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
#include "InstanceStaging.h"
#include "cli/Command.h"
#include "cli/ExitCode.h"
#include "cli/ModpackCommands.h"
#include "cli/Output.h"
#include "cli/Parser.h"
#include "cli/Registry.h"
#include "modplatform/atlauncher/ATLOptionalModSelection.h"
#include "modplatform/atlauncher/ATLPackInstallTask.h"
#include "modplatform/atlauncher/ATLShareCode.h"
#include "modplatform/helpers/ModpackInstallPolicy.h"
#include "modplatform/helpers/ModpackResolver.h"
#include "modplatform/technic/SolderPackInstallTask.h"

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
        const QString config_file =
            FS::pathCombine(temp.path(), u"config"_s, u"test.toml"_s);
        QVERIFY(FS::write(mod_a, QByteArrayLiteral("a")));
        QVERIFY(FS::write(mod_b, QByteArrayLiteral("b")));
        QVERIFY(FS::write(config_file, QByteArrayLiteral("c")));

        const QStringList mods = ModPlatform::collectBundledMods(temp.path());
        QCOMPARE(mods,
                 QStringList({u"mods/b-mod.jar"_s, u"mods/sub/a-mod.jar"_s}));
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
        const auto err = ATLauncher::parseShareCodeReply(error_reply);
        QVERIFY(!err);
        QCOMPARE(err.error(), u"Share code not found"_s);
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

        // Mutually exclusive ATLauncher options and invalid --java rejected.
        {
            const QList<QStringList> bad_invocations = {
                {u"polymc"_s, u"modpack"_s, u"install"_s, u"atlauncher:Pack"_s,
                 u"--share-code"_s, u"ABC"_s, u"--optional-mod"_s, u"ModA"_s},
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
};

QTEST_GUILESS_MAIN(ModpackInstallTest)

#include "ModpackInstall_test.moc"
