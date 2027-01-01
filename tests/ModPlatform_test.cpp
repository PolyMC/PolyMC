// SPDX-License-Identifier: GPL-3.0-only

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

#include "FileSystem.h"
#include "GZip.h"
#include "InstanceList.h"
#include "InstanceStaging.h"
#include "InstanceTask.h"
#include "Json.h"
#include "ModDownloadTask.h"
#include "NBT.h"
#include "Version.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/WorldList.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "minecraft/mod/tasks/LocalModUpdateTask.h"
#include "modplatform/ModAPI.h"
#include "modplatform/ModTypes.h"
#include "modplatform/atlauncher/ATLPackManifest.h"
#include "modplatform/flame/FileResolvingTask.h"
#include "modplatform/flame/FlameAPI.h"
#include "modplatform/flame/FlameModIndex.h"
#include "modplatform/flame/FlamePackIndex.h"
#include "modplatform/flame/PackManifest.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthPackIndex.h"
#include "modplatform/modrinth/ModrinthPackManifest.h"
#include "modplatform/packwiz/Packwiz.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

namespace
{
class MismatchedLayoutStagingTask : public InstanceTask
{
public:
    explicit MismatchedLayoutStagingTask(QString target_id)
        : m_target_id(std::move(target_id))
    {
        setName(InstanceName(u"Bad Layout"_s, u"2"_s));
        setOverride(true);
        setTargetInstanceId(m_target_id);
    }

protected:
    void executeTask() override
    {
        if (!FS::write(
                FS::pathCombine(m_stagingPath, u"minecraft/mods/bad.jar"_s),
                "bad"))
        {
            emitFailed(u"Failed to seed staged file"_s);
            return;
        }
        emitSucceeded();
    }

private:
    QString m_target_id;
};
}  // namespace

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
        QCOMPARE(mr_loaders,
                 (QStringList{u"babric"_s, u"ornithe"_s, u"rift"_s}));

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
        QVERIFY(
            facets.contains(u"[\"versions:1.20.4\",\"versions:1.21-pre2\"]"_s));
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
        const auto mr_mods_res = modrinth.parseCategories(mr_json, ModAPI::Mod);
        QVERIFY(mr_mods_res);
        const auto& mr_mods = mr_mods_res.value();
        QCOMPARE(mr_mods.size(), 2);
        QCOMPARE(mr_mods[0].id, u"optimization"_s);
        QCOMPARE(mr_mods[1].id, u"utility"_s);

        const auto mr_shaders_res =
            modrinth.parseCategories(mr_json, ModAPI::ShaderPack);
        QVERIFY(mr_shaders_res);
        const auto& mr_shaders = mr_shaders_res.value();
        QCOMPARE(mr_shaders.size(), 1);
        QCOMPARE(mr_shaders[0].id, u"realistic"_s);
        QVERIFY(!modrinth.parseCategories("{invalid", ModAPI::Mod));

        const FlameAPI flame;
        const QByteArray cf_json =
            "{\"data\":["
            "{\"id\":406,\"name\":\"World Gen\"},"
            "{\"id\":412,\"name\":\"Technology\"}]}";
        const auto cf_cats_res = flame.parseCategories(cf_json, ModAPI::Mod);
        QVERIFY(cf_cats_res);
        const auto& cf_cats = cf_cats_res.value();
        QCOMPARE(cf_cats.size(), 2);
        QCOMPARE(cf_cats[0].id, u"406"_s);
        QCOMPARE(cf_cats[0].name, u"World Gen"_s);
        QCOMPARE(cf_cats[1].id, u"412"_s);
        QVERIFY(!flame.parseCategories("{invalid", ModAPI::Mod));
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

    void testFlamePackClassRoutingAndMetadata()
    {
        // Case-insensitive .ZIP fallback before classId resolution
        Flame::File upper_zip;
        const QJsonObject upper_zip_obj =
            QJsonDocument::fromJson(
                "{\"id\":1001,\"modId\":10,"
                "\"fileName\":\"MyPack.ZIP\","
                "\"fileLength\":512,"
                "\"downloadUrl\":\"https://edge.forgecdn.net/MyPack.ZIP\","
                "\"hashes\":[{\"algo\":1,\"value\":\"deadbeef\"}]}")
                .object();
        QVERIFY(bool(upper_zip.parseFromObject(upper_zip_obj)));
        QCOMPARE(upper_zip.projectId, 10);
        QCOMPARE(upper_zip.targetFolder, u"resourcepacks"_s);
        QCOMPARE(upper_zip.type, Flame::File::Type::SingleFile);
        QVERIFY(!upper_zip.classResolved);

        // Blocked file keeps hash and stays unresolved
        Flame::File blocked_rp;
        blocked_rp.projectId = 20;
        blocked_rp.fileId = 2002;
        const QJsonObject blocked_obj =
            QJsonDocument::fromJson(
                "{\"id\":2002,\"modId\":20,"
                "\"fileName\":\"BlockedPack.zip\","
                "\"fileLength\":1024,"
                "\"downloadUrl\":null,"
                "\"hashes\":[{\"algo\":1,\"value\":\"cafe1234\"}]}")
                .object();
        QVERIFY(!bool(blocked_rp.parseFromObject(blocked_obj)));
        QVERIFY(!blocked_rp.resolved);
        QCOMPARE(blocked_rp.hash, u"cafe1234"_s);

        // Authoritative classId routing across resourcepacks, shaderpacks,
        // datapacks, saves, and .zip mods (including multiple files per
        // project)
        Flame::Manifest manifest;

        Flame::File legacy_zip_mod;
        legacy_zip_mod.projectId = 100;
        legacy_zip_mod.fileId = 10001;
        legacy_zip_mod.fileName = u"OldMod.zip"_s;
        legacy_zip_mod.targetFolder = u"resourcepacks"_s;
        legacy_zip_mod.resolved = true;
        manifest.files.insert(legacy_zip_mod.fileId, legacy_zip_mod);

        Flame::File resource_pack_a;
        resource_pack_a.projectId = 200;
        resource_pack_a.fileId = 20001;
        resource_pack_a.fileName = u"FreshPack.pack"_s;
        resource_pack_a.targetFolder = u"mods"_s;
        resource_pack_a.resolved = true;
        manifest.files.insert(resource_pack_a.fileId, resource_pack_a);

        Flame::File resource_pack_b;
        resource_pack_b.projectId = 200;
        resource_pack_b.fileId = 20002;
        resource_pack_b.fileName = u"FreshPackAddon.zip"_s;
        resource_pack_b.resolved = false;
        manifest.files.insert(resource_pack_b.fileId, resource_pack_b);

        Flame::File shader_pack;
        shader_pack.projectId = 300;
        shader_pack.fileId = 30001;
        shader_pack.fileName = u"Complementary.zip"_s;
        shader_pack.targetFolder = u"resourcepacks"_s;
        shader_pack.resolved = true;
        manifest.files.insert(shader_pack.fileId, shader_pack);

        Flame::File data_pack;
        data_pack.projectId = 400;
        data_pack.fileId = 40001;
        data_pack.fileName = u"Terralith.zip"_s;
        data_pack.targetFolder = u"resourcepacks"_s;
        data_pack.resolved = true;
        manifest.files.insert(data_pack.fileId, data_pack);

        Flame::File world_pack;
        world_pack.projectId = 500;
        world_pack.fileId = 50001;
        world_pack.fileName = u"Skyblock.zip"_s;
        world_pack.targetFolder = u"resourcepacks"_s;
        world_pack.resolved = true;
        manifest.files.insert(world_pack.fileId, world_pack);

        const QByteArray projects_json =
            "{\"data\":["
            "{\"id\":100,\"classId\":6,\"links\":{\"websiteUrl\":\"https://"
            "www.curseforge.com/minecraft/mc-mods/oldmod\"}},"
            "{\"id\":200,\"classId\":12,\"links\":{\"websiteUrl\":\"https://"
            "www.curseforge.com/minecraft/texture-packs/fresh/\"}},"
            "{\"id\":300,\"classId\":6552,\"links\":{\"websiteUrl\":\"https://"
            "www.curseforge.com/minecraft/shaders/comp\"}},"
            "{\"id\":400,\"classId\":6945,\"links\":{\"websiteUrl\":\"https://"
            "www.curseforge.com/minecraft/data-packs/terra\"}},"
            "{\"id\":500,\"classId\":17,\"links\":{\"websiteUrl\":\"https://"
            "www.curseforge.com/minecraft/worlds/sky\"}}"
            "]}";
        const auto res = Flame::applyProjectsMetadata(manifest, projects_json);
        QVERIFY2(bool(res), qPrintable(res ? QString() : res.error()));

        QCOMPARE(manifest.files.value(10001).targetFolder, u"mods"_s);
        QCOMPARE(manifest.files.value(10001).type, Flame::File::Type::Mod);
        QVERIFY(manifest.files.value(10001).classResolved);

        QCOMPARE(manifest.files.value(20001).targetFolder, u"resourcepacks"_s);
        QCOMPARE(manifest.files.value(20001).type,
                 Flame::File::Type::SingleFile);
        QCOMPARE(manifest.files.value(20002).targetFolder, u"resourcepacks"_s);
        QCOMPARE(
            manifest.files.value(20002).websiteUrl,
            u"https://www.curseforge.com/minecraft/texture-packs/fresh/download/20002"_s);

        QCOMPARE(manifest.files.value(30001).targetFolder, u"shaderpacks"_s);
        QCOMPARE(manifest.files.value(40001).targetFolder, u"datapacks"_s);
        QCOMPARE(manifest.files.value(50001).targetFolder, u"saves"_s);
        QCOMPARE(manifest.files.value(50001).type, Flame::File::Type::Folder);
    }

    void testFlameEmptyFileResolvingTaskSucceeds()
    {
        Flame::Manifest empty_manifest;
        Flame::FileResolvingTask task(nullptr, empty_manifest);
        QSignalSpy succeeded_spy(&task, &Task::succeeded);
        QSignalSpy failed_spy(&task, &Task::failed);

        task.start();
        QCOMPARE(succeeded_spy.count(), 1);
        QCOMPARE(failed_spy.count(), 0);
        QVERIFY(task.wasSuccessful());
    }

    void testCleanRelativePath()
    {
        QCOMPARE(FS::cleanRelativePath(u"resourcepacks\\FreshPack.zip"_s),
                 u"resourcepacks/FreshPack.zip"_s);
        QCOMPARE(FS::cleanRelativePath(u"./resourcepacks/FreshPack.zip"_s),
                 u"resourcepacks/FreshPack.zip"_s);
        QCOMPARE(FS::cleanRelativePath(u".\\.\\resourcepacks\\sub\\Pack.zip"_s),
                 u"resourcepacks/sub/Pack.zip"_s);
        QCOMPARE(FS::cleanRelativePath(u"mods/sodium.jar"_s),
                 u"mods/sodium.jar"_s);
        QCOMPARE(FS::cleanRelativePath(u"/etc/passwd"_s), QString());
        QCOMPARE(FS::cleanRelativePath(u"../escape.jar"_s), QString());
        QCOMPARE(FS::cleanRelativePath(u"."_s), QString());
    }

    void testAtLauncherVersionPathRulesAndJsonLatin1()
    {
        const QJsonObject obj =
            QJsonDocument::fromJson(
                "{\"version\":\"Pixelmon-1.21.1-9.4.5\","
                "\"minecraft\":\"1.21.1\","
                "\"noConfigs\":false,"
                "\"keeps\":{\"files\":[{\"base\":\"root\",\"target\":\"options."
                "txt\"}],"
                "\"folders\":[{\"base\":\"config\",\"target\":\"pixelmon\"}]},"
                "\"deletes\":{\"files\":[{\"base\":\"root\",\"target\":\"pixel."
                "dat\"},"
                "{\"base\":\"root\",\"target\":\"pixelc.dat\"}]}}")
                .object();

        const auto deletes_res = Json::requireObject(obj, "deletes"_L1);
        QVERIFY2(bool(deletes_res),
                 qPrintable(deletes_res ? QString() : deletes_res.error()));
        const auto files_res =
            Json::requireArray(deletes_res.value(), "files"_L1);
        QVERIFY2(bool(files_res),
                 qPrintable(files_res ? QString() : files_res.error()));
        QCOMPARE(files_res.value().size(), 2);
        QCOMPARE(Json::ensureString(obj, "minecraft"_L1), u"1.21.1"_s);

        ATLauncher::PackVersion version;
        const auto load_res = ATLauncher::loadVersion(version, obj);
        QVERIFY2(bool(load_res),
                 qPrintable(load_res ? QString() : load_res.error()));
        QCOMPARE(version.version, u"Pixelmon-1.21.1-9.4.5"_s);
        QCOMPARE(version.keeps.files.size(), 1);
        QCOMPARE(version.keeps.files.at(0).base, u"root"_s);
        QCOMPARE(version.keeps.files.at(0).target, u"options.txt"_s);
        QCOMPARE(version.keeps.folders.size(), 1);
        QCOMPARE(version.keeps.folders.at(0).base, u"config"_s);
        QCOMPARE(version.keeps.folders.at(0).target, u"pixelmon"_s);
        QCOMPARE(version.deletes.files.size(), 2);
        QCOMPARE(version.deletes.files.at(0).target, u"pixel.dat"_s);
        QCOMPARE(version.deletes.files.at(1).target, u"pixelc.dat"_s);
    }

    void testFlameLogoFallbackToUrl()
    {
        QJsonObject pack_obj =
            QJsonDocument::fromJson(
                "{\"id\":1360926,"
                "\"name\":\"Cobblemon SMP\","
                "\"summary\":\"Test\","
                "\"logo\":{\"title\":\"639337596229554933.webp\","
                "\"thumbnailUrl\":\"\","
                "\"url\":\"https://media.forgecdn.net/avatars/2339/138/"
                "639337596229554933.webp\"},"
                "\"authors\":[{\"name\":\"Author\",\"url\":\"https://"
                "example.com\"}],"
                "\"mainFileId\":1,"
                "\"latestFiles\":[{\"id\":1,\"gameVersions\":[\"1.21.1\"]}]}")
                .object();
        Flame::IndexedPack pack;
        const auto pack_res = Flame::loadIndexedPack(pack, pack_obj);
        QVERIFY2(bool(pack_res),
                 qPrintable(pack_res ? QString() : pack_res.error()));
        QCOMPARE(pack.logoName, u"639337596229554933.webp"_s);
        QCOMPARE(
            pack.logoUrl,
            u"https://media.forgecdn.net/avatars/2339/138/639337596229554933.webp"_s);

        QJsonObject mod_obj = QJsonDocument::fromJson(
                                  "{\"id\":1011903,"
                                  "\"name\":\"Cobblemon.gg\","
                                  "\"slug\":\"cobblemon-gg\","
                                  "\"logo\":{\"title\":\"\","
                                  "\"thumbnailUrl\":\"\","
                                  "\"url\":\"https://media.forgecdn.net/"
                                  "avatars/2285/711/639324270768117638.webp\"},"
                                  "\"authors\":[]}")
                                  .object();
        ModPlatform::IndexedPack mod_pack;
        const auto mod_res = FlameMod::loadIndexedPack(mod_pack, mod_obj);
        QVERIFY2(bool(mod_res),
                 qPrintable(mod_res ? QString() : mod_res.error()));
        QCOMPARE(mod_pack.logoName, u"639324270768117638.webp"_s);
        QCOMPARE(
            mod_pack.logoUrl,
            u"https://media.forgecdn.net/avatars/2285/711/639324270768117638.webp"_s);

        // Missing or null logo should not drop the pack from search results
        QJsonObject no_logo_obj = pack_obj;
        no_logo_obj.insert(u"logo"_s, QJsonValue::Null);
        Flame::IndexedPack no_logo_pack;
        const auto no_logo_res =
            Flame::loadIndexedPack(no_logo_pack, no_logo_obj);
        QVERIFY2(bool(no_logo_res),
                 qPrintable(no_logo_res ? QString() : no_logo_res.error()));
        QVERIFY(no_logo_pack.logoName.isEmpty());
        QVERIFY(no_logo_pack.logoUrl.isEmpty());
    }

    void testFindManagedPackInstance()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());

        auto global_settings = std::make_shared<SettingsObject>(
            FS::pathCombine(temp_dir.path(), u"global.cfg"_s));
        const QString instances_dir =
            FS::pathCombine(temp_dir.path(), u"instances"_s);
        QVERIFY(FS::ensureFolderPathExists(instances_dir));

        struct Spec
        {
            QString folder;
            QString type;
            QString id;
            QString managed_name;
            QString source;
            bool managed;
        };
        const QList<Spec> specs = {
            {u"My Cobblemon"_s,
             u"flame"_s,
             u"1360926"_s,
             u"Complex Gaming Cobblemon"_s,
             {},
             true},
            {u"Legacy Flame"_s,
             u"flame"_s,
             {},
             u"Legacy Manifest Name"_s,
             {},
             true},
            {u"All the Mods- All the Magic - ATM"_s, {}, {}, {}, {}, false},
            {u"Same Name Flame"_s,
             u"flame"_s,
             u"777"_s,
             u"Shared Pack"_s,
             {},
             true},
            {u"Same Name Custom MR"_s, u"modrinth"_s, u"cust1"_s,
             u"Shared Pack"_s, u"https://custom.example/v2"_s, true},
            {u"Same Name Official MR"_s,
             u"modrinth"_s,
             u"off1"_s,
             u"Shared Pack"_s,
             {},
             true},
            {u"My Pixelmon"_s,
             u"atlauncher"_s,
             u"PixelmonMod"_s,
             u"Pixelmon Mod"_s,
             {},
             true},
            {u"My FTB"_s, u"ftb"_s, u"100"_s, u"FTB Pack"_s, {}, true},
            {u"GTNH 2.7"_s, u"gtnh"_s, u"com.gtnewhorizons.gtnh"_s,
             u"GT New Horizons"_s, u"17"_s, true},
        };

        for (const auto& spec : specs)
        {
            const QString root = FS::pathCombine(instances_dir, spec.folder);
            QVERIFY(FS::ensureFolderPathExists(root));
            auto inst_settings = std::make_shared<SettingsObject>(
                FS::pathCombine(root, u"instance.cfg"_s));
            MinecraftInstance instance(global_settings, inst_settings, root);
            instance.setName(spec.folder);
            if (spec.managed)
            {
                instance.setManagedPack(spec.type, spec.id, spec.managed_name,
                                        u"v1"_s, u"1.0"_s);
                instance.setManagedPackSource(spec.source);
            }
            instance.saveNow();
        }

        InstanceList list(global_settings, instances_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        QCOMPARE(list.count(), specs.size());

        // Renamed CurseForge pack with listing name != manifest name matches by
        // ManagedPackID
        const auto cobblemon = list.findManagedPackInstance(
            u"flame"_s, u"1360926"_s,
            {u"Complex Gaming Cobblemon"_s, u"Cobblemon SMP - Listing"_s});
        QVERIFY(cobblemon != nullptr);
        QCOMPARE(cobblemon->id(), u"My Cobblemon"_s);

        // Different CurseForge project ID sharing a name must not match
        const auto other_cobblemon = list.findManagedPackInstance(
            u"flame"_s, u"835260"_s, {u"Complex Gaming Cobblemon"_s});
        QVERIFY(other_cobblemon == nullptr);

        // Legacy CurseForge install without ManagedPackID matches by manifest
        // name even when listing name differs
        const auto legacy_flame = list.findManagedPackInstance(
            u"flame"_s, u"99999"_s,
            {u"Legacy Manifest Name"_s, u"Different Listing Name"_s});
        QVERIFY(legacy_flame != nullptr);
        QCOMPARE(legacy_flame->id(), u"Legacy Flame"_s);

        // Legacy unmanaged instance matches via sanitized folder ID (':' ->
        // '-')
        const auto sanitized_match = list.findManagedPackInstance(
            u"flame"_s, u"310346"_s,
            {u"ATM-All the Magic"_s, u"All the Mods: All the Magic - ATM"_s});
        QVERIFY(sanitized_match != nullptr);
        QCOMPARE(sanitized_match->id(), u"All the Mods- All the Magic - ATM"_s);

        // Official Modrinth skips Flame and custom-source Modrinth instances of
        // the same name and finds the official Modrinth instance
        const auto official_mr = list.findManagedPackInstance(
            u"modrinth"_s, {}, {u"Shared Pack"_s}, {}, true);
        QVERIFY(official_mr != nullptr);
        QCOMPARE(official_mr->id(), u"Same Name Official MR"_s);

        // Local .mrpack import (matchsource=false) matches Modrinth without
        // hijacking Flame
        const auto local_mr = list.findManagedPackInstance(
            u"modrinth"_s, {}, {u"Shared Pack"_s}, {}, false);
        QVERIFY(local_mr != nullptr);
        QCOMPARE(local_mr->getManagedPackType(), u"modrinth"_s);

        // ATLauncher, FTB, and GTNH match renamed instances by ID
        const auto atl = list.findManagedPackInstance(
            u"atlauncher"_s, u"PixelmonMod"_s, {u"Pixelmon Mod"_s});
        QVERIFY(atl != nullptr);
        QCOMPARE(atl->id(), u"My Pixelmon"_s);

        const auto ftb =
            list.findManagedPackInstance(u"ftb"_s, u"100"_s, {u"FTB Pack"_s});
        QVERIFY(ftb != nullptr);
        QCOMPARE(ftb->id(), u"My FTB"_s);

        const auto gtnh = list.findManagedPackInstance(
            u"gtnh"_s, u"com.gtnewhorizons.gtnh"_s,
            {u"GT New Horizons"_s, u"GT New Horizons 2.8.0"_s});
        QVERIFY(gtnh != nullptr);
        QCOMPARE(gtnh->id(), u"GTNH 2.7"_s);

        // InstanceName::name() does not append a trailing space without version
        const InstanceName no_ver(u"GT New Horizons 2.8.0"_s, {});
        QCOMPARE(no_ver.name(), u"GT New Horizons 2.8.0"_s);
        const InstanceName with_ver(u"Pack"_s, u"1.0"_s);
        QCOMPARE(with_ver.name(), u"Pack 1.0"_s);
    }

    void testFlameLatestVersionFiltersByLoaders()
    {
        const QByteArray payload =
            "{\"data\":["
            "{\"id\":1001,\"modId\":42,\"displayName\":\"Mod 2.0 Forge\","
            "\"fileName\":\"mod-2.0-forge.jar\","
            "\"fileDate\":\"2025-02-01T00:00:00Z\",\"fileLength\":1234,"
            "\"downloadUrl\":\"https://edge.forgecdn.net/files/1/1/mod-2.0-forge.jar\","
            "\"releaseType\":1,\"gameVersions\":[\"1.21.1\",\"Forge\"]},"
            "{\"id\":1000,\"modId\":42,\"displayName\":\"Mod 1.9 Fabric\","
            "\"fileName\":\"mod-1.9-fabric.jar\","
            "\"fileDate\":\"2025-01-15T00:00:00Z\",\"fileLength\":1200,"
            "\"downloadUrl\":\"https://edge.forgecdn.net/files/1/0/mod-1.9-fabric.jar\","
            "\"releaseType\":1,\"gameVersions\":[\"1.21.1\",\"Fabric\"]}"
            "]}";

        const std::list<Version> versions = {Version(u"1.21.1"_s)};
        const ModPlatform::ModLoaderTypes loaders =
            ModPlatform::Fabric | ModPlatform::Quilt;
        const auto res = FlameAPI::parseLatestVersion(payload, versions, loaders);
        QVERIFY2(res, qPrintable(res ? QString() : res.error()));
        QCOMPARE(res.value().fileId.toInt(), 1000);
        QCOMPARE(res.value().fileName, u"mod-1.9-fabric.jar"_s);
    }

    void testFlamePackThirdPartyDisabledFlag()
    {
        const QJsonDocument doc = QJsonDocument::fromJson(
            "[{\"id\":77,\"displayName\":\"Blocked 1.0\","
            "\"gameVersions\":[\"1.20.1\"],\"downloadUrl\":\"\"}]");
        QJsonArray arr = doc.array();
        Flame::IndexedPack pack;
        pack.addonId = 55;
        const auto res = Flame::loadIndexedPackVersions(pack, arr);
        QVERIFY2(res, qPrintable(res ? QString() : res.error()));
        QVERIFY(pack.versionsLoaded);
        QVERIFY(pack.versions.isEmpty());
        QVERIFY(pack.thirdPartyDisabled);
    }

    void testUntrustedRemoteFilenamesNeverEscapeTargetFolder()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());

        const QString mods_path = FS::pathCombine(root.path(), u"mods"_s);
        QVERIFY(QDir().mkpath(mods_path));
        ResourceFolderModel model(QDir(mods_path),
                                  ResourceFolderModel::Kind::Mod, true);

        const QStringList bad_names = {
            QString(),
            u"."_s,
            u".."_s,
            u"..."_s,
            u"../escape.jar"_s,
            u"../../escape.jar"_s,
            u"..\\escape.jar"_s,
            u"sub/escape.jar"_s,
            u"sub\\escape.jar"_s,
            u"/tmp/escape.jar"_s,
            u"bad:name.jar"_s,
            u"bad\x01name.jar"_s,
            u".index"_s,
            u".index "_s,
            u".index."_s,
            u".index.disabled"_s,
            u".index .disabled"_s,
            u".polymc-dl-1234.tmp"_s,
            u".polymc-install-1234"_s,
        };

        for (const auto& bad_name : bad_names)
        {
            QVERIFY2(!bool(ModDownloadTask::resolveTargetPath(model.dir(),
                                                              bad_name)),
                     qPrintable(u"Expected rejection for: %1"_s.arg(bad_name)));

            ModPlatform::IndexedPack pack;
            pack.addonId = u"evil-id"_s;
            pack.name = u"Evil Mod"_s;
            pack.slug = u"evil-mod"_s;
            pack.provider = ModPlatform::Provider::MODRINTH;

            ModPlatform::IndexedVersion version;
            version.addonId = pack.addonId;
            version.fileId = u"v1"_s;
            version.fileName = bad_name;
            version.downloadUrl = u"https://example.invalid/evil.jar"_s;

            ModDownloadTask task(pack, version, &model, true);
            QSignalSpy failed_spy(&task, &Task::failed);
            QSignalSpy succeeded_spy(&task, &Task::succeeded);
            task.start();

            QCOMPARE(failed_spy.count(), 1);
            QCOMPARE(succeeded_spy.count(), 0);
            QVERIFY(!task.wasSuccessful());
        }

        // Neither an escaped file nor metadata for the failed downloads may exist
        QVERIFY(!QFileInfo::exists(FS::pathCombine(root.path(), u"escape.jar"_s)));
        QVERIFY(!QFileInfo::exists(
            FS::pathCombine(model.indexDir().absolutePath(),
                            u"evil-mod.pw.toml"_s)));

        // Valid simple filename resolves inside the target folder
        const auto ok_path =
            ModDownloadTask::resolveTargetPath(model.dir(), u"sodium-1.0.jar"_s);
        QVERIFY(bool(ok_path));
        QVERIFY(FS::isPathInside(mods_path, ok_path.value(), false));

