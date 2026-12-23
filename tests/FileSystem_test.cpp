#include <QTest>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QDir>
#include <QDebug>

#include <FileSystem.h>

#include <pathmatcher/RegexpMatcher.h>

namespace
{
void copyAndVerify(const QString& folder)
{
    QTemporaryDir tempDir;
    tempDir.setAutoRemove(true);
    qDebug() << "From:" << folder << "To:" << tempDir.path();

    QDir target_dir(FS::PathCombine(tempDir.path(), "test_folder"));
    qDebug() << tempDir.path();
    qDebug() << target_dir.path();
    FS::copy c(folder, target_dir.path());
    c.run();

    for (auto entry : target_dir.entryList())
    {
        qDebug() << entry;
    }
    QVERIFY(target_dir.entryList().contains("pack.mcmeta"));
    QVERIFY(target_dir.entryList().contains("assets"));
}

void copyWithBlacklistAndVerify(const QString& folder)
{
    QTemporaryDir tempDir;
    tempDir.setAutoRemove(true);
    qDebug() << "From:" << folder << "To:" << tempDir.path();

    QDir target_dir(FS::PathCombine(tempDir.path(), "test_folder"));
    qDebug() << tempDir.path();
    qDebug() << target_dir.path();
    FS::copy c(folder, target_dir.path());
    RegexpMatcher matcher("[.]?mcmeta");
    c.blacklist(&matcher);
    c.run();

    for (auto entry : target_dir.entryList())
    {
        qDebug() << entry;
    }
    QVERIFY(!target_dir.entryList().contains("pack.mcmeta"));
    QVERIFY(target_dir.entryList().contains("assets"));
}

void copyWithDotHiddenAndVerify(const QString& folder)
{
    QTemporaryDir tempDir;
    tempDir.setAutoRemove(true);
    qDebug() << "From:" << folder << "To:" << tempDir.path();

    QDir target_dir(FS::PathCombine(tempDir.path(), "test_folder"));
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

    QVERIFY(target_dir.entryList(filter).contains(".secret_folder"));
    target_dir.cd(".secret_folder");
    QVERIFY(target_dir.entryList(filter).contains(".secret_file.txt"));
}
}  // namespace

class FileSystemTest : public QObject
{
    Q_OBJECT

    const QString bothSlash = "/foo/";
    const QString trailingSlash = "foo/";
    const QString leadingSlash = "/foo";

private slots:
    void test_pathCombine()
    {
        QCOMPARE(QString("/foo/foo"), FS::PathCombine(bothSlash, bothSlash));
        QCOMPARE(QString("foo/foo"),
                 FS::PathCombine(trailingSlash, trailingSlash));
        QCOMPARE(QString("/foo/foo"),
                 FS::PathCombine(leadingSlash, leadingSlash));

        QCOMPARE(QString("/foo/foo/foo"),
                 FS::PathCombine(bothSlash, bothSlash, bothSlash));
        QCOMPARE(QString("foo/foo/foo"),
                 FS::PathCombine(trailingSlash, trailingSlash, trailingSlash));
        QCOMPARE(QString("/foo/foo/foo"),
                 FS::PathCombine(leadingSlash, leadingSlash, leadingSlash));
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

        QCOMPARE(FS::PathCombine(path1, path2), result);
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

        QCOMPARE(FS::PathCombine(path1, path2, path3), result);
    }

    void test_copy()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        // first try variant without trailing /
        QVERIFY(!folder.endsWith('/'));
        copyAndVerify(folder);

        // then variant with trailing /
        folder.append('/');
        QVERIFY(folder.endsWith('/'));
        copyAndVerify(folder);
    }

    void test_copy_with_blacklist()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        // first try variant without trailing /
        QVERIFY(!folder.endsWith('/'));
        copyWithBlacklistAndVerify(folder);

        // then variant with trailing /
        folder.append('/');
        QVERIFY(folder.endsWith('/'));
        copyWithBlacklistAndVerify(folder);
    }

    void test_copy_with_dot_hidden()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        // first try variant without trailing /
        QVERIFY(!folder.endsWith('/'));
        copyWithDotHiddenAndVerify(folder);

        // then variant with trailing /
        folder.append('/');
        QVERIFY(folder.endsWith('/'));
        copyWithDotHiddenAndVerify(folder);
    }

    void test_getDesktop()
    {
        QCOMPARE(FS::getDesktopDir(), QStandardPaths::writableLocation(
                                          QStandardPaths::DesktopLocation));
    }

    void test_isPathInsideDir()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString base = tempDir.path();
        const QString overrides = FS::PathCombine(base, "overrides");

        // A missing or empty overrides folder is still inside the base.
        QVERIFY(FS::isPathInsideDir(overrides, base));
        QVERIFY(QDir().mkdir(overrides));
        QVERIFY(FS::isPathInsideDir(overrides, base));

        // The base itself is not inside itself, and traversal or sibling
        // paths with a shared prefix are outside.
        QVERIFY(!FS::isPathInsideDir(base, base));
        QVERIFY(!FS::isPathInsideDir(FS::PathCombine(base, "../outside"),
                                     base));
        QVERIFY(!FS::isPathInsideDir(base + "2", base));

        // Paths under the filesystem root are inside it, but the root is
        // not inside itself.
        const QString root = QDir::rootPath();
        QVERIFY(FS::isPathInsideDir(FS::PathCombine(root, "polymc-test"),
                                    root));
        QVERIFY(!FS::isPathInsideDir(root, root));
    }
};

QTEST_GUILESS_MAIN(FileSystemTest)

#include "FileSystem_test.moc"
