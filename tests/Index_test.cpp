#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

#include <memory>

#include <meta/Index.h>
#include <meta/Version.h>
#include <meta/VersionList.h>

using namespace Qt::StringLiterals;

class IndexTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void test_hasUid_and_getList()
    {
        Meta::Index windex({std::make_shared<Meta::VersionList>(u"list1"_s),
                            std::make_shared<Meta::VersionList>(u"list2"_s),
                            std::make_shared<Meta::VersionList>(u"list3"_s)});
        QVERIFY(windex.hasUid(u"list1"_s));
        QVERIFY(!windex.hasUid(u"asdf"_s));
        QVERIFY(windex.get(u"list2"_s) != nullptr);
        QCOMPARE(windex.get(u"list2"_s)->uid(), u"list2"_s);
        QVERIFY(windex.get(u"adsf"_s) != nullptr);
    }

    void test_merge()
    {
        Meta::Index windex({std::make_shared<Meta::VersionList>(u"list1"_s),
                            std::make_shared<Meta::VersionList>(u"list2"_s),
                            std::make_shared<Meta::VersionList>(u"list3"_s)});
        QCOMPARE(windex.lists().size(), 3);
        windex.merge(std::shared_ptr<Meta::Index>(
            new Meta::Index({std::make_shared<Meta::VersionList>(u"list1"_s),
                             std::make_shared<Meta::VersionList>(u"list2"_s),
                             std::make_shared<Meta::VersionList>(u"list3"_s)})));
        QCOMPARE(windex.lists().size(), 3);
        windex.merge(std::shared_ptr<Meta::Index>(
            new Meta::Index({std::make_shared<Meta::VersionList>(u"list4"_s),
                             std::make_shared<Meta::VersionList>(u"list2"_s),
                             std::make_shared<Meta::VersionList>(u"list5"_s)})));
        QCOMPARE(windex.lists().size(), 5);
        windex.merge(std::shared_ptr<Meta::Index>(
            new Meta::Index({std::make_shared<Meta::VersionList>(u"list6"_s)})));
        QCOMPARE(windex.lists().size(), 6);
    }

    void testRecommendedPrefersMetadataFlag()
    {
        const QJsonDocument doc = QJsonDocument::fromJson(
            "{\"formatVersion\":1,\"name\":\"Forge\","
            "\"uid\":\"net.minecraftforge\",\"versions\":["
            "{\"version\":\"47.3.0\",\"type\":\"release\","
            "\"releaseTime\":\"2024-06-01T00:00:00+00:00\","
            "\"recommended\":false,\"sha256\":\"aaaa\"},"
            "{\"version\":\"47.2.0\",\"type\":\"release\","
            "\"releaseTime\":\"2024-01-01T00:00:00+00:00\","
            "\"recommended\":true,\"sha256\":\"bbbb\"}"
            "]}");
        Meta::VersionList list(u"net.minecraftforge"_s);
        const auto res = list.parse(doc.object());
        QVERIFY2(res, qPrintable(res ? QString() : res.error()));
        const auto rec = list.getRecommended();
        QVERIFY(rec != nullptr);
        QCOMPARE(rec->descriptor(), u"47.2.0"_s);
    }
};

QTEST_GUILESS_MAIN(IndexTest)

#include "Index_test.moc"
