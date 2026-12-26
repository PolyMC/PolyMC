#include <QTest>
#include <QFile>
#include <QJsonDocument>

#include <minecraft/MojangVersionFormat.h>

using namespace Qt::StringLiterals;

class MojangVersionFormatTest : public QObject
{
    Q_OBJECT

    static QJsonDocument readJson(const QString path)
    {
        QFile jsonFile(path);
        if (!jsonFile.open(QIODevice::ReadOnly))
        {
            qFatal("Couldn't open %s", qPrintable(path));
        }
        auto data = jsonFile.readAll();
        jsonFile.close();
        return QJsonDocument::fromJson(data);
    }

private Q_SLOTS:
    void test_Through_Simple()
    {
        QJsonDocument doc = readJson(
            QFINDTESTDATA("testdata/MojangVersionFormat/1.9-simple.json"));
        auto vfile =
            MojangVersionFormat::versionFileFromJson(doc, u"1.9-simple.json"_s);
        QVERIFY2(vfile.hasValue(), vfile ? "" : qPrintable(vfile.error()));
        auto doc2 = MojangVersionFormat::versionFileToJson(vfile.value());

        QCOMPARE(doc.toJson(), doc2.toJson());
    }

    void test_Through()
    {
        QJsonDocument doc =
            readJson(QFINDTESTDATA("testdata/MojangVersionFormat/1.9.json"));
        auto vfile = MojangVersionFormat::versionFileFromJson(doc, u"1.9.json"_s);
        QVERIFY2(vfile.hasValue(), vfile ? "" : qPrintable(vfile.error()));
        auto doc2 = MojangVersionFormat::versionFileToJson(vfile.value());
        QCOMPARE(doc.toJson(), doc2.toJson());
    }
};

QTEST_GUILESS_MAIN(MojangVersionFormatTest)

#include "MojangVersionFormat_test.moc"
