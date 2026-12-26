#pragma once

#include "modplatform/ModIndex.h"
#include "modplatform/helpers/NetworkModAPI.h"
#include "net/NetJob.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <list>
#include <memory>

class FlameAPI : public NetworkModAPI
{
public:
    NetJob::Ptr matchFingerprints(const QList<uint>& fingerprints,
                                  QByteArray* response) const;
    NetJob::Ptr getModDescription(const QString& addon,
                                  QByteArray* response) const;

    QString getLatestVersionURL(VersionSearchArgs& args) const
    {
        return getVersionsURL(args);
    }
    QString getModFileChangelogURL(int mod, int file) const;
    static ModPlatform::IndexedVersion parseLatestVersion(
        const QByteArray& response,
        const std::list<Version>& versions = {});
    static QString parseModFileChangelog(const QByteArray& response);

    NetJob::Ptr getProjects(QStringList addons,
                            QByteArray* response) const override;
    NetJob::Ptr getFiles(const QStringList& files,
                         std::shared_ptr<QByteArray> response) const;

private:
    inline int getSortFieldInt(const QString& sorting) const
    {
        return sorting == QLatin1StringView("Featured")         ? 1
               : sorting == QLatin1StringView("Popularity")     ? 2
               : sorting == QLatin1StringView("LastUpdated")    ? 3
               : sorting == QLatin1StringView("Name")           ? 4
               : sorting == QLatin1StringView("Author")         ? 5
               : sorting == QLatin1StringView("TotalDownloads") ? 6
               : sorting == QLatin1StringView("Category")       ? 7
               : sorting == QLatin1StringView("GameVersion")    ? 8
                                                                : 1;
    }

private:
    static inline auto getClassId(ResourceType type)
    {
        // https://api.curseforge.com/v1/categories?gameId=432&classesOnly=true
        switch (type)
        {
            case ResourcePack:
                return 12;
            case ShaderPack:
                return 6552;
            case DataPack:
                return 6945;
            default:
                return 6;
        }
    }

    inline QString getModSearchURL(SearchArgs& args) const override
    {
        const QString game_version_query =
            args.versions.size() != 0
                ? QStringLiteral("gameVersion=%1")
                      .arg(args.versions.front().toString())
                : QString();
        const auto loader = args.type == Mod
                                ? QStringLiteral("modLoaderType=%1&")
                                      .arg(getMappedModLoader(args.loaders))
                                : QString();

        const auto offset = QString::number(args.offset);
        const auto sort = QString::number(getSortFieldInt(args.sorting));
        const auto class_id = QString::number(getClassId(args.type));
        // Characters like & or # in the search would otherwise end the
        // parameter early
        const auto search =
            QString::fromUtf8(QUrl::toPercentEncoding(args.search));

        return QStringLiteral("https://api.curseforge.com/v1/mods/search?"
                   "gameId=432&"
                   "classId=%6&"
                   "index=%1&"
                   "pageSize=25&"
                   "searchFilter=%2&"
                   "sortField=%3&"
                   "sortOrder=desc&"
                   "%4"
                   "%5")
            .arg(offset, search, sort, loader, game_version_query, class_id);
    }

    inline QString getModInfoURL(QString& id) const override
    {
        return QStringLiteral("https://api.curseforge.com/v1/mods/%1").arg(id);
    }

    inline QString getVersionsURL(VersionSearchArgs& args) const override
    {
        const QString game_version_query =
            args.mcVersions.size() == 1
                ? QStringLiteral("gameVersion=%1&")
                      .arg(args.mcVersions.front().toString())
                : QString();
        const QString mod_loader_query =
            args.type == Mod ? QStringLiteral("modLoaderType=%1&")
                                   .arg(getMappedModLoader(args.loaders))
                             : QString();

        return QStringLiteral("https://api.curseforge.com/v1/mods/%1/"
                   "files?pageSize=10000&%2%3")
            .arg(args.addonId, game_version_query, mod_loader_query);
    }

public:
    static int getMappedModLoader(const ModLoaderTypes loaders)
    {
        // https://docs.curseforge.com/?http#tocS_ModLoaderType
        if (loaders & Forge)
        {
            return 1;
        }
        if (loaders & Fabric)
        {
            return 4;
        }
        // TODO: remove this once Quilt drops official Fabric support
        if (loaders & Quilt)
        {
            // NOTE: Most if not all Fabric mods should work *currently*
            return 4;  // Quilt would probably be 5
        }
        if (loaders & NeoForge)
        {
            return 6;
        }
        return 0;
    }
};
