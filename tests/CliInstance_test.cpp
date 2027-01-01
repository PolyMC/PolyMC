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
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <cstdio>
#include <memory>
#include <vector>

#include "Application.h"
#include "DesktopShortcut.h"
#include "FileSystem.h"
#include "InstanceList.h"
#include "InstanceTestUtils.h"
#include "cli/Command.h"
#include "cli/ExitCode.h"
#include "cli/InstanceCommands.h"
#include "cli/Output.h"
#include "cli/Parser.h"
#include "cli/Registry.h"
#include "icons/IconList.h"
#include "meta/Index.h"
#include "meta/VersionList.h"
#include "minecraft/PackProfile.h"
#include "settings/SettingsObject.h"

#if defined(Q_OS_UNIX)
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;
using InstanceTestUtils::createManualInstance;
using InstanceTestUtils::makeGlobalSettings;
using InstanceTestUtils::ScopedEnvVar;
using InstanceTestUtils::ScopedReadOnlyFile;

namespace
{

bool populateOfflineMeta(Meta::Index& index)
{
    const QByteArray mc_json = R"({
        "formatVersion": 1,
        "name": "Minecraft",
        "uid": "net.minecraft",
        "versions": [
            {"version": "1.21.1", "type": "release", "releaseTime": "2024-08-08T12:00:00+00:00"},
            {"version": "1.20.4", "type": "release", "releaseTime": "2023-12-07T12:00:00+00:00"},
            {"version": "1.20.1", "type": "release", "releaseTime": "2023-06-12T12:00:00+00:00"},
            {"version": "1.12.2", "type": "release", "releaseTime": "2017-09-18T12:00:00+00:00"},
            {"version": "1.8.9", "type": "release", "releaseTime": "2015-12-09T12:00:00+00:00"}
        ]
    })";
    const QByteArray fabric_json = R"({
        "formatVersion": 1,
        "name": "Fabric Loader",
        "uid": "net.fabricmc.fabric-loader",
        "versions": [
            {"version": "0.16.5", "releaseTime": "2024-09-01T00:00:00+00:00", "recommended": true},
            {"version": "0.16.0", "releaseTime": "2024-07-01T00:00:00+00:00", "recommended": false}
        ]
    })";
    const QByteArray forge_json = R"({
        "formatVersion": 1,
        "name": "Forge",
        "uid": "net.minecraftforge",
        "versions": [
            {
                "version": "47.2.0",
                "releaseTime": "2023-10-01T00:00:00+00:00",
                "recommended": true,
                "requires": [{"uid": "net.minecraft", "equals": "1.20.1"}]
            },
            {
                "version": "49.0.30",
                "releaseTime": "2024-02-01T00:00:00+00:00",
                "recommended": false,
                "requires": [{"uid": "net.minecraft", "equals": "1.20.4"}]
            }
        ]
    })";

    const QByteArray neoforge_json = R"({
        "formatVersion": 1,
        "name": "NeoForge",
        "uid": "net.neoforged.neoforge",
        "versions": [
            {
                "version": "21.1.1",
                "releaseTime": "2024-09-01T00:00:00+00:00",
                "recommended": true,
                "requires": [{"uid": "net.minecraft", "equals": "1.21.1"}]
            }
        ]
    })";

    return index.get(u"net.minecraft"_s)
               ->parse(QJsonDocument::fromJson(mc_json).object())
               .hasValue() &&
           index.get(u"net.fabricmc.fabric-loader"_s)
               ->parse(QJsonDocument::fromJson(fabric_json).object())
               .hasValue() &&
           index.get(u"net.minecraftforge"_s)
               ->parse(QJsonDocument::fromJson(forge_json).object())
               .hasValue() &&
           index.get(u"net.neoforged.neoforge"_s)
               ->parse(QJsonDocument::fromJson(neoforge_json).object())
               .hasValue();
}

struct CliRunResult
{
    Cli::ParseMode parse_mode = Cli::ParseMode::Gui;
    Cli::ExitCode exit_code = Cli::ExitCode::GeneralFailure;
    QByteArray stdout_bytes;
    QByteArray stderr_bytes;
    QString parse_message;
};

CliRunResult runInstanceCli(const QStringList& tail_args,
                            const Cli::InstanceCommandDeps& deps,
                            const QString& original_cwd)
{
    Cli::Registry registry;
    Cli::registerInstanceCommands(registry, &deps);

    QStringList argv = {u"polymc"_s};
    argv.append(tail_args);
    const Cli::ParseResult parsed = Cli::Parser::parse(argv, registry);

    CliRunResult out;
    out.parse_mode = parsed.m_mode;
    out.parse_message = parsed.m_message;

    QBuffer stdout_buf;
    QBuffer stderr_buf;
    stdout_buf.open(QIODevice::WriteOnly);
    stderr_buf.open(QIODevice::WriteOnly);
    Cli::Output output(parsed.m_json, parsed.m_quiet, &stdout_buf, &stderr_buf);

    if (parsed.m_mode == Cli::ParseMode::UsageError)
    {
        output.writeError(Cli::ExitCode::UsageError, parsed.m_message);
        out.exit_code = Cli::ExitCode::UsageError;
        out.stdout_bytes = stdout_buf.data();
        out.stderr_bytes = stderr_buf.data();
        return out;
    }
    if (parsed.m_mode == Cli::ParseMode::Help)
    {
        output.writeHelp(parsed.m_message);
        out.exit_code = Cli::ExitCode::Success;
        out.stdout_bytes = stdout_buf.data();
        out.stderr_bytes = stderr_buf.data();
        return out;
    }
    if (parsed.m_mode != Cli::ParseMode::Command || !parsed.m_command)
    {
        return out;
    }

    Cli::Context ctx;
    ctx.m_output = &output;
    ctx.m_original_cwd = original_cwd;
    ctx.m_args = parsed.m_command_args;

    QSignalSpy spy(parsed.m_command, &Cli::Command::finished);
    parsed.m_command->start(ctx);
    if (spy.isEmpty())
    {
        spy.wait(5000);
    }
    if (!spy.isEmpty())
    {
        out.exit_code = spy.at(0).at(0).value<Cli::ExitCode>();
    }
    out.stdout_bytes = stdout_buf.data();
    out.stderr_bytes = stderr_buf.data();
    return out;
}

QJsonDocument parseSingleJson(const QByteArray& bytes)
{
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
    if (err.error != QJsonParseError::NoError)
    {
        return {};
    }
    return doc;
}

struct CliTestEnv
{
    QTemporaryDir temp;
    QString inst_dir;
    QString icons_dir;
    QString default_cwd;
    SettingsObjectPtr global;
    std::unique_ptr<IconList> icons;
    std::unique_ptr<InstanceList> list;
    Meta::Index meta_index;
    Cli::InstanceCommandDeps deps;

    bool init()
    {
        if (!temp.isValid())
        {
            return false;
        }
        inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const QString builtin_icons_dir =
            FS::pathCombine(temp.path(), u"builtin-icons"_s);
        icons_dir = FS::pathCombine(temp.path(), u"icons"_s);
        default_cwd = temp.path();
        if (!FS::ensureFolderPathExists(builtin_icons_dir) ||
            !FS::ensureFolderPathExists(icons_dir) ||
            !FS::write(FS::pathCombine(builtin_icons_dir, u"default.svg"_s),
                       "") ||
            !FS::write(FS::pathCombine(builtin_icons_dir, u"fabric.svg"_s),
                       "") ||
            !FS::write(FS::pathCombine(builtin_icons_dir, u"grass.svg"_s), ""))
        {
            return false;
        }
        global = makeGlobalSettings(temp.path());
        icons =
            std::make_unique<IconList>(QStringList{builtin_icons_dir}, icons_dir);
        if (!populateOfflineMeta(meta_index))
        {
            return false;
        }
        deps.m_icons = icons.get();
        deps.m_meta_index = &meta_index;
        deps.m_executable_path = u"/opt/PolyMC/polymc"_s;
        return true;
    }

