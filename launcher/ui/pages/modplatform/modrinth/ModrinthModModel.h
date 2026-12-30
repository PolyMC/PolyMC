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

#pragma once

#include "ModrinthModPage.h"
#include "modplatform/ModIndex.h"
#include "ui/pages/modplatform/ModModel.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>

class ModrinthExtraProjects;

namespace Modrinth
{

class ListModel : public ModPlatform::ListModel
{
    Q_OBJECT

public:
    ListModel(ModrinthModPage* parent);
    ~ListModel() override = default;

private:
    void searchExtra() override;
    void onExtraProjects(QList<QJsonObject> projects);

    [[nodiscard]] Result<> loadIndexedPack(ModPlatform::IndexedPack& m,
                                           QJsonObject& obj) noexcept override;
    [[nodiscard]] Result<> loadExtraPackInfo(
        ModPlatform::IndexedPack& m, QJsonObject& obj) noexcept override;
    [[nodiscard]] Result<> loadIndexedPackVersions(
        ModPlatform::IndexedPack& m, QJsonArray& arr) noexcept override;

    QJsonArray documentToArray(QJsonDocument& obj) const override;

    static constexpr std::array<QLatin1StringView, 5> k_sorts = {
        QLatin1StringView("relevance"), QLatin1StringView("downloads"),
        QLatin1StringView("follows"), QLatin1StringView("updated"),
        QLatin1StringView("newest"),
    };
    std::span<const QLatin1StringView> getSorts() const override
    {
        return k_sorts;
    }

    ModrinthExtraProjects* m_extra;
};

}  // namespace Modrinth
