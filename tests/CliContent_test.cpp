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
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

#include "FileSystem.h"
#include "GZip.h"
#include "InstanceList.h"
#include "NBT.h"
#include "cli/Command.h"
#include "cli/ExitCode.h"
#include "cli/Output.h"
#include "cli/Parser.h"
#include "cli/Registry.h"
#include "cli/ServerCommands.h"
#include "cli/WorldCommands.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/ServersFile.h"
#include "settings/SettingsObject.h"

#include <memory>

using namespace Qt::StringLiterals;

namespace
{

SettingsObjectPtr createTestGlobalSettings(const QString& config_path)
{
    auto global = std::make_shared<SettingsObject>(config_path);
    global->registerSetting(u"ShowGameTime"_s, true);
    global->registerSetting(u"RecordGameTime"_s, true);
    global->registerSetting(u"PreLaunchCommand"_s, u""_s);
    global->registerSetting(u"WrapperCommand"_s, u""_s);
    global->registerSetting(u"PostExitCommand"_s, u""_s);
    global->registerSetting(u"ShowConsole"_s, false);
    global->registerSetting(u"AutoCloseConsole"_s, false);
    global->registerSetting(u"ShowConsoleOnError"_s, true);
    global->registerSetting(u"LogPrePostOutput"_s, true);
    global->registerSetting(u"ConsoleMaxLines"_s, 100000);
    global->registerSetting(u"ConsoleOverflowStop"_s, true);
    global->registerSetting(u"JavaPath"_s, u""_s);
    global->registerSetting(u"JvmArgs"_s, u""_s);
    global->registerSetting(u"IgnoreJavaCompatibility"_s, false);
    global->registerSetting(u"IgnoreJavaSecWarn"_s, false);
    global->registerSetting(u"JavaTimestamp"_s, 0);
    global->registerSetting(u"JavaVersion"_s, u""_s);
    global->registerSetting(u"JavaArchitecture"_s, u""_s);
    global->registerSetting(u"JavaRealArchitecture"_s, u""_s);
    global->registerSetting(u"JavaVendor"_s, u""_s);
    global->registerSetting(u"LaunchMaximized"_s, false);
    global->registerSetting(u"MinecraftWinWidth"_s, 854);
    global->registerSetting(u"MinecraftWinHeight"_s, 480);
    global->registerSetting(u"MinMemAlloc"_s, 512);
    global->registerSetting(u"MaxMemAlloc"_s, 1024);
    global->registerSetting(u"PermGen"_s, 128);
    global->registerSetting(u"MCLaunchMethod"_s, u"LauncherPart"_s);
    global->registerSetting(u"UseNativeOpenAL"_s, false);
    global->registerSetting(u"CustomOpenALPath"_s, u""_s);
    global->registerSetting(u"UseNativeGLFW"_s, false);
    global->registerSetting(u"CustomGLFWPath"_s, u""_s);
    global->registerSetting(u"UseNativeSDL"_s, false);
    global->registerSetting(u"CustomSDLPath"_s, u""_s);
    global->registerSetting(u"EnableFeralGamemode"_s, false);
    global->registerSetting(u"EnableMangoHud"_s, false);
    global->registerSetting(u"UseDiscreteGpu"_s, false);
    global->registerSetting(u"UseZink"_s, false);
    global->registerSetting(u"CloseAfterLaunch"_s, false);
    global->registerSetting(u"QuitAfterGameStop"_s, false);
    global->registerSetting(u"UseLoki"_s, false);
    return global;
}

bool createTestInstance(const QString& instances_dir, const QString& id,
                        const QString& name, const QString& mc_version,
                        const QString& loader_uid = {})
{
    const QString root = FS::pathCombine(instances_dir, id);
    if (!QDir().mkpath(FS::pathCombine(root, u".minecraft"_s)))
    {
        return false;
    }

    const QByteArray cfg =
        u"InstanceType=OneSix\nname=%1\n"_s.arg(name).toUtf8();
    if (!FS::write(FS::pathCombine(root, u"instance.cfg"_s), cfg))
    {
        return false;
    }

    QJsonArray components;
    if (!mc_version.isEmpty())
    {
        QJsonObject mc;
        mc.insert(u"uid"_s, u"net.minecraft"_s);
        mc.insert(u"version"_s, mc_version);
        components.append(mc);
    }
    if (!loader_uid.isEmpty())
    {
        QJsonObject loader;
        loader.insert(u"uid"_s, loader_uid);
        loader.insert(u"version"_s, u"0.16.5"_s);
        components.append(loader);
    }
    QJsonObject pack;
    pack.insert(u"formatVersion"_s, 1);
    pack.insert(u"components"_s, components);
    return bool(FS::write(FS::pathCombine(root, u"mmc-pack.json"_s),
                          QJsonDocument(pack).toJson(QJsonDocument::Compact)));
}

QMap<QString, QByteArray> snapshotDirectoryTree(const QString& root)
{
    QMap<QString, QByteArray> out;
    const QDir base(root);
    QDirIterator it(root,
                    QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
    {
        const QString path = it.next();
        const QFileInfo info(path);
        const QString rel = base.relativeFilePath(path);
        if (info.isDir())
        {
            out.insert(rel, QByteArrayLiteral("<dir>"));
        }
        else
        {
            const auto bytes = FS::read(path);
            out.insert(rel, bytes ? QCryptographicHash::hash(
                                        bytes.value(),
                                        QCryptographicHash::Sha256)
                                  : QByteArrayLiteral("<unreadable>"));
        }
    }
    return out;
}

bool createTestWorld(const QString& saves_dir, const QString& folder_name,
                     const QString& level_name, int game_type = 0,
                     int64_t seed = 42)
{
    const QString world_dir = FS::pathCombine(saves_dir, folder_name);
    if (!QDir().mkpath(world_dir))
    {
        return false;
    }

    NBT::Compound data;
    data.set("LevelName", NBT::Tag::makeString(level_name));
    data.set("GameType", NBT::Tag::makeInt(game_type));
    data.set("LastPlayed", NBT::Tag::makeLong(1700000000000));
    data.set("RandomSeed", NBT::Tag::makeLong(seed));

    NBT::Compound root;
    root.set("Data", NBT::Tag::makeCompound(std::move(data)));

    const auto nbt_bytes = NBT::serialize(root);
    if (!nbt_bytes)
    {
        return false;
    }
    const auto gz_bytes = GZip::zip(nbt_bytes.value());
    if (!gz_bytes)
    {
        return false;
    }
    return bool(FS::write(FS::pathCombine(world_dir, u"level.dat"_s),
                          gz_bytes.value()));
}

struct RunResult
{
    Cli::ExitCode m_code = Cli::ExitCode::GeneralFailure;
    QByteArray m_stdout;
    QByteArray m_stderr;
    bool m_finished = false;

    QJsonObject jsonObject() const
    {
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(m_stdout, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject())
        {
            return {};
        }
        return doc.object();
    }
};

RunResult runCli(const QStringList& args, InstanceList* instances,
                 const QString& original_cwd = {})
{
    RunResult out;

    Cli::Registry registry;
    Cli::registerWorldCommands(registry, instances);
    Cli::registerServerCommands(registry, instances);

    QStringList full_args = {u"polymc"_s};
    full_args.append(args);
    Cli::ParseResult parsed = Cli::Parser::parse(full_args, registry);

    QBuffer out_buf(&out.m_stdout);
    QBuffer err_buf(&out.m_stderr);
    (void)out_buf.open(QIODevice::WriteOnly);
    (void)err_buf.open(QIODevice::WriteOnly);
    Cli::Output output(parsed.m_json, parsed.m_quiet, &out_buf, &err_buf);

    if (parsed.m_mode == Cli::ParseMode::UsageError)
    {
        output.writeError(Cli::ExitCode::UsageError, parsed.m_message);
        out.m_code = Cli::ExitCode::UsageError;
        out.m_finished = true;
        return out;
    }
    if (parsed.m_mode == Cli::ParseMode::Help ||
        parsed.m_mode == Cli::ParseMode::Version)
    {
        output.writeHelp(parsed.m_message);
        out.m_code = Cli::ExitCode::Success;
        out.m_finished = true;
        return out;
    }
    if (parsed.m_mode != Cli::ParseMode::Command || !parsed.m_command)
    {
        out.m_code = Cli::ExitCode::GeneralFailure;
        out.m_finished = true;
        return out;
    }

    QSignalSpy spy(parsed.m_command, &Cli::Command::finished);
    Cli::Context ctx;
    ctx.m_output = &output;
    ctx.m_original_cwd = original_cwd;
    ctx.m_args = std::move(parsed.m_command_args);

    parsed.m_command->start(ctx);
    if (spy.isEmpty())
    {
        QEventLoop loop;
        QObject::connect(parsed.m_command, &Cli::Command::finished, &loop,
                         &QEventLoop::quit);
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        timer.start(5000);
        loop.exec();
    }

    if (!spy.isEmpty())
    {
        out.m_finished = true;
        out.m_code = spy.first().first().value<Cli::ExitCode>();
    }
    return out;
}

}  // namespace

class CliContentTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void registrationAndParserSurface()
    {
        Cli::Registry registry;
        Cli::registerWorldCommands(registry);
        Cli::registerServerCommands(registry);

