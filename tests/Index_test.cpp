#include <QTest>

#include <memory>

#include <meta/Index.h>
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
};

QTEST_GUILESS_MAIN(IndexTest)

#include "Index_test.moc"
