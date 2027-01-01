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

#include <QDir>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "FileSystem.h"
#include "GZip.h"
#include "NBT.h"
#include "minecraft/WorldList.h"
#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "modplatform/ContentUtils.h"
#include "modplatform/flame/FlameAPI.h"
#include "modplatform/modrinth/ModrinthAPI.h"

using namespace Qt::StringLiterals;

namespace
{

bool waitModelUpdate(QSignalSpy& spy)
{
    return !spy.isEmpty() || spy.wait(4000);
}

bool createTestWorld(const QString& saves_dir, const QString& folder_name,
                     const QString& level_name)
{
    const QString world_dir = FS::pathCombine(saves_dir, folder_name);
    if (!QDir().mkpath(world_dir))
    {
        return false;
    }

    NBT::Compound data;
    data.set("LevelName", NBT::Tag::makeString(level_name));
    data.set("GameType", NBT::Tag::makeInt(0));
    data.set("LastPlayed", NBT::Tag::makeLong(1700000000000));

    NBT::Compound root;
    root.set("Data", NBT::Tag::makeCompound(std::move(data)));

    const auto nbt_bytes = NBT::serialize(root);
    if (!nbt_bytes)
    {
        return false;
    }
    const auto gz_bytes = GZip::zip(nbt_bytes.value());
    if (!gz_bytes)
    {
        return false;
    }
    return bool(FS::write(FS::pathCombine(world_dir, u"level.dat"_s),
                          gz_bytes.value()));
}

}  // namespace

class ContentUtilsTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void parseProvidersAndLoaders()
    {
        QCOMPARE(ModPlatform::parseProvider(u"modrinth"_s),
                 ModPlatform::Provider::MODRINTH);
        QCOMPARE(ModPlatform::parseProvider(u"Modrinth"_s),
                 ModPlatform::Provider::MODRINTH);
        QCOMPARE(ModPlatform::parseProvider(u"curseforge"_s),
                 ModPlatform::Provider::FLAME);
        QCOMPARE(ModPlatform::parseProvider(u"flame"_s),
                 ModPlatform::Provider::FLAME);
        QCOMPARE(ModPlatform::parseProvider(u"cf"_s),
                 ModPlatform::Provider::FLAME);
        QVERIFY(!ModPlatform::parseProvider(u"unknown"_s).has_value());

        QCOMPARE(ModPlatform::parseModLoader(u"fabric"_s), ModPlatform::Fabric);
        QCOMPARE(ModPlatform::parseModLoader(u"NeoForge"_s),
                 ModPlatform::NeoForge);
        QCOMPARE(ModPlatform::parseModLoader(u"legacy-fabric"_s),
                 ModPlatform::LegacyFabric);
        QCOMPARE(ModPlatform::parseModLoader(u"bta-babric"_s),
                 ModPlatform::BTABabric);
        QVERIFY(!ModPlatform::parseModLoader(u"nope"_s).has_value());

        QVERIFY(ModPlatform::isNumericId(u"238222"_s));
        QVERIFY(!ModPlatform::isNumericId(u"jei"_s));
        QVERIFY(!ModPlatform::isNumericId(u""_s));
        QVERIFY(!ModPlatform::isNumericId(u"12a"_s));
    }

    void flameSlugUrlAndParsing()
    {
        const FlameAPI flame;
        const QString url = flame.getProjectBySlugURL(u"jei"_s, ModAPI::Mod);
        QCOMPARE(url,
                 u"https://api.curseforge.com/v1/mods/search?"
                 "gameId=432&classId=6&slug=jei"_s);

        const QString rp_url =
            flame.getProjectBySlugURL(u"faithful 32x"_s, ModAPI::ResourcePack);
        QVERIFY(rp_url.contains(u"classId=12"_s));
        QVERIFY(rp_url.contains(u"slug=faithful%2032x"_s));

        const QByteArray slug_json =
            "{\"data\":["
            "{\"id\":238222,\"classId\":6,\"name\":\"Just Enough Items\","
            "\"slug\":\"jei\",\"summary\":\"Item viewer\","
            "\"links\":{\"websiteUrl\":\"https://www.curseforge.com/minecraft/mc-mods/jei\"},"
            "\"authors\":[{\"name\":\"mezz\",\"url\":\"https://example.com\"}]},"
            "{\"id\":999999,\"classId\":6,\"name\":\"Other\","
            "\"slug\":\"jei-extra\",\"summary\":\"Extra\","
            "\"links\":{\"websiteUrl\":\"https://example.com\"},"
            "\"authors\":[{\"name\":\"other\",\"url\":\"https://example.com\"}]}"
            "]}";

        bool not_found = false;
        const auto found = ModPlatform::parseFlameSlugResponse(
            slug_json, u"JEI"_s, ModAPI::Mod, &not_found);
        QVERIFY(bool(found));
        QVERIFY(!not_found);
        QCOMPARE(found.value().addonId.toInt(), 238222);
        QCOMPARE(found.value().slug, u"jei"_s);

        const auto missing = ModPlatform::parseFlameSlugResponse(
            slug_json, u"does-not-exist"_s, ModAPI::Mod, &not_found);
        QVERIFY(!bool(missing));
        QVERIFY(not_found);
    }

    void projectResponseTypeValidation()
    {
        const ModrinthAPI mr_api;

        const QByteArray mod_json =
            "{\"id\":\"AANobbMI\",\"slug\":\"sodium\",\"title\":\"Sodium\","
            "\"project_type\":\"mod\",\"description\":\"Fast renderer\"}";
        QVERIFY(bool(ModPlatform::parseProjectResponse(
            ModPlatform::Provider::MODRINTH, mod_json, ModAPI::Mod, &mr_api)));
        // Dual mod/datapack project is allowed when requesting DataPack
        QVERIFY(bool(ModPlatform::parseProjectResponse(
            ModPlatform::Provider::MODRINTH, mod_json, ModAPI::DataPack,
            &mr_api)));
        // A mod project must be rejected when requesting ShaderPack
        QVERIFY(!bool(ModPlatform::parseProjectResponse(
            ModPlatform::Provider::MODRINTH, mod_json, ModAPI::ShaderPack,
            &mr_api)));

        const QByteArray cf_rp_json =
            "{\"data\":{\"id\":123,\"classId\":12,\"name\":\"Pack\","
            "\"slug\":\"pack\",\"summary\":\"RP\",\"links\":{},\"authors\":[]}}";
        QVERIFY(bool(ModPlatform::parseProjectResponse(
            ModPlatform::Provider::FLAME, cf_rp_json, ModAPI::ResourcePack)));
        QVERIFY(!bool(ModPlatform::parseProjectResponse(
            ModPlatform::Provider::FLAME, cf_rp_json, ModAPI::Mod)));
    }

    void versionMatchingAndSelection()
    {
        // Modrinth dual mod + datapack project
        ModPlatform::IndexedPack dual;
        dual.provider = ModPlatform::Provider::MODRINTH;
        dual.addonId = u"terralith"_s;
        dual.name = u"Terralith"_s;

        ModPlatform::IndexedVersion mod_jar;
        mod_jar.fileId = u"v-mod"_s;
        mod_jar.version = u"2.5.0 Mod"_s;
        mod_jar.version_number = u"2.5.0"_s;
        mod_jar.version_type = ModPlatform::ReleaseType::Release;
        mod_jar.mcVersion = {u"1.21-pre2"_s, u"1.21.1"_s};
        mod_jar.loaders = {u"fabric"_s, u"forge"_s};
        mod_jar.fileName = u"terralith-2.5.0.jar"_s;
        mod_jar.downloadUrl = u"https://cdn.modrinth.com/mod.jar"_s;

        ModPlatform::IndexedVersion dp_zip;
        dp_zip.fileId = u"v-dp"_s;
        dp_zip.version = u"2.5.0 Datapack"_s;
        dp_zip.version_number = u"2.5.0"_s;
        dp_zip.version_type = ModPlatform::ReleaseType::Release;
        dp_zip.mcVersion = {u"1.21.1"_s};
        dp_zip.loaders = {u"datapack"_s};
        dp_zip.fileName = u"terralith-2.5.0.zip"_s;
        dp_zip.downloadUrl = u"https://cdn.modrinth.com/dp.zip"_s;

        dual.versions = {mod_jar, dp_zip};

        // Mod selection with Quilt should match Fabric via Quilt->Fabric fallback
        const auto mod_pick = ModPlatform::selectBestVersion(
            dual, ModPlatform::Mod, u"1.21 Pre-Release 2"_s,
            ModPlatform::Quilt);
        QVERIFY(mod_pick.version.has_value());
        QCOMPARE(mod_pick.version->fileId.toString(), u"v-mod"_s);

        // DataPack selection must pick the datapack ZIP, not the Fabric JAR
        const auto dp_pick = ModPlatform::selectBestVersion(
            dual, ModPlatform::DataPack, u"1.21.1"_s, ModPlatform::Unspecified);
        QVERIFY(dp_pick.version.has_value());
        QCOMPARE(dp_pick.version->fileId.toString(), u"v-dp"_s);

        // Ambiguous version number resolved by compatibility when possible
        const auto explicit_dp = ModPlatform::selectBestVersion(
            dual, ModPlatform::DataPack, u"1.21.1"_s, ModPlatform::Unspecified,
            u"2.5.0"_s);
        QVERIFY(explicit_dp.version.has_value());
        QCOMPARE(explicit_dp.version->fileId.toString(), u"v-dp"_s);

        // CurseForge author opt-out detection
        ModPlatform::IndexedPack cf_pack;
        cf_pack.provider = ModPlatform::Provider::FLAME;
        cf_pack.addonId = 555;
        cf_pack.name = u"Blocked Mod"_s;
        cf_pack.websiteUrl = u"https://www.curseforge.com/minecraft/mc-mods/blocked"_s;

        ModPlatform::IndexedVersion blocked_ver;
        blocked_ver.fileId = 777;
        blocked_ver.version = u"1.0.0"_s;
        blocked_ver.mcVersion = {u"1.21.1"_s};
        blocked_ver.loaders = {u"neoforge"_s};
        blocked_ver.fileName = u"blocked-1.0.jar"_s;
        blocked_ver.downloadUrl = QString();
        cf_pack.versions = {blocked_ver};

        const auto blocked_pick = ModPlatform::selectBestVersion(
            cf_pack, ModPlatform::Mod, u"1.21.1"_s, ModPlatform::NeoForge);
        QVERIFY(!blocked_pick.version.has_value());
        QVERIFY(blocked_pick.blocked_by_author);
        QCOMPARE(blocked_pick.blocked_file_id, u"777"_s);
    }

    void findResourceUnambiguousAndAmbiguous()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QString mods_dir = FS::pathCombine(dir.path(), u"mods"_s);
        QVERIFY(QDir().mkpath(mods_dir));
        QVERIFY(bool(FS::write(FS::pathCombine(mods_dir, u"sodium-1.0.jar"_s),
                               QByteArray("a"))));
        QVERIFY(bool(FS::write(
            FS::pathCombine(mods_dir, u"lithium-1.0.jar.disabled"_s),
            QByteArray("b"))));

        const QString index_dir_path = FS::pathCombine(mods_dir, u".index"_s);
        QVERIFY(QDir().mkpath(index_dir_path));
        QDir index_dir(index_dir_path);

        ModPlatform::IndexedPack pack;
        pack.addonId = u"AANobbMI"_s;
        pack.slug = u"sodium"_s;
        pack.name = u"Sodium"_s;
        pack.provider = ModPlatform::Provider::MODRINTH;

        ModPlatform::IndexedVersion ver;
        ver.addonId = pack.addonId;
        ver.fileId = u"v1"_s;
        ver.fileName = u"sodium-1.0.jar"_s;
        ver.downloadUrl = u"https://example.invalid/sodium.jar"_s;

        auto meta = Metadata::create(index_dir, pack, ver);
        QVERIFY(bool(meta));
        QVERIFY(bool(Metadata::update(index_dir, meta.value())));

        ResourceFolderModel model(QDir(mods_dir),
                                  ResourceFolderModel::Kind::Mod, true);
        QSignalSpy spy(&model, &ResourceFolderModel::updateFinished);
        model.update();
        QVERIFY(waitModelUpdate(spy));

        // By exact filename
        const auto by_file =
            ModPlatform::findResource(model, u"sodium-1.0.jar"_s);
        QVERIFY(by_file.resource != nullptr);
        QCOMPARE(by_file.resource->fileinfo().fileName(), u"sodium-1.0.jar"_s);

        // By base filename without .disabled suffix
        const auto by_disabled_base =
            ModPlatform::findResource(model, u"lithium-1.0.jar"_s);
        QVERIFY(by_disabled_base.resource != nullptr);
        QCOMPARE(by_disabled_base.resource->fileinfo().fileName(),
                 u"lithium-1.0.jar.disabled"_s);

        // By slug and project ID
        const auto by_slug = ModPlatform::findResource(model, u"sodium"_s);
        QVERIFY(by_slug.resource != nullptr);
        QCOMPARE(by_slug.resource->fileinfo().fileName(), u"sodium-1.0.jar"_s);

        const auto by_id = ModPlatform::findResource(model, u"AANobbMI"_s);
        QVERIFY(by_id.resource != nullptr);
        QCOMPARE(by_id.resource->fileinfo().fileName(), u"sodium-1.0.jar"_s);

        // By local parsed Mod::details().mod_id (case-insensitive)
        auto* lithium_mod = qobject_cast<Mod*>(by_disabled_base.resource);
        QVERIFY(lithium_mod != nullptr);
        ModDetails details;
        details.mod_id = u"custom_lithium_id"_s;
        details.name = u"Lithium Mod"_s;
        lithium_mod->finishResolvingWithDetails(std::move(details));

        const auto by_mod_id =
            ModPlatform::findResource(model, u"CUSTOM_LITHIUM_ID"_s);
        QVERIFY(by_mod_id.resource != nullptr);
        QCOMPARE(by_mod_id.resource->fileinfo().fileName(),
                 u"lithium-1.0.jar.disabled"_s);

        // Missing
        const auto missing = ModPlatform::findResource(model, u"missing"_s);
        QVERIFY(missing.resource == nullptr);
        QCOMPARE(missing.error_kind, ModPlatform::LookupError::NotFound);
    }

    void findWorldExactAndAmbiguous()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString saves = FS::pathCombine(dir.path(), u"saves"_s);
        QVERIFY(createTestWorld(saves, u"world-a"_s, u"My Survival"_s));
        QVERIFY(createTestWorld(saves, u"world-b"_s, u"My Survival"_s));
        QVERIFY(createTestWorld(saves, u"creative-1"_s, u"Build World"_s));

        const auto worlds_res = WorldList::scanDirectory(saves);
        QVERIFY(bool(worlds_res));
        const auto& worlds = worlds_res.value();
        QCOMPARE(worlds.size(), 3);

        // Exact folder name resolves even when display name is duplicated
        const auto by_folder = ModPlatform::findWorld(worlds, u"world-a"_s);
        QVERIFY(by_folder.world.has_value());
        QCOMPARE(by_folder.world->folderName(), u"world-a"_s);

        // Unique display name resolves
        const auto by_unique_name =
            ModPlatform::findWorld(worlds, u"build world"_s);
        QVERIFY(by_unique_name.world.has_value());
        QCOMPARE(by_unique_name.world->folderName(), u"creative-1"_s);

        // Duplicate display name is an explicit ambiguous error
        const auto ambiguous = ModPlatform::findWorld(worlds, u"My Survival"_s);
        QVERIFY(!ambiguous.world.has_value());
        QCOMPARE(ambiguous.error_kind, ModPlatform::LookupError::Ambiguous);
        QCOMPARE(ambiguous.matches.size(), 2);

        // Missing
        const auto missing = ModPlatform::findWorld(worlds, u"nope"_s);
        QVERIFY(!missing.world.has_value());
        QCOMPARE(missing.error_kind, ModPlatform::LookupError::NotFound);
    }
};

QTEST_GUILESS_MAIN(ContentUtilsTest)

#include "ContentUtils_test.moc"
