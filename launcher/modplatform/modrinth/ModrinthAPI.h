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

#include "Version.h"
#include "modplatform/helpers/NetworkModAPI.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "net/NetJob.h"

#include <QString>
#include <QStringList>

#include <list>
#include <memory>

class ModrinthAPI : public NetworkModAPI
{
public:
    // Official Modrinth
    ModrinthAPI() = default;
    explicit ModrinthAPI(Modrinth::Source source);

    NetJob::Ptr currentVersions(const QStringList& hashes,
                                const QString& format) const;

    NetJob::Ptr latestVersions(const QStringList& hashes, const QString& format,
                               const std::list<Version>& versions,
                               ModLoaderTypes loaders,
                               ResourceType type = Mod) const;
    static QByteArray buildLatestVersionsBody(
        const QStringList& hashes, const QString& format,
        const std::list<Version>& versions, ModLoaderTypes loaders,
        ResourceType type = Mod);

    NetJob::Ptr getProjects(QStringList ids) const override;

    bool supportsExtendedFilters() const noexcept override
    {
        return true;
    }
    bool supportsModLoader(ModLoaderType type) const noexcept override;

    NetJob::Ptr getCategories(ResourceType type) const override;
    [[nodiscard]] Result<QList<ModPlatform::Category>> parseCategories(
        const QByteArray& response, ResourceType type) const override;

    NetJob::Ptr getVersion(const QString& id) const;

    // The user the token is for, needs one
    NetJob::Ptr getCurrentUser() const;
    // With the private ones when it's the user the token is for
    NetJob::Ptr getUserProjects(const QString& user) const;

    // The project a link to this source, or an ID or slug, names. Empty
    // if the text isn't one.
    QString projectReference(const QString& text) const;

public:
    const Modrinth::Source& source() const
    {
        return m_source;
    }

    // Modrinth API and website URLs are built from these
    QString apiRoot() const;
    QString websiteRoot() const;
    QString getAuthorURL(const QString& name) const;

    static QString getProjectType(ResourceType type);
    static QString mapMCVersion(const Version& version);
    static QStringList getModLoaderStrings(ModLoaderTypes types);
    static QString getModLoaderFilters(ModLoaderTypes types);
    static QString getSideFilters(ModPlatform::Side side);
    static QString getProjectTypeFacets(ResourceType type);
    static QString buildFacets(const SearchArgs& args);

private:
    QString getModSearchURL(SearchArgs& args) const override;
    QString getModInfoURL(QString& id) const override;
    QString getMultipleModInfoURL(const QStringList& ids) const;
    QString getVersionsURL(VersionSearchArgs& args) const override;
    bool validateModLoaders(ModLoaderTypes loaders) const;

    Modrinth::Source m_source;
};
