// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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
 *      Prism Launcher - Minecraft Launcher
 *      Copyright (C) 2022 Rachel Powers <508861+Ryex@users.noreply.github.com>
 */

#pragma once

#include <QByteArray>
#include <QFileInfo>
#include <QImage>
#include <QJsonValue>
#include <QObject>
#include <QString>

#include <atomic>
#include <utility>
#include <variant>

#include <pmc/Result.h>
#include "minecraft/mod/ModDetails.h"
#include "minecraft/mod/ResourcePack.h"
#include "tasks/Task.h"

namespace ResourcePackUtils
{
struct PackData
{
    int pack_format = 0;
    std::pair<int, int> min_format = {0, 0};
    std::pair<int, int> max_format = {0, 0};
    bool has_pack_format = false;

    QString description;
    bool has_description = false;

    QImage image;
};

QString processComponent(const QJsonValue& value, bool strikethrough = false,
                         bool underline = false);

void applyPackData(ResourcePack& pack, PackData&& data);

[[nodiscard]] Result<PackData> process(ResourcePack::Kind kind,
                                       ResourceType type,
                                       const QFileInfo& info);
[[nodiscard]] Result<> process(ResourcePack& pack);
[[nodiscard]] Result<> processZIP(ResourcePack& pack);
[[nodiscard]] Result<> processFolder(ResourcePack& pack);
}  // namespace ResourcePackUtils

class LocalResourceParseTask : public Task
{
    Q_OBJECT
public:
    enum class Mode
    {
        Mod,
        ResourcePack,
        DataPack,
        TexturePack,
    };

    LocalResourceParseTask(Mode mode, ResourceType type, const QFileInfo& file);

    [[nodiscard]] bool canAbort() const override
    {
        return true;
    }
    bool abort() override;
    void executeTask() override;

    const QLoggingCategory& logCategory() const override
    {
        return lcModParse();
    }

    void applyTo(Resource& resource);

private:
    Mode m_mode;
    ResourceType m_type;
    QFileInfo m_file_info;
    std::variant<ModDetails, ResourcePackUtils::PackData> m_result;
    std::atomic<bool> m_aborted = false;
};
