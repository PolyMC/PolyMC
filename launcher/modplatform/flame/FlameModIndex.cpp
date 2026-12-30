#include "FlameModIndex.h"

#include "Json.h"

#include <QFileInfo>
#include <QString>
#include <QUrl>
#include <QVector>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{

bool isNewerFlameVersion(const ModPlatform::IndexedVersion& a,
                         const ModPlatform::IndexedVersion& b)
{
    // dates are in RFC 3339 format
    return a.date > b.date;
}

QString enumToString(int algorithm)
{
    switch (algorithm)
    {
        case 1:
            return u"sha1"_s;
        case 2:
            return u"md5"_s;
        default:
            return {};
    }
}

}  // namespace

Result<> FlameMod::loadIndexedPack(ModPlatform::IndexedPack& pack,
                                   QJsonObject& object) noexcept
{
    PTRY_ASSIGN(pack.addonId, Json::requireInteger(object, "id"));
    pack.provider = ModPlatform::Provider::FLAME;
    PTRY_ASSIGN(pack.name, Json::requireString(object, "name"));
    PTRY_ASSIGN(pack.slug, Json::requireString(object, "slug"));

    pack.websiteUrl = Json::ensureString(Json::ensureObject(object, "links"),
                                         "websiteUrl", u""_s);
    pack.description = Json::ensureString(object, "summary", u""_s);

    const QJsonObject logo = Json::ensureObject(object, "logo");
    pack.logoName = Json::ensureString(logo, "title");
    pack.logoUrl = Json::ensureString(logo, "thumbnailUrl");
    if (pack.logoUrl.isEmpty())
    {
        pack.logoUrl = Json::ensureString(logo, "url");
    }
    if (pack.logoName.isEmpty() && !pack.logoUrl.isEmpty())
    {
        pack.logoName = QFileInfo(QUrl(pack.logoUrl).path()).fileName();
    }

    const auto authors = Json::ensureArray(object, "authors");
    for (const auto& author_entry : authors)
    {
        PTRY_VAR(const auto author, Json::requireObject(author_entry));
        ModPlatform::ModpackAuthor pack_author;
        PTRY_ASSIGN(pack_author.name, Json::requireString(author, "name"));
        PTRY_ASSIGN(pack_author.url, Json::requireString(author, "url"));
        pack.authors.append(pack_author);
    }

    pack.extraDataLoaded = false;
    loadURLs(pack, object);
    return {};
}

void FlameMod::loadURLs(ModPlatform::IndexedPack& pack,
                        QJsonObject& object) noexcept
{
    const auto links = Json::ensureObject(object, "links");

    pack.extraData.issuesUrl = Json::ensureString(links, "issuesUrl");
    if (pack.extraData.issuesUrl.endsWith(u'/'))
    {
        pack.extraData.issuesUrl.chop(1);
    }

    pack.extraData.sourceUrl = Json::ensureString(links, "sourceUrl");
    if (pack.extraData.sourceUrl.endsWith(u'/'))
    {
        pack.extraData.sourceUrl.chop(1);
    }

    pack.extraData.wikiUrl = Json::ensureString(links, "wikiUrl");
    if (pack.extraData.wikiUrl.endsWith(u'/'))
    {
        pack.extraData.wikiUrl.chop(1);
    }

    if (!pack.extraData.body.isEmpty())
    {
        pack.extraDataLoaded = true;
    }
}

void FlameMod::loadBody(ModPlatform::IndexedPack& pack,
                        QJsonObject& object) noexcept
{
    pack.extraData.body = Json::ensureString(object, "data");
    pack.extraDataLoaded = true;
}