#ifndef Q_OS_WIN
        // Live symlink inside mods/ pointing outside must be rejected
        const QString outside_file =
            FS::pathCombine(root.path(), u"outside.jar"_s);
        QVERIFY(bool(FS::write(outside_file, QByteArray("untouched"))));
        const QString live_link =
            FS::pathCombine(mods_path, u"linked.jar"_s);
        QVERIFY(QFile::link(outside_file, live_link));
        QVERIFY(!bool(
            ModDownloadTask::resolveTargetPath(model.dir(), u"linked.jar"_s)));

        // Dangling symlink inside mods/ pointing outside must also be rejected
        const QString dangling_target =
            FS::pathCombine(root.path(), u"dangling-escape.jar"_s);
        const QString dangling_link =
            FS::pathCombine(mods_path, u"dangling.jar"_s);
        QVERIFY(QFile::link(dangling_target, dangling_link));
        QVERIFY(!bool(ModDownloadTask::resolveTargetPath(model.dir(),
                                                         u"dangling.jar"_s)));
#endif
    }

    void testUntrustedRemoteSlugsNeverEscapeIndexFolder()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());

        const QString index_path = FS::pathCombine(root.path(), u".index"_s);
        QVERIFY(QDir().mkpath(index_path));
        const QDir index_dir(index_path);

        const QStringList bad_slugs = {
            u"../escape"_s,
            u"../../escape"_s,
            u"..\\escape"_s,
            u"sub/escape"_s,
            u"/tmp/escape"_s,
        };

        for (const auto& bad_slug : bad_slugs)
        {
            ModPlatform::IndexedPack pack;
            pack.addonId = u"evil-id"_s;
            pack.name = u"Evil Mod"_s;
            pack.slug = bad_slug;
            pack.provider = ModPlatform::Provider::MODRINTH;

            ModPlatform::IndexedVersion version;
            version.addonId = pack.addonId;
            version.fileId = u"v1"_s;
            version.fileName = u"ok.jar"_s;
            version.downloadUrl = u"https://example.invalid/ok.jar"_s;

            LocalModUpdateTask task(index_dir, pack, version);
            QSignalSpy failed_spy(&task, &Task::failed);
            QSignalSpy succeeded_spy(&task, &Task::succeeded);
            task.start();

            QCOMPARE(failed_spy.count(), 1);
            QCOMPARE(succeeded_spy.count(), 0);
            QVERIFY(!task.wasSuccessful());

            // Direct Packwiz call also refuses unsafe slugs
            auto mod_meta =
                Packwiz::V1::createModFormat(index_dir, pack, version);
            QVERIFY(bool(mod_meta));
            QVERIFY(!Packwiz::V1::updateModIndex(index_dir, mod_meta.value()));
        }

        QVERIFY(!QFileInfo::exists(
            FS::pathCombine(root.path(), u"escape.pw.toml"_s)));