    bool load()
    {
        list = std::make_unique<InstanceList>(global, inst_dir);
        deps.m_instances = list.get();
        return list->loadList() == InstanceList::NoError;
    }

    CliRunResult run(const QStringList& tail_args, const QString& cwd = {}) const
    {
        return runInstanceCli(tail_args, deps,
                              cwd.isEmpty() ? default_cwd : cwd);
    }
};

}  // namespace

class CliInstanceTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void test_registration_help_and_changes_data()
    {
        Cli::Registry registry;
        Cli::registerBuiltinCommands(registry);

        QVERIFY(registry.hasGroup(u"instance"_s));
        const QList<Cli::Command*> actions =
            registry.actionsInGroup(u"instance"_s);
        QCOMPARE(actions.size(), 16);

        const QStringList readonly_actions = {
            u"list"_s, u"component-list"_s, u"setting-get"_s, u"shortcut"_s};
        for (const Cli::Command* cmd : actions)
        {
            const bool expected_mutating =
                !readonly_actions.contains(cmd->action());
            QCOMPARE(cmd->changesData(), expected_mutating);
            if (cmd->action() != u"list"_s && cmd->action() != u"create"_s)
            {
                const QString cmd_help = Cli::Parser::formatCommandHelp(*cmd);
                QVERIFY2(cmd_help.contains("id:<ID>"_L1),
                         cmd->action().toUtf8().constData());
            }
        }

        const QString group_help =
            Cli::Parser::formatGroupHelp(registry, u"instance"_s);
        QVERIFY(group_help.contains("list"_L1));
        QVERIFY(group_help.contains("create"_L1));
        QVERIFY(group_help.contains("delete"_L1));
        QVERIFY(group_help.contains("component-set"_L1));
        QVERIFY(group_help.contains("setting-set"_L1));
        QVERIFY(group_help.contains("shortcut"_L1));

        // Unknown action produces UsageError with JSON error shape
        Cli::InstanceCommandDeps empty_deps;
        const auto bad = runInstanceCli({u"--json"_s, u"instance"_s, u"bogus"_s},
                                        empty_deps, {});
        QCOMPARE(bad.exit_code, Cli::ExitCode::UsageError);
        const QJsonObject err =
            parseSingleJson(bad.stdout_bytes).object().value("error"_L1).toObject();
        QCOMPARE(err.value("code"_L1).toString(), u"usage-error"_s);
        QCOMPARE(err.value("exitCode"_L1).toInt(), 2);
    }

    void test_list_create_copy_and_metadata()
    {
        CliTestEnv env;
        QVERIFY(env.init());
        QVERIFY(env.load());

        // Empty list returns [] in JSON and empty stdout in plain
        const auto empty_json = env.run({u"--json"_s, u"instance"_s, u"list"_s});
        QCOMPARE(empty_json.exit_code, Cli::ExitCode::Success);
        QCOMPARE(parseSingleJson(empty_json.stdout_bytes).array().size(), 0);

        // Create vanilla instance
        const auto created_vanilla = env.run(
            {u"instance"_s, u"create"_s, u"Vanilla One"_s, u"-m"_s, u"1.21.1"_s,
             u"-g"_s, u"Main"_s, u"--offline"_s, u"--json"_s});
        QCOMPARE(created_vanilla.exit_code, Cli::ExitCode::Success);
        const QJsonObject v_obj =
            parseSingleJson(created_vanilla.stdout_bytes).object();
        QCOMPARE(v_obj.value("name"_L1).toString(), u"Vanilla One"_s);
        QCOMPARE(v_obj.value("minecraftVersion"_L1).toString(), u"1.21.1"_s);
        QCOMPARE(v_obj.value("group"_L1).toString(), u"Main"_s);
        QCOMPARE(v_obj.value("loaders"_L1).toArray().size(), 0);
        const QString vanilla_id = v_obj.value("id"_L1).toString();
        QVERIFY(!vanilla_id.isEmpty());

        // Create modded instance (auto recommended Forge for 1.20.1)
        const auto created_forge = env.run(
            {u"--json"_s, u"instance"_s, u"create"_s, u"Forge Pack"_s, u"-m"_s,
             u"1.20.1"_s, u"-l"_s, u"forge"_s, u"-i"_s, u"grass"_s,
             u"--offline"_s});
        QCOMPARE(created_forge.exit_code, Cli::ExitCode::Success);
        const QJsonObject f_obj =
            parseSingleJson(created_forge.stdout_bytes).object();
        QCOMPARE(f_obj.value("icon"_L1).toString(), u"grass"_s);
        const QJsonArray f_loaders = f_obj.value("loaders"_L1).toArray();
        QCOMPARE(f_loaders.size(), 1);
        QCOMPARE(f_loaders.at(0).toObject().value("name"_L1).toString(),
                 u"forge"_s);
        QCOMPARE(f_loaders.at(0).toObject().value("version"_L1).toString(),
                 u"47.2.0"_s);

        // Create validation errors
        QCOMPARE(env.run({u"instance"_s, u"create"_s, u"No MC"_s}).exit_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(env.run({u"instance"_s, u"create"_s, u"Bad Loader"_s, u"-m"_s,
                          u"1.20.1"_s, u"-l"_s, u"bogus"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(env.run({u"instance"_s, u"create"_s, u"Ver Only"_s, u"-m"_s,
                          u"1.20.1"_s, u"--loader-version"_s, u"1.0"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(env.run({u"instance"_s, u"create"_s, u"Old Fabric"_s, u"-m"_s,
                          u"1.12.2"_s, u"-l"_s, u"fabric"_s, u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(env.run({u"instance"_s, u"create"_s, u"No Such MC"_s, u"-m"_s,
                          u"9.99.9"_s, u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::NotFound);
        QCOMPARE(env.run({u"instance"_s, u"create"_s, u"Mismatch"_s, u"-m"_s,
                          u"1.20.1"_s, u"-l"_s, u"forge"_s,
                          u"--loader-version"_s, u"49.0.30"_s, u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(env.run({u"instance"_s, u"create"_s, u"Bad Icon"_s, u"-m"_s,
                          u"1.21.1"_s, u"-i"_s, u"missing"_s, u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::NotFound);

        // List with --group filter and plain / quiet output
        const auto filtered = env.run(
            {u"--json"_s, u"instance"_s, u"list"_s, u"-g"_s, u"Main"_s});
        QCOMPARE(filtered.exit_code, Cli::ExitCode::Success);
        QCOMPARE(parseSingleJson(filtered.stdout_bytes).array().size(), 1);

        const auto ungrouped =
            env.run({u"--json"_s, u"instance"_s, u"list"_s, u"--group="_s});
        QCOMPARE(ungrouped.exit_code, Cli::ExitCode::Success);
        QCOMPARE(parseSingleJson(ungrouped.stdout_bytes).array().size(), 1);

        const auto plain_list = env.run({u"instance"_s, u"list"_s});
        QCOMPARE(plain_list.exit_code, Cli::ExitCode::Success);
        QVERIFY(plain_list.stdout_bytes.contains("ID"));
        QVERIFY(plain_list.stdout_bytes.contains("Forge Pack"));

        const auto quiet_list = env.run({u"-q"_s, u"instance"_s, u"list"_s});
        QCOMPARE(quiet_list.exit_code, Cli::ExitCode::Success);
        QVERIFY(quiet_list.stdout_bytes.isEmpty());

        const auto quiet_json =
            env.run({u"-q"_s, u"--json"_s, u"instance"_s, u"list"_s});
        QCOMPARE(quiet_json.exit_code, Cli::ExitCode::Success);
        QCOMPARE(parseSingleJson(quiet_json.stdout_bytes).array().size(), 2);

        // Copy instance (--no-saves)
        const auto src_inst = env.list->getInstanceById(vanilla_id);
        QVERIFY(src_inst != nullptr);
        QVERIFY(FS::write(
            FS::pathCombine(src_inst->gameRoot(), u"saves"_s, u"w"_s,
                            u"level.dat"_s),
            "save"));
        QVERIFY(FS::write(
            FS::pathCombine(src_inst->gameRoot(), u"options.txt"_s), "fov:1"));

        const auto copied = env.run(
            {u"--json"_s, u"instance"_s, u"copy"_s, vanilla_id,
             u"Vanilla Clone"_s, u"--no-saves"_s, u"-g"_s, u"Backups"_s});
        QCOMPARE(copied.exit_code, Cli::ExitCode::Success);
        const QJsonObject c_obj = parseSingleJson(copied.stdout_bytes).object();
        QCOMPARE(c_obj.value("sourceId"_L1).toString(), vanilla_id);
        QCOMPARE(c_obj.value("group"_L1).toString(), u"Backups"_s);
        const QString clone_id = c_obj.value("id"_L1).toString();
        const auto clone_inst = env.list->getInstanceById(clone_id);
        QVERIFY(clone_inst != nullptr);
        QVERIFY(QFileInfo::exists(
            FS::pathCombine(clone_inst->gameRoot(), u"options.txt"_s)));
        QVERIFY(!QFileInfo::exists(FS::pathCombine(
            clone_inst->gameRoot(), u"saves"_s, u"w"_s, u"level.dat"_s)));

        // Rename, group, icon, notes (inline + relative --file + --clear)
        const auto renamed = env.run(
            {u"--json"_s, u"instance"_s, u"rename"_s, clone_id, u"Renamed"_s});
        QCOMPARE(renamed.exit_code, Cli::ExitCode::Success);
        QCOMPARE(parseSingleJson(renamed.stdout_bytes)
                     .object()
                     .value("oldName"_L1)
                     .toString(),
                 u"Vanilla Clone"_s);
        QCOMPARE(clone_inst->name(), u"Renamed"_s);

        // Ambiguous name error returns UsageError with matchingIds
        QCOMPARE(env.run({u"instance"_s, u"rename"_s, vanilla_id, u"Renamed"_s})
                     .exit_code,
                 Cli::ExitCode::Success);
        const auto ambig = env.run(
            {u"--json"_s, u"instance"_s, u"group"_s, u"Renamed"_s, u"G"_s});
        QCOMPARE(ambig.exit_code, Cli::ExitCode::UsageError);
        const QJsonObject ambig_err =
            parseSingleJson(ambig.stdout_bytes)
                .object()
                .value("error"_L1)
                .toObject();
        QCOMPARE(ambig_err.value("details"_L1)
                     .toObject()
                     .value("matchingIds"_L1)
                     .toArray()
                     .size(),
                 2);

        // Group clear & conflict
        QCOMPARE(env.run({u"instance"_s, u"group"_s, clone_id}).exit_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(env.run({u"instance"_s, u"group"_s, clone_id, u"X"_s,
                          u"--clear"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);
        const auto grp_clr = env.run(
            {u"--json"_s, u"instance"_s, u"group"_s, clone_id, u"--clear"_s});
        QCOMPARE(grp_clr.exit_code, Cli::ExitCode::Success);
        QVERIFY(env.list->getInstanceGroup(clone_id).isEmpty());

        // Icon set & not found
        QCOMPARE(env.run({u"instance"_s, u"icon"_s, clone_id, u"fabric"_s})
                     .exit_code,
                 Cli::ExitCode::Success);
        QCOMPARE(clone_inst->iconKey(), u"fabric"_s);
        QCOMPARE(env.run({u"instance"_s, u"icon"_s, clone_id, u"missing"_s})
                     .exit_code,
                 Cli::ExitCode::NotFound);

        // Notes from relative file against m_original_cwd
        const QString cwd_dir =
            FS::pathCombine(env.temp.path(), u"caller_cwd"_s);
        QVERIFY(FS::write(FS::pathCombine(cwd_dir, u"note.txt"_s),
                              "Hello\nWorld"));
        const auto notes_file = env.run(
            {u"--json"_s, u"instance"_s, u"notes"_s, clone_id, u"-f"_s,
             u"note.txt"_s},
            cwd_dir);
        QCOMPARE(notes_file.exit_code, Cli::ExitCode::Success);
        QCOMPARE(clone_inst->notes(), u"Hello\nWorld"_s);
        QCOMPARE(env.run({u"instance"_s, u"notes"_s, clone_id, u"-f"_s,
                          u"missing.txt"_s},
                         cwd_dir)
                     .exit_code,
                 Cli::ExitCode::NotFound);
        QCOMPARE(env.run({u"instance"_s, u"notes"_s, clone_id, u"-f"_s,
                          QString()},
                         cwd_dir)
                     .exit_code,
                 Cli::ExitCode::UsageError);
        // Invalid UTF-8 notes file -> UsageError without overwriting notes
        const QString bad_utf8 = FS::pathCombine(cwd_dir, u"bad_utf8.bin"_s);
        QVERIFY(FS::write(bad_utf8, QByteArray("\xff\xfe\xfd", 3)).hasValue());
        QCOMPARE(env.run({u"instance"_s, u"notes"_s, clone_id, u"-f"_s,
                          u"bad_utf8.bin"_s},
                         cwd_dir)
                     .exit_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(clone_inst->notes(), u"Hello\nWorld"_s);
        // Oversized (>1 MiB) notes file -> UsageError
        const QString huge_notes = FS::pathCombine(cwd_dir, u"huge_notes.txt"_s);
        {
            QFile huge(huge_notes);
            QVERIFY(huge.open(QIODevice::WriteOnly));
            QVERIFY(huge.resize(1024 * 1024 + 64));
        }
        QCOMPARE(env.run({u"instance"_s, u"notes"_s, clone_id, u"-f"_s,
                          u"huge_notes.txt"_s},
                         cwd_dir)
                     .exit_code,
                 Cli::ExitCode::UsageError);
        // Empty / whitespace --loader-version -> UsageError
        QCOMPARE(env.run({u"instance"_s, u"create"_s, u"BadLV"_s, u"-m"_s,
                          u"1.20.4"_s, u"-l"_s, u"fabric"_s,
                          u"--loader-version"_s, QString(), u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(env.run({u"instance"_s, u"create"_s, u"BadLV2"_s, u"-m"_s,
                          u"1.20.4"_s, u"-l"_s, u"fabric"_s,
                          u"--loader-version"_s, u"   "_s, u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(env.run({u"instance"_s, u"rename"_s, clone_id,
                          u"Bad\x1b" u"[31mName"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(env.run({u"instance"_s, u"rename"_s, clone_id,
                          u"Bad\x7f" u"Name"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(env.run({u"instance"_s, u"notes"_s, clone_id, u"--clear"_s},
                         cwd_dir)
                     .exit_code,
                 Cli::ExitCode::Success);
        QVERIFY(clone_inst->notes().isEmpty());
    }

    void test_components_settings_shortcut_and_delete()
    {
        CliTestEnv env;
        QVERIFY(env.init());
        const QString cwd_dir = FS::pathCombine(env.temp.path(), u"cwd"_s);
        QVERIFY(FS::ensureFolderPathExists(cwd_dir));
        env.default_cwd = cwd_dir;

        QVERIFY(createManualInstance(env.inst_dir, u"pack1"_s, u"Pack One"_s,
                                     u"1.20.4"_s));
        QVERIFY(env.load());

        // Component add (auto-resolved offline loader), set, list, empty, remove
        const auto comp_add = env.run(
            {u"--json"_s, u"instance"_s, u"component-add"_s, u"pack1"_s,
             u"fabric"_s, u"--offline"_s});
        QCOMPARE(comp_add.exit_code, Cli::ExitCode::Success);
        QCOMPARE(parseSingleJson(comp_add.stdout_bytes)
                     .object()
                     .value("version"_L1)
                     .toString(),
                 u"0.16.5"_s);

        const auto comp_set = env.run(
            {u"--json"_s, u"instance"_s, u"component-set"_s, u"pack1"_s,
             u"fabric"_s, u"0.16.0"_s, u"--offline"_s});
        QCOMPARE(comp_set.exit_code, Cli::ExitCode::Success);

        const auto comp_empty = env.run(
            {u"--json"_s, u"instance"_s, u"component-add"_s, u"pack1"_s,
             u"org.example.patch"_s, u"--empty"_s, u"--name"_s,
             u"Custom Patch"_s});
        QCOMPARE(comp_empty.exit_code, Cli::ExitCode::Success);
        QCOMPARE(parseSingleJson(comp_empty.stdout_bytes)
                     .object()
                     .value("empty"_L1)
                     .toBool(),
                 true);

        const auto comp_list = env.run(
            {u"--json"_s, u"instance"_s, u"component-list"_s, u"pack1"_s});
        QCOMPARE(comp_list.exit_code, Cli::ExitCode::Success);
        QCOMPARE(parseSingleJson(comp_list.stdout_bytes)
                     .object()
                     .value("components"_L1)
                     .toArray()
                     .size(),
                 3);

        // Removing net.minecraft must fail; removing fabric succeeds
        QCOMPARE(env.run({u"instance"_s, u"component-remove"_s, u"pack1"_s,
                          u"minecraft"_s})
                     .exit_code,
                 Cli::ExitCode::GeneralFailure);
        QCOMPARE(env.run({u"instance"_s, u"component-remove"_s, u"pack1"_s,
                          u"fabric"_s})
                     .exit_code,
                 Cli::ExitCode::Success);

        // Settings get / set (including -- for jvm-args and relative java-path) / reset
#ifdef Q_OS_WIN
        const QString fake_java_name = u"java.exe"_s;
#else
        const QString fake_java_name = u"java"_s;
#endif
        const QString fake_java =
            FS::pathCombine(cwd_dir, u"bin"_s, fake_java_name);
        QVERIFY(FS::write(
            fake_java, "#!/bin/sh\nexit 0\n",
            QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                QFileDevice::ExeOwner));

        const auto set_java = env.run(
            {u"--json"_s, u"instance"_s, u"setting-set"_s, u"pack1"_s,
             u"java-path"_s, u"./bin/"_s + fake_java_name});
        QCOMPARE(set_java.exit_code, Cli::ExitCode::Success);
        QCOMPARE(parseSingleJson(set_java.stdout_bytes)
                     .object()
                     .value("setting"_L1)
                     .toObject()
                     .value("overridden"_L1)
                     .toBool(),
                 true);

        const auto set_jvm = env.run(
            {u"--json"_s, u"instance"_s, u"setting-set"_s, u"pack1"_s,
             u"jvm-args"_s, u"--"_s, u"-XX:+UseZGC -Dfoo=bar"_s});
        QCOMPARE(set_jvm.exit_code, Cli::ExitCode::Success);
        QCOMPARE(parseSingleJson(set_jvm.stdout_bytes)
                     .object()
                     .value("setting"_L1)
                     .toObject()
                     .value("value"_L1)
                     .toString(),
                 u"-XX:+UseZGC -Dfoo=bar"_s);

        const auto get_all = env.run(
            {u"--json"_s, u"instance"_s, u"setting-get"_s, u"pack1"_s});
        QCOMPARE(get_all.exit_code, Cli::ExitCode::Success);
        QCOMPARE(parseSingleJson(get_all.stdout_bytes)
                     .object()
                     .value("settings"_L1)
                     .toArray()
                     .size(),
                 8);

        QCOMPARE(env.run({u"instance"_s, u"setting-set"_s, u"pack1"_s,
                          u"unknown-key"_s, u"1"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);

        const auto reset_all = env.run(
            {u"--json"_s, u"instance"_s, u"setting-reset"_s, u"pack1"_s,
             u"--all"_s});
        QCOMPARE(reset_all.exit_code, Cli::ExitCode::Success);
        const auto get_jvm = env.run(
            {u"--json"_s, u"instance"_s, u"setting-get"_s, u"pack1"_s,
             u"jvm-args"_s});
        QCOMPARE(parseSingleJson(get_jvm.stdout_bytes)
                     .object()
                     .value("setting"_L1)
                     .toObject()
                     .value("overridden"_L1)
                     .toBool(),
                 false);

        // Shortcut (relative output dir against m_original_cwd)
        const QString rel_out = u"shortcuts"_s;
        QVERIFY(FS::ensureFolderPathExists(FS::pathCombine(cwd_dir, rel_out)));
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
        const auto sc = env.run(
            {u"--json"_s, u"instance"_s, u"shortcut"_s, u"pack1"_s, u"-o"_s,
             rel_out});
        QCOMPARE(sc.exit_code, Cli::ExitCode::Success);
        const QString sc_path =
            parseSingleJson(sc.stdout_bytes).object().value("path"_L1).toString();
        QVERIFY(QFileInfo::exists(sc_path));
#endif
        QCOMPARE(env.run({u"instance"_s, u"shortcut"_s, u"pack1"_s, u"-o"_s,
                          u"does-not-exist"_s})
                     .exit_code,
                 Cli::ExitCode::NotFound);
        QCOMPARE(env.run({u"instance"_s, u"shortcut"_s, u"pack1"_s, u"-o"_s,
                          QString()})
                     .exit_code,
                 Cli::ExitCode::UsageError);
        const QString not_a_dir = FS::pathCombine(cwd_dir, u"regular.txt"_s);
        QVERIFY(FS::write(not_a_dir, "file").hasValue());
        QCOMPARE(env.run({u"instance"_s, u"shortcut"_s, u"pack1"_s, u"-o"_s,
                          u"regular.txt"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);

        // Delete requires --yes (exit 8 UserActionNeeded)
        const auto del_no_yes =
            env.run({u"--json"_s, u"instance"_s, u"delete"_s, u"pack1"_s});
        QCOMPARE(del_no_yes.exit_code, Cli::ExitCode::UserActionNeeded);
        QCOMPARE(parseSingleJson(del_no_yes.stdout_bytes)
                     .object()
                     .value("error"_L1)
                     .toObject()
                     .value("exitCode"_L1)
                     .toInt(),
                 8);
        QVERIFY(env.list->getInstanceById(u"pack1"_s) != nullptr);

        // Permanent delete with --yes and outside symlink preservation
        const QString outside = FS::pathCombine(env.temp.path(), u"keep.txt"_s);
        QVERIFY(FS::write(outside, "safe"));
        const QString pack1_root = FS::pathCombine(env.inst_dir, u"pack1"_s);
#if defined(Q_OS_UNIX)
        QCOMPARE(::symlink(QFile::encodeName(outside).constData(),
                           QFile::encodeName(
                               FS::pathCombine(pack1_root, u"ext-link"_s))
                               .constData()),
                 0);
#endif
        const auto del_perm = env.run(
            {u"--json"_s, u"instance"_s, u"delete"_s, u"pack1"_s,
             u"--permanent"_s, u"--yes"_s});
        QCOMPARE(del_perm.exit_code, Cli::ExitCode::Success);
        const QJsonObject dp_obj =
            parseSingleJson(del_perm.stdout_bytes).object();
        QCOMPARE(dp_obj.value("permanent"_L1).toBool(), true);
        QCOMPARE(dp_obj.value("trashed"_L1).toBool(), false);
        QVERIFY(!QFileInfo::exists(pack1_root));
        QVERIFY(QFileInfo::exists(outside));

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
        // Trash delete with --yes in isolated XDG_DATA_HOME
        // (macOS ignores XDG_DATA_HOME and moves items into ~/.Trash)
        const QString fake_xdg =
            FS::pathCombine(env.temp.path(), u"xdg-data"_s);
        QVERIFY(FS::ensureFolderPathExists(fake_xdg));
        const ScopedEnvVar xdg_guard("XDG_DATA_HOME", fake_xdg.toUtf8());

        QVERIFY(createManualInstance(env.inst_dir, u"pack2"_s, u"Pack Two"_s,
                                     u"1.20.4"_s));
        QCOMPARE(env.list->loadList(), InstanceList::NoError);
        const auto del_trash = env.run(
            {u"--json"_s, u"instance"_s, u"delete"_s, u"pack2"_s, u"-y"_s});
        QCOMPARE(del_trash.exit_code, Cli::ExitCode::Success);
        const QJsonObject dt_obj =
            parseSingleJson(del_trash.stdout_bytes).object();
        QCOMPARE(dt_obj.value("trashed"_L1).toBool(), true);
        QCOMPARE(dt_obj.value("permanent"_L1).toBool(), false);
        QVERIFY(QFileInfo::exists(
            dt_obj.value("trashedLocation"_L1).toString()));
        QVERIFY(!QFileInfo::exists(FS::pathCombine(env.inst_dir, u"pack2"_s)));
#endif
    }

    void test_failed_saves_exit_with_general_failure()
    {
#if defined(Q_OS_UNIX)
        if (::geteuid() == 0)
        {
            QSKIP("Root bypasses read-only file permission checks.");
        }
#endif
        CliTestEnv env;
        QVERIFY(env.init());

        QVERIFY(createManualInstance(env.inst_dir, u"ro-pack"_s, u"RO Pack"_s,
                                     u"1.20.4"_s));
        const QString inst_root = FS::pathCombine(env.inst_dir, u"ro-pack"_s);
        const QString cfg_path = FS::pathCombine(inst_root, u"instance.cfg"_s);
        const QString pack_path =
            FS::pathCombine(inst_root, u"mmc-pack.json"_s);
        const QString groups_path =
            FS::pathCombine(env.inst_dir, u"instgroups.json"_s);
        QVERIFY(
            FS::write(groups_path, R"({"formatVersion":"1","groups":{}})"));
        QVERIFY(env.load());

        // 1. Read-only instance.cfg -> rename, icon, notes, setting-set/reset fail with exit 1
        {
            QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"setting-set"_s,
                              u"ro-pack"_s, u"max-memory"_s, u"2048"_s})
                         .exit_code,
                     Cli::ExitCode::Success);
            const ScopedReadOnlyFile ro_cfg(cfg_path);
            QVERIFY(ro_cfg.active);

            QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"rename"_s,
                              u"ro-pack"_s, u"Renamed"_s})
                         .exit_code,
                     Cli::ExitCode::GeneralFailure);
            QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"icon"_s,
                              u"ro-pack"_s, u"grass"_s})
                         .exit_code,
                     Cli::ExitCode::GeneralFailure);
            QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"notes"_s,
                              u"ro-pack"_s, u"New notes"_s})
                         .exit_code,
                     Cli::ExitCode::GeneralFailure);
            QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"setting-set"_s,
                              u"ro-pack"_s, u"max-memory"_s, u"6144"_s})
                         .exit_code,
                     Cli::ExitCode::GeneralFailure);
            QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"setting-reset"_s,
                              u"ro-pack"_s, u"--all"_s})
                         .exit_code,
                     Cli::ExitCode::GeneralFailure);
        }

        // 2. Read-only mmc-pack.json -> component-set, component-add, and component-remove fail with exit 1
        {
            const QString mc_patch = FS::pathCombine(inst_root, u"patches"_s,
                                                     u"net.minecraft.json"_s);
            const QByteArray mc_patch_body =
                R"({"formatVersion":1,"name":"Custom MC","uid":"net.minecraft","version":"1.20.4-custom"})";
            QVERIFY(FS::write(mc_patch, mc_patch_body).hasValue());

            const QString jar_path =
                FS::pathCombine(inst_root, u"jarmods"_s, u"x.jar"_s);
            const QByteArray jar_body = "jar-payload";
            QVERIFY(FS::write(jar_path, jar_body));
            const QString jm_patch =
                FS::pathCombine(inst_root, u"patches"_s, u"jm.x.json"_s);
            const QByteArray jm_patch_body = R"({
                "formatVersion": 1,
                "name": "JM X",
                "uid": "jm.x",
                "jarMods": [
                    {
                        "MMC-displayname": "x",
                        "MMC-filename": "x.jar",
                        "MMC-hint": "local",
                        "name": "org.multimc.jarmods:x:1"
                    }
                ]
            })";
            QVERIFY(FS::write(jm_patch, jm_patch_body));
            const QByteArray pack_with_jm = R"({
                "formatVersion": 1,
                "components": [
                    {"uid": "net.minecraft", "version": "1.20.4", "important": true},
                    {"uid": "jm.x", "cachedName": "JM X"}
                ]
            })";
            QVERIFY(FS::write(pack_path, pack_with_jm));
            QCOMPARE(env.list->loadList(), InstanceList::NoError);

            const ScopedReadOnlyFile ro_pack(pack_path);
            QVERIFY(ro_pack.active);

            const auto cset = env.run(
                {u"--json"_s, u"instance"_s, u"component-set"_s, u"ro-pack"_s,
                 u"minecraft"_s, u"1.21.1"_s, u"--offline"_s});
            QCOMPARE(cset.exit_code, Cli::ExitCode::GeneralFailure);
            QVERIFY(QFileInfo::exists(mc_patch));
            QCOMPARE(FS::read(mc_patch).value(), mc_patch_body);

            const auto cadd = env.run(
                {u"--json"_s, u"instance"_s, u"component-add"_s, u"ro-pack"_s,
                 u"org.example.ro"_s, u"--empty"_s});
            QCOMPARE(cadd.exit_code, Cli::ExitCode::GeneralFailure);
            QVERIFY(!QFileInfo::exists(FS::pathCombine(
                inst_root, u"patches"_s, u"org.example.ro.json"_s)));

            const auto crm = env.run(
                {u"--json"_s, u"instance"_s, u"component-remove"_s,
                 u"ro-pack"_s, u"jm.x"_s});
            QCOMPARE(crm.exit_code, Cli::ExitCode::GeneralFailure);
            QVERIFY(QFileInfo::exists(jm_patch));
            QCOMPARE(FS::read(jm_patch).value(), jm_patch_body);
            QVERIFY(QFileInfo::exists(jar_path));
            QCOMPARE(FS::read(jar_path).value(), jar_body);
        }

        // Verify empty explicit version rejected with UsageError
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"component-add"_s,
                          u"ro-pack"_s, u"fabric"_s, QString(),
                          u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"component-set"_s,
                          u"ro-pack"_s, u"minecraft"_s, u"   "_s,
                          u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);

        // 3. Read-only instgroups.json -> group, create -g, copy -g fail with exit 1
        {
            const ScopedReadOnlyFile ro_groups(groups_path);
            QVERIFY(ro_groups.active);

            const auto grp = env.run(
                {u"--json"_s, u"instance"_s, u"group"_s, u"ro-pack"_s,
                 u"NewGroup"_s});
            QCOMPARE(grp.exit_code, Cli::ExitCode::GeneralFailure);
            QCOMPARE(env.list->getInstanceGroup(u"ro-pack"_s), u"NewGroup"_s);

            const auto created = env.run(
                {u"--json"_s, u"instance"_s, u"create"_s, u"G"_s, u"-m"_s,
                 u"1.20.4"_s, u"-g"_s, u"Lost"_s, u"--offline"_s});
            QCOMPARE(created.exit_code, Cli::ExitCode::GeneralFailure);
            QCOMPARE(parseSingleJson(created.stdout_bytes)
                         .object()
                         .value("error"_L1)
                         .toObject()
                         .value("message"_L1)
                         .toString(),
                     u"Instance 'G' was created, but its group 'Lost' could "
                     "not be saved."_s);
            QVERIFY(QFileInfo::exists(FS::pathCombine(env.inst_dir, u"G"_s)));

            const auto copied = env.run(
                {u"--json"_s, u"instance"_s, u"copy"_s, u"ro-pack"_s,
                 u"Bcopy"_s, u"-g"_s, u"Lost2"_s});
            QCOMPARE(copied.exit_code, Cli::ExitCode::GeneralFailure);
            QCOMPARE(parseSingleJson(copied.stdout_bytes)
                         .object()
                         .value("error"_L1)
                         .toObject()
                         .value("message"_L1)
                         .toString(),
                     u"Instance 'Bcopy' was created, but its group 'Lost2' "
                     "could not be saved."_s);
            QVERIFY(
                QFileInfo::exists(FS::pathCombine(env.inst_dir, u"Bcopy"_s)));

            InstanceList disk_list(env.global, env.inst_dir);
            QCOMPARE(disk_list.loadList(), InstanceList::NoError);
            QCOMPARE(disk_list.getInstanceGroup(u"ro-pack"_s), QString());
            QCOMPARE(disk_list.getInstanceGroup(u"G"_s), QString());
            QCOMPARE(disk_list.getInstanceGroup(u"Bcopy"_s), QString());
        }

        // 4. Read-only subsystems suppress disk writes without reporting failure
        {
            const ScopedReadOnlyFile ro_cfg(cfg_path);
            const ScopedReadOnlyFile ro_groups(groups_path);
            InstanceList ro_list(env.global, env.inst_dir, nullptr, true);
            QCOMPARE(ro_list.loadList(), InstanceList::NoError);
            const auto ro_inst = ro_list.getInstanceById(u"ro-pack"_s);
            QVERIFY(ro_inst != nullptr);
            QVERIFY(ro_inst->settings()->isReadOnly());
            QVERIFY(ro_inst->settings()->set(u"name"_s, u"InMemoryOnly"_s));
            QVERIFY(ro_list.setInstanceGroup(u"ro-pack"_s, u"InMemoryGroup"_s));
            QVERIFY(ro_inst->getPackProfile()->saveNow());
        }
    }

    void test_commands_reject_id_and_display_name_collision()
    {
        CliTestEnv env;
        QVERIFY(env.init());
        QVERIFY(
            createManualInstance(env.inst_dir, u"A"_s, u"Old"_s, u"1.20.4"_s));
        QVERIFY(createManualInstance(env.inst_dir, u"A(1)"_s, u"A"_s,
                                     u"1.20.4"_s));
        QVERIFY(env.load());

        // Every instance command rejects ID/display-name collisions (no "ID wins")
        const auto ren_ambig = env.run(
            {u"--json"_s, u"instance"_s, u"rename"_s, u"A"_s, u"Older"_s});
        QCOMPARE(ren_ambig.exit_code, Cli::ExitCode::UsageError);
        const QJsonObject ren_err = parseSingleJson(ren_ambig.stdout_bytes)
                                        .object()
                                        .value("error"_L1)
                                        .toObject();
        QVERIFY(ren_err.value("message"_L1).toString().contains("id:<ID>"_L1));
        const QJsonArray ren_ids = ren_err.value("details"_L1)
                                       .toObject()
                                       .value("matchingIds"_L1)
                                       .toArray();
        QCOMPARE(ren_ids.size(), 2);
        QCOMPARE(ren_ids.at(0).toString(), u"A"_s);
        QCOMPARE(ren_ids.at(1).toString(), u"A(1)"_s);
        QCOMPARE(env.list->getInstanceById(u"A"_s)->name(), u"Old"_s);

        const auto del_ambig = env.run(
            {u"--json"_s, u"instance"_s, u"delete"_s, u"A"_s, u"--yes"_s,
             u"--permanent"_s});
        QCOMPARE(del_ambig.exit_code, Cli::ExitCode::UsageError);
        const QJsonArray del_ids = parseSingleJson(del_ambig.stdout_bytes)
                                       .object()
                                       .value("error"_L1)
                                       .toObject()
                                       .value("details"_L1)
                                       .toObject()
                                       .value("matchingIds"_L1)
                                       .toArray();
        QCOMPARE(del_ids.size(), 2);
        QCOMPARE(del_ids.at(0).toString(), u"A"_s);
        QCOMPARE(del_ids.at(1).toString(), u"A(1)"_s);
        QVERIFY(env.list->getInstanceById(u"A"_s) != nullptr);
        QVERIFY(env.list->getInstanceById(u"A(1)"_s) != nullptr);

        // id:<ID> disambiguates by exact ID only (ignoring display names)
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"rename"_s, u"id:"_s,
                          u"Bad"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"rename"_s, u"id:Old"_s,
                          u"Wrong"_s})
                     .exit_code,
                 Cli::ExitCode::NotFound);

        const auto ren_by_id = env.run(
            {u"--json"_s, u"instance"_s, u"rename"_s, u"id:A"_s,
             u"Still Old"_s});
        QCOMPARE(ren_by_id.exit_code, Cli::ExitCode::Success);
        QCOMPARE(env.list->getInstanceById(u"A"_s)->name(), u"Still Old"_s);
        QCOMPARE(env.list->getInstanceById(u"A(1)"_s)->name(), u"A"_s);

        const auto del_by_id = env.run(
            {u"--json"_s, u"instance"_s, u"delete"_s, u"id:A"_s, u"--yes"_s,
             u"--permanent"_s});
        QCOMPARE(del_by_id.exit_code, Cli::ExitCode::Success);
        QVERIFY(env.list->getInstanceById(u"A"_s) == nullptr);
        QVERIFY(env.list->getInstanceById(u"A(1)"_s) != nullptr);

        // Now "A" unambiguously matches A(1)
        const auto del_a1 = env.run(
            {u"--json"_s, u"instance"_s, u"delete"_s, u"A"_s, u"--yes"_s,
             u"--permanent"_s});
        QCOMPARE(del_a1.exit_code, Cli::ExitCode::Success);
        QVERIFY(env.list->getInstanceById(u"A(1)"_s) == nullptr);
    }

    void test_component_version_and_loader_validation()
    {
        CliTestEnv env;
        QVERIFY(env.init());
        QVERIFY(createManualInstance(env.inst_dir, u"fabric-pack"_s,
                                     u"Fabric Pack"_s, u"1.20.4"_s));
        QVERIFY(createManualInstance(env.inst_dir, u"forge-pack"_s,
                                     u"Forge Pack"_s, u"1.20.1"_s));
        QVERIFY(env.load());

        // Nonexistent versions must be rejected on component-add and component-set
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"component-set"_s,
                          u"fabric-pack"_s, u"minecraft"_s, u"9.99.99"_s,
                          u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::NotFound);

        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"component-add"_s,
                          u"fabric-pack"_s, u"fabric"_s, u"77.0-nope"_s,
                          u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::NotFound);

        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"component-add"_s,
                          u"forge-pack"_s, u"forge"_s, u"47.0-nope"_s,
                          u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::NotFound);

        // Existing Forge version for wrong MC (49.0.30 is for 1.20.4, pack is 1.20.1)
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"component-add"_s,
                          u"forge-pack"_s, u"forge"_s, u"49.0.30"_s,
                          u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);

        // Valid explicit versions succeed
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"component-add"_s,
                          u"fabric-pack"_s, u"fabric"_s, u"0.16.5"_s,
                          u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::Success);
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"component-set"_s,
                          u"fabric-pack"_s, u"fabric"_s, u"77.0-nope"_s,
                          u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::NotFound);
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"component-set"_s,
                          u"fabric-pack"_s, u"fabric"_s, u"0.16.0"_s,
                          u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::Success);

        // Changing MC to 1.8.9 while Fabric is installed must fail (Fabric needs >= 1.14)
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"component-set"_s,
                          u"fabric-pack"_s, u"minecraft"_s, u"1.8.9"_s,
                          u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);
        const auto fabric_comps = env.run(
            {u"--json"_s, u"instance"_s, u"component-list"_s, u"fabric-pack"_s});
        QCOMPARE(fabric_comps.exit_code, Cli::ExitCode::Success);
        QCOMPARE(parseSingleJson(fabric_comps.stdout_bytes)
                     .object()
                     .value("components"_L1)
                     .toArray()
                     .at(0)
                     .toObject()
                     .value("version"_L1)
                     .toString(),
                 u"1.20.4"_s);

        // Changing MC on a Forge instance warns about Forge needing update
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"component-add"_s,
                          u"forge-pack"_s, u"forge"_s, u"47.2.0"_s,
                          u"--offline"_s})
                     .exit_code,
                 Cli::ExitCode::Success);
        const auto mc_upgrade = env.run(
            {u"--json"_s, u"instance"_s, u"component-set"_s, u"forge-pack"_s,
             u"minecraft"_s, u"1.20.4"_s, u"--offline"_s});
        QCOMPARE(mc_upgrade.exit_code, Cli::ExitCode::Success);
        QVERIFY(mc_upgrade.stderr_bytes.contains("forge"));

        // Legacy net.neoforged: component-set refuses with exit 2; component-add uses new UID
        QVERIFY(createManualInstance(env.inst_dir, u"neo-old"_s, u"Neo Old"_s,
                                     u"1.20.1"_s, u"net.neoforged"_s,
                                     u"47.1.105"_s));
        QVERIFY(createManualInstance(env.inst_dir, u"neo-new"_s, u"Neo New"_s,
                                     u"1.21.1"_s));
        QCOMPARE(env.list->loadList(), InstanceList::NoError);

        const auto neo_set = env.run(
            {u"--json"_s, u"instance"_s, u"component-set"_s, u"neo-old"_s,
             u"net.neoforged"_s, u"21.1.1"_s, u"--offline"_s});
        QCOMPARE(neo_set.exit_code, Cli::ExitCode::UsageError);
        QVERIFY(parseSingleJson(neo_set.stdout_bytes)
                    .object()
                    .value("error"_L1)
                    .toObject()
                    .value("message"_L1)
                    .toString()
                    .contains("remove it and add neoforge"_L1));

        const auto neo_add = env.run(
            {u"--json"_s, u"instance"_s, u"component-add"_s, u"neo-new"_s,
             u"net.neoforged"_s, u"21.1.1"_s, u"--offline"_s});
        QCOMPARE(neo_add.exit_code, Cli::ExitCode::Success);
        QCOMPARE(parseSingleJson(neo_add.stdout_bytes)
                     .object()
                     .value("uid"_L1)
                     .toString(),
                 u"net.neoforged.neoforge"_s);
    }

    void test_setting_reset_memory_bounds_and_inactive_sibling_notice()
    {
        CliTestEnv env;
        QVERIFY(env.init());
        QVERIFY(createManualInstance(env.inst_dir, u"mem-pack"_s, u"Mem Pack"_s,
                                     u"1.20.4"_s));
        // Pre-store an inactive command override left behind by the GUI
        const QString cfg_path =
            FS::pathCombine(env.inst_dir, u"mem-pack"_s, u"instance.cfg"_s);
        QVERIFY(FS::write(
            cfg_path,
            "InstanceType=OneSix\nname=Mem Pack\niconKey=default\n"
            "OverrideCommands=false\nPreLaunchCommand=echo old\n"));
        QVERIFY(env.load());

        // Enabling OverrideCommands reports cleared inactive PreLaunchCommand
        const auto set_wrap = env.run(
            {u"--json"_s, u"instance"_s, u"setting-set"_s, u"mem-pack"_s,
             u"wrapper-command"_s, u"gamemoderun"_s});
        QCOMPARE(set_wrap.exit_code, Cli::ExitCode::Success);
        QCOMPARE(parseSingleJson(set_wrap.stdout_bytes)
                     .object()
                     .value("setting"_L1)
                     .toObject()
                     .value("value"_L1)
                     .toString(),
                 u"gamemoderun"_s);
        QVERIFY(set_wrap.stderr_bytes.contains("pre-launch-command"));
        const auto get_pre = env.run(
            {u"--json"_s, u"instance"_s, u"setting-get"_s, u"mem-pack"_s,
             u"pre-launch-command"_s});
        QCOMPARE(parseSingleJson(get_pre.stdout_bytes)
                     .object()
                     .value("setting"_L1)
                     .toObject()
                     .value("value"_L1)
                     .toString(),
                 QString());

        // max=9000, min=8000: resetting max (default 4096) must be refused
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"setting-set"_s,
                          u"mem-pack"_s, u"max-memory"_s, u"9000"_s})
                     .exit_code,
                 Cli::ExitCode::Success);
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"setting-set"_s,
                          u"mem-pack"_s, u"min-memory"_s, u"8000"_s})
                     .exit_code,
                 Cli::ExitCode::Success);

        const auto bad_reset_max = env.run(
            {u"--json"_s, u"instance"_s, u"setting-reset"_s, u"mem-pack"_s,
             u"max-memory"_s});
        QCOMPARE(bad_reset_max.exit_code, Cli::ExitCode::UsageError);

        const auto check_max = env.run(
            {u"--json"_s, u"instance"_s, u"setting-get"_s, u"mem-pack"_s,
             u"max-memory"_s});
        QCOMPARE(parseSingleJson(check_max.stdout_bytes)
                     .object()
                     .value("setting"_L1)
                     .toObject()
                     .value("value"_L1)
                     .toInt(),
                 9000);

        // Symmetric case: global min=2048, instance min=256, max=1024, reset min refused
        QVERIFY(env.global->set(u"MinMemAlloc"_s, 2048));
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"setting-reset"_s,
                          u"mem-pack"_s, u"--all"_s})
                     .exit_code,
                 Cli::ExitCode::Success);
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"setting-set"_s,
                          u"mem-pack"_s, u"min-memory"_s, u"256"_s})
                     .exit_code,
                 Cli::ExitCode::Success);
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"setting-set"_s,
                          u"mem-pack"_s, u"max-memory"_s, u"1024"_s})
                     .exit_code,
                 Cli::ExitCode::Success);
        QCOMPARE(env.run({u"--json"_s, u"instance"_s, u"setting-reset"_s,
                          u"mem-pack"_s, u"min-memory"_s})
                     .exit_code,
                 Cli::ExitCode::UsageError);
    }
};

