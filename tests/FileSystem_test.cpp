#include <QTest>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QDir>
#include <QDebug>

#include <FileSystem.h>

#include <pathmatcher/RegexpMatcher.h>

using namespace Qt::StringLiterals;

namespace
{
void copyAndVerify(const QString& folder)
{
    QTemporaryDir tempDir;
    tempDir.setAutoRemove(true);
    qDebug() << "From:" << folder << "To:" << tempDir.path();

    QDir target_dir(FS::pathCombine(tempDir.path(), u"test_folder"_s));
    qDebug() << tempDir.path();
    qDebug() << target_dir.path();
    FS::copy c(folder, target_dir.path());
    c.run();

    for (auto entry : target_dir.entryList())
    {
        qDebug() << entry;
    }
    QVERIFY(target_dir.entryList().contains(u"pack.mcmeta"_s));
    QVERIFY(target_dir.entryList().contains(u"assets"_s));
}

void copyWithBlacklistAndVerify(const QString& folder)
{
    QTemporaryDir tempDir;
    tempDir.setAutoRemove(true);
    qDebug() << "From:" << folder << "To:" << tempDir.path();

    QDir target_dir(FS::pathCombine(tempDir.path(), u"test_folder"_s));
    qDebug() << tempDir.path();
    qDebug() << target_dir.path();
    FS::copy c(folder, target_dir.path());
    RegexpMatcher matcher(u"[.]?mcmeta"_s);
    c.blacklist(&matcher);
    c.run();

    for (auto entry : target_dir.entryList())
    {
        qDebug() << entry;
    }
    QVERIFY(!target_dir.entryList().contains(u"pack.mcmeta"_s));
    QVERIFY(target_dir.entryList().contains(u"assets"_s));
}

void copyWithDotHiddenAndVerify(const QString& folder)
{
    QTemporaryDir tempDir;
    tempDir.setAutoRemove(true);
    qDebug() << "From:" << folder << "To:" << tempDir.path();

    QDir target_dir(FS::pathCombine(tempDir.path(), u"test_folder"_s));
    qDebug() << tempDir.path();
    qDebug() << target_dir.path();
    FS::copy c(folder, target_dir.path());
    c.run();

    auto filter =
        QDir::Filter::Files | QDir::Filter::Dirs | QDir::Filter::Hidden;

    for (auto entry : target_dir.entryList(filter))
    {
        qDebug() << entry;
    }

    QVERIFY(target_dir.entryList(filter).contains(u".secret_folder"_s));
    target_dir.cd(u".secret_folder"_s);
    QVERIFY(target_dir.entryList(filter).contains(u".secret_file.txt"_s));
}
}  // namespace

class FileSystemTest : public QObject
{
    Q_OBJECT

    const QString bothSlash = u"/foo/"_s;
    const QString trailingSlash = u"foo/"_s;
    const QString leadingSlash = u"/foo"_s;

private Q_SLOTS:
    void test_pathCombine()
    {
        QCOMPARE(u"/foo/foo"_s, FS::pathCombine(bothSlash, bothSlash));
        QCOMPARE(u"foo/foo"_s,
                 FS::pathCombine(trailingSlash, trailingSlash));
        QCOMPARE(u"/foo/foo"_s,
                 FS::pathCombine(leadingSlash, leadingSlash));

        QCOMPARE(u"/foo/foo/foo"_s,
                 FS::pathCombine(bothSlash, bothSlash, bothSlash));
        QCOMPARE(u"foo/foo/foo"_s,
                 FS::pathCombine(trailingSlash, trailingSlash, trailingSlash));
        QCOMPARE(u"/foo/foo/foo"_s,
                 FS::pathCombine(leadingSlash, leadingSlash, leadingSlash));
    }

