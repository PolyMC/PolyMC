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
    NetJob::Ptr searchModpacks(const QString& query,
                               QByteArray* response) const;

    bool supportsModLoader(ModLoaderType type) const noexcept override;
    NetJob::Ptr getCategories(ResourceType type,
                              QByteArray* response) const override;
    QList<ModPlatform::Category> parseCategories(
        const QByteArray& response, ResourceType type) const override;

    static int getMappedModLoader(ModLoaderType loader) noexcept;
    static int getMappedModLoader(ModLoaderTypes loaders) noexcept;
    static QStringList getModLoaderIds(ModLoaderTypes loaders);
    static QStringList getModLoaderStrings(ModLoaderTypes loaders);
    // Files without any loader tag, which are mostly old ones, are accepted
    static bool supportsLoaders(const ModPlatform::IndexedVersion& version,
                                ModLoaderTypes loaders);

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

    static inline int getClassId(ResourceType type) noexcept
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

    QString getModSearchURL(SearchArgs& args) const override;

    inline QString getModInfoURL(QString& id) const override
    {
        return QStringLiteral("https://api.curseforge.com/v1/mods/%1").arg(id);
    }

    QString getVersionsURL(VersionSearchArgs& args) const override;
};
