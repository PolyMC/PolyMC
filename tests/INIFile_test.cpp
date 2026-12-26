#include <QTemporaryDir>
#include <QTest>

#include <settings/INIFile.h>

using namespace Qt::StringLiterals;

class IniFileTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void initTestCase()
    {
    }
    void cleanupTestCase()
    {
    }

    void test_Escape_data()
    {
        QTest::addColumn<QString>("through");

        QTest::newRow("unix path") << "/abc/def/ghi/jkl";
        QTest::newRow("windows path")
            << "C:\\Program files\\terrible\\name\\of something\\";
        QTest::newRow("Plain text") << "Lorem ipsum dolor sit amet.";
        QTest::newRow("Escape sequences")
            << "Lorem\n\t\n\\n\\tAAZ\nipsum dolor\n\nsit amet.";
        QTest::newRow("Escape sequences 2") << "\"\n\n\"";
        QTest::newRow("Hashtags") << "some data#something";
    }
    void test_Escape()
    {
        QFETCH(QString, through);

        QString there = INIFile::escape(through);
        QString back = INIFile::unescape(there);

        QCOMPARE(back, through);
    }

    void test_SaveLoad()
    {
        QString a = u"a"_s;
        QString b =
            u"a\nb\t\n\\\\\\C:\\Program files\\terrible\\name\\of "
            "something\\#thisIsNotAComment"_s;
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        QString filename = tempDir.filePath(u"test_SaveLoad.ini"_s);

        // save
        INIFile f;
        f.set(u"a"_s, a);
        f.set(u"b"_s, b);
        QVERIFY(f.saveFile(filename));

        // load
        INIFile f2;
        QVERIFY(f2.loadFile(filename));
        QCOMPARE(a, f2.get(u"a"_s, u"NOT SET"_s).toString());
        QCOMPARE(b, f2.get(u"b"_s, u"NOT SET"_s).toString());
    }
};

QTEST_GUILESS_MAIN(IniFileTest)

#include "INIFile_test.moc"
