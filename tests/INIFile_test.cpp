#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <settings/INIFile.h>
#include <settings/SettingsObject.h>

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

    void test_SettingsObjectSkipsNoOpSaves()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        const QString filename = temp_dir.filePath(u"settings.cfg"_s);

        {
            QFile seed(filename);
            QVERIFY(seed.open(QIODevice::WriteOnly | QIODevice::Truncate));
            seed.write("# keep-marker\nFlag=false\nOldKey=legacy\n");
        }

        SettingsObject settings(filename);
        settings.registerSetting(u"Flag"_s, true);
        settings.registerSetting(u"Missing"_s, u"default"_s);
        settings.registerSetting({u"NewKey"_s, u"OldKey"_s}, u""_s);

        // No-op set of an existing value and no-op reset of an unset key must
        // leave the file untouched (preserving the comment marker).
        QVERIFY(settings.set(u"Flag"_s, false));
        settings.reset(u"Missing"_s);

        {
            QFile check(filename);
            QVERIFY(check.open(QIODevice::ReadOnly));
            QVERIFY(check.readAll().contains("# keep-marker"));
        }

        // Writing a synonym setting removes the legacy key and persists.
        QVERIFY(settings.set(u"NewKey"_s, u"legacy"_s));
        {
            QFile check(filename);
            QVERIFY(check.open(QIODevice::ReadOnly));
            const QByteArray saved = check.readAll();
            QVERIFY(!saved.contains("# keep-marker"));
            QVERIFY(saved.contains("NewKey=legacy"));
            QVERIFY(!saved.contains("OldKey="));
        }

        // Changing a value persists; resetting an existing key persists.
        QVERIFY(settings.set(u"Flag"_s, true));
        {
            INIFile reloaded;
            QVERIFY(reloaded.loadFile(filename));
            QCOMPARE(reloaded.get(u"Flag"_s, false).toBool(), true);
        }

        settings.reset(u"Flag"_s);
        {
            INIFile reloaded;
            QVERIFY(reloaded.loadFile(filename));
            QVERIFY(!reloaded.contains(u"Flag"_s));
        }
    }
};

QTEST_GUILESS_MAIN(IniFileTest)

#include "INIFile_test.moc"