        QVERIFY(registry.hasGroup(u"world"_s));
        QVERIFY(registry.hasGroup(u"server"_s));

        // World and server groups
        QVERIFY(registry.find(u"world"_s, u"list"_s) != nullptr);
        QVERIFY(!registry.find(u"world"_s, u"list"_s)->changesData());
        QVERIFY(registry.find(u"server"_s, u"list"_s) != nullptr);
        QVERIFY(!registry.find(u"server"_s, u"list"_s)->changesData());
        QVERIFY(registry.find(u"server"_s, u"add"_s) != nullptr);
        QVERIFY(registry.find(u"server"_s, u"add"_s)->changesData());
        QVERIFY(registry.find(u"server"_s, u"remove"_s) != nullptr);
        QVERIFY(registry.find(u"server"_s, u"remove"_s)->changesData());

        const auto srv_rm_short = Cli::Parser::parse(
            {u"polymc"_s, u"server"_s, u"remove"_s, u"inst"_s, u"--index"_s,
             u"0"_s, u"-y"_s},
            registry);
        QCOMPARE(srv_rm_short.m_mode, Cli::ParseMode::Command);
        QCOMPARE(srv_rm_short.m_command_args.optionValue(u"index"_s), u"0"_s);
        QVERIFY(srv_rm_short.m_command_args.hasOption(u"yes"_s));
    }

