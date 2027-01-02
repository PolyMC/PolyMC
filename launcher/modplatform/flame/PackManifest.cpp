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
    PTRY_VAR(const auto doc, Json::requireDocument(data));
    PTRY_VAR(const auto root, Json::requireObject(doc));

    const QJsonValue data_value = root.value("data"_L1);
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
    PTRY_ASSIGN(file.projectId, Json::requireInteger(object, "projectID"));
    PTRY_ASSIGN(file.fileId, Json::requireInteger(object, "fileID"));
    file.required = Json::ensureBoolean(object, "required", true);
    return {};
}

Result<> loadModloaderV1(Flame::Modloader& loader, const QJsonObject& object)
{
    PTRY_ASSIGN(loader.id, Json::requireString(object, "id"));
    loader.primary = Json::ensureBoolean(object, "primary", false);
    return {};
}

Result<> loadMinecraftV1(Flame::Minecraft& minecraft, const QJsonObject& object)
{
    PTRY_ASSIGN(minecraft.version, Json::requireString(object, "version"));
    // extra libraries... apparently only used for a custom Minecraft launcher
    // in the 1.2.5 FTB retro pack intended use is likely hardcoded in the
    // 'Flame' client, the manifest says nothing
    minecraft.libraries = Json::ensureString(object, "libraries", QString());
    const auto loaders = Json::ensureArray(object, "modLoaders", QJsonArray());
    for (const auto& item : loaders)
    {
        PTRY_VAR(const auto loader_object, Json::requireObject(item));
        Flame::Modloader loader;
        PTRY(loadModloaderV1(loader, loader_object));
        minecraft.modLoaders.append(loader);
    }
    return {};
}

Result<> loadManifestV1(Flame::Manifest& pack, const QJsonObject& object)
{
    PTRY_VAR(const auto minecraft_object,
             Json::requireObject(object, "minecraft"));
    PTRY(loadMinecraftV1(pack.minecraft, minecraft_object));

    pack.name = Json::ensureString(object, "name", u"Unnamed"_s);
    pack.version = Json::ensureString(object, "version", QString());
    pack.author = Json::ensureString(object, "author", u"Anonymous"_s);

    const auto files = Json::ensureArray(object, "files", QJsonArray());
    for (const auto& item : files)
    {
        PTRY_VAR(const auto file_object, Json::requireObject(item));
        Flame::File file;
        PTRY(loadFileV1(file, file_object));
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
    PTRY_VAR(const auto document, Json::requireDocument(path));
    PTRY_VAR(const auto object, Json::requireObject(document));
    PTRY_ASSIGN(manifest.manifestType,
                Json::requireString(object, "manifestType"));
    if (manifest.manifestType != "minecraftModpack"_L1)
    {
        return Unexpected(u"Not a modpack manifest!"_s);
    }
    PTRY_ASSIGN(manifest.manifestVersion,
                Json::requireInteger(object, "manifestVersion"));
    if (manifest.manifestVersion != 1)
    {
        return Unexpected(
            u"Unknown manifest version (%1)"_s.arg(manifest.manifestVersion));
    }
    return loadManifestV1(manifest, object);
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
    PTRY_VAR(const auto entries, extractFlameDataArray(data));

    QSet<QString> seen_hashes;
    if (blocked_hashes)
    {
        for (const QString& hash : std::as_const(*blocked_hashes))
        {
            seen_hashes.insert(hash);
        }
    }

    for (const auto& entry : entries)
    {
        PTRY_VAR(const auto obj, Json::requireObject(entry));
        PTRY_VAR(const auto id, Json::requireInteger(obj, "id"));
        auto it = manifest.files.find(id);
        if (it == manifest.files.end())
        {
            continue;
        }
        Flame::File& out = it.value();
        if (const auto parse_res = out.parseFromObject(obj, strict);
            !parse_res && blocked_hashes &&
            out.hashAlgorithm == QCryptographicHash::Sha1)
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
    PTRY_VAR(const auto projects, extractFlameDataArray(data));
    for (const auto& entry : projects)
    {
        PTRY_VAR(const auto project_obj, Json::requireObject(entry));
        PTRY_VAR(const int project_id, Json::requireInteger(project_obj, "id"));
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
    PTRY_VAR(auto parsed_file_name, Json::requireString(object, "fileName"));
    if (projectId == 0)
    {
        projectId = Json::ensureInteger(object, "modId", 0);
    }
    fileName = std::move(parsed_file_name);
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
    // Prefer SHA-1 (algo 1) over MD5 (algo 2)
    hash = QString();
    hashAlgorithm = QCryptographicHash::Sha1;
    bool has_sha1 = false;
    const auto hashes = Json::ensureArray(object, "hashes");
    for (const auto& item : hashes)
    {
        PTRY_VAR(const auto hash_object, Json::requireObject(item));
        PTRY_VAR(const auto algorithm,
                 Json::requireInteger(hash_object, "algo"));
        PTRY_VAR(auto value, Json::requireString(hash_object, "value"));
        if (value.isEmpty())
        {
            continue;
        }
        if (algorithm == 1)
        {
            hash = std::move(value);
            hashAlgorithm = QCryptographicHash::Sha1;
            has_sha1 = true;
        }
        else if (algorithm == 2 && !has_sha1)
        {
            hash = std::move(value);
            hashAlgorithm = QCryptographicHash::Md5;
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