#ifndef Q_OS_WIN
        // Symlink inside .index pointing outside must be refused
        const QString outside_toml =
            FS::pathCombine(root.path(), u"outside.pw.toml"_s);
        const QString linked_toml =
            FS::pathCombine(index_path, u"linked-slug.pw.toml"_s);
        QVERIFY(QFile::link(outside_toml, linked_toml));

        ModPlatform::IndexedPack pack;
        pack.addonId = u"id-link"_s;
        pack.name = u"Linked Mod"_s;
        pack.slug = u"linked-slug"_s;
        pack.provider = ModPlatform::Provider::MODRINTH;

        ModPlatform::IndexedVersion version;
        version.addonId = pack.addonId;
        version.fileId = u"v1"_s;
        version.fileName = u"linked-ok.jar"_s;
        version.downloadUrl = u"https://example.invalid/ok.jar"_s;

        LocalModUpdateTask task(index_dir, pack, version);
        QSignalSpy failed_spy(&task, &Task::failed);
        task.start();
        QCOMPARE(failed_spy.count(), 1);
        QVERIFY(!QFileInfo::exists(outside_toml));

        // Case-insensitive symlink inside .index pointing outside must also be
        // refused by Packwiz::getRealIndexName() and update/get calls.
        const QString outside_case =
            FS::pathCombine(root.path(), u"outside-case.pw.toml"_s);
        QVERIFY(bool(FS::write(outside_case, QByteArray("untouched-outside"))));
        const QString linked_upper =
            FS::pathCombine(index_path, u"CASE-LINK.pw.toml"_s);
        QVERIFY(QFile::link(outside_case, linked_upper));

        QVERIFY(!bool(Packwiz::getRealIndexName(index_dir,
                                                u"case-link.pw.toml"_s, true)));
        QVERIFY(!bool(Packwiz::getRealIndexName(index_dir,
                                                u"case-link.pw.toml"_s,
                                                false)));
        QVERIFY(!bool(Packwiz::V1::getIndexForMod(index_dir, u"case-link"_s)));

        ModPlatform::IndexedPack case_pack;
        case_pack.addonId = u"id-case-link"_s;
        case_pack.name = u"Case Linked Mod"_s;
        case_pack.slug = u"case-link"_s;
        case_pack.provider = ModPlatform::Provider::MODRINTH;
        auto case_meta =
            Packwiz::V1::createModFormat(index_dir, case_pack, version);
        QVERIFY(bool(case_meta));
        QVERIFY(!bool(Packwiz::V1::updateModIndex(index_dir, case_meta.value())));
        const auto untouched = FS::read(outside_case);
        QVERIFY(bool(untouched));
        QCOMPARE(untouched.value(), QByteArray("untouched-outside"));

        // ModDownloadTask must fail fast on an escaping .index symlink without
        // attempting any network download.
        ResourceFolderModel fast_fail_model(
            QDir(root.path()), ResourceFolderModel::Kind::Mod, true);
        ModDownloadTask fast_fail_task(case_pack, version, &fast_fail_model,
                                       true);
        QSignalSpy fast_fail_spy(&fast_fail_task, &Task::failed);
        fast_fail_task.start();
        QCOMPARE(fast_fail_spy.count(), 1);
        QVERIFY(!fast_fail_task.wasSuccessful());