namespace
{

int runHeadlessApp(const QStringList& args)
{
    const QString saved_cwd = QDir::currentPath();
    std::vector<QByteArray> storage;
    std::vector<char*> argv_ptrs;
    storage.reserve(static_cast<size_t>(args.size()));
    argv_ptrs.reserve(static_cast<size_t>(args.size()) + 1);
    for (const QString& arg : args)
    {
        storage.push_back(arg.toLocal8Bit());
    }
    for (QByteArray& item : storage)
    {
        argv_ptrs.push_back(item.data());
    }
    argv_ptrs.push_back(nullptr);
    int argc = static_cast<int>(storage.size());
    int code = -1;
    {
        Application app(argc, argv_ptrs.data());
        if (app.status() == Application::StartingUp ||
            app.status() == Application::Initialized)
        {
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            const int exec_code = app.exec();
            code = exec_code != 0 ? exec_code : app.exitCode();
        }
        else
        {
            code = app.exitCode();
        }
    }
    QDir::setCurrent(saved_cwd);
    return code;
}

bool test_headlessAppMissingDataDirAndShortcutDir()
{
    const ScopedEnvVar qpa_guard("QT_QPA_PLATFORM", "offscreen");

    QTemporaryDir temp;
    if (!temp.isValid())
    {
        std::fprintf(stderr, "FAIL: temp dir invalid\n");
        return false;
    }

    // 1. Read-only instance list with missing -d folder must exit 3 and not create it
    const QString missing_dir = FS::pathCombine(temp.path(), u"no-such-data"_s);
    const int missing_rc = runHeadlessApp(
        {u"polymc"_s, u"-d"_s, missing_dir, u"--json"_s, u"instance"_s,
         u"list"_s});
    if (missing_rc != Cli::toInt(Cli::ExitCode::NotFound) ||
        QFileInfo::exists(missing_dir))
    {
        std::fprintf(stderr,
                     "FAIL [missingDataDir]: rc=%d exists=%d\n", missing_rc,
                     QFileInfo::exists(missing_dir) ? 1 : 0);
        return false;
    }

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    // 2. Shortcut created with -d must include -d <quoted data dir> in Exec=
    const QString data_dir = FS::pathCombine(temp.path(), u"custom data"_s);
    const QString inst_dir = FS::pathCombine(data_dir, u"instances"_s);
    const QString out_dir = FS::pathCombine(temp.path(), u"shortcuts"_s);
    if (!createManualInstance(inst_dir, u"pack1"_s, u"Pack One"_s,
                              u"1.20.4"_s) ||
        !FS::ensureFolderPathExists(out_dir))
    {
        std::fprintf(stderr, "FAIL [shortcutWithDataDir]: setup failed\n");
        return false;
    }

    const int sc_rc = runHeadlessApp(
        {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"instance"_s,
         u"shortcut"_s, u"pack1"_s, u"-o"_s, out_dir});
    if (sc_rc != Cli::toInt(Cli::ExitCode::Success))
    {
        std::fprintf(stderr, "FAIL [shortcutWithDataDir]: rc=%d\n", sc_rc);
        return false;
    }

    const QString desktop_file =
        FS::pathCombine(out_dir, u"Launch pack1.desktop"_s);
    const auto content = FS::read(desktop_file);
    if (!content)
    {
        std::fprintf(stderr, "FAIL [shortcutWithDataDir]: missing file\n");
        return false;
    }
    const QString canonical_data = QDir(data_dir).canonicalPath();
    const QString expected_flag =
        u" -d %1 -l \"pack1\""_s.arg(
            DesktopShortcut::quoteDesktopExecArg(canonical_data));
    const QString text = QString::fromUtf8(content.value());
    if (!text.contains(expected_flag))
    {
        std::fprintf(stderr,
                     "FAIL [shortcutWithDataDir]: expected '%s' in:\n%s\n",
                     expected_flag.toUtf8().constData(),
                     text.toUtf8().constData());
        return false;
    }
#endif
    // 3. Blocked meta cache dir causes NetJob/FileSink failure and must
    //    report NetworkFailure (4), not NotFound (3)
    {
        const QString sync_data =
            FS::pathCombine(temp.path(), u"sync-meta-fail"_s);
        const QString meta_blocker =
            FS::pathCombine(sync_data, u"meta"_s, u"net.minecraft"_s);
        if (!FS::write(meta_blocker, "not-a-directory").hasValue())
        {
            std::fprintf(stderr, "FAIL [syncMetaFail]: setup failed\n");
            return false;
        }
        const int sync_rc = runHeadlessApp(
            {u"polymc"_s, u"-d"_s, sync_data, u"--json"_s, u"instance"_s,
             u"create"_s, u"SyncFail"_s, u"-m"_s, u"1.20.4"_s});
        if (sync_rc != Cli::toInt(Cli::ExitCode::NetworkFailure))
        {
            std::fprintf(stderr,
                         "FAIL [syncMetaFail]: expected NetworkFailure (4), "
                         "got %d\n",
                         sync_rc);
            return false;
        }
    }
    return true;
}

}  // namespace

int main(int argc, char* argv[])
{
    int rc = 0;
    {
        QCoreApplication app(argc, argv);
        CliInstanceTest tc;
        rc = QTest::qExec(&tc, argc, argv);
    }
    if (rc != 0)
    {
        return rc;
    }
    return test_headlessAppMissingDataDirAndShortcutDir() ? 0 : 1;
}

#include "CliInstance_test.moc"