Result<> FlameMod::loadIndexedPackVersions(
    ModPlatform::IndexedPack& pack, QJsonArray& array,
    MinecraftInstance* /*instance*/) noexcept
{
    QVector<ModPlatform::IndexedVersion> unsorted_versions;

    for (const auto& version_entry : std::as_const(array))
    {
        auto version_object = version_entry.toObject();
        PTRY_VAR(auto file, loadIndexedPackVersion(version_object));
        if (!file.addonId.isValid())
        {
            file.addonId = pack.addonId;
        }

        if (file.fileId.isValid())
        {  // Heuristic to check if the returned value
           // is valid
            unsorted_versions.append(file);
        }
    }

    std::sort(unsorted_versions.begin(), unsorted_versions.end(),
              isNewerFlameVersion);
    pack.versions = unsorted_versions;
    pack.versionsLoaded = true;
    return {};
}

Result<ModPlatform::IndexedVersion> FlameMod::loadIndexedPackVersion(
    QJsonObject& object) noexcept
{
    PTRY_VAR(const auto version_array,
             Json::requireArray(object, "gameVersions"));
    if (version_array.isEmpty())
    {
        return ModPlatform::IndexedVersion{};
    }

    ModPlatform::IndexedVersion file;
    for (const auto& version_value : version_array)
    {
        const auto version_text = version_value.toString();

        if (version_text.contains(u'.'))
        {
            file.mcVersion.append(version_text);
        }
        else if (version_text == "Forge"_L1)
        {
            file.loaders.append(u"forge"_s);
        }
        else if (version_text == "NeoForge"_L1)
        {
            file.loaders.append(u"neoforge"_s);
        }
        else if (version_text == "Fabric"_L1)
        {
            file.loaders.append(u"fabric"_s);
        }
        else if (version_text == "Quilt"_L1)
        {
            file.loaders.append(u"quilt"_s);
        }
        else if (version_text == "LiteLoader"_L1)
        {
            file.loaders.append(u"liteloader"_s);
        }
        else if (version_text == "Cauldron"_L1)
        {
            file.loaders.append(u"cauldron"_s);
        }
    }

    file.version_type = ModPlatform::releaseTypeFromFlame(
        Json::ensureInteger(object, "releaseType", 0));

    PTRY_ASSIGN(file.addonId, Json::requireInteger(object, "modId"));
    PTRY_ASSIGN(file.fileId, Json::requireInteger(object, "id"));
    PTRY_ASSIGN(file.date, Json::requireString(object, "fileDate"));
    PTRY_ASSIGN(file.version, Json::requireString(object, "displayName"));
    file.downloadUrl = Json::ensureString(object, "downloadUrl");
    PTRY_ASSIGN(file.fileName, Json::requireString(object, "fileName"));
    file.fileSize = Json::ensureInteger64(object, "fileLength", 0);

    const auto dependencies = Json::ensureArray(object, "dependencies");
    for (const auto& value : dependencies)
    {
        const auto dependency_object = value.toObject();

        ModPlatform::Dependency dependency;
        dependency.addonId = Json::ensureInteger(dependency_object, "modId");
        // https://docs.curseforge.com/rest-api/#tocS_FileRelationType
        switch (Json::ensureInteger(dependency_object, "relationType"))
        {
            case 1:
                dependency.type = ModPlatform::DependencyType::Embedded;
                break;
            case 2:
                dependency.type = ModPlatform::DependencyType::Optional;
                break;
            case 3:
                dependency.type = ModPlatform::DependencyType::Required;
                break;
            case 5:
                dependency.type = ModPlatform::DependencyType::Incompatible;
                break;
            default:
                break;
        }

        file.dependencies.append(dependency);
    }

    const auto hash_list = Json::ensureArray(object, "hashes");
    for (const auto& hash_value : hash_list)
    {
        const auto hash_entry = Json::ensureObject(hash_value);
        const auto hash_types = ModPlatform::ProviderCapabilities::hashType(
            ModPlatform::Provider::FLAME);
        const auto hash_algorithm =
            enumToString(Json::ensureInteger(hash_entry, "algo", 1));
        if (hash_types.contains(hash_algorithm))
        {
            PTRY_ASSIGN(file.hash, Json::requireString(hash_entry, "value"));
            file.hash_type = hash_algorithm;
            break;
        }
    }

    return file;
}