    void test_PathCombine1_data()
    {
        QTest::addColumn<QString>("result");
        QTest::addColumn<QString>("path1");
        QTest::addColumn<QString>("path2");

        QTest::newRow("qt 1") << "/abc/def/ghi/jkl" << "/abc/def" << "ghi/jkl";
        QTest::newRow("qt 2") << "/abc/def/ghi/jkl" << "/abc/def/" << "ghi/jkl";
#if defined(Q_OS_WIN)
        QTest::newRow("win native, from C:") << "C:/abc" << "C:" << "abc";
        QTest::newRow("win native 1")
            << "C:/abc/def/ghi/jkl" << "C:\\abc\\def" << "ghi\\jkl";
        QTest::newRow("win native 2")
            << "C:/abc/def/ghi/jkl" << "C:\\abc\\def\\" << "ghi\\jkl";
#endif
    }

    void test_PathCombine1()
    {
        QFETCH(QString, result);
        QFETCH(QString, path1);
        QFETCH(QString, path2);

        QCOMPARE(FS::pathCombine(path1, path2), result);
    }

    void test_PathCombine2_data()
    {
        QTest::addColumn<QString>("result");
        QTest::addColumn<QString>("path1");
        QTest::addColumn<QString>("path2");
        QTest::addColumn<QString>("path3");

        QTest::newRow("qt 1")
            << "/abc/def/ghi/jkl" << "/abc" << "def" << "ghi/jkl";
        QTest::newRow("qt 2")
            << "/abc/def/ghi/jkl" << "/abc/" << "def" << "ghi/jkl";
        QTest::newRow("qt 3")
            << "/abc/def/ghi/jkl" << "/abc" << "def/" << "ghi/jkl";
        QTest::newRow("qt 4")
            << "/abc/def/ghi/jkl" << "/abc/" << "def/" << "ghi/jkl";
#if defined(Q_OS_WIN)
        QTest::newRow("win 1")
            << "C:/abc/def/ghi/jkl" << "C:\\abc" << "def" << "ghi\\jkl";
        QTest::newRow("win 2")
            << "C:/abc/def/ghi/jkl" << "C:\\abc\\" << "def" << "ghi\\jkl";
        QTest::newRow("win 3")
            << "C:/abc/def/ghi/jkl" << "C:\\abc" << "def\\" << "ghi\\jkl";
        QTest::newRow("win 4")
            << "C:/abc/def/ghi/jkl" << "C:\\abc\\" << "def\\" << "ghi\\jkl";
#endif
    }

    void test_PathCombine2()
    {
        QFETCH(QString, result);
        QFETCH(QString, path1);
        QFETCH(QString, path2);
        QFETCH(QString, path3);

        QCOMPARE(FS::pathCombine(path1, path2, path3), result);
    }

    void test_copy()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        // first try variant without trailing /
        QVERIFY(!folder.endsWith(u'/'));
        copyAndVerify(folder);

        // then variant with trailing /
        folder.append(u'/');
        QVERIFY(folder.endsWith(u'/'));
        copyAndVerify(folder);
    }

    void test_copy_with_blacklist()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        // first try variant without trailing /
        QVERIFY(!folder.endsWith(u'/'));
        copyWithBlacklistAndVerify(folder);

        // then variant with trailing /
        folder.append(u'/');
        QVERIFY(folder.endsWith(u'/'));
        copyWithBlacklistAndVerify(folder);
    }

    void test_copy_with_dot_hidden()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        // first try variant without trailing /
        QVERIFY(!folder.endsWith(u'/'));
        copyWithDotHiddenAndVerify(folder);

        // then variant with trailing /
        folder.append(u'/');
        QVERIFY(folder.endsWith(u'/'));
        copyWithDotHiddenAndVerify(folder);
    }

    void test_getDesktop()
    {
        QCOMPARE(FS::getDesktopDir(), QStandardPaths::writableLocation(
                                          QStandardPaths::DesktopLocation));
    }
};

QTEST_GUILESS_MAIN(FileSystemTest)

#include "FileSystem_test.moc"
