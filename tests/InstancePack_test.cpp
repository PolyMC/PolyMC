// SPDX-License-Identifier: GPL-3.0-only

#include <QDirIterator>
#include <QTemporaryDir>
#include <QTest>

#include <FileSystem.h>
#include <MMCZip.h>
#include <p2p/InstancePackTask.h>

using namespace Qt::StringLiterals;

class InstancePackTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void test_pack()
    {
        QTemporaryDir dir;
        const QDir root(dir.filePath(u"instance"_s));
        // By path, and whether it gets shared
        const QList<std::pair<QString, bool>> files{
            {u"mmc-pack.json"_s, true},
            {u"patches/custom.json"_s, true},
            {u".minecraft/mods/Mödrinth mod.jar"_s, true},
            {u".minecraft/mods/off.jar.disabled"_s, true},
            {u".minecraft/mods/.index/mod.pw.toml"_s, true},
            {u".minecraft/config/empty.cfg"_s, true},
            {u".minecraft/logs/latest.log"_s, false},
            {u"natives/lib.so"_s, false},
            {u".packignore"_s, false},
            {u".modpackignore"_s, false},
            {u"modpack-downloads.json"_s, false}};
        QStringList expected{u"icon.png"_s, u"instance.cfg"_s};
        for (const auto& [path, shared] : files)
        {
            (void)FS::write(root.filePath(path), path.contains(u"empty"_s)
                                                     ? QByteArray()
                                                     : path.toUtf8());
            if (shared)
            {
                expected.append(path);
            }
        }
        (void)FS::write(root.filePath(u"instance.cfg"_s),
                        "name=A\nJavaPath=/secret\n");
        (void)FS::write(dir.filePath(u"icon.png"_s), "icon");

        InstancePackTask::Options options;
        options.instanceRoot = root.path();
        options.blockedPaths = QStringList{u".minecraft/logs"_s};
        options.iconPath = dir.filePath(u"icon.png"_s);
        options.outputPath = dir.filePath(u"pack.zip"_s);
        InstancePackTask task(options);
        task.start();
        QTRY_VERIFY(task.isFinished());
        QVERIFY2(task.wasSuccessful(), qPrintable(task.failReason()));

        const QDir out(dir.filePath(u"out"_s));
        QVERIFY(MMCZip::extractDir(options.outputPath, out.path()));
        QStringList found;
        QDirIterator it(out.path(), QDir::Files | QDir::Hidden,
                        QDirIterator::Subdirectories);
        while (it.hasNext())
        {
            found.append(out.relativeFilePath(it.next()));
        }
        found.sort();
        expected.sort();
        QCOMPARE(found, expected);
        for (const auto& [path, shared] : files)
        {
            if (shared)
            {
                const auto packed = FS::read(out.filePath(path));
                QVERIFY(packed);
                QCOMPARE(packed.value(),
                         FS::read(root.filePath(path)).valueOr({}));
            }
        }
        QCOMPARE(FS::read(out.filePath(u"instance.cfg"_s)).valueOr({}),
                 QByteArray("name=A\n"));
    }

    void test_filterConfig()
    {
        QCOMPARE(InstancePackTask::filterConfig(
                     "InstanceType=OneSix\n"
                     "PreLaunchCommand=evil\n"
                     "OverrideCommands=true\n"
                     "WrapperCommand=evil\n"
                     "JvmArgs=-javaagent:evil\n"
                     "OverrideAccountProfileId=1234\n"
                     "notes=private\n"
                     "name=A \\# B\\nPostExitCommand=evil\n"),
                 QByteArray("InstanceType=OneSix\n"
                            "name=A \\# B\\nPostExitCommand=evil\n"));
    }

    void test_abort()
    {
        QTemporaryDir dir;
        (void)FS::write(dir.filePath(u"instance/instance.cfg"_s), "name=A\n");
        (void)FS::write(dir.filePath(u"instance/big"_s),
                        QByteArray(64 * 1024 * 1024, 'a'));
        InstancePackTask::Options options;
        options.instanceRoot = dir.filePath(u"instance"_s);
        options.outputPath = dir.filePath(u"pack.zip"_s);
        InstancePackTask task(options);
        task.start();
        task.abort();
        QTRY_COMPARE(task.getState(), Task::State::AbortedByUser);
    }

    void test_missingInstance()
    {
        QTemporaryDir dir;
        InstancePackTask::Options options;
        options.instanceRoot = dir.filePath(u"missing"_s);
        options.outputPath = dir.filePath(u"pack.zip"_s);
        InstancePackTask task(options);
        task.start();
        QTRY_VERIFY(task.isFinished());
        QVERIFY(!task.wasSuccessful());
    }
};

QTEST_GUILESS_MAIN(InstancePackTest)

#include "InstancePack_test.moc"