#endif
    }

    void testWorldScanDoesNotCreateMissingFolder()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());

        const QString missing = FS::pathCombine(root.path(), u"saves"_s);
        QVERIFY(!QFileInfo::exists(missing));
        const auto worlds = WorldList::scanDirectory(missing);
        QVERIFY(bool(worlds));
        QVERIFY(worlds.value().isEmpty());
        QVERIFY(!QFileInfo::exists(missing));

        // Regular file at saves path must return an error, not empty success.
        const QString file_saves =
            FS::pathCombine(root.path(), u"saves-as-file"_s);
        QVERIFY(bool(FS::write(file_saves, QByteArray("not-a-dir"))));
        QVERIFY(!bool(WorldList::scanDirectory(file_saves)));

#ifndef Q_OS_WIN
        // Broken symlink at saves path must return an error.
        const QString broken_saves =
            FS::pathCombine(root.path(), u"saves-broken"_s);
        QVERIFY(QFile::link(FS::pathCombine(root.path(), u"does-not-exist"_s),
                            broken_saves));
        QVERIFY(!bool(WorldList::scanDirectory(broken_saves)));

        // Unreadable saves directory must return an error when non-root.
        if (::geteuid() != 0)
        {
            const QString unreadable_saves =
                FS::pathCombine(root.path(), u"saves-unreadable"_s);
            QVERIFY(QDir().mkpath(unreadable_saves));
            const QFileDevice::Permissions orig_perms =
                QFile::permissions(unreadable_saves);
            QVERIFY(QFile::setPermissions(unreadable_saves,
                                          QFileDevice::Permissions()));
            const auto unreadable_res =
                WorldList::scanDirectory(unreadable_saves);
            QVERIFY(QFile::setPermissions(unreadable_saves, orig_perms));
            QVERIFY(!bool(unreadable_res));
        }
#endif
    }

    void testWorldListReadOnlyBlocksMutations()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());

        const QString missing_saves =
            FS::pathCombine(root.path(), u"ro_saves"_s);
        WorldList ro_missing(missing_saves, true);
        QVERIFY(ro_missing.isReadOnly());
        QVERIFY(!QDir(missing_saves).exists());
        ro_missing.startWatching();
        QVERIFY(!QDir(missing_saves).exists());
        QCOMPARE(ro_missing.supportedDragActions(), Qt::IgnoreAction);
        QCOMPARE(ro_missing.supportedDropActions(), Qt::IgnoreAction);
        QVERIFY(
            !ro_missing.flags(QModelIndex()).testFlag(Qt::ItemIsDropEnabled));

        // Seed a minimal world directory and verify all read-only mutators
        // refuse to modify disk or model.
        const QString saves_dir = FS::pathCombine(root.path(), u"saves"_s);
        const QString world_dir = FS::pathCombine(saves_dir, u"TestWorld"_s);
        QVERIFY(FS::ensureFolderPathExists(world_dir));
        const QString level_dat = FS::pathCombine(world_dir, u"level.dat"_s);
        NBT::Compound level_root;
        NBT::Compound level_data;
        level_data.set("LevelName", NBT::Tag::makeString(u"Test World"_s));
        level_root.set("Data", NBT::Tag::makeCompound(std::move(level_data)));
        const auto serialized_level = NBT::serialize(level_root);
        QVERIFY(bool(serialized_level));
        const auto zipped_level = GZip::zip(serialized_level.value());
        QVERIFY(bool(zipped_level));
        QVERIFY(bool(FS::write(level_dat, zipped_level.value())));
        const QString icon_png = FS::pathCombine(world_dir, u"icon.png"_s);
        QVERIFY(bool(FS::write(icon_png, QByteArray("png"))));

        WorldList ro_list(saves_dir, true);
        QSignalSpy reset_spy(&ro_list, &QAbstractItemModel::modelReset);
        QVERIFY(ro_list.update());
        QVERIFY(!reset_spy.isEmpty() || reset_spy.wait(4000));
        QCOMPARE(ro_list.rowCount(), 1);

        const QModelIndex first = ro_list.index(0, 0);
        const Qt::ItemFlags item_flags = ro_list.flags(first);
        QVERIFY(!item_flags.testFlag(Qt::ItemIsUserCheckable));
        QVERIFY(!item_flags.testFlag(Qt::ItemIsDragEnabled));
        QVERIFY(!item_flags.testFlag(Qt::ItemIsDropEnabled));

        QVERIFY(!ro_list.deleteWorld(0));
        QVERIFY(!ro_list.deleteWorlds(0, 0));
        QVERIFY(!ro_list.resetIcon(0));
        QVERIFY(!ro_list.queueWorldInstalls({QFileInfo(world_dir)}));
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(world_dir)});
        QVERIFY(!ro_list.dropMimeData(&mime, Qt::CopyAction, 0, 0,
                                      QModelIndex()));
        ro_list.installWorld(QFileInfo(world_dir));

        QVERIFY(QFileInfo::exists(level_dat));
        QVERIFY(QFileInfo::exists(icon_png));
        QCOMPARE(ro_list.rowCount(), 1);
    }

    void testModrinthLatestVersionsDataPackLoaderFilter()
    {
        const QByteArray dp_body = ModrinthAPI::buildLatestVersionsBody(
            {u"abc123"_s}, u"sha512"_s, {Version(u"1.21.1"_s)},
            ModAPI::Unspecified, ModAPI::DataPack);
        const QJsonObject dp_obj = QJsonDocument::fromJson(dp_body).object();
        QCOMPARE(dp_obj.value("algorithm"_L1).toString(), u"sha512"_s);
        const QJsonArray dp_loaders = dp_obj.value("loaders"_L1).toArray();
        QCOMPARE(dp_loaders.size(), 1);
        QCOMPARE(dp_loaders.at(0).toString(), u"datapack"_s);

        const QByteArray mod_body = ModrinthAPI::buildLatestVersionsBody(
            {u"abc123"_s}, u"sha512"_s, {Version(u"1.21.1"_s)}, ModAPI::Fabric,
            ModAPI::Mod);
        const QJsonObject mod_obj = QJsonDocument::fromJson(mod_body).object();
        const QJsonArray mod_loaders = mod_obj.value("loaders"_L1).toArray();
        QCOMPARE(mod_loaders.size(), 1);
        QCOMPARE(mod_loaders.at(0).toString(), u"fabric"_s);

        const QByteArray rp_body = ModrinthAPI::buildLatestVersionsBody(
            {u"abc123"_s}, u"sha512"_s, {Version(u"1.21.1"_s)},
            ModAPI::Unspecified, ModAPI::ResourcePack);
        const QJsonObject rp_obj = QJsonDocument::fromJson(rp_body).object();
        QVERIFY(!rp_obj.contains("loaders"_L1));
    }

    void testPackUpdatePreservesWorldsOnRemoval()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());

        const QString game_root =
            FS::pathCombine(temp.path(), u"inst"_s, u".minecraft"_s);
        QVERIFY(FS::write(
            FS::pathCombine(game_root, u"saves/RemovedPackWorld/level.dat"_s),
            "user-level"));
        QVERIFY(FS::write(
            FS::pathCombine(game_root,
                            u"saves/RemovedPackWorld/region/r.0.0.mca"_s),
            "user-region"));
        QVERIFY(FS::write(FS::pathCombine(game_root, u"saves/PackWorld.zip"_s),
                          "world-zip"));
        QVERIFY(FS::write(
            FS::pathCombine(game_root, u"saves/PackWorld.zip.disabled"_s),
            "world-zip-disabled"));
        QVERIFY(FS::write(
            FS::pathCombine(game_root, u"Saves/CaseWorld/level.dat"_s),
            "case-level"));
        QVERIFY(FS::write(FS::pathCombine(game_root, u"mods/old-mod.jar"_s),
                          "old-mod"));
        QVERIFY(FS::write(
            FS::pathCombine(game_root, u"mods/old-disabled.jar.disabled"_s),
            "old-disabled"));
        QVERIFY(FS::write(
            FS::pathCombine(game_root, u"mods/saves/nested.jar"_s), "nested"));
        QVERIFY(FS::write(FS::pathCombine(game_root, u"config/old.cfg"_s),
                          "old-cfg"));
        QVERIFY(FS::write(
            FS::pathCombine(game_root, u"saves_backup/note.txt"_s), "backup"));
        QVERIFY(FS::write(FS::pathCombine(temp.path(), u"outside.txt"_s),
                          "outside"));

#ifndef Q_OS_WIN
        QVERIFY(
            QFile::link(FS::pathCombine(game_root, u"saves/RemovedPackWorld"_s),
                        FS::pathCombine(game_root, u"world_alias"_s)));
