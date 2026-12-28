// SPDX-License-Identifier: GPL-3.0-only

#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

#include "Version.h"
#include "modplatform/ModAPI.h"
#include "modplatform/ModTypes.h"
#include "modplatform/flame/FlameAPI.h"
#include "modplatform/flame/FlameModIndex.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthPackIndex.h"

using namespace Qt::StringLiterals;

class ModPlatformTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testExtendedLoaders()
    {
        const ModrinthAPI modrinth;
        const FlameAPI flame;

        QCOMPARE(ModAPI::getModLoaderString(ModPlatform::Babric), u"babric"_s);
        QCOMPARE(ModAPI::getModLoaderString(ModPlatform::BTABabric),
                 u"bta-babric"_s);
        QCOMPARE(ModAPI::getModLoaderString(ModPlatform::LegacyFabric),
                 u"legacy-fabric"_s);
        QCOMPARE(ModAPI::getModLoaderString(ModPlatform::Ornithe),
                 u"ornithe"_s);
        QCOMPARE(ModAPI::getModLoaderString(ModPlatform::Rift), u"rift"_s);

        QCOMPARE(ModAPI::getModLoaderDisplayName(ModPlatform::BTABabric),
                 u"BTA (Babric)"_s);
        QCOMPARE(ModAPI::getModLoaderDisplayName(ModPlatform::LegacyFabric),
                 u"Legacy Fabric"_s);

        for (const auto loader : ModAPI::allModLoaders())
        {
            QVERIFY(modrinth.supportsModLoader(loader));
        }

        QVERIFY(flame.supportsModLoader(ModPlatform::Forge));
        QVERIFY(flame.supportsModLoader(ModPlatform::NeoForge));
        QVERIFY(flame.supportsModLoader(ModPlatform::Fabric));
        QVERIFY(flame.supportsModLoader(ModPlatform::Quilt));
        QVERIFY(!flame.supportsModLoader(ModPlatform::Babric));
        QVERIFY(!flame.supportsModLoader(ModPlatform::BTABabric));
        QVERIFY(!flame.supportsModLoader(ModPlatform::LegacyFabric));
        QVERIFY(!flame.supportsModLoader(ModPlatform::Ornithe));
        QVERIFY(!flame.supportsModLoader(ModPlatform::Rift));

        const auto mr_loaders = ModrinthAPI::getModLoaderStrings(
            ModPlatform::Babric | ModPlatform::Ornithe | ModPlatform::Rift);
        QCOMPARE(mr_loaders, (QStringList{u"babric"_s, u"ornithe"_s,
                                          u"rift"_s}));

        const auto quilt_loaders =
            ModrinthAPI::getModLoaderStrings(ModPlatform::Quilt);
        QVERIFY(quilt_loaders.contains(u"quilt"_s));
        QVERIFY(quilt_loaders.contains(u"fabric"_s));

        const auto flame_ids = FlameAPI::getModLoaderIds(
            ModPlatform::Forge | ModPlatform::NeoForge | ModPlatform::Babric);
        QCOMPARE(flame_ids, (QStringList{u"6"_s, u"1"_s}));
    }

    void testModrinthFacets()
    {
        ModAPI::SearchArgs args;
        args.type = ModAPI::Mod;
        args.loaders = ModPlatform::LegacyFabric | ModPlatform::Ornithe;
        args.versions = {Version(u"1.20.4"_s),
                         Version(u"1.21 Pre-Release 2"_s)};
        args.side = ModPlatform::Side::ClientSide;
        args.category_ids = {u"optimization"_s, u"utility"_s};
        args.open_source = true;

        const QString facets = ModrinthAPI::buildFacets(args);
        QVERIFY(facets.contains(
            u"[\"categories:legacy-fabric\",\"categories:ornithe\"]"_s));
        QVERIFY(facets.contains(
            u"[\"versions:1.20.4\",\"versions:1.21-pre2\"]"_s));
        QVERIFY(facets.contains(u"\"environment:client_only\""_s));
        QVERIFY(facets.contains(u"[\"categories:optimization\"]"_s));
        QVERIFY(facets.contains(u"[\"categories:utility\"]"_s));
        QVERIFY(facets.contains(u"[\"open_source:true\"]"_s));
        QVERIFY(facets.contains(u"[\"project_type:mod\"]"_s));

        ModAPI::SearchArgs universal_args;
        universal_args.type = ModAPI::DataPack;
        universal_args.side = ModPlatform::Side::UniversalSide;
        const QString universal_facets =
            ModrinthAPI::buildFacets(universal_args);
        QVERIFY(
            universal_facets.contains(u"\"environment:client_and_server\""_s));
        QVERIFY(
            universal_facets.contains(u"[\"all_project_types:datapack\"]"_s));
    }

    void testParseCategories()
    {
        const ModrinthAPI modrinth;
        const QByteArray mr_json =
            "[{\"name\":\"optimization\",\"project_type\":\"mod\"},"
            "{\"name\":\"realistic\",\"project_type\":\"shader\"},"
            "{\"name\":\"utility\",\"project_type\":\"mod\"}]";
        const auto mr_mods = modrinth.parseCategories(mr_json, ModAPI::Mod);
        QCOMPARE(mr_mods.size(), 2);
        QCOMPARE(mr_mods[0].id, u"optimization"_s);
        QCOMPARE(mr_mods[1].id, u"utility"_s);

        const auto mr_shaders =
            modrinth.parseCategories(mr_json, ModAPI::ShaderPack);
        QCOMPARE(mr_shaders.size(), 1);
        QCOMPARE(mr_shaders[0].id, u"realistic"_s);

        const FlameAPI flame;
        const QByteArray cf_json =
            "{\"data\":["
            "{\"id\":406,\"name\":\"World Gen\"},"
            "{\"id\":412,\"name\":\"Technology\"}]}";
        const auto cf_cats = flame.parseCategories(cf_json, ModAPI::Mod);
        QCOMPARE(cf_cats.size(), 2);
        QCOMPARE(cf_cats[0].id, u"406"_s);
        QCOMPARE(cf_cats[0].name, u"World Gen"_s);
        QCOMPARE(cf_cats[1].id, u"412"_s);
    }

    void testReleaseTypesAndVersionParsing()
    {
        QCOMPARE(ModPlatform::releaseTypeFromString(u"release"_s),
                 ModPlatform::ReleaseType::Release);
        QCOMPARE(ModPlatform::releaseTypeFromString(u"BETA"_s),
                 ModPlatform::ReleaseType::Beta);
        QCOMPARE(ModPlatform::releaseTypeFromString(u"alpha"_s),
                 ModPlatform::ReleaseType::Alpha);
        QCOMPARE(ModPlatform::releaseTypeFromString(u"other"_s),
                 ModPlatform::ReleaseType::Unknown);

        QCOMPARE(ModPlatform::releaseTypeFromFlame(1),
                 ModPlatform::ReleaseType::Release);
        QCOMPARE(ModPlatform::releaseTypeFromFlame(2),
                 ModPlatform::ReleaseType::Beta);
        QCOMPARE(ModPlatform::releaseTypeFromFlame(3),
                 ModPlatform::ReleaseType::Alpha);
        QCOMPARE(ModPlatform::releaseTypeFromFlame(99),
                 ModPlatform::ReleaseType::Unknown);

        const QJsonObject mr_obj =
            QJsonDocument::fromJson(
                "{\"project_id\":\"AANobbMI\","
                "\"id\":\"ver1\","
                "\"date_published\":\"2026-01-01T00:00:00Z\","
                "\"game_versions\":[\"1.21.4\"],"
                "\"loaders\":[\"ornithe\"],"
                "\"name\":\"Test Beta\","
                "\"version_number\":\"1.0.0-beta.1\","
                "\"version_type\":\"beta\","
                "\"files\":[{"
                "\"filename\":\"test.jar\","
                "\"url\":\"https://cdn.modrinth.com/test.jar\","
                "\"primary\":true,"
                "\"size\":1024,"
                "\"hashes\":{\"sha512\":\"deadbeef\"}}]}")
                .object();
        const auto mr_ver = Modrinth::loadIndexedPackVersion(mr_obj);
        QVERIFY(bool(mr_ver));
        QCOMPARE(mr_ver.value().version_type, ModPlatform::ReleaseType::Beta);
        QCOMPARE(mr_ver.value().loaders, (QStringList{u"ornithe"_s}));

        QJsonObject cf_obj =
            QJsonDocument::fromJson(
                "{\"modId\":12345,"
                "\"id\":67890,"
                "\"fileDate\":\"2026-01-01T00:00:00Z\","
                "\"displayName\":\"CF Alpha\","
                "\"fileName\":\"cf-alpha.jar\","
                "\"downloadUrl\":\"https://edge.forgecdn.net/cf-alpha.jar\","
                "\"fileLength\":2048,"
                "\"releaseType\":3,"
                "\"gameVersions\":[\"1.21.4\",\"NeoForge\",\"Client\"],"
                "\"hashes\":[{\"algo\":1,\"value\":\"abcdef\"}]}")
                .object();
        const auto cf_ver = FlameMod::loadIndexedPackVersion(cf_obj);
        QVERIFY(bool(cf_ver));
        QCOMPARE(cf_ver.value().version_type, ModPlatform::ReleaseType::Alpha);
        QCOMPARE(cf_ver.value().mcVersion, (QStringList{u"1.21.4"_s}));
        QCOMPARE(cf_ver.value().loaders, (QStringList{u"neoforge"_s}));
    }

    void testFlameSupportsLoaders()
    {
        ModPlatform::IndexedVersion forge;
        forge.loaders = {u"forge"_s};
        ModPlatform::IndexedVersion fabric;
        fabric.loaders = {u"fabric"_s};
        const ModPlatform::IndexedVersion untagged;

        const auto forge_and_neoforge = ModAPI::Forge | ModAPI::NeoForge;
        QVERIFY(FlameAPI::supportsLoaders(forge, forge_and_neoforge));
        QVERIFY(!FlameAPI::supportsLoaders(fabric, forge_and_neoforge));

        // Quilt also loads Fabric mods
        QVERIFY(FlameAPI::supportsLoaders(fabric, ModAPI::Quilt));
        QVERIFY(!FlameAPI::supportsLoaders(forge, ModAPI::Quilt));

        // The API can't filter by LiteLoader, but files are tagged with it
        ModPlatform::IndexedVersion liteloader;
        liteloader.loaders = {u"liteloader"_s};
        QVERIFY(FlameAPI::supportsLoaders(liteloader, ModAPI::LiteLoader));
        QVERIFY(FlameAPI::supportsLoaders(liteloader,
                                          ModAPI::Forge | ModAPI::LiteLoader));
        QVERIFY(!FlameAPI::supportsLoaders(liteloader, ModAPI::Forge));

        QVERIFY(FlameAPI::supportsLoaders(untagged, ModAPI::Quilt));
        QVERIFY(FlameAPI::supportsLoaders(forge, ModAPI::Unspecified));
    }
};

QTEST_GUILESS_MAIN(ModPlatformTest)

#include "ModPlatform_test.moc"
