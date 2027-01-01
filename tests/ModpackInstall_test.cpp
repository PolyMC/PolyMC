// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "FileSystem.h"
#include "InstanceList.h"
#include "InstanceStaging.h"
#include "cli/Command.h"
#include "cli/ExitCode.h"
#include "cli/ModpackCommands.h"
#include "cli/Output.h"
#include "cli/Parser.h"
#include "cli/Registry.h"
#include "minecraft/MinecraftInstance.h"
#include "modplatform/atlauncher/ATLOptionalModSelection.h"
#include "modplatform/atlauncher/ATLPackInstallTask.h"
#include "modplatform/atlauncher/ATLShareCode.h"
#include "modplatform/helpers/ModpackInstallPolicy.h"
#include "modplatform/helpers/ModpackResolver.h"
#include "modplatform/technic/SolderPackInstallTask.h"
#include "settings/SettingsObject.h"

#include <memory>

#ifndef Q_OS_WIN
#include <fcntl.h>
#include <sys/stat.h>
#else
#include <string>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

using namespace Qt::StringLiterals;

namespace
{

bool setPathMtimeHoursAgo(const QString& path, int hours_ago)
{
    const qint64 target = QDateTime::currentSecsSinceEpoch() -
                          static_cast<qint64>(hours_ago) * 3600;
#ifndef Q_OS_WIN
    struct timespec times[2]{};
    times[0].tv_sec = target;
    times[0].tv_nsec = 0;
    times[1].tv_sec = target;
    times[1].tv_nsec = 0;
    const QByteArray encoded = QFile::encodeName(path);
    return ::utimensat(AT_FDCWD, encoded.constData(), times,
                       AT_SYMLINK_NOFOLLOW) == 0;
#else
    const std::wstring wide = path.toStdWString();
    HANDLE handle = CreateFileW(
        wide.c_str(), FILE_WRITE_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    ULARGE_INTEGER uli{};
    uli.QuadPart =
        (static_cast<unsigned long long>(target) + 11644473600ULL) *
        10000000ULL;
    FILETIME ft{};
    ft.dwLowDateTime = uli.LowPart;
    ft.dwHighDateTime = uli.HighPart;
    const BOOL ok = SetFileTime(handle, nullptr, &ft, &ft);
    CloseHandle(handle);
    return ok != 0;
#endif
}

}  // namespace

class ModpackInstallTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testCollectBundledMods()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());

        QVERIFY(ModPlatform::collectBundledMods(temp.path()).isEmpty());

        const QString mod_a =
            FS::pathCombine(temp.path(), u"mods"_s, u"b-mod.jar"_s);
        const QString mod_b =
            FS::pathCombine(temp.path(), u"mods"_s, u"sub"_s, u"a-mod.jar"_s);
        const QString hidden_mod =
            FS::pathCombine(temp.path(), u"mods"_s, u".hidden.jar"_s);
        const QString hidden_sub_mod = FS::pathCombine(
            temp.path(), u"mods"_s, u".secret"_s, u"nested.jar"_s);
        const QString jar_mod =
            FS::pathCombine(temp.path(), u"jarmods"_s, u"patch.jar"_s);
        const QString core_mod =
            FS::pathCombine(temp.path(), u"coremods"_s, u"core.jar"_s);
        const QString config_file =
            FS::pathCombine(temp.path(), u"config"_s, u"test.toml"_s);
        QVERIFY(FS::write(mod_a, QByteArrayLiteral("a")));
        QVERIFY(FS::write(mod_b, QByteArrayLiteral("b")));
        QVERIFY(FS::write(hidden_mod, QByteArrayLiteral("h")));
        QVERIFY(FS::write(hidden_sub_mod, QByteArrayLiteral("hs")));
        QVERIFY(FS::write(jar_mod, QByteArrayLiteral("j")));
        QVERIFY(FS::write(core_mod, QByteArrayLiteral("c")));
        QVERIFY(FS::write(config_file, QByteArrayLiteral("cfg")));

        const QStringList mods = ModPlatform::collectBundledMods(temp.path());
        QCOMPARE(mods, QStringList({u"coremods/core.jar"_s,
                                    u"jarmods/patch.jar"_s,
                                    u"mods/.hidden.jar"_s,
                                    u"mods/.secret/nested.jar"_s,
                                    u"mods/b-mod.jar"_s,
                                    u"mods/sub/a-mod.jar"_s}));

        // Staging scan detects bundled mods placed in an alternate game root
        // (e.g. .minecraft/mods/sneaky.jar when primary game dir is minecraft)
        // as well as instance-root jarmods/, patches/, and libraries/.
        QTemporaryDir staging;
        QVERIFY(staging.isValid());
        QVERIFY(FS::write(
            FS::pathCombine(staging.path(), u"minecraft/mods/normal.jar"_s),
            QByteArrayLiteral("n")));
        QVERIFY(FS::write(
            FS::pathCombine(staging.path(), u".minecraft/mods/sneaky.jar"_s),
            QByteArrayLiteral("s")));
        QVERIFY(FS::write(
            FS::pathCombine(staging.path(), u"jarmods/root-jarmod.jar"_s),
            QByteArrayLiteral("j")));
        QVERIFY(FS::write(
            FS::pathCombine(staging.path(), u"patches/net.minecraft.json"_s),
            QByteArrayLiteral("{}")));
        QVERIFY(FS::write(
            FS::pathCombine(staging.path(), u"libraries/local-lib.jar"_s),
            QByteArrayLiteral("l")));
        const QStringList staging_mods =
            ModPlatform::collectBundledModsInStaging(staging.path(),
                                                     u"minecraft"_s);
        QCOMPARE(staging_mods,
                 QStringList({u".minecraft/mods/sneaky.jar"_s,
                              u"jarmods/root-jarmod.jar"_s,
                              u"libraries/local-lib.jar"_s,
                              u"mods/normal.jar"_s,
                              u"patches/net.minecraft.json"_s}));
    }

    void testAtlOptionalModSelectionAndShareCode()
    {
        ATLauncher::VersionMod lib;
        lib.name = u"SharedLib"_s;
        lib.optional = true;
        lib.effectively_hidden = true;

        ATLauncher::VersionMod map_a;
        map_a.name = u"MapA"_s;
        map_a.optional = true;
        map_a.selected = true;
        map_a.recommended = true;
        map_a.group = u"maps"_s;
        map_a.depends = {u"SharedLib"_s};

        ATLauncher::VersionMod map_b;
        map_b.name = u"MapB"_s;
        map_b.optional = true;
        map_b.group = u"maps"_s;
        map_b.warning = u"beta"_s;

        ATLauncher::VersionMod addon;
        addon.name = u"MapAAddon"_s;
        addon.optional = true;
        addon.depends = {u"MapA"_s};

        ATLauncher::PackVersion version;
        version.warnings.insert(u"beta"_s, u"Experimental mod"_s);
        version.mods = {lib, map_a, map_b, addon};

        ATLauncher::OptionalModSelection sel(
            ATLauncher::collectOptionalMods(version));
        // Default selection enables MapA and its hidden dependency SharedLib.
        QCOMPARE(sel.selectedMods(),
                 QVector<QString>({u"SharedLib"_s, u"MapA"_s}));

        // Enabling MapAAddon succeeds and keeps MapA + SharedLib.
        sel.setMod(sel.indexOf(u"MapAAddon"_s), true);
        QCOMPARE(sel.selectedMods(),
                 QVector<QString>({u"SharedLib"_s, u"MapA"_s, u"MapAAddon"_s}));

        // Enabling MapB (same group as MapA) disables MapA, cascades to
        // MapAAddon, and disables effectively_hidden SharedLib.
        sel.setMod(sel.indexOf(u"MapB"_s), true);
        QCOMPARE(sel.selectedMods(), QVector<QString>({u"MapB"_s}));
        QCOMPARE(sel.warningsForSelected(version),
                 QStringList({u"MapB: Experimental mod"_s}));

        // Explicit selection validates names and pulls dependencies.
        QVERIFY(!sel.applyExplicitMods({u"NoSuchMod"_s}));
        QVERIFY(sel.applyExplicitMods({u"mapaaddon"_s}));
        QCOMPARE(sel.selectedMods(),
                 QVector<QString>({u"SharedLib"_s, u"MapA"_s, u"MapAAddon"_s}));

        // Mutually exclusive group conflicts (direct and via dependency) fail
        // with an error naming the dropped mod instead of silently dropping it.
        const auto direct_conflict =
            sel.applyExplicitMods({u"MapA"_s, u"MapB"_s});
        QVERIFY(!direct_conflict);
        QVERIFY(direct_conflict.error().contains(u"MapA"_s));

        const auto dep_conflict =
            sel.applyExplicitMods({u"MapB"_s, u"MapAAddon"_s});
        QVERIFY(!dep_conflict);
        QVERIFY(dep_conflict.error().contains(u"MapB"_s));

        const auto reverse_dep_conflict =
            sel.applyExplicitMods({u"MapAAddon"_s, u"MapB"_s});
        QVERIFY(!reverse_dep_conflict);
        QVERIFY(reverse_dep_conflict.error().contains(u"MapAAddon"_s));

        // Share code JSON parsing and application.
        const QByteArray good_reply =
            "{"
            "\"error\":false,"
            "\"code\":200,"
            "\"message\":null,"
            "\"data\":{"
            "\"pack\":\"Example Pack\","
            "\"version\":\"1.2.3\","
            "\"mods\":{\"optional\":["
            "{\"name\":\"MapB\",\"selected\":true},"
            "{\"name\":\"MapA\",\"selected\":false}"
            "]}"
            "}"
            "}";
        const auto parsed = ATLauncher::parseShareCodeReply(good_reply);
        QVERIFY(static_cast<bool>(parsed));
        QVERIFY(ATLauncher::shareCodeMatchesPack(
            parsed.value(), u"Example Pack"_s, u"ExamplePack"_s));
        QVERIFY(!ATLauncher::shareCodeMatchesPack(
            parsed.value(), u"Other Pack"_s, u"OtherPack"_s));

        sel.applyShareCode(parsed.value());
        QCOMPARE(sel.selectedMods(), QVector<QString>({u"MapB"_s}));

        const QByteArray error_reply =
            "{"
            "\"error\":true,"
            "\"code\":404,"
            "\"message\":\"Share code not found\""
            "}";
        bool api_not_found = false;
        const auto err =
            ATLauncher::parseShareCodeReply(error_reply, &api_not_found);
        QVERIFY(!err);
        QVERIFY(api_not_found);
        QCOMPARE(err.error(), u"Share code not found"_s);

        // Non-404 API error does not flag api_not_found, while 410 does.
        const QByteArray gone_reply =
            "{"
            "\"error\":true,"
            "\"code\":410,"
            "\"message\":\"Share code expired\""
            "}";
        api_not_found = false;
        const auto err410 =
            ATLauncher::parseShareCodeReply(gone_reply, &api_not_found);
        QVERIFY(!err410);
        QVERIFY(api_not_found);

        const QByteArray server_err_reply =
            "{"
            "\"error\":true,"
            "\"code\":500,"
            "\"message\":\"Internal error\""
            "}";
        api_not_found = true;
        const auto err500 =
            ATLauncher::parseShareCodeReply(server_err_reply, &api_not_found);
        QVERIFY(!err500);
        QVERIFY(!api_not_found);

        // Empty share_code.pack must never match any pack.
        ATLauncher::ShareCode empty_pack_code;
        empty_pack_code.pack = QString();
        QVERIFY(!ATLauncher::shareCodeMatchesPack(
            empty_pack_code, u"Example Pack"_s, u"ExamplePack"_s));

        // applyExplicitMods rolls back selection cleanly on conflict.
        {
            const auto before = sel.selectedMods();
            QVERIFY(!sel.applyExplicitMods({u"MapA"_s, u"MapB"_s}));
            QCOMPARE(sel.selectedMods(), before);
        }

        // Cyclic exclusive-group + dependency edges must terminate cleanly
        // without stack overflow or unsatisfied dependencies.
        {
            ATLauncher::VersionMod cyc_a;
            cyc_a.name = u"CycA"_s;
            cyc_a.optional = true;
            cyc_a.group = u"exclusive"_s;
            cyc_a.depends = {u"CycB"_s};

            ATLauncher::VersionMod cyc_b;
            cyc_b.name = u"CycB"_s;
            cyc_b.optional = true;
            cyc_b.group = u"exclusive"_s;
            cyc_b.depends = {u"CycA"_s};

            ATLauncher::OptionalModSelection cyc_sel({cyc_a, cyc_b});
            cyc_sel.setMod(cyc_sel.indexOf(u"CycA"_s), true);
            QVERIFY(cyc_sel.selectedMods().isEmpty());
        }

        // Self-conflicting mod (depends on another mod in its own exclusive
        // group) is unsatisfiable and leaves state invariant-clean (no stuck
        // hidden deps, no group violations).
        {
            ATLauncher::VersionMod hidden_dep;
            hidden_dep.name = u"HiddenDep"_s;
            hidden_dep.optional = true;
            hidden_dep.effectively_hidden = true;

            ATLauncher::VersionMod mod_b;
            mod_b.name = u"PeerB"_s;
            mod_b.optional = true;
            mod_b.group = u"grp"_s;
            mod_b.depends = {u"HiddenDep"_s};

            ATLauncher::VersionMod mod_a;
            mod_a.name = u"PeerA"_s;
            mod_a.optional = true;
            mod_a.group = u"grp"_s;
            mod_a.depends = {u"HiddenDep"_s, u"PeerB"_s};

            ATLauncher::OptionalModSelection conflict_sel(
                {hidden_dep, mod_b, mod_a});
            conflict_sel.setMod(conflict_sel.indexOf(u"PeerA"_s), true);
            QVERIFY(conflict_sel.selectedMods().isEmpty());
            QVERIFY(!conflict_sel.isSelected(u"HiddenDep"_s));

            // PeerB itself is valid and cleanly enables PeerB + HiddenDep.
            conflict_sel.setMod(conflict_sel.indexOf(u"PeerB"_s), true);
            QCOMPARE(conflict_sel.selectedMods(),
                     QVector<QString>({u"HiddenDep"_s, u"PeerB"_s}));
        }

        // Acyclic DAG counterexamples:
        // (1) Unsatisfiable B depending on conflicting groups g1/g2 must NOT
        //     leave Y enabled with disabled dependency Z.
        {
            ATLauncher::VersionMod z;
            z.name = u"Z"_s;
            z.optional = true;
            z.group = u"g2"_s;

            ATLauncher::VersionMod y;
            y.name = u"Y"_s;
            y.optional = true;
            y.group = u"g1"_s;
            y.depends = {u"Z"_s};

            ATLauncher::VersionMod k;
            k.name = u"K"_s;
            k.optional = true;
            k.group = u"g2"_s;

            ATLauncher::VersionMod c;
            c.name = u"C"_s;
            c.optional = true;
            c.depends = {u"Y"_s, u"K"_s};

            ATLauncher::VersionMod b;
            b.name = u"B"_s;
            b.optional = true;
            b.group = u"g1"_s;
            b.depends = {u"C"_s};

            ATLauncher::OptionalModSelection dag_sel({z, y, k, c, b});
            dag_sel.setMod(dag_sel.indexOf(u"Y"_s), true);
            QCOMPARE(dag_sel.selectedMods(),
                     QVector<QString>({u"Z"_s, u"Y"_s}));
            dag_sel.setMod(dag_sel.indexOf(u"B"_s), true);
            QCOMPARE(dag_sel.selectedMods(),
                     QVector<QString>({u"Z"_s, u"Y"_s}));
        }

        // (2) Unsatisfiable G2 requiring two hidden/visible peers in group "h"
        //     must NOT enable both H1 and H2 simultaneously.
        {
            ATLauncher::VersionMod h1;
            h1.name = u"H1"_s;
            h1.optional = true;
            h1.effectively_hidden = true;
            h1.group = u"h"_s;

            ATLauncher::VersionMod h2;
            h2.name = u"H2"_s;
            h2.optional = true;
            h2.group = u"h"_s;

            ATLauncher::VersionMod g1;
            g1.name = u"G1"_s;
            g1.optional = true;
            g1.group = u"g"_s;
            g1.depends = {u"H1"_s};

            ATLauncher::VersionMod g2;
            g2.name = u"G2"_s;
            g2.optional = true;
            g2.group = u"g"_s;
            g2.depends = {u"H1"_s, u"H2"_s};

            ATLauncher::OptionalModSelection grp_sel({h1, h2, g1, g2});
            grp_sel.setMod(grp_sel.indexOf(u"G1"_s), true);
            QCOMPARE(grp_sel.selectedMods(),
                     QVector<QString>({u"H1"_s, u"G1"_s}));
            grp_sel.setMod(grp_sel.indexOf(u"G2"_s), true);
            QCOMPARE(grp_sel.selectedMods(),
                     QVector<QString>({u"H1"_s, u"G1"_s}));
        }

        // (3) Mutual cycle of hidden mods H1 <-> H2 depended on by visible A
        //     must both auto-disable when A is disabled.
        {
            ATLauncher::VersionMod h1;
            h1.name = u"H1"_s;
            h1.optional = true;
            h1.effectively_hidden = true;
            h1.depends = {u"H2"_s};

            ATLauncher::VersionMod h2;
            h2.name = u"H2"_s;
            h2.optional = true;
            h2.effectively_hidden = true;
            h2.depends = {u"H1"_s};

            ATLauncher::VersionMod vis;
            vis.name = u"Vis"_s;
            vis.optional = true;
            vis.depends = {u"H1"_s};

            ATLauncher::OptionalModSelection hid_sel({h1, h2, vis});
            hid_sel.setMod(hid_sel.indexOf(u"Vis"_s), true);
            QCOMPARE(hid_sel.selectedMods(),
                     QVector<QString>({u"H1"_s, u"H2"_s, u"Vis"_s}));
            hid_sel.setMod(hid_sel.indexOf(u"Vis"_s), false);
            QVERIFY(hid_sel.selectedMods().isEmpty());
        }

        // Non-exclusive dependency cycle A <-> B stays cleanly toggleable.
        {
            ATLauncher::VersionMod a;
            a.name = u"A"_s;
            a.optional = true;
            a.depends = {u"B"_s};

            ATLauncher::VersionMod b;
            b.name = u"B"_s;
            b.optional = true;
            b.depends = {u"A"_s};

            ATLauncher::OptionalModSelection loop_sel({a, b});
            loop_sel.setMod(loop_sel.indexOf(u"A"_s), true);
            QCOMPARE(loop_sel.selectedMods(),
                     QVector<QString>({u"A"_s, u"B"_s}));
            loop_sel.setMod(loop_sel.indexOf(u"A"_s), false);
            QVERIFY(loop_sel.selectedMods().isEmpty());
        }
    }

    void testParseModpackSpec()
    {
        const auto mr =
            ModPlatform::parseModpackSpec(u"modrinth:fabulously-optimized@6.4.0"_s);
        QVERIFY(static_cast<bool>(mr));
        QCOMPARE(mr.value().platform, ModPlatform::PackPlatform::Modrinth);
        QCOMPARE(mr.value().pack, u"fabulously-optimized"_s);
        QCOMPARE(mr.value().version, u"6.4.0"_s);

        const auto cf = ModPlatform::parseModpackSpec(u"cf:238222"_s);
        QVERIFY(static_cast<bool>(cf));
        QCOMPARE(cf.value().platform, ModPlatform::PackPlatform::CurseForge);
        QCOMPARE(cf.value().pack, u"238222"_s);
        QVERIFY(cf.value().version.isEmpty());

        const auto atl = ModPlatform::parseModpackSpec(u"atl:MyPack@1.0"_s);
        QVERIFY(static_cast<bool>(atl));
        QCOMPARE(atl.value().platform, ModPlatform::PackPlatform::ATLauncher);

        const auto ftb = ModPlatform::parseModpackSpec(u"ftb:100"_s);
        QVERIFY(static_cast<bool>(ftb));
        QCOMPARE(ftb.value().platform, ModPlatform::PackPlatform::FTB);

        const auto technic = ModPlatform::parseModpackSpec(u"technic:tekkit@1.2"_s);
        QVERIFY(static_cast<bool>(technic));
        QCOMPARE(technic.value().platform, ModPlatform::PackPlatform::Technic);

        const auto gtnh = ModPlatform::parseModpackSpec(u"gtnh:2.7.4"_s);
        QVERIFY(static_cast<bool>(gtnh));
        QCOMPARE(gtnh.value().platform, ModPlatform::PackPlatform::GTNH);
        QCOMPARE(gtnh.value().pack, u"2.7.4"_s);

        QVERIFY(!ModPlatform::parseModpackSpec(u"no-colon"_s));
        QVERIFY(!ModPlatform::parseModpackSpec(u"unknown:pack"_s));
        QVERIFY(!ModPlatform::parseModpackSpec(u"modrinth:"_s));
        QVERIFY(!ModPlatform::parseModpackSpec(u"modrinth:pack@"_s));
        QVERIFY(!ModPlatform::parseModpackSpec(u"modrinth:@1.0"_s));
    }

    void testPlatformSelectors()
    {
        ModPlatform::ResolveFailureKind kind =
            ModPlatform::ResolveFailureKind::None;

        // Modrinth version selection (latest, by id, by version number,
        // ambiguous rejection).
        QVector<Modrinth::ModpackVersion> mr_versions;
        mr_versions.append({u"Release 2"_s, u"2.0"_s, u"ver2"_s, u"p1"_s,
                            u"2025-02-01"_s, u"https://cdn.modrinth.com/2.mrpack"_s});
        mr_versions.append({u"Release 1"_s, u"1.0"_s, u"ver1"_s, u"p1"_s,
                            u"2025-01-01"_s, u"https://cdn.modrinth.com/1.mrpack"_s});
        const auto mr_latest =
            ModPlatform::selectModrinthVersion(mr_versions, {}, &kind);
        QVERIFY(static_cast<bool>(mr_latest));
        QCOMPARE(mr_latest.value().id, u"ver2"_s);

        const auto mr_by_num =
            ModPlatform::selectModrinthVersion(mr_versions, u"1.0"_s, &kind);
        QVERIFY(static_cast<bool>(mr_by_num));
        QCOMPARE(mr_by_num.value().id, u"ver1"_s);

        // Without @version, Modrinth prefers newest full release over newer
        // alpha/beta, falling back to newest when no release exists.
        {
            const QByteArray mr_json =
                "["
                "{"
                "\"id\":\"ver_alpha\",\"project_id\":\"p1\",\"name\":\"3.0 Alpha\","
                "\"version_number\":\"3.0-alpha.1\",\"version_type\":\"alpha\","
                "\"date_published\":\"2025-03-01T00:00:00Z\","
                "\"files\":[{\"primary\":true,\"url\":\"https://cdn.modrinth.com/3a.mrpack\"}]"
                "},"
                "{"
                "\"id\":\"ver_rel\",\"project_id\":\"p1\",\"name\":\"2.0 Release\","
                "\"version_number\":\"2.0.0\",\"version_type\":\"release\","
                "\"date_published\":\"2025-02-01T00:00:00Z\","
                "\"files\":[{\"primary\":true,\"url\":\"https://cdn.modrinth.com/2.mrpack\"}]"
                "}"
                "]";
            Modrinth::Modpack pack;
            QVERIFY(static_cast<bool>(Modrinth::loadIndexedVersions(
                pack, QJsonDocument::fromJson(mr_json))));
            const auto picked =
                ModPlatform::selectModrinthVersion(pack.versions, {}, &kind);
            QVERIFY(static_cast<bool>(picked));
            QCOMPARE(picked.value().id, u"ver_rel"_s);

            // Explicit @version still selects the alpha.
            const auto explicit_alpha = ModPlatform::selectModrinthVersion(
                pack.versions, u"3.0-alpha.1"_s, &kind);
            QVERIFY(static_cast<bool>(explicit_alpha));
            QCOMPARE(explicit_alpha.value().id, u"ver_alpha"_s);

            // When only pre-releases exist, fall back to newest.
            const QByteArray mr_beta_only =
                "["
                "{"
                "\"id\":\"ver_b2\",\"project_id\":\"p1\",\"name\":\"Beta 2\","
                "\"version_number\":\"0.2-beta\",\"version_type\":\"beta\","
                "\"date_published\":\"2025-02-01T00:00:00Z\","
                "\"files\":[{\"primary\":true,\"url\":\"https://cdn.modrinth.com/b2.mrpack\"}]"
                "},"
                "{"
                "\"id\":\"ver_a1\",\"project_id\":\"p1\",\"name\":\"Alpha 1\","
                "\"version_number\":\"0.1-alpha\",\"version_type\":\"alpha\","
                "\"date_published\":\"2025-01-01T00:00:00Z\","
                "\"files\":[{\"primary\":true,\"url\":\"https://cdn.modrinth.com/a1.mrpack\"}]"
                "}"
                "]";
            Modrinth::Modpack beta_pack;
            QVERIFY(static_cast<bool>(Modrinth::loadIndexedVersions(
                beta_pack, QJsonDocument::fromJson(mr_beta_only))));
            const auto picked_beta = ModPlatform::selectModrinthVersion(
                beta_pack.versions, {}, &kind);
            QVERIFY(static_cast<bool>(picked_beta));
            QCOMPARE(picked_beta.value().id, u"ver_b2"_s);
        }

        // Without @version, CurseForge prefers newest downloadable full release
        // (releaseType=1) over newer alpha (3) or beta (2), falling back to
        // newest downloadable file when no release exists.
        {
            const QByteArray cf_json =
                "["
                "{\"id\":300,\"displayName\":\"16.1.0-alpha.3\",\"releaseType\":3,\"gameVersions\":[\"1.21\"],\"downloadUrl\":\"https://edge.forgecdn.net/300.zip\"},"
                "{\"id\":250,\"displayName\":\"16.0.1-blocked\",\"releaseType\":1,\"gameVersions\":[\"1.21\"],\"downloadUrl\":\"\"},"
                "{\"id\":200,\"displayName\":\"16.0.0\",\"releaseType\":1,\"gameVersions\":[\"1.21\"],\"downloadUrl\":\"https://edge.forgecdn.net/200.zip\"}"
                "]";
            const auto parsed = ModPlatform::parseFlameFileList(
                QJsonDocument::fromJson(cf_json).array(), 42);
            QVERIFY(static_cast<bool>(parsed));
            const auto picked = ModPlatform::selectFlameVersion(
                parsed.value(), {}, true, &kind);
            QVERIFY(static_cast<bool>(picked));
            QCOMPARE(picked.value().fileId, 200);

            const QByteArray cf_pre_only =
                "["
                "{\"id\":400,\"displayName\":\"1.0-beta.2\",\"releaseType\":2,\"gameVersions\":[\"1.21\"],\"downloadUrl\":\"https://edge.forgecdn.net/400.zip\"},"
                "{\"id\":350,\"displayName\":\"1.0-alpha.1\",\"releaseType\":3,\"gameVersions\":[\"1.21\"],\"downloadUrl\":\"https://edge.forgecdn.net/350.zip\"}"
                "]";
            const auto parsed_pre = ModPlatform::parseFlameFileList(
                QJsonDocument::fromJson(cf_pre_only).array(), 42);
            QVERIFY(static_cast<bool>(parsed_pre));
            const auto picked_pre = ModPlatform::selectFlameVersion(
                parsed_pre.value(), {}, true, &kind);
            QVERIFY(static_cast<bool>(picked_pre));
            QCOMPARE(picked_pre.value().fileId, 400);
        }

        // CurseForge opt-out must fail with ActionRequired, never fabricate URL.
        QVector<Flame::IndexedVersion> cf_versions;
        cf_versions.append({10, 200, u"v2"_s, u"1.20.1"_s, QString()});
        cf_versions.append(
            {10, 100, u"v1"_s, u"1.20.1"_s, u"https://edge.forgecdn.net/v1.zip"_s});
        const auto cf_blocked =
            ModPlatform::selectFlameVersion(cf_versions, u"200"_s, true, &kind);
        QVERIFY(!cf_blocked);
        QCOMPARE(kind, ModPlatform::ResolveFailureKind::ActionRequired);

        const auto cf_latest_ok =
            ModPlatform::selectFlameVersion(cf_versions, {}, true, &kind);
        QVERIFY(static_cast<bool>(cf_latest_ok));
        QCOMPARE(cf_latest_ok.value().fileId, 100);

        QVector<Flame::IndexedVersion> cf_all_blocked;
        cf_all_blocked.append({10, 200, u"v2"_s, u"1.20.1"_s, QString()});
        const auto cf_opt_out =
            ModPlatform::selectFlameVersion(cf_all_blocked, {}, false, &kind);
        QVERIFY(!cf_opt_out);
        QCOMPARE(kind, ModPlatform::ResolveFailureKind::ActionRequired);

        // Even if a downloadUrl is present, allowModDistribution=false must
        // never be bypassed.
        const auto cf_opt_out_with_url =
            ModPlatform::selectFlameVersion(cf_versions, {}, false, &kind);
        QVERIFY(!cf_opt_out_with_url);
        QCOMPARE(kind, ModPlatform::ResolveFailureKind::ActionRequired);

        // Remote modpack URL validation explicitly rejects file:// (including
        // UNC file://), empty hosts, embedded credentials, and unsupported
        // schemes.
        {
            QVERIFY(static_cast<bool>(ModPlatform::validateRemoteModpackUrl(
                QUrl(u"https://cdn.modrinth.com/pack.mrpack"_s), false)));
            QVERIFY(!ModPlatform::validateRemoteModpackUrl(
                QUrl(u"http://cdn.modrinth.com/pack.mrpack"_s), false));
            QVERIFY(static_cast<bool>(ModPlatform::validateRemoteModpackUrl(
                QUrl(u"http://technic.example/pack.zip"_s), true)));
            QVERIFY(!ModPlatform::validateRemoteModpackUrl(
                QUrl(u"https://user:pass@cdn.modrinth.com/pack.mrpack"_s),
                true));
            QVERIFY(!ModPlatform::validateRemoteModpackUrl(
                QUrl(u"file:///etc/passwd"_s), true));
            QVERIFY(!ModPlatform::validateRemoteModpackUrl(
                QUrl(u"file://evil-smb/share/pack.zip"_s), true));
            QVERIFY(!ModPlatform::validateRemoteModpackUrl(
                QUrl(u"ftp://example.invalid/pack.zip"_s), true));
            QVERIFY(!ModPlatform::validateRemoteModpackUrl(
                QUrl(u"https:///no-host.zip"_s), true));

            // Solder base URL normalization rejects query/fragment/credentials
            // and safely appends encoded path segments.
            const auto solder_ok = ModPlatform::validateSolderBaseUrl(
                u"  https://solder.example/api///  "_s);
            QVERIFY(static_cast<bool>(solder_ok));
            QCOMPARE(ModPlatform::appendEncodedUrlPath(
                         solder_ok.value(),
                         {u"modpack"_s,
                          QString::fromUtf8(
                              QUrl::toPercentEncoding(u"my pack"_s)),
                          QString::fromUtf8(
                              QUrl::toPercentEncoding(u"../1.0"_s))})
                         .toString(QUrl::FullyEncoded),
                     u"https://solder.example/api/modpack/my%20pack/..%2F1.0"_s);
            QVERIFY(!ModPlatform::validateSolderBaseUrl(
                u"https://solder.example/api?foo=1"_s));
            QVERIFY(!ModPlatform::validateSolderBaseUrl(
                u"https://solder.example/api#frag"_s));
            QVERIFY(!ModPlatform::validateSolderBaseUrl(
                u"file:///tmp/solder"_s));

            // Display website URL sanitization strips credentials/query/frag
            // and drops javascript:/file:/control-char URLs.
            QCOMPARE(
                ModPlatform::sanitizeRemoteDisplayUrl(
                    u"https://user:secret@example.invalid/pack?token=abc#f"_s),
                u"https://example.invalid/pack"_s);
            QVERIFY(ModPlatform::sanitizeRemoteDisplayUrl(
                        u"javascript:alert(1)"_s)
                        .isEmpty());
            QVERIFY(ModPlatform::sanitizeRemoteDisplayUrl(
                        u"file:///etc/passwd"_s)
                        .isEmpty());
            QVERIFY(ModPlatform::sanitizeRemoteDisplayUrl(
                        u"https://example.invalid/a\nb"_s)
                        .isEmpty());
        }

        // Positive integer parsing rejects 0 and overflow; leading-zero
        // CurseForge file IDs match numerically; duplicate page-boundary file
        // IDs are deduplicated instead of falsely flagged as ambiguous.
        {
            int parsed32 = 0;
            QVERIFY(!ModPlatform::parsePositiveInt32(u"0"_s, parsed32));
            QVERIFY(!ModPlatform::parsePositiveInt32(
                u"99999999999999999"_s, parsed32));
            QVERIFY(ModPlatform::parsePositiveInt32(u"0012345"_s, parsed32));
            QCOMPARE(parsed32, 12345);

            const QByteArray dup_json =
                "["
                "{\"id\":12345,\"displayName\":\"1.0.0\",\"releaseType\":1,\"gameVersions\":[\"1.21\"],\"downloadUrl\":\"https://edge.forgecdn.net/12345.zip\"},"
                "{\"id\":12345,\"displayName\":\"1.0.0\",\"releaseType\":1,\"gameVersions\":[\"1.21\"],\"downloadUrl\":\"https://edge.forgecdn.net/12345.zip\"}"
                "]";
            const auto deduped = ModPlatform::parseFlameFileList(
                QJsonDocument::fromJson(dup_json).array(), 42);
            QVERIFY(static_cast<bool>(deduped));
            QCOMPARE(deduped.value().size(), 1);

            const auto by_name = ModPlatform::selectFlameVersion(
                deduped.value(), u"1.0.0"_s, true, &kind);
            QVERIFY(static_cast<bool>(by_name));
            QCOMPARE(by_name.value().fileId, 12345);

            const auto by_padded_id = ModPlatform::selectFlameVersion(
                deduped.value(), u"0012345"_s, true, &kind);
            QVERIFY(static_cast<bool>(by_padded_id));
            QCOMPARE(by_padded_id.value().fileId, 12345);
        }

        // CurseForge file-list pagination helper follows pagination metadata up
        // to the safety page cap and stops cleanly on completion or cap.
        {
            const QJsonObject p1 = QJsonDocument::fromJson(
                "{\"pagination\":{\"index\":0,\"pageSize\":50,\"resultCount\":50,\"totalCount\":120}}")
                                       .object();
            const auto next1 =
                ModPlatform::parseFlameFilesPagination(p1, 0, 50, 1);
            QVERIFY(next1.has_more);
            QCOMPARE(next1.next_index, 50);

            const QJsonObject p3 = QJsonDocument::fromJson(
                "{\"pagination\":{\"index\":100,\"pageSize\":50,\"resultCount\":20,\"totalCount\":120}}")
                                       .object();
            const auto next3 =
                ModPlatform::parseFlameFilesPagination(p3, 100, 20, 3);
            QVERIFY(!next3.has_more);

            // Safety cap at 20 pages stops even when totalCount is larger.
            const QJsonObject p20 = QJsonDocument::fromJson(
                "{\"pagination\":{\"index\":950,\"pageSize\":50,\"resultCount\":50,\"totalCount\":5000}}")
                                        .object();
            const auto next20 =
                ModPlatform::parseFlameFilesPagination(p20, 950, 50, 20);
            QVERIFY(!next20.has_more);

            // Missing pagination or empty page stops safely; oversized
            // resultCount clamps to fetched_count so items are not skipped.
            QVERIFY(!ModPlatform::parseFlameFilesPagination(
                         QJsonObject{}, 0, 50, 1)
                         .has_more);
            QVERIFY(!ModPlatform::parseFlameFilesPagination(p1, 50, 0, 2)
                         .has_more);
            const auto clamped =
                ModPlatform::parseFlameFilesPagination(p1, 0, 25, 1);
            QVERIFY(clamped.has_more);
            QCOMPARE(clamped.next_index, 25);
        }

        // FTB versions are oldest-first; latest picks the last entry.
        FTB::Modpack ftb_pack;
        ftb_pack.id = 95;
        ftb_pack.name = u"FTB Pack"_s;
        ftb_pack.versions.append({1, u"1.0.0"_s, u"Release"_s, 10, {}});
        ftb_pack.versions.append({2, u"1.1.0"_s, u"Release"_s, 20, {}});
        const auto ftb_latest =
            ModPlatform::selectFtbVersion(ftb_pack, {}, &kind);
        QVERIFY(static_cast<bool>(ftb_latest));
        QCOMPARE(ftb_latest.value().name, u"1.1.0"_s);
        const auto ftb_by_id =
            ModPlatform::selectFtbVersion(ftb_pack, u"1"_s, &kind);
        QVERIFY(static_cast<bool>(ftb_by_id));
        QCOMPARE(ftb_by_id.value().name, u"1.0.0"_s);

        // Duplicate FTB version names fail as ambiguous; numeric ID resolves
        // unambiguously.
        {
            FTB::Modpack dup_ftb;
            dup_ftb.id = 96;
            dup_ftb.name = u"Dup FTB"_s;
            dup_ftb.versions.append({10, u"1.0.0"_s, u"Release"_s, 10, {}});
            dup_ftb.versions.append({11, u"1.0.0"_s, u"Release"_s, 20, {}});
            const auto ambig =
                ModPlatform::selectFtbVersion(dup_ftb, u"1.0.0"_s, &kind);
            QVERIFY(!ambig);
            QCOMPARE(kind, ModPlatform::ResolveFailureKind::UsageError);
            const auto exact_id =
                ModPlatform::selectFtbVersion(dup_ftb, u"11"_s, &kind);
            QVERIFY(static_cast<bool>(exact_id));
            QCOMPARE(exact_id.value().id, 11);
        }

        // ATLauncher pack & version selection.
        ATLauncher::IndexedPack atl_pack;
        atl_pack.id = 42;
        atl_pack.name = u"Cool Pack"_s;
        atl_pack.safeName = u"CoolPack"_s;
        atl_pack.versions.append({u"2.0"_s, u"1.20.1"_s});
        atl_pack.versions.append({u"1.0"_s, u"1.19.2"_s});
        const auto atl_found = ModPlatform::selectAtlPack(
            {atl_pack}, u"cool-pack"_s, &kind);
        QVERIFY(static_cast<bool>(atl_found));
        QCOMPARE(atl_found.value().id, 42);
        const auto atl_ver =
            ModPlatform::selectAtlVersion(atl_found.value(), u"1.0"_s, &kind);
        QVERIFY(static_cast<bool>(atl_ver));
        QCOMPARE(atl_ver.value().minecraft, u"1.19.2"_s);

        // Technic Solder version selection.
        TechnicSolder::Pack solder;
        solder.recommended = u"1.5"_s;
        solder.latest = u"1.6"_s;
        solder.builds = {u"1.4"_s, u"1.5"_s, u"1.6"_s};
        const auto solder_rec =
            ModPlatform::selectTechnicSolderVersion(solder, {}, {}, &kind);
        QVERIFY(static_cast<bool>(solder_rec));
        QCOMPARE(solder_rec.value(), u"1.5"_s);
        const auto solder_missing = ModPlatform::selectTechnicSolderVersion(
            solder, u"9.9"_s, {}, &kind);
        QVERIFY(!solder_missing);
        QCOMPARE(kind, ModPlatform::ResolveFailureKind::NotFound);

        // GTNH download Java selection.
        QVector<Gtnh::Download> gtnh_dls = {
            {u"https://example.invalid/j21.zip"_s, 17, 25},
            {u"https://example.invalid/j8.zip"_s, 8, 8},
        };
        const auto gtnh_j8 =
            ModPlatform::selectGtnhDownload(gtnh_dls, 8, &kind);
        QVERIFY(static_cast<bool>(gtnh_j8));
        QCOMPARE(gtnh_j8.value().min_java, 8);
        const auto gtnh_j21 =
            ModPlatform::selectGtnhDownload(gtnh_dls, 21, &kind);
        QVERIFY(static_cast<bool>(gtnh_j21));
        QCOMPARE(gtnh_j21.value().min_java, 17);
        const auto gtnh_bad_java =
            ModPlatform::selectGtnhDownload(gtnh_dls, 11, &kind);
        QVERIFY(!gtnh_bad_java);
        QCOMPARE(kind, ModPlatform::ResolveFailureKind::NotFound);
    }

    void testCliModpackParsingAndValidation()
    {
        Cli::Registry registry;
        Cli::registerBuiltinCommands(registry);

        // modpack install with repeatable --optional-mod and global --json
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"modpack"_s, u"install"_s,
                 u"atlauncher:MyPack@1.0"_s, u"--optional-mod"_s, u"MapA"_s,
                 u"--optional-mod"_s, u"MapB"_s, u"--allow-blocked"_s,
                 u"--json"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Command);
            QVERIFY(res.m_command != nullptr);
            QCOMPARE(res.m_command->fullName(), u"modpack install"_s);
            QVERIFY(res.m_json);
            QCOMPARE(res.m_command_args.m_positional,
                     QStringList({u"atlauncher:MyPack@1.0"_s}));
            QCOMPARE(res.m_command_args.optionValues(u"optional-mod"_s),
                     QStringList({u"MapA"_s, u"MapB"_s}));
            QVERIFY(res.m_command_args.hasOption(u"allow-blocked"_s));
        }

        // Legacy --import + --launch is rejected as usage error.
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"-I"_s, u"pack.zip"_s, u"-l"_s, u"inst1"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }

        // Empty --import value is rejected as usage error (not GUI fallback).
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"--import"_s, u""_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }

        // ModpackImportCommand supports forwarding ONLY for legacy -I/--import,
        // and restricts ?client=y -> /file rewrite to CurseForge hosts.
        {
            Cli::Command* import_cmd = registry.find(u"modpack"_s, u"import"_s);
            QVERIFY(import_cmd != nullptr);

            Cli::ParsedCommandArgs normal_args;
            normal_args.m_from_legacy_flag = false;
            QVERIFY(!import_cmd->supportsForwarding(normal_args));

            Cli::ParsedCommandArgs legacy_args;
            legacy_args.m_from_legacy_flag = true;
            QVERIFY(import_cmd->supportsForwarding(legacy_args));

            Cli::Context cf_ctx;
            cf_ctx.m_args.m_from_legacy_flag = true;
            cf_ctx.m_args.m_positional = {
                u"https://www.curseforge.com/minecraft/modpacks/foo/download/123?client=y"_s};
            const auto cf_msg = import_cmd->buildForwardMessage(cf_ctx);
            QVERIFY(cf_msg.has_value());
            QCOMPARE(
                cf_msg->args.value(u"path"_s),
                u"https://www.curseforge.com/minecraft/modpacks/foo/download/123/file"_s);

            // Trailing slash, uppercase query, extra param, and fragment.
            cf_ctx.m_args.m_positional = {
                u"https://www.curseforge.com/minecraft/modpacks/foo/download/123/?foo=1&CLIENT=Y#frag"_s};
            const auto cf_complex = import_cmd->buildForwardMessage(cf_ctx);
            QVERIFY(cf_complex.has_value());
            QCOMPARE(
                cf_complex->args.value(u"path"_s),
                u"https://www.curseforge.com/minecraft/modpacks/foo/download/123/file?foo=1#frag"_s);

            // Already ends with /file -> do not append /file/file.
            cf_ctx.m_args.m_positional = {
                u"https://www.curseforge.com/minecraft/modpacks/foo/download/123/file?client=y"_s};
            const auto cf_dup = import_cmd->buildForwardMessage(cf_ctx);
            QVERIFY(cf_dup.has_value());
            QCOMPARE(
                cf_dup->args.value(u"path"_s),
                u"https://www.curseforge.com/minecraft/modpacks/foo/download/123/file"_s);

            Cli::Context other_ctx;
            other_ctx.m_args.m_from_legacy_flag = true;
            other_ctx.m_args.m_positional = {
                u"https://example.invalid/download/123?client=y"_s};
            const auto other_msg = import_cmd->buildForwardMessage(other_ctx);
            QVERIFY(other_msg.has_value());
            QCOMPARE(other_msg->args.value(u"path"_s),
                     u"https://example.invalid/download/123?client=y"_s);

            // Malformed URL with credentials/token must not leak secrets.
            QBuffer bad_out;
            QBuffer bad_err;
            QVERIFY(bad_out.open(QIODevice::WriteOnly));
            QVERIFY(bad_err.open(QIODevice::WriteOnly));
            Cli::Output bad_output(true, false, &bad_out, &bad_err);
            Cli::Context bad_ctx;
            bad_ctx.m_output = &bad_output;
            bad_ctx.m_args.m_from_legacy_flag = true;
            bad_ctx.m_args.m_positional = {
                u"https://user:topsecret@:80/pack.zip?token=leakme#fragsecret"_s};
            QVERIFY(!import_cmd->buildForwardMessage(bad_ctx).has_value());
            QVERIFY(!bad_out.data().contains("topsecret"));
            QVERIFY(!bad_out.data().contains("leakme"));
            QVERIFY(!bad_out.data().contains("fragsecret"));
        }

        // Legacy -I / --import selects offscreen platform before QApplication.
        {
            char arg0[] = "polymc";
            char arg1[] = "-I";
            char arg2[] = "/tmp/pack.zip";
            char* argv[] = {arg0, arg1, arg2, nullptr};
            QVERIFY(Cli::wantsOffscreenPlatform(3, argv, registry));
        }

        // Missing local file on modpack import fails with ExitCode::NotFound
        // and emits valid JSON error envelope.
        {
            QTemporaryDir temp;
            QVERIFY(temp.isValid());
            const auto parsed = Cli::Parser::parse(
                {u"polymc"_s, u"--json"_s, u"modpack"_s, u"import"_s,
                 u"does-not-exist.mrpack"_s},
                registry);
            QCOMPARE(parsed.m_mode, Cli::ParseMode::Command);

            QBuffer out_buf;
            QBuffer err_buf;
            QVERIFY(out_buf.open(QIODevice::WriteOnly));
            QVERIFY(err_buf.open(QIODevice::WriteOnly));
            Cli::Output output(true, false, &out_buf, &err_buf);

            Cli::Context ctx;
            ctx.m_output = &output;
            ctx.m_original_cwd = temp.path();
            ctx.m_args = parsed.m_command_args;

            QSignalSpy done(parsed.m_command, &Cli::Command::finished);
            parsed.m_command->start(ctx);
            QCOMPARE(done.count(), 1);
            QCOMPARE(done.at(0).at(0).value<Cli::ExitCode>(),
                     Cli::ExitCode::NotFound);

            const QJsonDocument doc = QJsonDocument::fromJson(out_buf.data());
            QVERIFY(doc.isObject());
            const QJsonObject err = doc.object().value("error"_L1).toObject();
            QCOMPARE(err.value("code"_L1).toString(), u"not-found"_s);
            QCOMPARE(err.value("exitCode"_L1).toInt(), 3);
        }

        // ATLauncher-only flags rejected on Modrinth with UsageError (exit 2).
        {
            const auto parsed = Cli::Parser::parse(
                {u"polymc"_s, u"--json"_s, u"modpack"_s, u"install"_s,
                 u"modrinth:fabulously-optimized"_s, u"--share-code"_s,
                 u"ABC123"_s},
                registry);
            QCOMPARE(parsed.m_mode, Cli::ParseMode::Command);

            QBuffer out_buf;
            QBuffer err_buf;
            QVERIFY(out_buf.open(QIODevice::WriteOnly));
            QVERIFY(err_buf.open(QIODevice::WriteOnly));
            Cli::Output output(true, false, &out_buf, &err_buf);

            Cli::Context ctx;
            ctx.m_output = &output;
            ctx.m_args = parsed.m_command_args;

            QSignalSpy done(parsed.m_command, &Cli::Command::finished);
            parsed.m_command->start(ctx);
            QCOMPARE(done.count(), 1);
            QCOMPARE(done.at(0).at(0).value<Cli::ExitCode>(),
                     Cli::ExitCode::UsageError);

            const QJsonDocument doc = QJsonDocument::fromJson(out_buf.data());
            const QJsonObject err = doc.object().value("error"_L1).toObject();
            QCOMPARE(err.value("code"_L1).toString(), u"usage-error"_s);
            QCOMPARE(err.value("exitCode"_L1).toInt(), 2);
        }

        // modpack optional-mods rejects non-ATLauncher platforms.
        {
            const auto parsed = Cli::Parser::parse(
                {u"polymc"_s, u"modpack"_s, u"optional-mods"_s, u"ftb:95"_s},
                registry);
            QCOMPARE(parsed.m_mode, Cli::ParseMode::Command);

            QBuffer out_buf;
            QBuffer err_buf;
            QVERIFY(out_buf.open(QIODevice::WriteOnly));
            QVERIFY(err_buf.open(QIODevice::WriteOnly));
            Cli::Output output(false, false, &out_buf, &err_buf);

            Cli::Context ctx;
            ctx.m_output = &output;
            ctx.m_args = parsed.m_command_args;

            QSignalSpy done(parsed.m_command, &Cli::Command::finished);
            parsed.m_command->start(ctx);
            QCOMPARE(done.count(), 1);
            QCOMPARE(done.at(0).at(0).value<Cli::ExitCode>(),
                     Cli::ExitCode::UsageError);
        }

        // modpack update requires --yes (exits 8 UserActionNeeded).
        {
            QTemporaryDir temp;
            QVERIFY(temp.isValid());
            const QString dummy_zip =
                FS::pathCombine(temp.path(), u"pack.zip"_s);
            QVERIFY(FS::write(dummy_zip, QByteArrayLiteral("zip")));

            const auto parsed = Cli::Parser::parse(
                {u"polymc"_s, u"--json"_s, u"modpack"_s, u"update"_s,
                 u"myinst"_s, u"pack.zip"_s},
                registry);
            QCOMPARE(parsed.m_mode, Cli::ParseMode::Command);

            QBuffer out_buf;
            QBuffer err_buf;
            QVERIFY(out_buf.open(QIODevice::WriteOnly));
            QVERIFY(err_buf.open(QIODevice::WriteOnly));
            Cli::Output output(true, false, &out_buf, &err_buf);

            Cli::Context ctx;
            ctx.m_output = &output;
            ctx.m_original_cwd = temp.path();
            ctx.m_args = parsed.m_command_args;

            QSignalSpy done(parsed.m_command, &Cli::Command::finished);
            parsed.m_command->start(ctx);
            QCOMPARE(done.count(), 1);
            QCOMPARE(done.at(0).at(0).value<Cli::ExitCode>(),
                     Cli::ExitCode::UserActionNeeded);

            const QJsonDocument doc = QJsonDocument::fromJson(out_buf.data());
            const QJsonObject err = doc.object().value("error"_L1).toObject();
            QCOMPARE(err.value("code"_L1).toString(), u"user-action-needed"_s);
            QCOMPARE(err.value("exitCode"_L1).toInt(), 8);
            QCOMPARE(err.value("details"_L1)
                         .toObject()
                         .value("kind"_L1)
                         .toString(),
                     u"confirmation-required"_s);
        }

        // ActionRequired JSON and human message include blocked names & URLs.
        {
            ModPlatform::ModpackActionRequired action;
            action.kind = ModPlatform::ActionRequiredKind::BlockedMods;
            action.message = u"Blocked mods detected."_s;
            action.blocked_mods.append(
                {u"mod-a.jar"_s, u"https://example.invalid/mod-a"_s, u"mods"_s});

            const QJsonObject details = Cli::actionRequiredToJson(action);
            QCOMPARE(details.value("kind"_L1).toString(), u"blocked-mods"_s);
            const QJsonArray blocked = details.value("blockedMods"_L1).toArray();
            QCOMPARE(blocked.size(), 1);
            QCOMPARE(blocked.at(0).toObject().value("name"_L1).toString(),
                     u"mod-a.jar"_s);
            QCOMPARE(blocked.at(0).toObject().value("url"_L1).toString(),
                     u"https://example.invalid/mod-a"_s);

            const QString msg = Cli::formatActionRequiredMessage(action);
            QVERIFY(msg.contains(u"mod-a.jar"_s));
            QVERIFY(msg.contains(u"https://example.invalid/mod-a"_s));
            QVERIFY(msg.contains(u"--allow-blocked"_s));
        }

        // ActionRequired JSON and human message for UntrustedMods,
        // LoaderVersionRequired, and ThirdPartyDownloadsDisabled.
        {
            ModPlatform::ModpackActionRequired untrusted;
            untrusted.kind = ModPlatform::ActionRequiredKind::UntrustedMods;
            untrusted.message = u"Untrusted mods detected."_s;
            untrusted.untrusted_mods.append(
                {u"mods/ext.jar"_s, {u"https://github.com/org/repo/ext.jar"_s}});
            untrusted.untrusted_mods.append({u"mods/bundled.jar"_s, {}});

            const QJsonObject details = Cli::actionRequiredToJson(untrusted);
            QCOMPARE(details.value("kind"_L1).toString(), u"untrusted-mods"_s);
            const QJsonArray mods = details.value("untrustedMods"_L1).toArray();
            QCOMPARE(mods.size(), 2);
            QCOMPARE(mods.at(0).toObject().value("path"_L1).toString(),
                     u"mods/ext.jar"_s);

            const QString msg = Cli::formatActionRequiredMessage(untrusted);
            QVERIFY(msg.contains(u"mods/ext.jar"_s));
            QVERIFY(msg.contains(u"https://github.com/org/repo/ext.jar"_s));
            QVERIFY(msg.contains(u"mods/bundled.jar (bundled)"_s));
            QVERIFY(msg.contains(u"--allow-untrusted"_s));
        }

        {
            ModPlatform::ModpackActionRequired opt_out;
            opt_out.kind =
                ModPlatform::ActionRequiredKind::ThirdPartyDownloadsDisabled;
            opt_out.message = u"Third-party downloads disabled."_s;
            const QString site =
                u"https://www.curseforge.com/minecraft/modpacks/example"_s;
            const QJsonObject details =
                Cli::actionRequiredToJson(opt_out, site);
            QCOMPARE(details.value("kind"_L1).toString(),
                     u"third-party-downloads-disabled"_s);
            QCOMPARE(details.value("websiteUrl"_L1).toString(), site);
            const QString msg = Cli::formatActionRequiredMessage(opt_out, site);
            QVERIFY(msg.contains(site));
        }

        // Mutually exclusive ATLauncher options, empty --optional-mod, and
        // invalid --java rejected.
        {
            const QList<QStringList> bad_invocations = {
                {u"polymc"_s, u"modpack"_s, u"install"_s, u"atlauncher:Pack"_s,
                 u"--share-code"_s, u"ABC"_s, u"--optional-mod"_s, u"ModA"_s},
                {u"polymc"_s, u"modpack"_s, u"install"_s, u"atlauncher:Pack"_s,
                 u"--optional-mod"_s, u"   "_s},
                {u"polymc"_s, u"modpack"_s, u"install"_s, u"atlauncher:Pack"_s,
                 u"--optional-mods"_s, u"invalid-preset"_s},
                {u"polymc"_s, u"modpack"_s, u"install"_s, u"modrinth:pack"_s,
                 u"--java"_s, u"21"_s},
                {u"polymc"_s, u"modpack"_s, u"install"_s, u"gtnh:gtnh"_s,
                 u"--java"_s, u"0"_s},
                {u"polymc"_s, u"modpack"_s, u"import"_s,
                 u"ftp://example.invalid/pack.zip"_s},
            };

            for (const QStringList& argv : bad_invocations)
            {
                Cli::Registry fresh_registry;
                Cli::registerBuiltinCommands(fresh_registry);
                const auto parsed = Cli::Parser::parse(argv, fresh_registry);
                QCOMPARE(parsed.m_mode, Cli::ParseMode::Command);
                QBuffer out_buf;
                QBuffer err_buf;
                QVERIFY(out_buf.open(QIODevice::WriteOnly));
                QVERIFY(err_buf.open(QIODevice::WriteOnly));
                Cli::Output output(false, false, &out_buf, &err_buf);
                Cli::Context ctx;
                ctx.m_output = &output;
                ctx.m_args = parsed.m_command_args;

                QSignalSpy done(parsed.m_command, &Cli::Command::finished);
                parsed.m_command->start(ctx);
                QCOMPARE(done.count(), 1);
                QCOMPARE(done.at(0).at(0).value<Cli::ExitCode>(),
                         Cli::ExitCode::UsageError);
            }
        }
    }

    void testCurseForgeKeyConsentAndLocalStandIn()
    {
        // Consent matrix
        QCOMPARE(ModPlatform::checkHeadlessFlameKey(
                     u"saved-key"_s, u"https://example.invalid/api"_s, false),
                 ModPlatform::FlameKeyStatus::Available);
        QCOMPARE(ModPlatform::checkHeadlessFlameKey(
                     {}, u"https://example.invalid/api"_s, false),
                 ModPlatform::FlameKeyStatus::ConsentRequired);
        QCOMPARE(ModPlatform::checkHeadlessFlameKey(
                     {}, u"https://example.invalid/api"_s, true),
                 ModPlatform::FlameKeyStatus::ShouldFetch);
        QCOMPARE(ModPlatform::checkHeadlessFlameKey({}, {}, true),
                 ModPlatform::FlameKeyStatus::Unavailable);

        // Notice matches GUI Terms of Service text and formats CLI action.
        const auto key_action = ModPlatform::makeCurseForgeKeyRequiredAction();
        QCOMPARE(key_action.kind,
                 ModPlatform::ActionRequiredKind::CurseForgeKeyRequired);
        QVERIFY(key_action.message.contains(u"Terms of Service"_s));
        const QJsonObject details = Cli::actionRequiredToJson(key_action);
        QCOMPARE(details.value("kind"_L1).toString(),
                 u"curseforge-key-required"_s);
        const QString formatted = Cli::formatActionRequiredMessage(key_action);
        QVERIFY(formatted.contains(u"--fetch-curseforge-key"_s));

        // Legacy -I hints suggest `polymc modpack import <source> <flag>`.
        {
            ModPlatform::ModpackActionRequired blocked;
            blocked.kind = ModPlatform::ActionRequiredKind::BlockedMods;
            blocked.message = u"Blocked"_s;
            const QString blocked_hint = Cli::formatActionRequiredMessage(
                blocked, {}, u"my pack.zip"_s);
            QVERIFY(blocked_hint.contains(
                u"polymc modpack import \"my pack.zip\" --allow-blocked"_s));

            ModPlatform::ModpackActionRequired untrusted;
            untrusted.kind = ModPlatform::ActionRequiredKind::UntrustedMods;
            untrusted.message = u"Untrusted"_s;
            const QString untrusted_hint = Cli::formatActionRequiredMessage(
                untrusted, {}, u"pack.mrpack"_s);
            QVERIFY(untrusted_hint.contains(
                u"polymc modpack import pack.mrpack --allow-untrusted"_s));

            const QString key_hint =
                Cli::formatActionRequiredMessage(key_action, {}, u"cf.zip"_s);
            QVERIFY(key_hint.contains(
                u"polymc modpack import cf.zip --fetch-curseforge-key"_s));
        }
    }

    void testStagingCleanupSafety()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());

        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const QString outside_dir = FS::pathCombine(temp.path(), u"outside"_s);
        const QString outside_file =
            FS::pathCombine(outside_dir, u"precious.txt"_s);
        const QString sibling_cfg =
            FS::pathCombine(inst_dir, u"real_instance/instance.cfg"_s);
        const QString temp_root =
            FS::pathCombine(inst_dir, u".LAUNCHER_TEMP"_s);
        const QString stale_dir = FS::pathCombine(temp_root, u"stale_dir"_s);
        const QString stale_sub = FS::pathCombine(stale_dir, u"sub"_s);
        const QString stale_file = FS::pathCombine(stale_sub, u"leftover.txt"_s);
        const QString stale_top_file =
            FS::pathCombine(temp_root, u"junk.tmp"_s);
        const QString fresh_dir = FS::pathCombine(temp_root, u"fresh_dir"_s);
        const QString fresh_file =
            FS::pathCombine(fresh_dir, u"sub/active.txt"_s);
        const QString old_top_fresh_dir =
            FS::pathCombine(temp_root, u"old_top_fresh_child"_s);
        const QString old_top_fresh_sub =
            FS::pathCombine(old_top_fresh_dir, u"sub"_s);
        const QString old_top_fresh_file =
            FS::pathCombine(old_top_fresh_sub, u"recent.txt"_s);

        QVERIFY(FS::write(outside_file, "keep"));
        QVERIFY(FS::write(sibling_cfg, "name=Real\n"));
        QVERIFY(FS::write(stale_file, "junk"));
        QVERIFY(FS::write(stale_top_file, "junk"));
        QVERIFY(FS::write(fresh_file, "busy"));
        QVERIFY(FS::write(old_top_fresh_file, "busy"));

