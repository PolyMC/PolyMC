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
    auto addon_id_res = Json::requireInteger(object, "id");
    if (!addon_id_res)
    {
        return Unexpected(std::move(addon_id_res).error());
    }
    pack.addonId = addon_id_res.value();
    pack.provider = ModPlatform::Provider::FLAME;

    auto name_res = Json::requireString(object, "name");
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }
    pack.name = std::move(name_res).value();

    auto slug_res = Json::requireString(object, "slug");
    if (!slug_res)
    {
        return Unexpected(std::move(slug_res).error());
    }
    pack.slug = std::move(slug_res).value();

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
        auto author_res = Json::requireObject(author_entry);
        if (!author_res)
        {
            return Unexpected(std::move(author_res).error());
        }
        ModPlatform::ModpackAuthor pack_author;
        auto author_name_res = Json::requireString(author_res.value(), "name");
        if (!author_name_res)
        {
            return Unexpected(std::move(author_name_res).error());
        }
        pack_author.name = std::move(author_name_res).value();

        auto author_url_res = Json::requireString(author_res.value(), "url");
        if (!author_url_res)
        {
            return Unexpected(std::move(author_url_res).error());
        }
        pack_author.url = std::move(author_url_res).value();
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

        auto file_res = loadIndexedPackVersion(version_object);
        if (!file_res)
        {
            return Unexpected(std::move(file_res).error());
        }
        auto file = std::move(file_res).value();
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
    auto version_array_res = Json::requireArray(object, "gameVersions");
    if (!version_array_res)
    {
        return Unexpected(std::move(version_array_res).error());
    }
    const auto version_array = std::move(version_array_res).value();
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

    auto addon_id_res = Json::requireInteger(object, "modId");
    if (!addon_id_res)
    {
        return Unexpected(std::move(addon_id_res).error());
    }
    file.addonId = addon_id_res.value();

    auto file_id_res = Json::requireInteger(object, "id");
    if (!file_id_res)
    {
        return Unexpected(std::move(file_id_res).error());
    }
    file.fileId = file_id_res.value();

    auto date_res = Json::requireString(object, "fileDate");
    if (!date_res)
    {
        return Unexpected(std::move(date_res).error());
    }
    file.date = std::move(date_res).value();

    auto version_res = Json::requireString(object, "displayName");
    if (!version_res)
    {
        return Unexpected(std::move(version_res).error());
    }
    file.version = std::move(version_res).value();

    file.downloadUrl = Json::ensureString(object, "downloadUrl");

    auto file_name_res = Json::requireString(object, "fileName");
    if (!file_name_res)
    {
        return Unexpected(std::move(file_name_res).error());
    }
    file.fileName = std::move(file_name_res).value();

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
            auto hash_res = Json::requireString(hash_entry, "value");
            if (!hash_res)
            {
                return Unexpected(std::move(hash_res).error());
            }
            file.hash = std::move(hash_res).value();
            file.hash_type = hash_algorithm;
            break;
        }
    }

    return file;
}
