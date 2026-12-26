#include "PackManifest.h"
#include "Json.h"

#include <QJsonArray>

using namespace Qt::StringLiterals;

namespace
{

Result<> loadFileV1(Flame::File& file, const QJsonObject& object)
{
    auto project_id_res = Json::requireInteger(object, "projectID");
    if (!project_id_res)
    {
        return Unexpected(std::move(project_id_res).error());
    }
    auto file_id_res = Json::requireInteger(object, "fileID");
    if (!file_id_res)
    {
        return Unexpected(std::move(file_id_res).error());
    }
    file.projectId = project_id_res.value();
    file.fileId = file_id_res.value();
    file.required = Json::ensureBoolean(object, "required", true);
    return {};
}

Result<> loadModloaderV1(Flame::Modloader& loader, const QJsonObject& object)
{
    auto id_res = Json::requireString(object, "id");
    if (!id_res)
    {
        return Unexpected(std::move(id_res).error());
    }
    loader.id = std::move(id_res).value();
    loader.primary = Json::ensureBoolean(object, "primary", false);
    return {};
}

Result<> loadMinecraftV1(Flame::Minecraft& minecraft, const QJsonObject& object)
{
    auto version_res = Json::requireString(object, "version");
    if (!version_res)
    {
        return Unexpected(std::move(version_res).error());
    }
    minecraft.version = std::move(version_res).value();
    // extra libraries... apparently only used for a custom Minecraft launcher
    // in the 1.2.5 FTB retro pack intended use is likely hardcoded in the
    // 'Flame' client, the manifest says nothing
    minecraft.libraries = Json::ensureString(object, "libraries", QString());
    const auto loaders = Json::ensureArray(object, "modLoaders", QJsonArray());
    for (const auto& item : loaders)
    {
        auto loader_object_res = Json::requireObject(item);
        if (!loader_object_res)
        {
            return Unexpected(std::move(loader_object_res).error());
        }
        Flame::Modloader loader;
        if (auto res = loadModloaderV1(loader, loader_object_res.value()); !res)
        {
            return Unexpected(std::move(res).error());
        }
        minecraft.modLoaders.append(loader);
    }
    return {};
}

Result<> loadManifestV1(Flame::Manifest& pack, const QJsonObject& object)
{
    auto minecraft_object_res = Json::requireObject(object, "minecraft");
    if (!minecraft_object_res)
    {
        return Unexpected(std::move(minecraft_object_res).error());
    }

    if (auto res =
            loadMinecraftV1(pack.minecraft, minecraft_object_res.value());
        !res)
    {
        return Unexpected(std::move(res).error());
    }

    pack.name = Json::ensureString(object, "name", u"Unnamed"_s);
    pack.version = Json::ensureString(object, "version", QString());
    pack.author = Json::ensureString(object, "author", u"Anonymous"_s);

    const auto files = Json::ensureArray(object, "files", QJsonArray());
    for (const auto& item : files)
    {
        auto file_object_res = Json::requireObject(item);
        if (!file_object_res)
        {
            return Unexpected(std::move(file_object_res).error());
        }

        Flame::File file;
        if (auto res = loadFileV1(file, file_object_res.value()); !res)
        {
            return Unexpected(std::move(res).error());
        }

        pack.files.insert(file.fileId, file);
    }

    pack.overrides = Json::ensureString(object, "overrides", u"overrides"_s);

    pack.is_loaded = true;
    return {};
}

}  // namespace

Result<> Flame::loadManifest(Flame::Manifest& manifest,
                             const QString& path) noexcept
{
    auto document_res = Json::requireDocument(path);
    if (!document_res)
    {
        return Unexpected(std::move(document_res).error());
    }
    auto object_res = Json::requireObject(document_res.value());
    if (!object_res)
    {
        return Unexpected(std::move(object_res).error());
    }
    auto manifest_type_res =
        Json::requireString(object_res.value(), "manifestType");
    if (!manifest_type_res)
    {
        return Unexpected(std::move(manifest_type_res).error());
    }
    manifest.manifestType = std::move(manifest_type_res).value();
    if (manifest.manifestType != "minecraftModpack"_L1)
    {
        return Unexpected(u"Not a modpack manifest!"_s);
    }
    auto manifest_version_res =
        Json::requireInteger(object_res.value(), "manifestVersion");
    if (!manifest_version_res)
    {
        return Unexpected(std::move(manifest_version_res).error());
    }
    manifest.manifestVersion = manifest_version_res.value();
    if (manifest.manifestVersion != 1)
    {
        return Unexpected(
            u"Unknown manifest version (%1)"_s.arg(manifest.manifestVersion));
    }
    return loadManifestV1(manifest, object_res.value());
}

Result<> Flame::File::parseFromObject(const QJsonObject& object,
                                      bool strict) noexcept
{
    auto file_name_res = Json::requireString(object, "fileName");
    if (!file_name_res)
    {
        return Unexpected(std::move(file_name_res).error());
    }
    fileName = std::move(file_name_res).value();
    fileLength = Json::ensureInteger64(object, "fileLength", 0);
    if (fileName.endsWith(u".zip"_s))
    {
        // this is probably a resource pack
        type = File::Type::SingleFile;
        targetFolder = u"resourcepacks"_s;
    }
    else
    {
        // this is probably a mod, dunno what else could modpacks download
        type = File::Type::Mod;
        targetFolder = u"mods"_s;
    }
    // get the hash
    hash = QString();
    const auto hashes = Json::ensureArray(object, "hashes");
    for (const auto& item : hashes)
    {
        auto hash_object_res = Json::requireObject(item);
        if (!hash_object_res)
        {
            return Unexpected(std::move(hash_object_res).error());
        }
        auto algorithm_res =
            Json::requireInteger(hash_object_res.value(), "algo");
        if (!algorithm_res)
        {
            return Unexpected(std::move(algorithm_res).error());
        }
        auto value_res = Json::requireString(hash_object_res.value(), "value");
        if (!value_res)
        {
            return Unexpected(std::move(value_res).error());
        }
        if (algorithm_res.value() == 1)
        {
            hash = std::move(value_res).value();
        }
    }

    // may fail, if the project is blocked
    const QString raw_url = Json::ensureString(object, "downloadUrl");
    url = QUrl(raw_url, QUrl::TolerantMode);
    if (!url.isValid() && strict)
    {
        return Unexpected(u"Invalid URL: %1"_s.arg(raw_url));
    }

    resolved = true;
    return {};
}
