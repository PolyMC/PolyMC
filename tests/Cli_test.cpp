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
#include "LocalPeer.h"
#include "MMCZip.h"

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
};

QTEST_GUILESS_MAIN(CliTest)

#include "Cli_test.moc"