#ifndef Q_OS_WIN
        const QString direct_link = FS::pathCombine(temp_root, u"link_out"_s);
        const QString nested_link =
            FS::pathCombine(stale_dir, u"nested_out"_s);
        const QString broken_link = FS::pathCombine(temp_root, u"broken_link"_s);
        const QString fresh_link = FS::pathCombine(temp_root, u"fresh_link"_s);
        QVERIFY(QFile::link(outside_dir, direct_link));
        QVERIFY(QFile::link(outside_dir, nested_link));
        QVERIFY(QFile::link(FS::pathCombine(temp.path(), u"missing_target"_s),
                            broken_link));
        QVERIFY(QFile::link(outside_dir, fresh_link));
        // Backdate old symlinks (without following them; outside_dir stays fresh).
        QVERIFY(setPathMtimeHoursAgo(direct_link, 25));
        QVERIFY(setPathMtimeHoursAgo(nested_link, 25));
        QVERIFY(setPathMtimeHoursAgo(broken_link, 25));
#endif

        // Backdate children before parents so directory mtimes stay >24h old.
        QVERIFY(setPathMtimeHoursAgo(stale_file, 25));
        QVERIFY(setPathMtimeHoursAgo(stale_sub, 25));
        QVERIFY(setPathMtimeHoursAgo(stale_dir, 25));
        QVERIFY(setPathMtimeHoursAgo(stale_top_file, 25));
        // Backdate top folders of old_top_fresh_dir while leaving recent.txt fresh.
        QVERIFY(setPathMtimeHoursAgo(old_top_fresh_sub, 25));
        QVERIFY(setPathMtimeHoursAgo(old_top_fresh_dir, 25));

        QVERIFY(InstanceStaging::cleanupStagingRoot(inst_dir));
        QVERIFY(!QFileInfo::exists(stale_dir));
        QVERIFY(!QFileInfo::exists(stale_top_file));
        QVERIFY(QFileInfo::exists(fresh_file));
        QVERIFY(QFileInfo::exists(old_top_fresh_file));