    void worldListJsonPlainAndMissing()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString inst_dir = FS::pathCombine(dir.path(), u"instances"_s);
        QVERIFY(createTestInstance(inst_dir, u"alpha"_s, u"Alpha"_s,
                                   u"1.21.1"_s));
        QVERIFY(createTestInstance(inst_dir, u"dup1"_s, u"Shared"_s,
                                   u"1.21.1"_s));
        QVERIFY(createTestInstance(inst_dir, u"dup2"_s, u"Shared"_s,
                                   u"1.21.1"_s));

        auto global =
            createTestGlobalSettings(FS::pathCombine(dir.path(), u"poly.cfg"_s));
        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);

        // Missing / ambiguous instances delegate to shared Cli::resolveInstance
        const auto missing =
            runCli({u"--json"_s, u"world"_s, u"list"_s, u"nope"_s}, &list);
        QVERIFY(missing.m_finished);
        QCOMPARE(missing.m_code, Cli::ExitCode::NotFound);
        QCOMPARE(missing.jsonObject()
                     .value("error"_L1)
                     .toObject()
                     .value("code"_L1)
                     .toString(),
                 u"not-found"_s);

        for (const QStringList& args : {
                 QStringList{u"--json"_s, u"world"_s, u"list"_s, u"Shared"_s},
                 QStringList{u"--json"_s, u"server"_s, u"list"_s, u"Shared"_s},
             })
        {
            const auto amb = runCli(args, &list);
            QCOMPARE(amb.m_code, Cli::ExitCode::UsageError);
            const QJsonArray ids = amb.jsonObject()
                                       .value("error"_L1)
                                       .toObject()
                                       .value("details"_L1)
                                       .toObject()
                                       .value("matchingIds"_L1)
                                       .toArray();
            QCOMPARE(ids.size(), 2);
            QCOMPARE(ids.at(0).toString(), u"dup1"_s);
            QCOMPARE(ids.at(1).toString(), u"dup2"_s);
        }

        // Exact id:<ID> selector disambiguates shared display names
        for (const QStringList& args : {
                 QStringList{u"--json"_s, u"world"_s, u"list"_s, u"id:dup1"_s},
                 QStringList{u"--json"_s, u"server"_s, u"list"_s, u"id:dup1"_s},
             })
        {
            const auto exact = runCli(args, &list);
            QCOMPARE(exact.m_code, Cli::ExitCode::Success);
            QCOMPARE(exact.jsonObject().value("instance"_L1).toString(),
                     u"dup1"_s);
        }

        // Empty saves folder -> Success without creating saves/ on disk
        const QString saves_dir = list.getInstanceById(u"alpha"_s)->worldDir();
        QVERIFY(!QDir(saves_dir).exists());
        const auto empty =
            runCli({u"--json"_s, u"world"_s, u"list"_s, u"alpha"_s}, &list);
        QVERIFY(empty.m_finished);
        QCOMPARE(empty.m_code, Cli::ExitCode::Success);
        QVERIFY(!QDir(saves_dir).exists());
        QCOMPARE(empty.jsonObject().value("worlds"_L1).toArray().size(), 0);

        // Populated worlds
        QVERIFY(
            createTestWorld(saves_dir, u"surv"_s, u"Survival One"_s, 0, 1234));
        QVERIFY(
            createTestWorld(saves_dir, u"build"_s, u"Creative Lab"_s, 1, 5678));

        const auto populated =
            runCli({u"--json"_s, u"world"_s, u"list"_s, u"alpha"_s}, &list);
        QCOMPARE(populated.m_code, Cli::ExitCode::Success);
        const QJsonArray worlds =
            populated.jsonObject().value("worlds"_L1).toArray();
        QCOMPARE(worlds.size(), 2);
        QCOMPARE(worlds.at(0).toObject().value("folder"_L1).toString(),
                 u"build"_s);
        QCOMPARE(worlds.at(0).toObject().value("gameMode"_L1).toString(),
                 u"Creative"_s);
        QCOMPARE(worlds.at(1).toObject().value("folder"_L1).toString(),
                 u"surv"_s);
        QCOMPARE(worlds.at(1).toObject().value("seed"_L1).toInteger(), 1234);

        // Resolve by display name as well as ID
        const auto by_name =
            runCli({u"--json"_s, u"world"_s, u"list"_s, u"Alpha"_s}, &list);
        QCOMPARE(by_name.m_code, Cli::ExitCode::Success);
        QCOMPARE(by_name.jsonObject().value("instance"_L1).toString(),
                 u"alpha"_s);
        QCOMPARE(by_name.jsonObject().value("worlds"_L1).toArray().size(), 2);

        const auto quiet =
            runCli({u"--quiet"_s, u"world"_s, u"list"_s, u"alpha"_s}, &list);
        QCOMPARE(quiet.m_code, Cli::ExitCode::Success);
        QVERIFY(quiet.m_stdout.isEmpty());
    }

    void serverLifecyclePreservesUnknownNbtAndRefusesRunning()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString inst_dir = FS::pathCombine(dir.path(), u"instances"_s);
        QVERIFY(createTestInstance(inst_dir, u"srv"_s, u"ServerTest"_s,
                                   u"1.21.1"_s));

        auto global =
            createTestGlobalSettings(FS::pathCombine(dir.path(), u"poly.cfg"_s));
        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        const InstancePtr inst = list.getInstanceById(u"srv"_s);
        QVERIFY(inst != nullptr);

        // Empty list does not create servers.dat; lookup works by display name
        const QString servers_path =
            ServersFile::pathForGameRoot(inst->gameRoot());
        QVERIFY(!QFileInfo::exists(servers_path));
        const auto empty =
            runCli({u"--json"_s, u"server"_s, u"list"_s, u"ServerTest"_s},
                   &list);
        QCOMPARE(empty.m_code, Cli::ExitCode::Success);
        QCOMPARE(empty.jsonObject().value("instance"_L1).toString(), u"srv"_s);
        QCOMPARE(empty.jsonObject().value("servers"_L1).toArray().size(), 0);
        QVERIFY(!QFileInfo::exists(servers_path));

        // Seed servers.dat with unknown root + per-server NBT fields
        NBT::Compound root_nbt;
        root_nbt.set("customRootTag", NBT::Tag::makeString(u"keep-root"_s));
        NBT::Compound existing_srv;
        existing_srv.set("name", NBT::Tag::makeString(u"DupName"_s));
        existing_srv.set("ip", NBT::Tag::makeString(u"one.example.net"_s));
        existing_srv.set("hidden", NBT::Tag::makeByte(1));
        existing_srv.set("customServerTag", NBT::Tag::makeInt(777));
        NBT::List srv_list;
        srv_list.append(NBT::Tag::makeCompound(std::move(existing_srv)));
        root_nbt.set("servers", NBT::Tag::makeList(std::move(srv_list)));
        const auto raw_bytes = NBT::serialize(root_nbt);
        QVERIFY(bool(raw_bytes));
        QVERIFY(bool(FS::write(servers_path, raw_bytes.value())));

        // Invalid input validation
        QCOMPARE(runCli({u"server"_s, u"add"_s, u"srv"_s, u" "_s,
                         u"mc.example.net"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(runCli({u"server"_s, u"add"_s, u"srv"_s, u"Good"_s,
                         u"bad host"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(runCli({u"server"_s, u"add"_s, u"srv"_s, u"Good"_s,
                         u"mc.example.net"_s, u"--resource-packs"_s, u"bogus"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(runCli({u"server"_s, u"add"_s, u"srv"_s, u"Good\n"_s,
                         u"mc.example.net"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(runCli({u"server"_s, u"add"_s, u"srv"_s, u"Good"_s,
                         u"mc.example.net\t"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::UsageError);
        // C1 controls, Unicode line/paragraph separators, untrimmed address,
        // and control chars in --resource-packs must all be rejected.
        QCOMPARE(runCli({u"server"_s, u"add"_s, u"srv"_s, u"Safe"_s,
                         u"mc.example.net\u009b31m"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(runCli({u"server"_s, u"add"_s, u"srv"_s,
                         u"Line1\u2028Line2"_s, u"mc.example.net"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(runCli({u"server"_s, u"add"_s, u"srv"_s, u"Good"_s,
                         u" play.example.net "_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(runCli({u"server"_s, u"add"_s, u"srv"_s, u"Good"_s,
                         u"play.example.net\u00A0"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(runCli({u"server"_s, u"add"_s, u"srv"_s, u"Good"_s,
                         u"mc.example.net"_s, u"--resource-packs"_s,
                         u"enabled\n"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::UsageError);

        // Refuse while instance is running (even when --yes is omitted!)
        inst->setRunning(true);
        const auto while_running =
            runCli({u"--json"_s, u"server"_s, u"add"_s, u"srv"_s, u"Blocked"_s,
                    u"two.example.net"_s},
                   &list);
        QCOMPARE(while_running.m_code, Cli::ExitCode::AlreadyRunning);
        const auto rm_running =
            runCli({u"--json"_s, u"server"_s, u"remove"_s, u"srv"_s,
                    u"--index"_s, u"0"_s, u"--yes"_s},
                   &list);
        QCOMPARE(rm_running.m_code, Cli::ExitCode::AlreadyRunning);
        const auto rm_running_no_yes =
            runCli({u"--json"_s, u"server"_s, u"remove"_s, u"srv"_s,
                    u"--index"_s, u"0"_s},
                   &list);
        QCOMPARE(rm_running_no_yes.m_code, Cli::ExitCode::AlreadyRunning);
        inst->setRunning(false);

        // Add a second server with same display name and resource-packs=enabled
        const auto added =
            runCli({u"--json"_s, u"server"_s, u"add"_s, u"srv"_s, u"DupName"_s,
                    u"two.example.net"_s, u"--resource-packs"_s, u"enabled"_s},
                   &list);
        QCOMPARE(added.m_code, Cli::ExitCode::Success);
        QCOMPARE(added.jsonObject()
                     .value("server"_L1)
                     .toObject()
                     .value("index"_L1)
                     .toInt(),
                 1);
        QCOMPARE(added.jsonObject()
                     .value("server"_L1)
                     .toObject()
                     .value("resourcePacks"_L1)
                     .toString(),
                 u"enabled"_s);

        // Remove without --yes against missing instance/target or ambiguous
        // target must report those errors before asking for --yes.
        QCOMPARE(runCli({u"--json"_s, u"server"_s, u"remove"_s, u"no-such"_s,
                         u"two.example.net"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::NotFound);
        QCOMPARE(runCli({u"--json"_s, u"server"_s, u"remove"_s, u"srv"_s,
                         u"missing.example.net"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::NotFound);
        QCOMPARE(runCli({u"--json"_s, u"server"_s, u"remove"_s, u"srv"_s,
                         u"DupName"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::UsageError);

        // Strict --index parsing rejects -0, -1, +0, whitespace, and control
        // chars, while large numeric indices return NotFound.
        for (const QString& bad_idx :
             {u"-0"_s, u"-1"_s, u"+0"_s, u" 0\n"_s, u"\t0\r"_s, u"   "_s,
              u"abc"_s})
        {
            QCOMPARE(runCli({u"server"_s, u"remove"_s, u"srv"_s, u"--index"_s,
                             bad_idx, u"--yes"_s},
                            &list)
                         .m_code,
                     Cli::ExitCode::UsageError);
        }
        QCOMPARE(runCli({u"server"_s, u"remove"_s, u"srv"_s, u"--index"_s,
                         u"2147483648"_s, u"--yes"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::NotFound);
        QCOMPARE(runCli({u"server"_s, u"remove"_s, u"srv"_s, u"--index"_s,
                         u"99999999999999999999999"_s, u"--yes"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::NotFound);

        // Remove valid unique target without --yes -> UserActionNeeded (8)
        const auto no_yes =
            runCli({u"--json"_s, u"server"_s, u"remove"_s, u"srv"_s,
                    u"two.example.net"_s},
                   &list);
        QCOMPARE(no_yes.m_code, Cli::ExitCode::UserActionNeeded);

        // Remove ambiguous name -> UsageError (2) with details.matches
        const auto ambiguous =
            runCli({u"--json"_s, u"server"_s, u"remove"_s, u"srv"_s,
                    u"DupName"_s, u"--yes"_s},
                   &list);
        QCOMPARE(ambiguous.m_code, Cli::ExitCode::UsageError);
        QCOMPARE(ambiguous.jsonObject()
                     .value("error"_L1)
                     .toObject()
                     .value("details"_L1)
                     .toObject()
                     .value("matches"_L1)
                     .toArray()
                     .size(),
                 2);

        // Conflicting target + --index, and out-of-range --index
        QCOMPARE(runCli({u"server"_s, u"remove"_s, u"srv"_s, u"DupName"_s,
                         u"--index"_s, u"1"_s, u"--yes"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::UsageError);
        QCOMPARE(runCli({u"server"_s, u"remove"_s, u"srv"_s, u"--index"_s,
                         u"9"_s, u"--yes"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::NotFound);

        // Remove index 1 cleanly
        const auto removed =
            runCli({u"--json"_s, u"server"_s, u"remove"_s, u"srv"_s,
                    u"--index"_s, u"1"_s, u"--yes"_s},
                   &list);
        QCOMPARE(removed.m_code, Cli::ExitCode::Success);
        QCOMPARE(removed.jsonObject()
                     .value("removed"_L1)
                     .toObject()
                     .value("address"_L1)
                     .toString(),
                 u"two.example.net"_s);

        // Verify unknown root & per-server NBT fields survived add + remove!
        const auto disk_bytes = FS::read(servers_path);
        QVERIFY(bool(disk_bytes));
        const auto parsed = NBT::parse(disk_bytes.value());
        QVERIFY(bool(parsed));
        const NBT::Tag* custom_root =
            parsed.value().m_compound.find("customRootTag");
        QVERIFY(custom_root != nullptr);
        QCOMPARE(custom_root->asString(), u"keep-root"_s);

        const NBT::Tag* list_tag = parsed.value().m_compound.find("servers");
        QVERIFY(list_tag != nullptr && list_tag->asList() != nullptr);
        QCOMPARE(list_tag->asList()->m_elements.size(), size_t(1));
        const auto* first = list_tag->asList()->m_elements.at(0).asCompound();
        QVERIFY(first != nullptr);
        QVERIFY(first->find("hidden") != nullptr);
        QCOMPARE(first->find("hidden")->asByte(), int8_t(1));
        QVERIFY(first->find("customServerTag") != nullptr);
        constexpr int32_t expected_custom_tag = 777;
        QCOMPARE(first->find("customServerTag")->asInt(), expected_custom_tag);
    }

    void serverUntrimmedTargetCaseInsensitivePlainOutputAndCorruptDat()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString inst_dir = FS::pathCombine(dir.path(), u"instances"_s);
        QVERIFY(createTestInstance(inst_dir, u"edge"_s, u"Edge"_s,
                                   u"1.21.1"_s));

        auto global =
            createTestGlobalSettings(FS::pathCombine(dir.path(), u"poly.cfg"_s));
        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        const InstancePtr inst = list.getInstanceById(u"edge"_s);
        QVERIFY(inst != nullptr);

        // Seed world and test plain-text world list output
        QVERIFY(createTestWorld(inst->worldDir(), u"w1"_s, u"Plain World"_s));
        const auto plain_worlds =
            runCli({u"world"_s, u"list"_s, u"edge"_s}, &list);
        QCOMPARE(plain_worlds.m_code, Cli::ExitCode::Success);
        QVERIFY(plain_worlds.m_stdout.contains("Plain World"));

        // Seed servers.dat with a leading/trailing-space name plus normal entry
        const QString servers_path =
            ServersFile::pathForGameRoot(inst->gameRoot());
        NBT::Compound root_nbt;
        NBT::List srv_list;
        {
            NBT::Compound spaced;
            spaced.set("name", NBT::Tag::makeString(u" Lobby "_s));
            spaced.set("ip", NBT::Tag::makeString(u"lobby.example.net"_s));
            srv_list.append(NBT::Tag::makeCompound(std::move(spaced)));
        }
        {
            NBT::Compound mixed;
            mixed.set("name", NBT::Tag::makeString(u"MainHub"_s));
            mixed.set("ip", NBT::Tag::makeString(u"hub.example.net"_s));
            srv_list.append(NBT::Tag::makeCompound(std::move(mixed)));
        }
        root_nbt.set("servers", NBT::Tag::makeList(std::move(srv_list)));
        const auto serialized = NBT::serialize(root_nbt);
        QVERIFY(bool(serialized));
        QVERIFY(bool(FS::write(servers_path, serialized.value())));

        // Plain-text server list
        const auto plain_list =
            runCli({u"server"_s, u"list"_s, u"edge"_s}, &list);
        QCOMPARE(plain_list.m_code, Cli::ExitCode::Success);
        QVERIFY(plain_list.m_stdout.contains("lobby.example.net"));
        QVERIFY(plain_list.m_stdout.contains("MainHub"));

        // Control chars in remove target must be rejected
        QCOMPARE(runCli({u"server"_s, u"remove"_s, u"edge"_s, u"MainHub\n"_s,
                         u"--yes"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::UsageError);

        // Exact untrimmed name removes " Lobby " cleanly
        const auto rm_spaced = runCli(
            {u"server"_s, u"remove"_s, u"edge"_s, u" Lobby "_s, u"--yes"_s},
            &list);
        QCOMPARE(rm_spaced.m_code, Cli::ExitCode::Success);
        QVERIFY(rm_spaced.m_stdout.contains("lobby.example.net"));

        // Case-insensitive fallback removes "MainHub" via "mainhub"
        const auto rm_ci = runCli(
            {u"server"_s, u"remove"_s, u"edge"_s, u"mainhub"_s, u"--yes"_s},
            &list);
        QCOMPARE(rm_ci.m_code, Cli::ExitCode::Success);
        QVERIFY(rm_ci.m_stdout.contains("hub.example.net"));

        // Corrupt servers.dat fails list/add/remove with GeneralFailure
        QVERIFY(bool(FS::write(servers_path, QByteArray("corrupt-nbt"))));
        QCOMPARE(runCli({u"--json"_s, u"server"_s, u"list"_s, u"edge"_s}, &list)
                     .m_code,
                 Cli::ExitCode::GeneralFailure);
        QCOMPARE(runCli({u"--json"_s, u"server"_s, u"add"_s, u"edge"_s,
                         u"New"_s, u"new.example.net"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::GeneralFailure);
        QCOMPARE(runCli({u"--json"_s, u"server"_s, u"remove"_s, u"edge"_s,
                         u"--index"_s, u"0"_s, u"--yes"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::GeneralFailure);
    }

    void listCommandsDoNotModifyDiskSnapshot()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString inst_dir = FS::pathCombine(dir.path(), u"instances"_s);
        QVERIFY(createTestInstance(inst_dir, u"snap"_s, u"Snap"_s, u"1.21.1"_s));

        const QString inst_root = FS::pathCombine(inst_dir, u"snap"_s);
        const QString mc_root = FS::pathCombine(inst_root, u".minecraft"_s);
        const QString saves_dir = FS::pathCombine(mc_root, u"saves"_s);
        QVERIFY(createTestWorld(saves_dir, u"w1"_s, u"World One"_s));

        auto global =
            createTestGlobalSettings(FS::pathCombine(dir.path(), u"poly.cfg"_s));
        global->setReadOnly(true);
        InstanceList list(global, inst_dir, nullptr, true);
        QCOMPARE(list.loadList(), InstanceList::NoError);

        const QMap<QString, QByteArray> before =
            snapshotDirectoryTree(inst_root);

        for (const QStringList& args : {
                 QStringList{u"--json"_s, u"world"_s, u"list"_s, u"snap"_s},
                 QStringList{u"--json"_s, u"server"_s, u"list"_s, u"snap"_s},
             })
        {
            const auto res = runCli(args, &list);
            QCOMPARE(res.m_code, Cli::ExitCode::Success);
        }

        const QMap<QString, QByteArray> after =
            snapshotDirectoryTree(inst_root);
        QCOMPARE(after, before);
    }

    void invalidInstanceAndBrokenSavesFailSafely()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString inst_dir = FS::pathCombine(dir.path(), u"instances"_s);
        QVERIFY(createTestInstance(inst_dir, u"valid"_s, u"Valid"_s,
                                   u"1.21.1"_s));

        // Seed an invalid instance (unknown InstanceType -> !isValid()).
        const QString invalid_root = FS::pathCombine(inst_dir, u"broken"_s);
        QVERIFY(QDir().mkpath(invalid_root));
        QVERIFY(bool(FS::write(
            FS::pathCombine(invalid_root, u"instance.cfg"_s),
            QByteArray("InstanceType=UnknownLegacy\nname=Broken\n"))));

        auto global =
            createTestGlobalSettings(FS::pathCombine(dir.path(), u"poly.cfg"_s));
        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        const InstancePtr invalid = list.getInstanceById(u"broken"_s);
        QVERIFY(invalid != nullptr);
        QVERIFY(!invalid->isValid());

        // C1: world/server commands must reject !isValid() and must not write
        // a stray servers.dat into the instance root.
        QCOMPARE(runCli({u"--json"_s, u"world"_s, u"list"_s, u"broken"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::GeneralFailure);
        QCOMPARE(runCli({u"--json"_s, u"server"_s, u"list"_s, u"broken"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::GeneralFailure);
        QCOMPARE(runCli({u"--json"_s, u"server"_s, u"add"_s, u"broken"_s,
                         u"Test"_s, u"play.example.net"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::GeneralFailure);
        QCOMPARE(runCli({u"--json"_s, u"server"_s, u"remove"_s, u"broken"_s,
                         u"--index"_s, u"0"_s, u"--yes"_s},
                        &list)
                     .m_code,
                 Cli::ExitCode::GeneralFailure);
        QVERIFY(!QFileInfo::exists(
            FS::pathCombine(invalid_root, u"servers.dat"_s)));

        // Non-directory saves path must fail world list, not return [].
        const InstancePtr valid = list.getInstanceById(u"valid"_s);
        QVERIFY(valid != nullptr);
        const QString saves_path = valid->worldDir();
        QVERIFY(bool(FS::write(saves_path, QByteArray("not-a-directory"))));
        const auto non_dir =
            runCli({u"--json"_s, u"world"_s, u"list"_s, u"valid"_s}, &list);
        QCOMPARE(non_dir.m_code, Cli::ExitCode::GeneralFailure);
        QVERIFY(FS::deletePath(saves_path));

#ifndef Q_OS_WIN
        // Broken symlink at saves path must fail world list.
        QVERIFY(QFile::link(FS::pathCombine(dir.path(), u"missing_saves"_s),
                            saves_path));
        const auto broken_link =
            runCli({u"--json"_s, u"world"_s, u"list"_s, u"valid"_s}, &list);
        QCOMPARE(broken_link.m_code, Cli::ExitCode::GeneralFailure);
        QVERIFY(QFile::remove(saves_path));

        // Unreadable saves directory must fail world list when non-root.
        if (::geteuid() != 0)
        {
            QVERIFY(QDir().mkpath(saves_path));
            const QFileDevice::Permissions orig_perms =
                QFile::permissions(saves_path);
            QVERIFY(
                QFile::setPermissions(saves_path, QFileDevice::Permissions()));
            const auto unreadable =
                runCli({u"--json"_s, u"world"_s, u"list"_s, u"valid"_s}, &list);
            QVERIFY(QFile::setPermissions(saves_path, orig_perms));
            QCOMPARE(unreadable.m_code, Cli::ExitCode::GeneralFailure);
        }
#endif
    }
};

QTEST_GUILESS_MAIN(CliContentTest)

#include "CliContent_test.moc"
