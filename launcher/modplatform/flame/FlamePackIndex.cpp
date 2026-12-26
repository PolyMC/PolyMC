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

void Flame::loadIndexedPack(Flame::IndexedPack& pack, QJsonObject& object)
{
    pack.addonId = Json::requireInteger(object, "id");
    pack.name = Json::requireString(object, "name");
    pack.description = Json::ensureString(object, "summary", u""_s);

    const auto logo = Json::requireObject(object, "logo");
    pack.logoName = Json::requireString(logo, "title");
    pack.logoUrl = Json::requireString(logo, "thumbnailUrl");

    const auto authors = Json::requireArray(object, "authors");
    for (const auto& author_entry : authors)
    {
        const auto author = Json::requireObject(author_entry);
        Flame::ModpackAuthor pack_author;
        pack_author.name = Json::requireString(author, "name");
        pack_author.url = Json::requireString(author, "url");
        pack.authors.append(pack_author);
    }
    const int default_file_id = Json::requireInteger(object, "mainFileId");

    bool found = false;
    // check if there are some files before adding the pack
    const auto files = Json::requireArray(object, "latestFiles");
    for (const auto& file_entry : files)
    {
        const auto file = Json::requireObject(file_entry);
        const int id = Json::requireInteger(file, "id");

        // NOTE: for now, ignore everything that's not the default...
        if (id != default_file_id)
        {
            continue;
        }

        const auto version_array = Json::requireArray(file, "gameVersions");
        if (version_array.isEmpty())
        {
            continue;
        }

        found = true;
        break;
    }
    if (!found)
    {
        throw JSONValidationError(
            u"Pack with no good file, skipping: %1"_s.arg(pack.name));
    }

    loadIndexedInfo(pack, object);
}

void Flame::loadIndexedInfo(IndexedPack& pack, QJsonObject& object)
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

void Flame::loadIndexedPackVersions(Flame::IndexedPack& pack, QJsonArray& array)
{
    QVector<Flame::IndexedVersion> unsorted_versions;
    for (const auto& version_entry : std::as_const(array))
    {
        const auto version = Json::requireObject(version_entry);
        Flame::IndexedVersion file;

        file.addonId = pack.addonId;
        file.fileId = Json::requireInteger(version, "id");
        const auto version_array = Json::requireArray(version, "gameVersions");
        if (version_array.isEmpty())
        {
            continue;
        }

        // pick the latest version supported
        file.mcVersion = version_array[0].toString();
        file.version = Json::requireString(version, "displayName");
        file.downloadUrl = Json::ensureString(version, "downloadUrl");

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
}
