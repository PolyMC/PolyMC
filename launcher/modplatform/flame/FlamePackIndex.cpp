#include "FlamePackIndex.h"

#include "Json.h"

#include <QFileInfo>
#include <QUrl>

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
    PTRY_ASSIGN(pack.addonId, Json::requireInteger(object, "id"));
    PTRY_ASSIGN(pack.name, Json::requireString(object, "name"));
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

    PTRY_VAR(const auto authors, Json::requireArray(object, "authors"));
    for (const auto& author_entry : authors)
    {
        PTRY_VAR(const auto author, Json::requireObject(author_entry));
        Flame::ModpackAuthor pack_author;
        PTRY_ASSIGN(pack_author.name, Json::requireString(author, "name"));
        PTRY_ASSIGN(pack_author.url, Json::requireString(author, "url"));
        pack.authors.append(pack_author);
    }

    PTRY_VAR(const int default_file_id,
             Json::requireInteger(object, "mainFileId"));

    bool found = false;
    // check if there are some files before adding the pack
    PTRY_VAR(const auto files, Json::requireArray(object, "latestFiles"));
    for (const auto& file_entry : files)
    {
        PTRY_VAR(const auto file, Json::requireObject(file_entry));
        PTRY_VAR(const auto id, Json::requireInteger(file, "id"));

        // NOTE: for now, ignore everything that's not the default...
        if (id != default_file_id)
        {
            continue;
        }

        PTRY_VAR(const auto version_array,
                 Json::requireArray(file, "gameVersions"));
        if (version_array.isEmpty())
        {
            continue;
        }

        found = true;
        break;
    }
    if (!found)
    {
        return Unexpected(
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
    int total_entries = 0;
    for (const auto& version_entry : std::as_const(array))
    {
        PTRY_VAR(const auto version, Json::requireObject(version_entry));
        Flame::IndexedVersion file;

        file.addonId = pack.addonId;
        PTRY_ASSIGN(file.fileId, Json::requireInteger(version, "id"));

        PTRY_VAR(const auto version_array,
                 Json::requireArray(version, "gameVersions"));
        if (version_array.isEmpty())
        {
            continue;
        }
        ++total_entries;

        // pick the latest version supported
        file.mcVersion = version_array.at(0).toString();
        PTRY_ASSIGN(file.version, Json::requireString(version, "displayName"));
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
    pack.thirdPartyDisabled = (total_entries > 0 && unsorted_versions.isEmpty());
    pack.versionsLoaded = true;
    return {};
}
