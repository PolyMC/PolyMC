// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <array>
#include <list>

#include <Version.h>
#include "Result.h"
#include "modplatform/ModTypes.h"
#include "net/NetJob.h"

class ModAPI
{
public:
    virtual ~ModAPI() = default;

    using ResourceType = ModPlatform::ResourceType;
    using ModLoaderType = ModPlatform::ModLoaderType;
    using ModLoaderTypes = ModPlatform::ModLoaderTypes;
    using enum ModPlatform::ResourceType;
    using enum ModPlatform::ModLoaderType;

    struct SearchArgs
    {
        int offset = 0;
        QString search;
        QString sorting;
        ModLoaderTypes loaders;
        std::list<Version> versions;
        ResourceType type = Mod;
        ModPlatform::Side side = ModPlatform::Side::NoSide;
        QStringList category_ids;
        bool open_source = false;
    };

    virtual NetJob::Ptr searchMods(SearchArgs&& args, QByteArray* response,
                                   const QString& caller) const = 0;

    virtual NetJob::Ptr getProject(QString id, QByteArray* response) const = 0;
    virtual NetJob::Ptr getProjects(QStringList ids,
                                    QByteArray* response) const = 0;

    virtual bool supportsExtendedFilters() const noexcept
    {
        return false;
    }
    virtual bool supportsModLoader(ModLoaderType type) const noexcept = 0;

    virtual NetJob::Ptr getCategories(ResourceType type,
                                      QByteArray* response) const = 0;
    [[nodiscard]] virtual Result<QList<ModPlatform::Category>> parseCategories(
        const QByteArray& response, ResourceType type) const = 0;

    struct VersionSearchArgs
    {
        QString addonId;
        std::list<Version> mcVersions;
        ModLoaderTypes loaders;
        ResourceType type = Mod;
    };

    virtual NetJob::Ptr getVersions(VersionSearchArgs&& args,
                                    QByteArray* response) const = 0;

    static constexpr std::array<ModLoaderType, 10> allModLoaders() noexcept
    {
        return {NeoForge, Forge,     LiteLoader,   Fabric,  Quilt,
                Babric,   BTABabric, LegacyFabric, Ornithe, Rift};
    }

    static constexpr bool isPrimaryModLoader(ModLoaderType type) noexcept
    {
        switch (type)
        {
            case NeoForge:
            case Forge:
            case LiteLoader:
            case Fabric:
            case Quilt:
                return true;
            default:
                return false;
        }
    }

    static QString getModLoaderString(ModLoaderType type)
    {
        switch (type)
        {
            case Unspecified:
                break;
            case Forge:
                return QStringLiteral("forge");
            case NeoForge:
                return QStringLiteral("neoforge");
            case Cauldron:
                return QStringLiteral("cauldron");
            case LiteLoader:
                return QStringLiteral("liteloader");
            case Fabric:
                return QStringLiteral("fabric");
            case Quilt:
                return QStringLiteral("quilt");
            case Babric:
                return QStringLiteral("babric");
            case BTABabric:
                return QStringLiteral("bta-babric");
            case LegacyFabric:
                return QStringLiteral("legacy-fabric");
            case Ornithe:
                return QStringLiteral("ornithe");
            case Rift:
                return QStringLiteral("rift");
        }
        return QStringLiteral("");
    }

    static QString getModLoaderDisplayName(ModLoaderType type)
    {
        switch (type)
        {
            case Unspecified:
                break;
            case Forge:
                return QStringLiteral("Forge");
            case NeoForge:
                return QStringLiteral("NeoForge");
            case Cauldron:
                return QStringLiteral("Cauldron");
            case LiteLoader:
                return QStringLiteral("LiteLoader");
            case Fabric:
                return QStringLiteral("Fabric");
            case Quilt:
                return QStringLiteral("Quilt");
            case Babric:
                return QStringLiteral("Babric");
            case BTABabric:
                return QStringLiteral("BTA (Babric)");
            case LegacyFabric:
                return QStringLiteral("Legacy Fabric");
            case Ornithe:
                return QStringLiteral("Ornithe");
            case Rift:
                return QStringLiteral("Rift");
        }
        return QStringLiteral("");
    }

protected:
    inline QString getGameVersionsString(
        const std::list<Version>& versions) const
    {
        if (versions.empty())
        {
            return {};
        }

        QString result;
        for (const auto& version : versions)
        {
            result += QStringLiteral("\"%1\",").arg(version.toString());
        }
        result.chop(1);  // remove last comma
        return result;
    }
};
