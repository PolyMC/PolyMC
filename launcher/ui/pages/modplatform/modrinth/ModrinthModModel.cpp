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
 */

#include "ModrinthModModel.h"
#include "Logging.h"

#include <QDebug>

#include "Application.h"
#include "Json.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthExtraProjects.h"
#include "modplatform/modrinth/ModrinthPackIndex.h"

using namespace Qt::StringLiterals;

namespace Modrinth
{

// NOLINTNEXTLINE(modernize-avoid-c-arrays)
const char* ListModel::sorts[5]{"relevance", "downloads", "follows", "updated",
                                "newest"};

ListModel::ListModel(ModrinthModPage* parent)
    : ModPlatform::ListModel(parent), m_extra(new ModrinthExtraProjects(this))
{
    connect(m_extra, &ModrinthExtraProjects::projectsFound, this,
            &ListModel::onExtraProjects);
}

void ListModel::searchExtra()
{
    auto* api = static_cast<const ModrinthAPI*>(m_parent->apiProvider());
    const auto& active_filter = m_parent->getFilter();

    ModrinthExtraProjects::Filter filter;
    filter.project_type = ModrinthAPI::getProjectType(m_parent->resourceType());
    if (active_filter.versions.size() == 1)
    {
        filter.minecraft_version = active_filter.versions.front().toString();
    }
    if (m_parent->resourceType() == ModAPI::Mod &&
        active_filter.loaders != ModAPI::Unspecified)
    {
        filter.loaders =
            ModrinthAPI::getModLoaderStrings(active_filter.loaders);
    }

    m_extra->search(*api, currentSearchTerm, filter);
}

void ListModel::onExtraProjects(QList<QJsonObject> projects)
{
    QList<ModPlatform::IndexedPack> packs;
    for (auto& project : projects)
    {
        ModPlatform::IndexedPack pack;
        const auto pack_res = loadIndexedPack(pack, project);
        if (!pack_res)
        {
            qCWarning(lcModPlatform) << "Error while loading a project from"
                       << m_parent->debugName() << ":" << pack_res.error();
            continue;
        }

        auto status = ModrinthExtraProjects::statusLabel(project);
        if (!status.isEmpty())
        {
            pack.description = u"[%1] %2"_s.arg(status, pack.description);
        }
        packs.append(pack);
    }

    addExtraPacks(packs);
}

Result<> ListModel::loadIndexedPack(ModPlatform::IndexedPack& m,
                                    QJsonObject& obj) noexcept
{
    // Modrinth list models only live on Modrinth pages
    auto* api = static_cast<const ModrinthAPI*>(m_parent->apiProvider());
    return Modrinth::loadIndexedPack(m, obj, m_parent->resourceType(), api);
}

Result<> ListModel::loadExtraPackInfo(ModPlatform::IndexedPack& m,
                                      QJsonObject& obj) noexcept
{
    return Modrinth::loadExtraPackData(m, obj);
}

Result<> ListModel::loadIndexedPackVersions(ModPlatform::IndexedPack& m,
                                            QJsonArray& arr) noexcept
{
    return Modrinth::loadIndexedPackVersions(m, arr, m_parent->m_instance);
}

QJsonArray ListModel::documentToArray(QJsonDocument& obj) const
{
    return obj.object().value("hits"_L1).toArray();
}

}  // namespace Modrinth

#include "moc_ModrinthModModel.cpp"