#endif

        QStringList scheduled;
        const QStringList world_entries = {
            u"saves/RemovedPackWorld/level.dat"_s,
            u"./saves/RemovedPackWorld/level.dat"_s,
            u"saves\\RemovedPackWorld\\region\\r.0.0.mca"_s,
            u"saves/PackWorld.zip"_s,
            u"Saves/CaseWorld/level.dat"_s,
#ifndef Q_OS_WIN
            u"world_alias/level.dat"_s,
#endif
            u"../outside.txt"_s,
        };
        for (const QString& entry : world_entries)
        {
            InstanceTask::schedulePackFileRemoval(game_root, entry, scheduled);
        }
        QVERIFY2(scheduled.isEmpty(), qPrintable(u"Unexpectedly scheduled: "_s +
                                                 scheduled.join(u", "_s)));

        const QStringList non_world_entries = {
            u"mods/old-mod.jar"_s,      u"mods/old-disabled.jar"_s,
            u"mods/saves/nested.jar"_s, u"config/old.cfg"_s,
            u"saves_backup/note.txt"_s,
        };
        for (const QString& entry : non_world_entries)
        {
            InstanceTask::schedulePackFileRemoval(game_root, entry, scheduled);
        }
        QCOMPARE(scheduled.size(), 5);
        QVERIFY(scheduled.contains(
            FS::pathCombine(game_root, u"mods/old-mod.jar"_s)));
        QVERIFY(scheduled.contains(
            FS::pathCombine(game_root, u"mods/old-disabled.jar.disabled"_s)));
        QVERIFY(scheduled.contains(
            FS::pathCombine(game_root, u"mods/saves/nested.jar"_s)));
        QVERIFY(scheduled.contains(
            FS::pathCombine(game_root, u"config/old.cfg"_s)));
        QVERIFY(scheduled.contains(
            FS::pathCombine(game_root, u"saves_backup/note.txt"_s)));

        // Managed MultiMC / GTNH layout: base is instanceRoot(), game_root is
        // target->gameRoot() (test both .minecraft and minecraft layouts)
        const QString inst_root = FS::pathCombine(temp.path(), u"inst"_s);
        QVERIFY(FS::write(
            FS::pathCombine(inst_root, u"patches/net.minecraft.json"_s), "{}"));
        QVERIFY(FS::write(
            FS::pathCombine(inst_root, u"minecraft/saves/AltWorld/level.dat"_s),
            "alt-world"));
        QVERIFY(FS::write(
            FS::pathCombine(inst_root, u"minecraft/mods/alt.jar"_s), "alt"));
#ifndef Q_OS_WIN
        QVERIFY(
            QFile::link(FS::pathCombine(game_root, u"saves/RemovedPackWorld"_s),
                        FS::pathCombine(inst_root, u"inst_world_link"_s)));
#endif

        QStringList multimc_scheduled;
        const QStringList multimc_world_entries = {
            u".minecraft/saves/RemovedPackWorld/level.dat"_s,
            u".minecraft/Saves/CaseWorld/level.dat"_s,
            u"minecraft/saves/AltWorld/level.dat"_s,
#ifndef Q_OS_WIN
            u"inst_world_link/level.dat"_s,
#endif
        };
        for (const QString& entry : multimc_world_entries)
        {
            InstanceTask::schedulePackFileRemoval(inst_root, entry,
                                                  multimc_scheduled, game_root);
        }
        QVERIFY2(multimc_scheduled.isEmpty(),
                 qPrintable(u"Unexpectedly scheduled MultiMC entries: "_s +
                            multimc_scheduled.join(u", "_s)));

        InstanceTask::schedulePackFileRemoval(inst_root,
                                              u"patches/net.minecraft.json"_s,
                                              multimc_scheduled, game_root);
        InstanceTask::schedulePackFileRemoval(inst_root,
                                              u".minecraft/mods/old-mod.jar"_s,
                                              multimc_scheduled, game_root);
        QCOMPARE(multimc_scheduled.size(), 2);

        // Direct isProtectedWorldPath checks (used by ATLauncher shouldKeep
        // too)
        QVERIFY(InstanceTask::isProtectedWorldPath(
            game_root, FS::pathCombine(game_root, u"saves"_s)));
        QVERIFY(InstanceTask::isProtectedWorldPath(
            game_root,
            FS::pathCombine(game_root, u"saves/RemovedPackWorld/level.dat"_s)));
        QVERIFY(InstanceTask::isProtectedWorldPath(
            game_root,
            FS::pathCombine(game_root, u"Saves/CaseWorld/level.dat"_s)));
#ifndef Q_OS_WIN
        QVERIFY(InstanceTask::isProtectedWorldPath(
            game_root, FS::pathCombine(game_root, u"world_alias/level.dat"_s)));
#endif
        QVERIFY(!InstanceTask::isProtectedWorldPath(
            game_root, FS::pathCombine(game_root, u"saves_backup/note.txt"_s)));
        QVERIFY(!InstanceTask::isProtectedWorldPath(
            game_root, FS::pathCombine(game_root, u"mods/saves/nested.jar"_s)));
    }

    void testCommitStagedInstancePreservesWorlds()
    {
        for (const QString& game_dir : {u".minecraft"_s, u"minecraft"_s})
        {
            QTemporaryDir temp;
            QVERIFY(temp.isValid());

            auto global_settings = std::make_shared<SettingsObject>(
                FS::pathCombine(temp.path(), u"global.cfg"_s));
            const QString instances_dir =
                FS::pathCombine(temp.path(), u"instances"_s);
            const QString inst_id = u"PackInst"_s;
            const QString inst_root = FS::pathCombine(instances_dir, inst_id);
            const QString game_root = FS::pathCombine(inst_root, game_dir);
            QVERIFY(FS::ensureFolderPathExists(game_root));

            {
                auto inst_settings = std::make_shared<SettingsObject>(
                    FS::pathCombine(inst_root, u"instance.cfg"_s));
                MinecraftInstance inst(global_settings, inst_settings,
                                       inst_root);
                inst.setName(u"My Pack"_s);
                inst.setManagedPack(u"modrinth"_s, u"pack-id"_s, u"My Pack"_s,
                                    u"1.0"_s, u"1.0"_s);
                inst.saveNow();
            }

            QVERIFY(
                FS::write(FS::pathCombine(
                              game_root, u"saves/RemovedPackWorld/level.dat"_s),
                          "user-removed-world"));
            QVERIFY(
                FS::write(FS::pathCombine(game_root,
                                          u"saves/SharedPackWorld/level.dat"_s),
                          "user-played-shared"));
            QVERIFY(FS::write(
                FS::pathCombine(game_root,
                                u"saves/SharedPackWorld/region/r.1.0.mca"_s),
                "user-chunks"));
            QVERIFY(FS::write(FS::pathCombine(game_root, u"mods/old-mod.jar"_s),
                              "old-mod"));
            QVERIFY(FS::write(FS::pathCombine(game_root, u"config/pack.cfg"_s),
                              "old-cfg"));

            InstanceList list(global_settings, instances_dir);
            QCOMPARE(list.loadList(), InstanceList::NoError);
            const auto loaded = list.getInstanceById(inst_id);
            QVERIFY(loaded != nullptr);
            QCOMPARE(QFileInfo(loaded->gameRoot()).fileName(), game_dir);

            // Simulate old pack removal (including old bundled worlds)
            QStringList to_remove;
            const QStringList old_pack_files = {
                u"saves/RemovedPackWorld/level.dat"_s,
                u"saves/SharedPackWorld/level.dat"_s,
                u"mods/old-mod.jar"_s,
                u"config/pack.cfg"_s,
            };
            for (const QString& rel : old_pack_files)
            {
                InstanceTask::schedulePackFileRemoval(loaded->gameRoot(), rel,
                                                      to_remove);
            }
            for (const QString& path : to_remove)
            {
                QVERIFY(QFile::remove(path));
            }

            // Prepare staged update with shared world, brand-new world, and
            // updated non-world files
            const QString staging = list.getStagedInstancePath();
            QVERIFY(!staging.isEmpty());
            const QString staged_game = FS::pathCombine(staging, game_dir);
            QVERIFY(
                FS::write(FS::pathCombine(staged_game,
                                          u"saves/SharedPackWorld/level.dat"_s),
                          "pack-fresh-shared"));
            QVERIFY(FS::write(
                FS::pathCombine(staged_game,
                                u"saves/SharedPackWorld/region/r.9.9.mca"_s),
                "pack-extra-chunk"));
            QVERIFY(FS::write(
                FS::pathCombine(staged_game, u"saves/NewPackWorld/level.dat"_s),
                "pack-new-world"));
            QVERIFY(
                FS::write(FS::pathCombine(staged_game, u"mods/new-mod.jar"_s),
                          "new-mod"));
            QVERIFY(FS::write(
                FS::pathCombine(staged_game, u"config/pack.cfg"_s), "new-cfg"));

            QVERIFY(list.commitStagedInstance(
                staging, InstanceName(u"My Pack"_s, u"2.0"_s), {}, true,
                inst_id));

            // Removed bundled world was NOT deleted
            const auto removed_world_data = FS::read(FS::pathCombine(
                game_root, u"saves/RemovedPackWorld/level.dat"_s));
            QVERIFY(removed_world_data);
            QCOMPARE(removed_world_data.value(),
                     QByteArray("user-removed-world"));

            // Existing shared world was NOT clobbered or polluted
            const auto shared_world_data = FS::read(FS::pathCombine(
                game_root, u"saves/SharedPackWorld/level.dat"_s));
            QVERIFY(shared_world_data);
            QCOMPARE(shared_world_data.value(),
                     QByteArray("user-played-shared"));
            const auto user_chunk_data = FS::read(FS::pathCombine(
                game_root, u"saves/SharedPackWorld/region/r.1.0.mca"_s));
            QVERIFY(user_chunk_data);
            QCOMPARE(user_chunk_data.value(), QByteArray("user-chunks"));
            QVERIFY(!QFileInfo::exists(FS::pathCombine(
                game_root, u"saves/SharedPackWorld/region/r.9.9.mca"_s)));

            // Newly added bundled world WAS installed
            const auto new_world_data = FS::read(
                FS::pathCombine(game_root, u"saves/NewPackWorld/level.dat"_s));
            QVERIFY(new_world_data);
            QCOMPARE(new_world_data.value(), QByteArray("pack-new-world"));

            // Normal non-world pack files updated properly
            QVERIFY(!QFileInfo::exists(
                FS::pathCombine(game_root, u"mods/old-mod.jar"_s)));
            const auto new_mod_data =
                FS::read(FS::pathCombine(game_root, u"mods/new-mod.jar"_s));
            QVERIFY(new_mod_data);
            QCOMPARE(new_mod_data.value(), QByteArray("new-mod"));
            const auto new_cfg_data =
                FS::read(FS::pathCombine(game_root, u"config/pack.cfg"_s));
            QVERIFY(new_cfg_data);
            QCOMPARE(new_cfg_data.value(), QByteArray("new-cfg"));
        }
    }

    void testCommitStagedInstanceWorldEdgeCases()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());

        auto global_settings = std::make_shared<SettingsObject>(
            FS::pathCombine(temp.path(), u"global.cfg"_s));
        const QString instances_dir =
            FS::pathCombine(temp.path(), u"instances"_s);
        const QString inst_id = u"EdgeInst"_s;
        const QString inst_root = FS::pathCombine(instances_dir, inst_id);
        const QString game_root = FS::pathCombine(inst_root, u".minecraft"_s);
        QVERIFY(FS::ensureFolderPathExists(game_root));

        {
            auto inst_settings = std::make_shared<SettingsObject>(
                FS::pathCombine(inst_root, u"instance.cfg"_s));
            MinecraftInstance inst(global_settings, inst_settings, inst_root);
            inst.setName(u"Edge Pack"_s);
            inst.saveNow();
        }

        QVERIFY(FS::write(
            FS::pathCombine(game_root, u"saves/SharedWorld/level.dat"_s),
            "user-data"));

        InstanceList list(global_settings, instances_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);

        const bool case_sensitive_fs = !QFileInfo::exists(
            FS::pathCombine(game_root, u"Saves/SharedWorld/level.dat"_s));

        // 1. Case-variant world/saves names must not clobber existing world
        {
            const QString staging = list.getStagedInstancePath();
            QVERIFY(!staging.isEmpty());
            const QString staged_game =
                FS::pathCombine(staging, u".minecraft"_s);
            QVERIFY(FS::write(
                FS::pathCombine(staged_game, u"saves/sharedworld/level.dat"_s),
                "case-clobber"));
            QVERIFY(FS::write(
                FS::pathCombine(staged_game, u"Saves/SharedWorld/level.dat"_s),
                "dir-case-clobber"));

            QVERIFY(list.commitStagedInstance(
                staging, InstanceName(u"Edge Pack"_s, u"2"_s), {}, true,
                inst_id));

            const auto data = FS::read(
                FS::pathCombine(game_root, u"saves/SharedWorld/level.dat"_s));
            QVERIFY(data);
            QCOMPARE(data.value(), QByteArray("user-data"));
            if (case_sensitive_fs)
            {
                QVERIFY(!QFileInfo::exists(FS::pathCombine(
                    game_root, u"Saves/SharedWorld/level.dat"_s)));
                QVERIFY(!QFileInfo::exists(FS::pathCombine(
                    game_root, u"saves/sharedworld/level.dat"_s)));
            }
        }

        // 2. Regular file named "saves" in staging must not wipe existing saves
        {
            const QString staging = list.getStagedInstancePath();
            QVERIFY(!staging.isEmpty());
            const QString staged_game =
                FS::pathCombine(staging, u".minecraft"_s);
            QVERIFY(FS::write(FS::pathCombine(staged_game, u"saves"_s),
                              "not-a-directory"));
            QVERIFY(FS::write(FS::pathCombine(staged_game, u"mods/ok.jar"_s),
                              "ok-mod"));

            QVERIFY(list.commitStagedInstance(
                staging, InstanceName(u"Edge Pack"_s, u"3"_s), {}, true,
                inst_id));

            const auto data = FS::read(
                FS::pathCombine(game_root, u"saves/SharedWorld/level.dat"_s));
            QVERIFY(data);
            QCOMPARE(data.value(), QByteArray("user-data"));
            QVERIFY(QFileInfo::exists(
                FS::pathCombine(game_root, u"mods/ok.jar"_s)));
        }

        // 3. Regular file named ".minecraft" in staging must fail safely
        {
            const QString staging = list.getStagedInstancePath();
            QVERIFY(!staging.isEmpty());
            QVERIFY(FS::write(FS::pathCombine(staging, u".minecraft"_s),
                              "not-a-dir"));

            QVERIFY(!list.commitStagedInstance(
                staging, InstanceName(u"Edge Pack"_s, u"4"_s), {}, true,
                inst_id));
            QVERIFY(list.destroyStagingPath(staging));

            const auto data = FS::read(
                FS::pathCombine(game_root, u"saves/SharedWorld/level.dat"_s));
            QVERIFY(data);
            QCOMPARE(data.value(), QByteArray("user-data"));
        }

