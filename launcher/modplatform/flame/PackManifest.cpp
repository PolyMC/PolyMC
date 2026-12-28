#include "PackManifest.h"
#include "Json.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

using namespace Qt::StringLiterals;

namespace
{

Result<QJsonArray> extractFlameDataArray(const QByteArray& data)
{
    auto doc_res = Json::requireDocument(data);
    if (!doc_res)
    {
        return Unexpected(std::move(doc_res).error());
    }
    auto root_res = Json::requireObject(doc_res.value());
    if (!root_res)
    {
        return Unexpected(std::move(root_res).error());
    }

    const QJsonValue data_value = root_res.value().value("data"_L1);
    if (data_value.isArray())
    {
        return data_value.toArray();
    }
    if (data_value.isObject())
    {
        QJsonArray single;
        single.append(data_value.toObject());
        return single;
    }
    return Unexpected(u"Missing 'data' array in CurseForge API response"_s);
}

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

void Flame::applyClassId(Flame::File& file, int class_id) noexcept
{
    // https://api.curseforge.com/v1/categories?gameId=432&classesOnly=true
    switch (class_id)
    {
        case 6:  // Mods
            file.type = Flame::File::Type::Mod;
            file.targetFolder = u"mods"_s;
            file.classResolved = true;
            break;
        case 12:  // Resource Packs (and Texture Packs)
            file.type = Flame::File::Type::SingleFile;
            file.targetFolder = u"resourcepacks"_s;
            file.classResolved = true;
            break;
        case 17:  // Worlds
            file.type = Flame::File::Type::Folder;
            file.targetFolder = u"saves"_s;
            file.classResolved = true;
            break;
        case 4471:  // Modpacks
            file.type = Flame::File::Type::Modpack;
            file.classResolved = true;
            break;
        case 6552:  // Shaders
            file.type = Flame::File::Type::SingleFile;
            file.targetFolder = u"shaderpacks"_s;
            file.classResolved = true;
            break;
        case 6945:  // Data Packs
            file.type = Flame::File::Type::SingleFile;
            file.targetFolder = u"datapacks"_s;
            file.classResolved = true;
            break;
        default:
            break;
    }
}

Result<> Flame::applyFilesMetadata(Flame::Manifest& manifest,
                                   const QByteArray& data, bool strict,
                                   QStringList* blocked_hashes) noexcept
{
    auto entries_res = extractFlameDataArray(data);
    if (!entries_res)
    {
        return Unexpected(std::move(entries_res).error());
    }

    QSet<QString> seen_hashes;
    if (blocked_hashes)
    {
        for (const QString& hash : std::as_const(*blocked_hashes))
        {
            seen_hashes.insert(hash);
        }
    }

    const auto entries = std::move(entries_res).value();
    for (const auto& entry : entries)
    {
        auto obj_res = Json::requireObject(entry);
        if (!obj_res)
        {
            return Unexpected(std::move(obj_res).error());
        }
        auto id_res = Json::requireInteger(obj_res.value(), "id");
        if (!id_res)
        {
            return Unexpected(std::move(id_res).error());
        }
        auto it = manifest.files.find(id_res.value());
        if (it == manifest.files.end())
        {
            continue;
        }
        Flame::File& out = it.value();
        if (const auto parse_res = out.parseFromObject(obj_res.value(), strict);
            !parse_res && blocked_hashes)
        {
            const QString normalized_hash = out.hash.toLower();
            if (!normalized_hash.isEmpty() &&
                !seen_hashes.contains(normalized_hash))
            {
                seen_hashes.insert(normalized_hash);
                blocked_hashes->append(normalized_hash);
            }
        }
    }
    return {};
}

Result<> Flame::applyProjectsMetadata(Flame::Manifest& manifest,
                                      const QByteArray& data) noexcept
{
    auto projects_res = extractFlameDataArray(data);
    if (!projects_res)
    {
        return Unexpected(std::move(projects_res).error());
    }

    const auto projects = std::move(projects_res).value();
    for (const auto& entry : projects)
    {
        auto obj_res = Json::requireObject(entry);
        if (!obj_res)
        {
            return Unexpected(std::move(obj_res).error());
        }
        const auto& project_obj = obj_res.value();
        auto id_res = Json::requireInteger(project_obj, "id");
        if (!id_res)
        {
            return Unexpected(std::move(id_res).error());
        }
        const int project_id = id_res.value();
        const int class_id = Json::ensureInteger(project_obj, "classId", 0);
        QString website_url = Json::ensureString(
            Json::ensureObject(project_obj, "links"), "websiteUrl");
        while (website_url.endsWith(u'/'))
        {
            website_url.chop(1);
        }

        for (auto& file : manifest.files)
        {
            if (file.projectId != project_id)
            {
                continue;
            }
            if (class_id != 0)
            {
                Flame::applyClassId(file, class_id);
            }
            if ((!file.resolved || file.url.isEmpty()) &&
                !website_url.isEmpty())
            {
                file.websiteUrl = u"%1/download/%2"_s.arg(
                    website_url, QString::number(file.fileId));
            }
        }
    }

    return {};
}

Result<> Flame::File::parseFromObject(const QJsonObject& object,
                                      bool strict) noexcept
{
    auto file_name_res = Json::requireString(object, "fileName");
    if (!file_name_res)
    {
        return Unexpected(std::move(file_name_res).error());
    }
    if (projectId == 0)
    {
        projectId = Json::ensureInteger(object, "modId", 0);
    }
    fileName = std::move(file_name_res).value();
    fileLength = Json::ensureInteger64(object, "fileLength", 0);
    if (!classResolved)
    {
        if (fileName.endsWith(".zip"_L1, Qt::CaseInsensitive))
        {
            // Fallback until project classId is resolved from /v1/mods
            type = File::Type::SingleFile;
            targetFolder = u"resourcepacks"_s;
        }
        else
        {
            type = File::Type::Mod;
            targetFolder = u"mods"_s;
        }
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
    const bool valid_url = !raw_url.isEmpty() && url.isValid();
    if (!valid_url && strict)
    {
        resolved = false;
        return Unexpected(u"Invalid URL: %1"_s.arg(raw_url));
    }

    resolved = valid_url;
    return {};
}
