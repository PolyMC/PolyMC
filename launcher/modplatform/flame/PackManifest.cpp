#include "PackManifest.h"
#include "Json.h"

#include <QJsonArray>

using namespace Qt::StringLiterals;

namespace
{

void loadFileV1(Flame::File& file, const QJsonObject& object)
{
    file.projectId = Json::requireInteger(object, "projectID");
    file.fileId = Json::requireInteger(object, "fileID");
    file.required = Json::ensureBoolean(object, "required", true);
}

void loadModloaderV1(Flame::Modloader& loader, const QJsonObject& object)
{
    loader.id = Json::requireString(object, "id");
    loader.primary = Json::ensureBoolean(object, "primary", false);
}

void loadMinecraftV1(Flame::Minecraft& minecraft, const QJsonObject& object)
{
    minecraft.version = Json::requireString(object, "version");
    // extra libraries... apparently only used for a custom Minecraft launcher
    // in the 1.2.5 FTB retro pack intended use is likely hardcoded in the
    // 'Flame' client, the manifest says nothing
    minecraft.libraries = Json::ensureString(object, "libraries", QString());
    const auto loaders = Json::ensureArray(object, "modLoaders", QJsonArray());
    for (const auto& item : loaders)
    {
        const auto loader_object = Json::requireObject(item);
        Flame::Modloader loader;
        loadModloaderV1(loader, loader_object);
        minecraft.modLoaders.append(loader);
    }
}

void loadManifestV1(Flame::Manifest& pack, const QJsonObject& object)
{
    const auto minecraft_object = Json::requireObject(object, "minecraft");

    loadMinecraftV1(pack.minecraft, minecraft_object);

    pack.name = Json::ensureString(object, "name", u"Unnamed"_s);
    pack.version = Json::ensureString(object, "version", QString());
    pack.author = Json::ensureString(object, "author", u"Anonymous"_s);

    const auto files = Json::ensureArray(object, "files", QJsonArray());
    for (const auto& item : files)
    {
        const auto file_object = Json::requireObject(item);

        Flame::File file;
        loadFileV1(file, file_object);

        pack.files.insert(file.fileId, file);
    }

    pack.overrides = Json::ensureString(object, "overrides", u"overrides"_s);

    pack.is_loaded = true;
}

}  // namespace

void Flame::loadManifest(Flame::Manifest& manifest, const QString& path)
{
    const auto document = Json::requireDocument(path);
    const auto object = Json::requireObject(document);
    manifest.manifestType = Json::requireString(object, "manifestType");
    if (manifest.manifestType != "minecraftModpack"_L1)
    {
        throw JSONValidationError(u"Not a modpack manifest!"_s);
    }
    manifest.manifestVersion = Json::requireInteger(object, "manifestVersion");
    if (manifest.manifestVersion != 1)
    {
        throw JSONValidationError(
            u"Unknown manifest version (%1)"_s.arg(manifest.manifestVersion));
    }
    loadManifestV1(manifest, object);
}

bool Flame::File::parseFromObject(const QJsonObject& object, bool strict)
{
    fileName = Json::requireString(object, "fileName");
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
        const auto hash_object = Json::requireObject(item);
        const auto algorithm = Json::requireInteger(hash_object, "algo");
        const auto value = Json::requireString(hash_object, "value");
        if (algorithm == 1)
        {
            hash = value;
        }
    }

    // may throw, if the project is blocked
    const QString raw_url = Json::ensureString(object, "downloadUrl");
    url = QUrl(raw_url, QUrl::TolerantMode);
    if (!url.isValid() && strict)
    {
        throw JSONValidationError(u"Invalid URL: %1"_s.arg(raw_url));
    }

    resolved = true;
    return true;
}
