#include <QTest>

#include <minecraft/ParseUtils.h>
#include <minecraft/launch/MinecraftServerTarget.h>

class ParseUtilsTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void test_Through_data()
    {
        QTest::addColumn<QString>("timestamp");
        const char* timestamps[] = {
            "2016-02-29T13:49:54+01:00", "2016-02-26T15:21:11+00:01",
            "2016-02-24T15:52:36+01:13", "2016-02-18T17:41:00+00:00",
            "2016-02-17T15:23:19+00:00", "2016-02-16T15:22:39+09:22",
            "2016-02-10T15:06:41+00:00", "2016-02-04T15:28:02-05:33"};
        for (unsigned i = 0; i < (sizeof(timestamps) / sizeof(const char*));
             i++)
        {
            QTest::newRow(timestamps[i]) << QString::fromLatin1(timestamps[i]);
        }
    }
    void test_Through()
    {
        QFETCH(QString, timestamp);

        auto time_parsed = timeFromS3Time(timestamp);
        auto time_serialized = timeToS3Time(time_parsed);

        QCOMPARE(time_serialized, timestamp);
    }

    void testServerTargetParse()
    {
        const auto valid =
            MinecraftServerTarget::parse(u"play.example.com:25566");
        QCOMPARE(valid.address, QStringLiteral("play.example.com"));
        QCOMPARE(valid.port, static_cast<quint16>(25566));

        const auto ipv6 = MinecraftServerTarget::parse(u"[::1]:25570");
        QCOMPARE(ipv6.address, QStringLiteral("::1"));
        QCOMPARE(ipv6.port, static_cast<quint16>(25570));

        const auto newline_injected =
            MinecraftServerTarget::parse(u"play.example.com\nmainClass Evil");
        QVERIFY(newline_injected.address.isEmpty());

        const auto cr_injected =
            MinecraftServerTarget::parse(u"play.example.com\rlaunch");
        QVERIFY(cr_injected.address.isEmpty());

        const auto spaces =
            MinecraftServerTarget::parse(u"play.example.com extra");
        QVERIFY(spaces.address.isEmpty());
    }
};

QTEST_GUILESS_MAIN(ParseUtilsTest)

#include "ParseUtils_test.moc"