#ifndef Q_OS_WIN
        // 4. Symlinked world + dangling world symlink inside regular saves/
        {
            const QString ext_world =
                FS::pathCombine(temp.path(), u"external_world"_s);
            QVERIFY(FS::write(FS::pathCombine(ext_world, u"level.dat"_s),
                              "ext-world-data"));
            QVERIFY(QFile::link(
                ext_world, FS::pathCombine(game_root, u"saves/LinkedWorld"_s)));
            QVERIFY(QFile::link(
                FS::pathCombine(temp.path(), u"missing_target"_s),
                FS::pathCombine(game_root, u"saves/DanglingWorld"_s)));

            const QString staging = list.getStagedInstancePath();
            QVERIFY(!staging.isEmpty());
            const QString staged_game =
                FS::pathCombine(staging, u".minecraft"_s);
            QVERIFY(FS::write(
                FS::pathCombine(staged_game, u"saves/LinkedWorld/level.dat"_s),
                "clobber-linked"));
            QVERIFY(
                FS::write(FS::pathCombine(staged_game,
                                          u"saves/DanglingWorld/level.dat"_s),
                          "clobber-dangling"));
            QVERIFY(FS::write(
                FS::pathCombine(staged_game, u"saves/FreshWorld/level.dat"_s),
                "fresh-world"));

            QVERIFY(list.commitStagedInstance(
                staging, InstanceName(u"Edge Pack"_s, u"5"_s), {}, true,
                inst_id));

            QVERIFY(
                QFileInfo(FS::pathCombine(game_root, u"saves/LinkedWorld"_s))
                    .isSymLink());
            const auto ext_data =
                FS::read(FS::pathCombine(ext_world, u"level.dat"_s));
            QVERIFY(ext_data);
            QCOMPARE(ext_data.value(), QByteArray("ext-world-data"));
            QVERIFY(
                QFileInfo(FS::pathCombine(game_root, u"saves/DanglingWorld"_s))
                    .isSymLink());
            const auto fresh_data = FS::read(
                FS::pathCombine(game_root, u"saves/FreshWorld/level.dat"_s));
            QVERIFY(fresh_data);
            QCOMPARE(fresh_data.value(), QByteArray("fresh-world"));
        }

        // 5. Symlinked saves/ directory itself must remain intact and
        // un-clobbered
        {
            const QString sym_inst_id = u"SymSavesInst"_s;
            const QString sym_inst_root =
                FS::pathCombine(instances_dir, sym_inst_id);
            const QString sym_game_root =
                FS::pathCombine(sym_inst_root, u".minecraft"_s);
            QVERIFY(FS::ensureFolderPathExists(sym_game_root));
            {
                auto inst_settings = std::make_shared<SettingsObject>(
                    FS::pathCombine(sym_inst_root, u"instance.cfg"_s));
                MinecraftInstance inst(global_settings, inst_settings,
                                       sym_inst_root);
                inst.setName(u"Sym Saves Pack"_s);
                inst.saveNow();
            }

            const QString ext_saves =
                FS::pathCombine(temp.path(), u"external_saves"_s);
            QVERIFY(FS::write(
                FS::pathCombine(ext_saves, u"ExternalWorld/level.dat"_s),
                "ext-saves-data"));
            const QString saves_link =
                FS::pathCombine(sym_game_root, u"saves"_s);
            QVERIFY(QFile::link(ext_saves, saves_link));

            QCOMPARE(list.loadList(), InstanceList::NoError);

            const QString staging = list.getStagedInstancePath();
            QVERIFY(!staging.isEmpty());
            const QString staged_game =
                FS::pathCombine(staging, u".minecraft"_s);
            QVERIFY(
                FS::write(FS::pathCombine(staged_game,
                                          u"saves/ExternalWorld/level.dat"_s),
                          "clobber-ext-saves"));
            QVERIFY(FS::write(FS::pathCombine(staged_game, u"mods/new.jar"_s),
                              "new-mod"));

            QVERIFY(list.commitStagedInstance(
                staging, InstanceName(u"Sym Saves Pack"_s, u"2"_s), {}, true,
                sym_inst_id));

            QVERIFY(QFileInfo(saves_link).isSymLink());
            const auto ext_data = FS::read(
                FS::pathCombine(ext_saves, u"ExternalWorld/level.dat"_s));
            QVERIFY(ext_data);
            QCOMPARE(ext_data.value(), QByteArray("ext-saves-data"));
            QVERIFY(QFileInfo::exists(
                FS::pathCombine(sym_game_root, u"mods/new.jar"_s)));
        }

        // 6. Symlinked destination game folder (.minecraft / minecraft) must
        // stay intact and refuse overwrite commit
        for (const QString& game_dir : {u".minecraft"_s, u"minecraft"_s})
        {
            const QString sym_game_id =
                game_dir == u".minecraft"_s ? u"SymDotMcInst"_s : u"SymMcInst"_s;
            const QString sym_game_inst_root =
                FS::pathCombine(instances_dir, sym_game_id);
            QVERIFY(FS::ensureFolderPathExists(sym_game_inst_root));
            {
                auto inst_settings = std::make_shared<SettingsObject>(
                    FS::pathCombine(sym_game_inst_root, u"instance.cfg"_s));
                MinecraftInstance inst(global_settings, inst_settings,
                                       sym_game_inst_root);
                inst.setName(sym_game_id);
                inst.saveNow();
            }

            const QString ext_game =
                FS::pathCombine(temp.path(), u"external_"_s + sym_game_id);
            QVERIFY(FS::write(
                FS::pathCombine(ext_game, u"saves/UserWorld/level.dat"_s),
                "ext-game-world"));
            const QString game_link =
                FS::pathCombine(sym_game_inst_root, game_dir);
            QVERIFY(QFile::link(ext_game, game_link));

            QCOMPARE(list.loadList(), InstanceList::NoError);

            // Even a staged update with no saves/ must not unlink the symlink
            const QString staging = list.getStagedInstancePath();
            QVERIFY(!staging.isEmpty());
            const QString staged_game = FS::pathCombine(staging, game_dir);
            QVERIFY(FS::write(FS::pathCombine(staged_game, u"mods/new.jar"_s),
                              "new-mod"));

            QVERIFY(!list.commitStagedInstance(
                staging, InstanceName(sym_game_id, u"2"_s), {}, true,
                sym_game_id));
            QVERIFY(list.destroyStagingPath(staging));

            QVERIFY(QFileInfo(game_link).isSymLink());
            const auto ext_data = FS::read(
                FS::pathCombine(ext_game, u"saves/UserWorld/level.dat"_s));
            QVERIFY(ext_data);
            QCOMPARE(ext_data.value(), QByteArray("ext-game-world"));
            QVERIFY(!QFileInfo::exists(
                FS::pathCombine(ext_game, u"mods/new.jar"_s)));
        }

        // 7. Dangling symlinked destination game folder and symlinked staged
        // game folder must refuse overwrite commit
        {
            const QString dangling_id = u"DanglingGameInst"_s;
            const QString dangling_root =
                FS::pathCombine(instances_dir, dangling_id);
            QVERIFY(FS::ensureFolderPathExists(dangling_root));
            {
                auto inst_settings = std::make_shared<SettingsObject>(
                    FS::pathCombine(dangling_root, u"instance.cfg"_s));
                MinecraftInstance inst(global_settings, inst_settings,
                                       dangling_root);
                inst.setName(dangling_id);
                inst.saveNow();
            }
            const QString dangling_link =
                FS::pathCombine(dangling_root, u".minecraft"_s);
            QVERIFY(QFile::link(
                FS::pathCombine(temp.path(), u"missing_game_target"_s),
                dangling_link));

            QCOMPARE(list.loadList(), InstanceList::NoError);

            const QString staging = list.getStagedInstancePath();
            QVERIFY(!staging.isEmpty());
            QVERIFY(FS::write(
                FS::pathCombine(staging, u".minecraft/mods/new.jar"_s), "new"));

            QVERIFY(!list.commitStagedInstance(
                staging, InstanceName(dangling_id, u"2"_s), {}, true,
                dangling_id));
            QVERIFY(list.destroyStagingPath(staging));
            QVERIFY(QFileInfo(dangling_link).isSymLink());
        }

        {
            const QString staged_target =
                FS::pathCombine(temp.path(), u"staged_symlink_target"_s);
            QVERIFY(FS::write(FS::pathCombine(staged_target, u"mods/evil.jar"_s),
                              "evil"));

            const QString staging = list.getStagedInstancePath();
            QVERIFY(!staging.isEmpty());
            QVERIFY(QFile::link(
                staged_target, FS::pathCombine(staging, u".minecraft"_s)));

            QVERIFY(!list.commitStagedInstance(
                staging, InstanceName(u"Edge Pack"_s, u"6"_s), {}, true,
                inst_id));
            QVERIFY(list.destroyStagingPath(staging));

            QVERIFY(!QFileInfo(game_root).isSymLink());
            const auto data = FS::read(
                FS::pathCombine(game_root, u"saves/SharedWorld/level.dat"_s));
            QVERIFY(data);
            QCOMPARE(data.value(), QByteArray("user-data"));
        }
