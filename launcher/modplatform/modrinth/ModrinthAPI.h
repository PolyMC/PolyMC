// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include "BuildConfig.h"
#include "Logging.h"
#include "Version.h"
#include "modplatform/ModAPI.h"
#include "modplatform/helpers/NetworkModAPI.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "net/NetJob.h"

#include <QDebug>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <list>
#include <memory>
#include <utility>

class ModrinthAPI : public NetworkModAPI
{
public:
    // Official Modrinth
    ModrinthAPI() = default;
    explicit ModrinthAPI(Modrinth::Source source) : m_source(std::move(source))
    {
    }

    NetJob::Ptr currentVersions(const QStringList& hashes,
                                const QString& format,
                                QByteArray* response) const;

    NetJob::Ptr latestVersions(const QStringList& hashes, const QString& format,
                               const std::list<Version>& versions,
                               ModLoaderTypes loaders,
                               std::shared_ptr<QByteArray> response) const;

    NetJob::Ptr getProjects(QStringList ids,
                            QByteArray* response) const override;

    NetJob::Ptr getVersion(const QString& id, QByteArray* response) const;

    // The user the token is for, needs one
    NetJob::Ptr getCurrentUser(QByteArray* response) const;
    // With the private ones when it's the user the token is for
    NetJob::Ptr getUserProjects(const QString& user,
                                QByteArray* response) const;

    // The project a link to this source, or an ID or slug, names. Empty
    // if the text isn't one.
    QString projectReference(const QString& text) const;

public:
    const Modrinth::Source& source() const
    {
        return m_source;
    }

    // Modrinth API and website URLs are built from these
    inline QString apiRoot() const
    {
        // Read here instead of stored, static ModrinthAPI objects can be
        // created before BuildConfig
        if (m_source.isOfficial())
        {
            return BuildConfig.MODRINTH_PROD_URL;
        }
        return m_source.api_url;
    }

    inline QString websiteRoot() const
    {
        return m_source.websiteRoot();
    }

    inline QString getAuthorURL(const QString& name) const
    {
        return websiteRoot() + QStringLiteral("/user/") + name;
    }

    static inline QString getProjectType(ResourceType type)
    {
        switch (type)
        {
            case ResourcePack:
                return QStringLiteral("resourcepack");
            case ShaderPack:
                return QStringLiteral("shader");
            case DataPack:
                return QStringLiteral("datapack");
            default:
                return QStringLiteral("mod");
        }
    }

    static const QStringList getModLoaderStrings(const ModLoaderTypes types)
    {
        QStringList loaders;
        for (auto loader : {Forge, NeoForge, Fabric, Quilt})
        {
            if ((types & loader) || types == Unspecified)
            {
                loaders << ModAPI::getModLoaderString(loader);
            }
        }
        if ((types & Quilt) && (~types & Fabric))
        {
            // Add Fabric if Quilt is in use, if Fabric isn't already there
            loaders << ModAPI::getModLoaderString(Fabric);
        }
        return loaders;
    }

    static const QString getModLoaderFilters(ModLoaderTypes types)
    {
        QStringList filters;
        for (const auto& loader : getModLoaderStrings(types))
        {
            filters << QStringLiteral("\"categories:%1\"").arg(loader);
        }
        return filters.join(u',');
    }

    static QString getProjectTypeFacets(ResourceType type)
    {
        const auto project_type = getProjectType(type);
        if (type == DataPack)
        {
            return QStringLiteral("[\"all_project_types:%1\"]")
                .arg(project_type);
        }
        return QStringLiteral("[\"project_type:%1\"]").arg(project_type);
    }

private:
    inline QString getModSearchURL(SearchArgs& args) const override
    {
        if (args.type == Mod && !validateModLoaders(args.loaders))
        {
            qCWarning(lcModPlatform) << "Modrinth only have Forge, NeoForge and "
                          "Fabric-compatible mods!";
            return QStringLiteral("");
        }

        const auto offset = QString::number(args.offset);
        const auto filter =
            args.type == Mod
                ? QStringLiteral("[%1],").arg(getModLoaderFilters(args.loaders))
                : QString();
        const auto type_facets = getProjectTypeFacets(args.type);
        // Characters like & or # in the search would otherwise end the
        // parameter early
        const auto search =
            QString::fromUtf8(QUrl::toPercentEncoding(args.search));

        return QString(apiRoot() +
                       QStringLiteral("/search?"
                                      "offset=%1&"
                                      "limit=25&"
                                      "query=%2&"
                                      "index=%3&"
                                      "facets=[%4%5%6]"))
            .arg(offset, search, args.sorting, filter,
                 getGameVersionsArray(args.versions), type_facets);
    }

    inline QString getModInfoURL(QString& id) const override
    {
        return apiRoot() + QStringLiteral("/project/") + id;
    }

    inline QString getMultipleModInfoURL(const QStringList& ids) const
    {
        if (ids.isEmpty())
        {
            return apiRoot() + QStringLiteral("/projects?ids=[]");
        }
        return apiRoot() +
               QStringLiteral("/projects?ids=[\"%1\"]").arg(ids.join(QStringLiteral("\",\"")));
    }

    inline QString getVersionsURL(VersionSearchArgs& args) const override
    {
        const auto loaders =
            args.type == Mod
                ? QStringLiteral("&loaders=[\"%1\"]")
                      .arg(getModLoaderStrings(args.loaders).join(QStringLiteral("\",\"")))
                : QString();
        return QString(apiRoot() +
                       QStringLiteral("/project/%1/version?"
                                      "game_versions=[%2]"
                                      "%3"))
            .arg(args.addonId, getGameVersionsString(args.mcVersions), loaders);
    }

    QString getGameVersionsArray(const std::list<Version>& versions) const
    {
        if (versions.empty())
        {
            return {};
        }

        QString result;
        for (const auto& version : versions)
        {
            result += QStringLiteral("\"versions:%1\",").arg(version.toString());
        }
        result.chop(1);  // remove last comma
        return QStringLiteral("[%1],").arg(result);
    }

    inline bool validateModLoaders(ModLoaderTypes loaders) const
    {
        return (loaders == Unspecified) ||
               (loaders & (Forge | NeoForge | Fabric | Quilt));
    }

    Modrinth::Source m_source;
};
