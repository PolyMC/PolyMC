#include "FlamePackIndex.h"

#include "Json.h"

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{

bool isNewerFile(const Flame::IndexedVersion& a, const Flame::IndexedVersion& b)
{
    return a.fileId > b.fileId;
}

}  // namespace

Result<> Flame::loadIndexedPack(Flame::IndexedPack& pack,
                                QJsonObject& object) noexcept
{
    auto addon_id_res = Json::requireInteger(object, "id");
    if (!addon_id_res)
    {
        return std::unexpected(std::move(addon_id_res).error());
    }
    pack.addonId = *addon_id_res;

    auto name_res = Json::requireString(object, "name");
    if (!name_res)
    {
        return std::unexpected(std::move(name_res).error());
    }
    pack.name = *std::move(name_res);

    pack.description = Json::ensureString(object, "summary", u""_s);

    auto logo_res = Json::requireObject(object, "logo");
    if (!logo_res)
    {
        return std::unexpected(std::move(logo_res).error());
    }
    auto logo_name_res = Json::requireString(*logo_res, "title");
    if (!logo_name_res)
    {
        return std::unexpected(std::move(logo_name_res).error());
    }
    pack.logoName = *std::move(logo_name_res);

    auto logo_url_res = Json::requireString(*logo_res, "thumbnailUrl");
    if (!logo_url_res)
    {
        return std::unexpected(std::move(logo_url_res).error());
    }
    pack.logoUrl = *std::move(logo_url_res);

    auto authors_res = Json::requireArray(object, "authors");
    if (!authors_res)
    {
        return std::unexpected(std::move(authors_res).error());
    }
    const auto authors = *std::move(authors_res);
    for (const auto& author_entry : authors)
    {
        auto author_res = Json::requireObject(author_entry);
        if (!author_res)
        {
            return std::unexpected(std::move(author_res).error());
        }
        Flame::ModpackAuthor pack_author;
        auto author_name_res = Json::requireString(*author_res, "name");
        if (!author_name_res)
        {
            return std::unexpected(std::move(author_name_res).error());
        }
        pack_author.name = *std::move(author_name_res);

        auto author_url_res = Json::requireString(*author_res, "url");
        if (!author_url_res)
        {
            return std::unexpected(std::move(author_url_res).error());
        }
        pack_author.url = *std::move(author_url_res);
        pack.authors.append(pack_author);
    }

    auto default_file_id_res = Json::requireInteger(object, "mainFileId");
    if (!default_file_id_res)
    {
        return std::unexpected(std::move(default_file_id_res).error());
    }
    const int default_file_id = *default_file_id_res;

    bool found = false;
    // check if there are some files before adding the pack
    auto files_res = Json::requireArray(object, "latestFiles");
    if (!files_res)
    {
        return std::unexpected(std::move(files_res).error());
    }
    const auto files = *std::move(files_res);
    for (const auto& file_entry : files)
    {
        auto file_res = Json::requireObject(file_entry);
        if (!file_res)
        {
            return std::unexpected(std::move(file_res).error());
        }
        auto id_res = Json::requireInteger(*file_res, "id");
        if (!id_res)
        {
            return std::unexpected(std::move(id_res).error());
        }

        // NOTE: for now, ignore everything that's not the default...
        if (*id_res != default_file_id)
        {
            continue;
        }

        auto version_array_res = Json::requireArray(*file_res, "gameVersions");
        if (!version_array_res)
        {
            return std::unexpected(std::move(version_array_res).error());
        }
        if (version_array_res->isEmpty())
        {
            continue;
        }

        found = true;
        break;
    }
    if (!found)
    {
        return std::unexpected(
            u"Pack with no good file, skipping: %1"_s.arg(pack.name));
    }

    loadIndexedInfo(pack, object);
    return {};
}

void Flame::loadIndexedInfo(IndexedPack& pack, QJsonObject& object) noexcept
{
    const auto links = Json::ensureObject(object, "links");

    pack.extra.websiteUrl = Json::ensureString(links, "websiteUrl");
    if (pack.extra.websiteUrl.endsWith(u'/'))
    {
        pack.extra.websiteUrl.chop(1);
    }

    pack.extra.issuesUrl = Json::ensureString(links, "issuesUrl");
    if (pack.extra.issuesUrl.endsWith(u'/'))
    {
        pack.extra.issuesUrl.chop(1);
    }

    pack.extra.sourceUrl = Json::ensureString(links, "sourceUrl");
    if (pack.extra.sourceUrl.endsWith(u'/'))
    {
        pack.extra.sourceUrl.chop(1);
    }

    pack.extra.wikiUrl = Json::ensureString(links, "wikiUrl");
    if (pack.extra.wikiUrl.endsWith(u'/'))
    {
        pack.extra.wikiUrl.chop(1);
    }

    pack.extraInfoLoaded = true;
}

Result<> Flame::loadIndexedPackVersions(Flame::IndexedPack& pack,
                                        QJsonArray& array) noexcept
{
    QVector<Flame::IndexedVersion> unsorted_versions;
    for (const auto& version_entry : std::as_const(array))
    {
        auto version_res = Json::requireObject(version_entry);
        if (!version_res)
        {
            return std::unexpected(std::move(version_res).error());
        }
        Flame::IndexedVersion file;

        file.addonId = pack.addonId;
        auto file_id_res = Json::requireInteger(*version_res, "id");
        if (!file_id_res)
        {
            return std::unexpected(std::move(file_id_res).error());
        }
        file.fileId = *file_id_res;

        auto version_array_res =
            Json::requireArray(*version_res, "gameVersions");
        if (!version_array_res)
        {
            return std::unexpected(std::move(version_array_res).error());
        }
        if (version_array_res->isEmpty())
        {
            continue;
        }

        // pick the latest version supported
        file.mcVersion = version_array_res->at(0).toString();

        auto display_name_res = Json::requireString(*version_res, "displayName");
        if (!display_name_res)
        {
            return std::unexpected(std::move(display_name_res).error());
        }
        file.version = *std::move(display_name_res);

        file.downloadUrl = Json::ensureString(*version_res, "downloadUrl");

        // only add if we have a download URL (third party distribution is
        // enabled)
        if (!file.downloadUrl.isEmpty())
        {
            unsorted_versions.append(file);
        }
    }

    std::sort(unsorted_versions.begin(), unsorted_versions.end(), isNewerFile);
    pack.versions = unsorted_versions;
    pack.versionsLoaded = true;
    return {};
}
