// SPDX-License-Identifier: GPL-3.0-only
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>

#include "CliRuntime.h"
#include "Dispatch.h"
#include "FileSystem.h"
#include "InstanceList.h"
#include "LocalPeer.h"
#include "MMCZip.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/auth/AccountList.h"
#include "minecraft/auth/MinecraftAccount.h"

using namespace Qt::StringLiterals;

namespace
{
struct RunOutput
{
    int code = -1;
    QString out;
    QString err;
};

RunOutput runCli(const QString& data_dir, const QStringList& args)
{
    RunOutput res;
    QTextStream out(&res.out);
    QTextStream err(&res.err);
    Cli::Runtime rt(data_dir, &out, &err);
    res.code = Cli::dispatch(rt, args);
    return res;
}
}  // namespace

class CliTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void infoAndVersion()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const auto ver = runCli(tmp.path(), {u"--version"_s, u"--json"_s});
        QCOMPARE(ver.code, 0);
        const QJsonObject ver_obj =
            QJsonDocument::fromJson(ver.out.toUtf8()).object();
        QVERIFY(!ver_obj.value(u"version"_s).toString().isEmpty());

        const auto info = runCli(tmp.path(), {u"info"_s, u"--json"_s});
        QCOMPARE(info.code, 0);
        const QJsonObject info_obj =
            QJsonDocument::fromJson(info.out.toUtf8()).object();
        QCOMPARE(info_obj.value(u"dataDir"_s).toString(),
                 QDir::cleanPath(tmp.path()));
        QCOMPARE(info_obj.value(u"running"_s).toBool(), false);
    }

    void readOnlyListDoesNotTouchDiskAndRespectsLock()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString data_dir = FS::pathCombine(tmp.path(), u"fresh"_s);

        // Read-only `list` must not create polymc.cfg or log files.
        const auto listed = runCli(data_dir, {u"list"_s, u"--json"_s});
        QCOMPARE(listed.code, 0);
        QCOMPARE(QJsonDocument::fromJson(listed.out.toUtf8()).array().size(), 0);
        QVERIFY(!QFileInfo::exists(FS::pathCombine(data_dir, u"polymc.cfg"_s)));
        QVERIFY(!QFileInfo::exists(FS::pathCombine(data_dir, u"PolyMC-0.log"_s)));

        // Hold the exact LocalPeer lockfile and verify mutating commands fail
        // with exit code 7 while read-only `info` reports running=true.
        const ApplicationId app_id = ApplicationId::fromPath(data_dir);
        QLockFile lock(
            FS::pathCombine(QDir::tempPath(), app_id.toString() + u"-lockfile"_s));
        lock.setStaleLockTime(0);
        QVERIFY(lock.tryLock(0));

        const auto info = runCli(data_dir, {u"info"_s, u"--json"_s});
        QCOMPARE(info.code, 0);
        QCOMPARE(QJsonDocument::fromJson(info.out.toUtf8())
                     .object()
                     .value(u"running"_s)
                     .toBool(),
                 true);

        const auto blocked =
            runCli(data_dir, {u"delete"_s, u"missing"_s, u"--permanent"_s});
        QCOMPARE(blocked.code, 7);

        lock.unlock();
    }

    void reentrantInstallImportCopyDelete()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString data_dir = FS::pathCombine(tmp.path(), u"data"_s);

        // Build a minimal MultiMC zip archive to test re-entrant `install` -> `import`.
        const QString pack_src = FS::pathCombine(tmp.path(), u"pack_src"_s);
        QVERIFY(FS::write(
            FS::pathCombine(pack_src, u"instance.cfg"_s),
            "InstanceType=OneSix\nname=TestPack\n"));
        QVERIFY(FS::write(
            FS::pathCombine(pack_src, u"mmc-pack.json"_s),
            "{\"formatVersion\":1,\"components\":[{\"uid\":\"net.minecraft\",\"version\":\"1.21.4\"}]}"));
        const QString archive = FS::pathCombine(tmp.path(), u"testpack.zip"_s);
        QVERIFY(MMCZip::compressDirFiles(
            archive, pack_src, QDir(pack_src).entryInfoList(QDir::Files)));

        // `install <local-archive>` re-entrantly dispatches `import`.
        const auto installed = runCli(
            data_dir,
            {u"install"_s, archive, u"--name"_s, u"MyPack"_s, u"--group"_s,
             u"Testing"_s, u"--json"_s});
        QVERIFY2(installed.code == 0, qPrintable(installed.err + installed.out));
        QCOMPARE(QJsonDocument::fromJson(installed.out.toUtf8())
                     .object()
                     .value(u"imported"_s)
                     .toString(),
                 u"MyPack"_s);

        const auto listed = runCli(data_dir, {u"list"_s, u"--json"_s});
        QCOMPARE(listed.code, 0);
        const QJsonArray arr = QJsonDocument::fromJson(listed.out.toUtf8()).array();
        QCOMPARE(arr.size(), 1);
        QCOMPARE(arr.first().toObject().value(u"name"_s).toString(), u"MyPack"_s);
        QCOMPARE(arr.first().toObject().value(u"minecraft"_s).toString(),
                 u"1.21.4"_s);
        QCOMPARE(arr.first().toObject().value(u"group"_s).toString(), u"Testing"_s);

        const auto copied =
            runCli(data_dir, {u"copy"_s, u"MyPack"_s, u"MyPackCopy"_s, u"--json"_s});
        QVERIFY2(copied.code == 0, qPrintable(copied.err + copied.out));

        const auto deleted = runCli(
            data_dir, {u"delete"_s, u"MyPackCopy"_s, u"--permanent"_s, u"--json"_s});
        QVERIFY2(deleted.code == 0, qPrintable(deleted.err + deleted.out));

        const auto listed_after = runCli(data_dir, {u"list"_s, u"--json"_s});
        QCOMPARE(
            QJsonDocument::fromJson(listed_after.out.toUtf8()).array().size(), 1);
    }

    void accountOfflineLifecycle()
    {
#ifdef LAUNCHER_STRICT_DRM
        QSKIP("Offline accounts require an existing MSA account under strict DRM.");
#endif
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString data_dir = FS::pathCombine(tmp.path(), u"data"_s);

        const auto added = runCli(
            data_dir, {u"account"_s, u"add-offline"_s, u"Steve"_s, u"--json"_s});
        QVERIFY2(added.code == 0, qPrintable(added.err + added.out));

        const auto listed =
            runCli(data_dir, {u"account"_s, u"list"_s, u"--json"_s});
        QCOMPARE(listed.code, 0);
        const QJsonArray arr =
            QJsonDocument::fromJson(listed.out.toUtf8()).array();
        QCOMPARE(arr.size(), 1);
        QCOMPARE(arr.first().toObject().value(u"name"_s).toString(), u"Steve"_s);
        QCOMPARE(arr.first().toObject().value(u"default"_s).toBool(), true);

        const auto removed = runCli(
            data_dir, {u"account"_s, u"remove"_s, u"Steve"_s, u"--json"_s});
        QCOMPARE(removed.code, 0);

        const auto empty_list =
            runCli(data_dir, {u"account"_s, u"list"_s, u"--json"_s});
        QCOMPARE(
            QJsonDocument::fromJson(empty_list.out.toUtf8()).array().size(), 0);
    }

    void mrpackImportAndReentrantUpdatePreservesSaves()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString data_dir = FS::pathCombine(tmp.path(), u"data"_s);

        // Build v1 synthetic .mrpack with overrides.
        const QString v1_src = FS::pathCombine(tmp.path(), u"mr_v1"_s);
        QVERIFY(FS::write(
            FS::pathCombine(v1_src, u"modrinth.index.json"_s),
            "{\"formatVersion\":1,\"game\":\"minecraft\",\"versionId\":\"1.0.0\","
            "\"name\":\"SynthPack\",\"files\":[],"
            "\"dependencies\":{\"minecraft\":\"1.21.1\",\"fabric-loader\":\"0.16.0\"}}"));
        QVERIFY(FS::write(
            FS::pathCombine(v1_src, u"overrides/config/old_only.txt"_s),
            "old"));
        QVERIFY(FS::write(
            FS::pathCombine(v1_src, u"overrides/config/shared.txt"_s), "v1"));
        const QString v1_zip = FS::pathCombine(tmp.path(), u"pack-v1.mrpack"_s);
        QVERIFY(MMCZip::compressDirFiles(
            v1_zip, v1_src,
            {QFileInfo(FS::pathCombine(v1_src, u"modrinth.index.json"_s)),
             QFileInfo(
                 FS::pathCombine(v1_src, u"overrides/config/old_only.txt"_s)),
             QFileInfo(
                 FS::pathCombine(v1_src, u"overrides/config/shared.txt"_s))}));

        const auto imported = runCli(
            data_dir,
            {u"import"_s, v1_zip, u"--pack-id"_s, u"synth-id"_s,
             u"--version-id"_s, u"ver-1"_s, u"--group"_s, u"Packs"_s,
             u"--json"_s});
        QVERIFY2(imported.code == 0, qPrintable(imported.err + imported.out));

        QString inst_id;
        QString game_root;
        {
            Cli::Runtime rt(data_dir);
            const auto found = rt.findInstance(u"SynthPack"_s);
            QVERIFY(found);
            const InstancePtr inst = found.value();
            inst_id = inst->id();
            game_root = inst->gameRoot();
            QVERIFY(inst->isManagedPack());
            QCOMPARE(inst->getManagedPackType(), u"modrinth"_s);
            QCOMPARE(inst->getManagedPackID(), u"synth-id"_s);
            QCOMPARE(inst->getManagedPackVersionID(), u"ver-1"_s);
            QCOMPARE(inst->getManagedPackVersionName(), u"1.0.0"_s);
        }

        QVERIFY(QFileInfo::exists(
            FS::pathCombine(game_root, u"config/old_only.txt"_s)));
        const QString save_file =
            FS::pathCombine(game_root, u"saves/MyWorld/level.dat"_s);
        QVERIFY(FS::write(save_file, "player-world-data"));

        // Build v2 .mrpack: bumps MC + NeoForge, removes old_only.txt, updates
        // shared.txt, adds new_only.txt, and attempts to include a saves/ file.
        const QString v2_src = FS::pathCombine(tmp.path(), u"mr_v2"_s);
        QVERIFY(FS::write(
            FS::pathCombine(v2_src, u"modrinth.index.json"_s),
            "{\"formatVersion\":1,\"game\":\"minecraft\",\"versionId\":\"2.0.0\","
            "\"name\":\"SynthPack\",\"files\":[],"
            "\"dependencies\":{\"minecraft\":\"1.21.4\",\"neoforge\":\"21.4.0\"}}"));
        QVERIFY(FS::write(
            FS::pathCombine(v2_src, u"overrides/config/shared.txt"_s), "v2"));
        QVERIFY(FS::write(
            FS::pathCombine(v2_src, u"overrides/config/new_only.txt"_s),
            "new"));
        QVERIFY(FS::write(
            FS::pathCombine(v2_src, u"overrides/saves/MyWorld/level.dat"_s),
            "clobber-attempt"));
        const QString v2_zip = FS::pathCombine(tmp.path(), u"pack-v2.mrpack"_s);
        QVERIFY(MMCZip::compressDirFiles(
            v2_zip, v2_src,
            {QFileInfo(FS::pathCombine(v2_src, u"modrinth.index.json"_s)),
             QFileInfo(
                 FS::pathCombine(v2_src, u"overrides/config/shared.txt"_s)),
             QFileInfo(
                 FS::pathCombine(v2_src, u"overrides/config/new_only.txt"_s)),
             QFileInfo(FS::pathCombine(
                 v2_src, u"overrides/saves/MyWorld/level.dat"_s))}));

        const auto updated = runCli(
            data_dir, {u"update"_s, u"SynthPack"_s, v2_zip, u"--json"_s});
        QVERIFY2(updated.code == 0, qPrintable(updated.err + updated.out));
        const QJsonObject upd_obj =
            QJsonDocument::fromJson(updated.out.toUtf8()).object();
        QCOMPARE(upd_obj.value(u"updated"_s).toString(), inst_id);

        // Verify outdated override removed, new override applied, saves intact.
        QVERIFY(!QFileInfo::exists(
            FS::pathCombine(game_root, u"config/old_only.txt"_s)));
        QVERIFY(QFileInfo::exists(
            FS::pathCombine(game_root, u"config/new_only.txt"_s)));
        const auto shared_data =
            FS::read(FS::pathCombine(game_root, u"config/shared.txt"_s));
        QVERIFY(shared_data);
        QCOMPARE(shared_data.value(), QByteArray("v2"));
        const auto world_data = FS::read(save_file);
        QVERIFY(world_data);
        QCOMPARE(world_data.value(), QByteArray("player-world-data"));

        const auto listed = runCli(data_dir, {u"list"_s, u"--json"_s});
        QCOMPARE(listed.code, 0);
        const QJsonArray arr =
            QJsonDocument::fromJson(listed.out.toUtf8()).array();
        QCOMPARE(arr.size(), 1);
        QCOMPARE(arr.first().toObject().value(u"minecraft"_s).toString(),
                 u"1.21.4"_s);

        {
            Cli::Runtime rt(data_dir);
            const auto found = rt.findInstance(inst_id);
            QVERIFY(found);
            QCOMPARE(found.value()->getManagedPackID(), u"synth-id"_s);
            QCOMPARE(found.value()->getManagedPackVersionName(), u"2.0.0"_s);
        }
    }

    void launchRejectsUnownedMsaAccountWithoutDemo()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString data_dir = FS::pathCombine(tmp.path(), u"data"_s);

        const QString pack_src = FS::pathCombine(tmp.path(), u"inst_src"_s);
        QVERIFY(FS::write(
            FS::pathCombine(pack_src, u"instance.cfg"_s),
            "InstanceType=OneSix\nname=LaunchCheck\n"));
        QVERIFY(FS::write(
            FS::pathCombine(pack_src, u"mmc-pack.json"_s),
            "{\"formatVersion\":1,\"components\":[{\"uid\":\"net.minecraft\",\"version\":\"1.21.4\"}]}"));
        const QString archive = FS::pathCombine(tmp.path(), u"inst.zip"_s);
        QVERIFY(MMCZip::compressDirFiles(
            archive, pack_src, QDir(pack_src).entryInfoList(QDir::Files)));
        QCOMPARE(runCli(data_dir, {u"import"_s, archive}).code, 0);

        {
            Cli::Runtime rt(data_dir);
            auto msa = MinecraftAccount::createBlankMSA();
            rt.accounts()->addAccount(msa);
            rt.accounts()->setDefaultAccount(msa);
            QVERIFY(rt.accounts()->saveList());
        }

        const auto res =
            runCli(data_dir, {u"launch"_s, u"LaunchCheck"_s, u"--offline"_s});
        QVERIFY(res.code != 0);
        QVERIFY2(res.err.contains("does not own Minecraft"_L1) ||
                     res.err.contains("valid Microsoft account"_L1),
                 qPrintable(res.err));
    }
};

QTEST_GUILESS_MAIN(CliTest)

#include "Cli_test.moc"
