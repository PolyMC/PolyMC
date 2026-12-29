// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <QByteArray>
#include <QFile>
#include <QString>
#include <QTemporaryDir>
#include <QTest>

#include <net/HttpMetaCache.h>
#include <net/MetaCacheStore.h>

using namespace Qt::StringLiterals;

class MetaCacheStoreTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void test_binaryRoundTripAndMerge()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString index_path = dir.filePath(u"metacache"_s);
        const QString meta_root = dir.filePath(u"meta"_s);
        const QString logos_root = dir.filePath(u"logos"_s);

        {
            HttpMetaCache cache(index_path);
            cache.addBase(u"meta"_s, meta_root);
            cache.addBase(u"logos"_s, logos_root);

            auto first = cache.resolveEntry(u"meta"_s, u"b/index.json"_s);
            first->setStale(false);
            first->setETag(QByteArrayLiteral("\"etag-b\""));
            first->setMD5Sum(
                QByteArrayLiteral("0123456789abcdef0123456789abcdef"));
            first->setRemoteChangedTimestamp(
                QByteArrayLiteral("Mon, 28 Dec 2026 20:00:00 GMT"));
            first->setLocalChangedTimestamp(1735416000123LL);
            first->setLocalValidatedTimestamp(1735416000LL);
            first->setCurrentAge(12);
            first->setMaximumAge(3600);
            QVERIFY(cache.updateEntry(first));

            auto second = cache.resolveEntry(u"meta"_s, u"a/eternal.json"_s);
            second->setStale(false);
            second->makeEternal(true);
            second->setLocalChangedTimestamp(1735415000000LL);
            QVERIFY(cache.updateEntry(second));

            auto third = cache.resolveEntry(u"logos"_s, u"pack/üñîçødê.png"_s);
            third->setStale(false);
            third->setETag(QByteArrayLiteral("\"logo-etag\""));
            QVERIFY(cache.updateEntry(third));

            cache.SaveNow();
        }

        // Verify on-disk file starts with binary magic, not JSON
        QFile saved(index_path);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        const QByteArray bytes = saved.readAll();
        saved.close();
        QCOMPARE(bytes.left(8), QByteArray("PMCMCH\0\0", 8));

        // Reload, verify all fields, then update one entry and evict another
        {
            HttpMetaCache cache(index_path);
            cache.addBase(u"meta"_s, meta_root);
            cache.addBase(u"logos"_s, logos_root);
            cache.Load();

            auto first = cache.getEntry(u"meta"_s, u"b/index.json"_s);
            QVERIFY(first != nullptr);
            QCOMPARE(first->getETag(), QByteArrayLiteral("\"etag-b\""));
            QCOMPARE(first->getMD5Sum(),
                     QByteArrayLiteral("0123456789abcdef0123456789abcdef"));
            QCOMPARE(first->getRemoteChangedTimestamp(),
                     QByteArrayLiteral("Mon, 28 Dec 2026 20:00:00 GMT"));
            QCOMPARE(first->getLocalValidatedTimestamp(), 1735416000LL);
            QCOMPARE(first->getCurrentAge(), 12LL);
            QCOMPARE(first->getMaximumAge(), 3600LL);
            QVERIFY(!first->isEternal());

            auto second = cache.getEntry(u"meta"_s, u"a/eternal.json"_s);
            QVERIFY(second != nullptr);
            QVERIFY(second->isEternal());
            QVERIFY(second->getMD5Sum().isEmpty());

            auto third = cache.getEntry(u"logos"_s, u"pack/üñîçødê.png"_s);
            QVERIFY(third != nullptr);
            QCOMPARE(third->getETag(), QByteArrayLiteral("\"logo-etag\""));

            // Mutate one and evict another to exercise 2-way cold/active merge
            first->setETag(QByteArrayLiteral("\"etag-b-v2\""));
            QVERIFY(cache.updateEntry(first));
            QVERIFY(cache.evictEntry(second));
            cache.SaveNow();
        }

        {
            HttpMetaCache cache(index_path);
            cache.addBase(u"meta"_s, meta_root);
            cache.addBase(u"logos"_s, logos_root);
            cache.Load();

            auto first = cache.getEntry(u"meta"_s, u"b/index.json"_s);
            QVERIFY(first != nullptr);
            QCOMPARE(first->getETag(), QByteArrayLiteral("\"etag-b-v2\""));
            QVERIFY(cache.getEntry(u"meta"_s, u"a/eternal.json"_s) == nullptr);
            QVERIFY(cache.getEntry(u"logos"_s, u"pack/üñîçødê.png"_s) !=
                    nullptr);
        }
    }

    void test_legacyJsonMigration()
    {
        MetaCacheStore store;
        store.addBase(u"meta"_s, u"/tmp/meta"_s);

        const QByteArray legacy_json = QByteArrayLiteral(
            "{"
            "\"version\":\"1\","
            "\"entries\":["
            "{"
            "\"base\":\"meta\","
            "\"path\":\"z.json\","
            "\"md5sum\":\"abcdef0123456789abcdef0123456789\","
            "\"etag\":\"\\\"v1\\\"\","
            "\"last_changed_timestamp\":1000,"
            "\"last_validated_timestamp\":2000,"
            "\"current_age\":5,"
            "\"max_age\":60,"
            "\"remote_changed_timestamp\":\"Tue, 01 Jan 2026 00:00:00 GMT\""
            "},"
            "{"
            "\"base\":\"meta\","
            "\"path\":\"a.json\","
            "\"eternal\":true,"
            "\"last_changed_timestamp\":3000"
            "},"
            "{"
            "\"base\":\"meta\","
            "\"path\":\"../escape.json\","
            "\"eternal\":true"
            "},"
            "{"
            "\"base\":\"unknown_base\","
            "\"path\":\"ignored.json\","
            "\"eternal\":true"
            "}"
            "]"
            "}");

        QCOMPARE(store.load(legacy_json), MetaCacheStore::LoadStatus::Migrated);
        QVERIFY(store.get(u"meta"_s, u"../escape.json"_s) == nullptr);

        auto entry_z = store.get(u"meta"_s, u"z.json"_s);
        QVERIFY(entry_z != nullptr);
        QCOMPARE(entry_z->getETag(), QByteArrayLiteral("\"v1\""));
        QCOMPARE(entry_z->getMD5Sum(),
                 QByteArrayLiteral("abcdef0123456789abcdef0123456789"));
        QCOMPARE(entry_z->getMaximumAge(), 60LL);

        auto entry_a = store.get(u"meta"_s, u"a.json"_s);
        QVERIFY(entry_a != nullptr);
        QVERIFY(entry_a->isEternal());

        // Re-serialize to binary v2 and reload
        qsizetype base_count = 0;
        size_t entry_count = 0;
        const QByteArray binary = store.serialize(base_count, entry_count);
        QCOMPARE(entry_count, size_t{2});
        QCOMPARE(binary.left(8), QByteArray("PMCMCH\0\0", 8));

        MetaCacheStore reloaded;
        reloaded.addBase(u"meta"_s, u"/tmp/meta"_s);
        QCOMPARE(reloaded.load(binary), MetaCacheStore::LoadStatus::Ok);
        QVERIFY(reloaded.get(u"meta"_s, u"a.json"_s) != nullptr);
        QVERIFY(reloaded.get(u"meta"_s, u"z.json"_s) != nullptr);
    }

    void test_corruptionAndVersionRejection()
    {
        MetaCacheStore store;
        store.addBase(u"meta"_s, u"/tmp/meta"_s);
        QVERIFY(store.load(QByteArrayLiteral("not valid data")) ==
                MetaCacheStore::LoadStatus::Damaged);

        // Produce a valid binary blob first
        const QByteArray legacy = QByteArrayLiteral(
            "{\"version\":\"1\",\"entries\":[{\"base\":\"meta\",\"path\":\"ok."
            "json\",\"eternal\":true}]}");
        QCOMPARE(store.load(legacy), MetaCacheStore::LoadStatus::Migrated);
        qsizetype base_count = 0;
        size_t entry_count = 0;
        const QByteArray valid = store.serialize(base_count, entry_count);

        // Single-bit flip must fail CRC32
        QByteArray flipped = valid;
        flipped[flipped.size() - 1] =
            static_cast<char>(flipped[flipped.size() - 1] ^ 0x01);
        QCOMPARE(store.load(flipped), MetaCacheStore::LoadStatus::Damaged);
        QVERIFY(store.get(u"meta"_s, u"ok.json"_s) == nullptr);

        // Truncated blob must fail
        QCOMPARE(store.load(valid.left(valid.size() - 5)),
                 MetaCacheStore::LoadStatus::Damaged);

        // Unknown version must return UnsupportedVersion
        QByteArray future = valid;
        future[8] = 99;
        QCOMPARE(store.load(future),
                 MetaCacheStore::LoadStatus::UnsupportedVersion);
    }
};

QTEST_GUILESS_MAIN(MetaCacheStoreTest)

#include "MetaCacheStore_test.moc"