#endif
    }

    void testCommitStagedInstanceGameDirLayoutMismatch()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());

        auto global_settings = std::make_shared<SettingsObject>(
            FS::pathCombine(temp.path(), u"global.cfg"_s));
        const QString instances_dir =
            FS::pathCombine(temp.path(), u"instances"_s);

        const QString dot_inst_id = u"DotMcInst"_s;
        const QString dot_inst_root = FS::pathCombine(instances_dir, dot_inst_id);
        const QString dot_game_root =
            FS::pathCombine(dot_inst_root, u".minecraft"_s);
        QVERIFY(FS::ensureFolderPathExists(dot_game_root));
        {
            auto inst_settings = std::make_shared<SettingsObject>(
                FS::pathCombine(dot_inst_root, u"instance.cfg"_s));
            MinecraftInstance inst(global_settings, inst_settings,
                                   dot_inst_root);
            inst.setName(u"Dot Layout Pack"_s);
            inst.saveNow();
        }
        QVERIFY(FS::write(
            FS::pathCombine(dot_game_root, u"saves/SharedWorld/level.dat"_s),
            "user-dot-world"));

        const QString mc_inst_id = u"MinecraftLayoutInst"_s;
        const QString mc_inst_root = FS::pathCombine(instances_dir, mc_inst_id);
        const QString mc_game_root =
            FS::pathCombine(mc_inst_root, u"minecraft"_s);
        QVERIFY(FS::ensureFolderPathExists(mc_game_root));
        {
            auto inst_settings = std::make_shared<SettingsObject>(
                FS::pathCombine(mc_inst_root, u"instance.cfg"_s));
            MinecraftInstance inst(global_settings, inst_settings,
                                   mc_inst_root);
            inst.setName(u"Minecraft Layout Pack"_s);
            inst.saveNow();
        }
        QVERIFY(FS::write(
            FS::pathCombine(mc_game_root, u"saves/UserWorld/level.dat"_s),
            "user-mc-world"));

        InstanceList list(global_settings, instances_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        const auto mc_loaded = list.getInstanceById(mc_inst_id);
        QVERIFY(mc_loaded != nullptr);
        QCOMPARE(QFileInfo(mc_loaded->gameRoot()).fileName(), u"minecraft"_s);

        // 1. Staged .minecraft instead of minecraft must be refused
        {
            const QString staging = list.getStagedInstancePath();
            QVERIFY(!staging.isEmpty());
            QVERIFY(FS::write(
                FS::pathCombine(staging, u".minecraft/mods/hijack.jar"_s),
                "hijack"));
            QVERIFY(FS::write(
                FS::pathCombine(staging,
                                u".minecraft/saves/PackWorld/level.dat"_s),
                "pack-world"));

            QVERIFY(!list.commitStagedInstance(
                staging, InstanceName(u"Minecraft Layout Pack"_s, u"2"_s), {},
                true, mc_inst_id));
            QVERIFY(list.destroyStagingPath(staging));

            QVERIFY(!QFileInfo::exists(
                FS::pathCombine(mc_inst_root, u".minecraft"_s)));
            QCOMPARE(QFileInfo(mc_loaded->gameRoot()).fileName(),
                     u"minecraft"_s);
            const auto data = FS::read(
                FS::pathCombine(mc_game_root, u"saves/UserWorld/level.dat"_s));
            QVERIFY(data);
            QCOMPARE(data.value(), QByteArray("user-mc-world"));
        }

        // 2. Staged .minecraft alongside minecraft must be refused before merge
        {
            const QString staging = list.getStagedInstancePath();
            QVERIFY(!staging.isEmpty());
            QVERIFY(FS::write(
                FS::pathCombine(staging, u"minecraft/mods/ok.jar"_s), "ok"));
            QVERIFY(FS::write(
                FS::pathCombine(staging, u".minecraft/mods/hijack.jar"_s),
                "hijack"));

            QVERIFY(!list.commitStagedInstance(
                staging, InstanceName(u"Minecraft Layout Pack"_s, u"3"_s), {},
                true, mc_inst_id));
            QVERIFY(list.destroyStagingPath(staging));

            QVERIFY(!QFileInfo::exists(
                FS::pathCombine(mc_inst_root, u".minecraft"_s)));
            QVERIFY(!QFileInfo::exists(
                FS::pathCombine(mc_game_root, u"mods/ok.jar"_s)));
            QCOMPARE(QFileInfo(mc_loaded->gameRoot()).fileName(),
                     u"minecraft"_s);
        }

        // 3. Staged case-variant .Minecraft into minecraft/ instance must be
        // refused
        {
            const QString staging = list.getStagedInstancePath();
            QVERIFY(!staging.isEmpty());
            QVERIFY(FS::write(
                FS::pathCombine(staging, u".Minecraft/mods/hijack.jar"_s),
                "hijack"));

            QVERIFY(!list.commitStagedInstance(
                staging, InstanceName(u"Minecraft Layout Pack"_s, u"4"_s), {},
                true, mc_inst_id));
            QVERIFY(list.destroyStagingPath(staging));

            QVERIFY(!QFileInfo::exists(
                FS::pathCombine(mc_inst_root, u".Minecraft"_s)));
            QVERIFY(!QFileInfo::exists(
                FS::pathCombine(mc_inst_root, u".minecraft"_s)));
            QCOMPARE(QFileInfo(mc_loaded->gameRoot()).fileName(),
                     u"minecraft"_s);
        }

        // 4. Reverse: staged minecraft / Minecraft into .minecraft/ instance
        // (both alone and alongside .minecraft) must be refused
        for (const QString& staged_alt : {u"minecraft"_s, u"Minecraft"_s})
        {
            for (const bool with_dot : {false, true})
            {
                const QString staging = list.getStagedInstancePath();
                QVERIFY(!staging.isEmpty());
                QVERIFY(FS::write(
                    FS::pathCombine(staging, staged_alt + u"/mods/split.jar"_s),
                    "split"));
                if (with_dot)
                {
                    QVERIFY(FS::write(
                        FS::pathCombine(staging, u".minecraft/mods/side.jar"_s),
                        "side"));
                }

                QVERIFY(!list.commitStagedInstance(
                    staging, InstanceName(u"Dot Layout Pack"_s, u"2"_s), {},
                    true, dot_inst_id));
                QVERIFY(list.destroyStagingPath(staging));

                QVERIFY(!QFileInfo::exists(
                    FS::pathCombine(dot_inst_root, staged_alt)));
                QVERIFY(!QFileInfo::exists(
                    FS::pathCombine(dot_game_root, u"mods/side.jar"_s)));
            }
        }

        // 5. Same-layout case-variant (.Minecraft into .minecraft/ and
        // Minecraft into minecraft/) must not split directories on
        // case-sensitive filesystems or clobber worlds on case-insensitive
        // filesystems
        const bool case_sensitive_fs = !QFileInfo::exists(
            FS::pathCombine(dot_inst_root, u".Minecraft"_s));
        {
            const QString staging = list.getStagedInstancePath();
            QVERIFY(!staging.isEmpty());
            QVERIFY(FS::write(
                FS::pathCombine(staging,
                                u".Minecraft/saves/SharedWorld/level.dat"_s),
                "case-split-clobber"));
            QVERIFY(FS::write(
                FS::pathCombine(staging, u".Minecraft/mods/split.jar"_s),
                "split"));

            const bool committed = list.commitStagedInstance(
                staging, InstanceName(u"Dot Layout Pack"_s, u"3"_s), {}, true,
                dot_inst_id);
            if (case_sensitive_fs)
            {
                QVERIFY(!committed);
                QVERIFY(list.destroyStagingPath(staging));
                QVERIFY(!QFileInfo::exists(
                    FS::pathCombine(dot_inst_root, u".Minecraft"_s)));
            }
            else
            {
                QVERIFY(committed);
            }

            const auto data = FS::read(FS::pathCombine(
                dot_game_root, u"saves/SharedWorld/level.dat"_s));
            QVERIFY(data);
            QCOMPARE(data.value(), QByteArray("user-dot-world"));
        }

        {
            const QString staging = list.getStagedInstancePath();
            QVERIFY(!staging.isEmpty());
            QVERIFY(FS::write(
                FS::pathCombine(staging,
                                u"Minecraft/saves/UserWorld/level.dat"_s),
                "case-split-clobber"));
            QVERIFY(FS::write(
                FS::pathCombine(staging, u"Minecraft/mods/split.jar"_s),
                "split"));

            const bool committed = list.commitStagedInstance(
                staging, InstanceName(u"Minecraft Layout Pack"_s, u"5"_s), {},
                true, mc_inst_id);
            if (case_sensitive_fs)
            {
                QVERIFY(!committed);
                QVERIFY(list.destroyStagingPath(staging));
                QVERIFY(!QFileInfo::exists(
                    FS::pathCombine(mc_inst_root, u"Minecraft"_s)));
            }
            else
            {
                QVERIFY(committed);
            }

            const auto data = FS::read(
                FS::pathCombine(mc_game_root, u"saves/UserWorld/level.dat"_s));
            QVERIFY(data);
            QCOMPARE(data.value(), QByteArray("user-mc-world"));
        }
    }

    void testCommitRetryPreservesPartialNewBundledWorld()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());

        auto global_settings = std::make_shared<SettingsObject>(
            FS::pathCombine(temp.path(), u"global.cfg"_s));
        const QString instances_dir =
            FS::pathCombine(temp.path(), u"instances"_s);
        const QString inst_id = u"RetryPack"_s;
        const QString inst_root = FS::pathCombine(instances_dir, inst_id);
        const QString game_root = FS::pathCombine(inst_root, u".minecraft"_s);
        QVERIFY(FS::ensureFolderPathExists(game_root));

        {
            auto inst_settings = std::make_shared<SettingsObject>(
                FS::pathCombine(inst_root, u"instance.cfg"_s));
            MinecraftInstance inst(global_settings, inst_settings, inst_root);
            inst.setName(u"Retry Pack"_s);
            inst.saveNow();
        }

        // Seed an existing user world in destination.
        QVERIFY(FS::write(
            FS::pathCombine(game_root, u"saves/ExistingWorld/level.dat"_s),
            "user-existing"));

        InstanceList list(global_settings, instances_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);

        const QString staging = list.getStagedInstancePath();
        QVERIFY(!staging.isEmpty());
        // Staged update carries both colliding ExistingWorld and brand-new
        // NewBundledWorld.
        QVERIFY(FS::write(
            FS::pathCombine(staging,
                            u".minecraft/saves/ExistingWorld/level.dat"_s),
            "clobber-attempt"));
        QVERIFY(FS::write(
            FS::pathCombine(staging,
                            u".minecraft/saves/NewBundledWorld/level.dat"_s),
            "new-level"));
        QVERIFY(FS::write(
            FS::pathCombine(
                staging,
                u".minecraft/saves/NewBundledWorld/region/r.0.0.mca"_s),
            "new-region"));

        // Simulate Pass 1 succeeding at preserveExistingWorlds (dropping
        // ExistingWorld) and moving level.dat before failing on a transient
        // lock, leaving region/r.0.0.mca in staging for Pass 2.
        bool permanent = false;
        bool worlds_preserved = false;
        QVERIFY(list.commitStagedInstance(
            staging, InstanceName(u"Retry Pack"_s, u"2"_s), {}, true, inst_id,
            &permanent, &worlds_preserved));
        QVERIFY(!permanent);
        QVERIFY(worlds_preserved);

        // Now simulate a retry where NewBundledWorld already exists in dst
        // (partially moved) while remaining chunk is still in staging.
        const QString staging2 = list.getStagedInstancePath();
        QVERIFY(!staging2.isEmpty());
        QVERIFY(FS::write(
            FS::pathCombine(
                staging2,
                u".minecraft/saves/NewBundledWorld/region/r.1.0.mca"_s),
            "retry-region"));
        QVERIFY(list.commitStagedInstance(
            staging2, InstanceName(u"Retry Pack"_s, u"2"_s), {}, true, inst_id,
            &permanent, &worlds_preserved));

        const auto existing_data = FS::read(
            FS::pathCombine(game_root, u"saves/ExistingWorld/level.dat"_s));
        QVERIFY(existing_data);
        QCOMPARE(existing_data.value(), QByteArray("user-existing"));

        const auto retry_chunk = FS::read(FS::pathCombine(
            game_root, u"saves/NewBundledWorld/region/r.1.0.mca"_s));
        QVERIFY(retry_chunk);
        QCOMPARE(retry_chunk.value(), QByteArray("retry-region"));

        // Permanent refusal (mismatched game dir) must set permanent=true
        // immediately so InstanceStaging does not spin in backoff retries.
        const QString staging_bad = list.getStagedInstancePath();
        QVERIFY(!staging_bad.isEmpty());
        QVERIFY(FS::write(
            FS::pathCombine(staging_bad, u"minecraft/mods/wrong-layout.jar"_s),
            "bad"));
        bool bad_permanent = false;
        bool bad_preserved = false;
        QVERIFY(!list.commitStagedInstance(
            staging_bad, InstanceName(u"Retry Pack"_s, u"3"_s), {}, true,
            inst_id, &bad_permanent, &bad_preserved));
        QVERIFY(bad_permanent);
        QVERIFY(!bad_preserved);
        QVERIFY(list.destroyStagingPath(staging_bad));

        // InstanceStaging must fail immediately on permanent refusal rather
        // than spinning through exponential backoff retries (7.5s).
        auto* raw_task = new MismatchedLayoutStagingTask(inst_id);
        std::unique_ptr<Task> wrapped(list.wrapInstanceTask(raw_task));
        QSignalSpy finished(wrapped.get(), &Task::finished);
        QElapsedTimer timer;
        timer.start();
        wrapped->start();
        QVERIFY(!finished.isEmpty() || finished.wait(3000));
        QVERIFY(!wrapped->wasSuccessful());
        QVERIFY2(timer.elapsed() < 2000,
                 qPrintable(u"Permanent failure waited %1ms instead of failing "
                            "immediately"_s.arg(timer.elapsed())));
    }

    void testMergeFoldersSkipsWindowsJunction()
    {
#ifndef Q_OS_WIN
        QSKIP("NTFS junction test is Windows-only");
#else
        QTemporaryDir temp;
        QVERIFY(temp.isValid());

        const QString external_dir = FS::pathCombine(temp.path(), u"ext"_s);
        const QString external_file =
            FS::pathCombine(external_dir, u"keep.txt"_s);
        QVERIFY(FS::write(external_file, "EXTERNAL_DATA"));

        const QString src_dir = FS::pathCombine(temp.path(), u"src"_s);
        const QString dst_dir = FS::pathCombine(temp.path(), u"dst"_s);
        QVERIFY(FS::write(FS::pathCombine(src_dir, u"normal.txt"_s),
                          "NORMAL_DATA"));

        const QString junction_path = FS::pathCombine(src_dir, u"linked"_s);
        const int rc = QProcess::execute(
            u"cmd.exe"_s,
            {u"/c"_s, u"mklink"_s, u"/J"_s,
             QDir::toNativeSeparators(junction_path),
             QDir::toNativeSeparators(external_dir)});
        QCOMPARE(rc, 0);
        QVERIFY(QFileInfo(junction_path).isJunction());

        QVERIFY(FS::mergeFolders(dst_dir, src_dir));

        // Regular file moved, junction target files untouched and not copied.
        const auto normal_data =
            FS::read(FS::pathCombine(dst_dir, u"normal.txt"_s));
        QVERIFY(normal_data);
        QCOMPARE(normal_data.value(), QByteArray("NORMAL_DATA"));
        QVERIFY(!QFileInfo::exists(
            FS::pathCombine(dst_dir, u"linked/keep.txt"_s)));
        const auto ext_data = FS::read(external_file);
        QVERIFY(ext_data);
        QCOMPARE(ext_data.value(), QByteArray("EXTERNAL_DATA"));
#endif
    }

    void testCommitPreservesUnicodeNormalizedWorld()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());

        auto global_settings = std::make_shared<SettingsObject>(
            FS::pathCombine(temp.path(), u"global.cfg"_s));
        const QString instances_dir =
            FS::pathCombine(temp.path(), u"instances"_s);
        const QString inst_id = u"UniPack"_s;
        const QString inst_root = FS::pathCombine(instances_dir, inst_id);
        const QString game_root = FS::pathCombine(inst_root, u".minecraft"_s);
        QVERIFY(FS::ensureFolderPathExists(game_root));

        {
            auto inst_settings = std::make_shared<SettingsObject>(
                FS::pathCombine(inst_root, u"instance.cfg"_s));
            MinecraftInstance inst(global_settings, inst_settings, inst_root);
            inst.setName(u"Uni Pack"_s);
            inst.saveNow();
        }

        // NFC "Café" in destination vs NFD "Cafe\u0301" in staging
        const QString nfc_name = u"Caf\u00e9"_s;
        const QString nfd_name = u"Cafe\u0301"_s;
        const QString dst_nfc_level = FS::pathCombine(
            game_root, u"saves"_s, nfc_name, u"level.dat"_s);
        QVERIFY(FS::write(dst_nfc_level, "user-cafe"));

        InstanceList list(global_settings, instances_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);

        const QString staging = list.getStagedInstancePath();
        QVERIFY(!staging.isEmpty());
        QVERIFY(FS::write(FS::pathCombine(staging, u".minecraft/saves"_s,
                                          nfd_name, u"level.dat"_s),
                          "pack-cafe"));

        QVERIFY(list.commitStagedInstance(
            staging, InstanceName(u"Uni Pack"_s, u"2"_s), {}, true, inst_id));

        // On normalization-insensitive filesystems (APFS), the filesystem probe
        // drops the staged NFD copy; on normalization-sensitive filesystems,
        // both remain distinct without overwriting user-cafe.
        const auto data = FS::read(dst_nfc_level);
        QVERIFY(data);
        QCOMPARE(data.value(), QByteArray("user-cafe"));
    }
};

QTEST_GUILESS_MAIN(ModPlatformTest)

#include "ModPlatform_test.moc"