#ifndef Q_OS_WIN
        QVERIFY(!QFileInfo(direct_link).isSymLink());
        QVERIFY(!QFileInfo(broken_link).isSymLink());
        QVERIFY(QFileInfo(fresh_link).isSymLink());
#endif
        QVERIFY(QFileInfo::exists(outside_file));
        QVERIFY(QFileInfo::exists(sibling_cfg));

#ifndef Q_OS_WIN
        // If .LAUNCHER_TEMP itself is a symlink to an outside directory, refuse
        // to traverse or touch the outside target.
        const QString inst_dir2 = FS::pathCombine(temp.path(), u"instances2"_s);
        const QString outside2 = FS::pathCombine(temp.path(), u"outside2"_s);
        const QString outside2_file =
            FS::pathCombine(outside2, u"do_not_delete.txt"_s);
        QVERIFY(QDir().mkpath(inst_dir2));
        QVERIFY(FS::write(outside2_file, "safe"));
        QVERIFY(QFile::link(outside2,
                            FS::pathCombine(inst_dir2, u".LAUNCHER_TEMP"_s)));

        QVERIFY(!InstanceStaging::cleanupStagingRoot(inst_dir2));
        QVERIFY(QFileInfo::exists(outside2_file));
#endif
    }

    void testHeadlessPromptExistingInstanceNeverUpdates()
    {
        class ProbeInstanceTask : public InstanceTask
        {
        public:
            ExistingInstanceAction probe() const
            {
                return promptExistingInstanceUpdate(nullptr, u"1.0.0"_s);
            }

            void executeTask() override
            {
            }

            static bool isCreateNew(ExistingInstanceAction action) noexcept
            {
                return action == ExistingInstanceAction::CreateNew;
            }
        };

        ProbeInstanceTask task;
        ModPlatform::ModpackInstallPolicy headless;
        headless.prompt_mode = ModPlatform::PromptMode::Headless;
        task.setInstallPolicy(headless);
        QVERIFY(ProbeInstanceTask::isCreateNew(task.probe()));
    }

    void testTaskCancelRemembered()
    {
        // removeScheduledFiles must abort without deleting any file when cancel
        // was already requested.
        {
            QTemporaryDir temp;
            QVERIFY(temp.isValid());
            const QString target_file =
                FS::pathCombine(temp.path(), u"keep.txt"_s);
            QVERIFY(FS::write(target_file, "precious"));

            class RemoveProbeTask : public InstanceTask
            {
            public:
                explicit RemoveProbeTask(QString path) : m_path(std::move(path))
                {
                }
                bool m_remove_result = true;

            protected:
                void executeTask() override
                {
                    requestAbort();
                    m_remove_result = removeScheduledFiles({m_path});
                }

            private:
                QString m_path;
            };

            RemoveProbeTask task(target_file);
            QSignalSpy aborted(&task, &Task::aborted);
            task.start();
            QCOMPARE(aborted.count(), 1);
            QVERIFY(!task.m_remove_result);
            QCOMPARE(task.getState(), Task::State::AbortedByUser);
            QVERIFY(QFileInfo::exists(target_file));
        }

        // ATLauncher and Technic Solder remember cancel even while unabortable
        // (e.g. during unpacking).
        {
            ATLauncher::PackInstallTask atl(nullptr, u"Pack"_s, u"1.0"_s);
            QVERIFY(!atl.isAbortRequested());
            QVERIFY(!atl.abort());
            QVERIFY(atl.isAbortRequested());

            Technic::SolderPackInstallTask solder(nullptr, QUrl(), u"pack"_s,
                                                  u"1.0"_s, u"1.20.1"_s);
            QVERIFY(!solder.isAbortRequested());
            QVERIFY(!solder.abort());
            QVERIFY(solder.isAbortRequested());
        }
    }

    void testStagingCommitDeferralProtectsLiveInstance()
    {
        class DeferredUpdateTask : public InstanceTask
        {
        public:
            DeferredUpdateTask(QString target_id, QString old_file,
                               QString staged_file, bool abort_before_succeed,
                               int* pre_count, int* post_count)
                : m_old_file(std::move(old_file)),
                  m_staged_file(std::move(staged_file)),
                  m_abort_before_succeed(abort_before_succeed),
                  m_pre_count(pre_count),
                  m_post_count(post_count)
            {
                setTargetInstanceId(std::move(target_id));
                setOverride(true);
            }

            Result<> applyPreCommitChanges() override
            {
                ++(*m_pre_count);
                return removeScheduledFilesForCommit({m_old_file});
            }

            void applyPostCommitChanges(MinecraftInstance* target) override
            {
                ++(*m_post_count);
                if (target)
                {
                    target->setManagedPack(u"modrinth"_s, u"pack-1"_s,
                                           u"Pack"_s, u"v2"_s, u"2.0"_s);
                }
            }

        protected:
            void executeTask() override
            {
                if (!m_staged_file.isEmpty())
                {
                    (void)FS::write(
                        FS::pathCombine(m_stagingPath, m_staged_file),
                        QByteArrayLiteral("new-mod"));
                }
                if (m_abort_before_succeed)
                {
                    requestAbort();
                }
                emitSucceeded();
            }

        private:
            QString m_old_file;
            QString m_staged_file;
            bool m_abort_before_succeed = false;
            int* m_pre_count = nullptr;
            int* m_post_count = nullptr;
        };

        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const QString live_root = FS::pathCombine(inst_dir, u"pack1"_s);
        const QString live_cfg = FS::pathCombine(live_root, u"instance.cfg"_s);
        const QString old_mod =
            FS::pathCombine(live_root, u"minecraft/mods/old.jar"_s);
        const QString live_world =
            FS::pathCombine(live_root, u"minecraft/saves/World1/level.dat"_s);
        QVERIFY(FS::write(
            live_cfg,
            "InstanceType=OneSix\nname=Pack\nManagedPack=true\n"
            "ManagedPackType=modrinth\nManagedPackID=pack-1\n"
            "ManagedPackName=Pack\nManagedPackVersionID=v1\n"
            "ManagedPackVersionName=1.0\n"));
        QVERIFY(FS::write(old_mod, "old-bytes"));
        QVERIFY(FS::write(live_world, "world-bytes"));

        auto global_settings = std::make_shared<SettingsObject>(
            FS::pathCombine(temp.path(), u"polymc.cfg"_s));
        InstanceList list(global_settings, inst_dir);
        list.loadList();
        const InstancePtr inst = list.getInstanceById(u"pack1"_s);
        QVERIFY(inst != nullptr);

        // 1) Aborted update leaves live files and instance.cfg untouched.
        {
            int pre_count = 0;
            int post_count = 0;
            auto* child = new DeferredUpdateTask(
                u"pack1"_s, old_mod, u"minecraft/mods/new.jar"_s, true,
                &pre_count, &post_count);
            child->setName(InstanceName(u"Pack"_s, u"2.0"_s));
            unique_qobject_ptr<Task> wrapped(list.wrapInstanceTask(child));
            QSignalSpy aborted(wrapped.get(), &Task::aborted);
            wrapped->start();
            QCOMPARE(aborted.count(), 1);
            QCOMPARE(pre_count, 0);
            QCOMPARE(post_count, 0);
            QVERIFY(QFileInfo::exists(old_mod));
            QVERIFY(!QFileInfo::exists(
                FS::pathCombine(live_root, u"minecraft/mods/new.jar"_s)));
            QCOMPARE(inst->getManagedPackVersionName(), u"1.0"_s);
        }

        // 2) Successful commit removes read-only old mod, merges new mod,
        //    preserves world, and updates managed pack metadata.
        {
            QVERIFY(QFile::setPermissions(old_mod, QFileDevice::ReadOwner));
            int pre_count = 0;
            int post_count = 0;
            auto* child = new DeferredUpdateTask(
                u"pack1"_s, old_mod, u"minecraft/mods/new.jar"_s, false,
                &pre_count, &post_count);
            child->setName(InstanceName(u"Pack"_s, u"2.0"_s));
            unique_qobject_ptr<Task> wrapped(list.wrapInstanceTask(child));
            QSignalSpy succeeded(wrapped.get(), &Task::succeeded);
            wrapped->start();
            QCOMPARE(succeeded.count(), 1);
            QCOMPARE(pre_count, 1);
            QCOMPARE(post_count, 1);
            QVERIFY(!QFileInfo::exists(old_mod));
            QVERIFY(QFileInfo::exists(
                FS::pathCombine(live_root, u"minecraft/mods/new.jar"_s)));
            QVERIFY(QFileInfo::exists(live_world));
            QCOMPARE(inst->getManagedPackVersionName(), u"2.0"_s);
        }

        // 3) Overwriting a missing/deleted target instance fails permanently
        //    without resurrecting a config-less ghost directory.
        {
            const QString gone_dir = FS::pathCombine(inst_dir, u"deleted_id"_s);
            int pre_count = 0;
            int post_count = 0;
            auto* child = new DeferredUpdateTask(
                u"deleted_id"_s, QString(), u"minecraft/mods/ghost.jar"_s,
                false, &pre_count, &post_count);
            child->setName(InstanceName(u"Ghost"_s, u"2.0"_s));
            unique_qobject_ptr<Task> wrapped(list.wrapInstanceTask(child));
            QSignalSpy failed(wrapped.get(), &Task::failed);
            wrapped->start();
            QCOMPARE(failed.count(), 1);
            QCOMPARE(pre_count, 0);
            QCOMPARE(post_count, 0);
            QVERIFY(!QFileInfo::exists(gone_dir));
        }

#ifndef Q_OS_WIN
        // 3) Permanent world-preservation failure aborts before pre-commit
        //    deletions or post-commit metadata mutations run.
        {
            const QString sym_root = FS::pathCombine(inst_dir, u"pack_sym"_s);
            const QString outside_game =
                FS::pathCombine(temp.path(), u"outside_game"_s);
            const QString outside_mod =
                FS::pathCombine(outside_game, u"mods/keep.jar"_s);
            const QString outside_world =
                FS::pathCombine(outside_game, u"saves/W/level.dat"_s);
            QVERIFY(FS::write(
                FS::pathCombine(sym_root, u"instance.cfg"_s),
                "InstanceType=OneSix\nname=SymPack\nManagedPack=true\n"
                "ManagedPackType=modrinth\nManagedPackID=sym\n"
                "ManagedPackName=SymPack\nManagedPackVersionID=v1\n"
                "ManagedPackVersionName=1.0\n"));
            QVERIFY(FS::write(outside_mod, "keep"));
            QVERIFY(FS::write(outside_world, "world"));
            QVERIFY(QFile::link(outside_game,
                                FS::pathCombine(sym_root, u"minecraft"_s)));
            list.loadList();
            const InstancePtr sym_inst = list.getInstanceById(u"pack_sym"_s);
            QVERIFY(sym_inst != nullptr);

            int pre_count = 0;
            int post_count = 0;
            auto* child = new DeferredUpdateTask(
                u"pack_sym"_s, outside_mod,
                u"minecraft/saves/W/level.dat"_s, false, &pre_count,
                &post_count);
            child->setName(InstanceName(u"SymPack"_s, u"2.0"_s));
            unique_qobject_ptr<Task> wrapped(list.wrapInstanceTask(child));
            QSignalSpy failed(wrapped.get(), &Task::failed);
            wrapped->start();
            QCOMPARE(failed.count(), 1);
            QCOMPARE(pre_count, 0);
            QCOMPARE(post_count, 0);
            QVERIFY(QFileInfo::exists(outside_mod));
            QCOMPARE(sym_inst->getManagedPackVersionName(), u"1.0"_s);
        }
#endif
    }
};

QTEST_GUILESS_MAIN(ModpackInstallTest)

#include "ModpackInstall_test.moc"
