// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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
#include <QJsonValue>
#include <QObject>
#include <QString>

#include <atomic>
#include <utility>

#include "minecraft/mod/DataPack.h"
#include "minecraft/mod/tasks/LocalResourcePackParseTask.h"
#include "tasks/Task.h"

namespace DataPackUtils
{
bool process(DataPack* pack);
bool processZIP(DataPack* pack);
bool processFolder(DataPack* pack);
bool processMCMeta(DataPack* pack, QByteArray&& data);

QString processComponent(const QJsonValue& value, bool strikethrough = false,
                         bool underline = false);

/** Checks whether a file is valid as a data pack or not. */
bool validate(const QFileInfo& file);

/** Checks whether a file is valid as a resource pack or not. */
bool validateResourcePack(const QFileInfo& file);
}  // namespace DataPackUtils

class LocalDataPackParseTask : public Task
{
    Q_OBJECT

public:
    LocalDataPackParseTask(int token, ResourceType type,
                           const QFileInfo& info);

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

    [[nodiscard]] int token() const noexcept
    {
        return m_token;
    }

    ResourcePackUtils::Result takeResult()
    {
        return std::move(m_result);
    }

private:
    int m_token;
    ResourceType m_type;
    QFileInfo m_file_info;
    ResourcePackUtils::Result m_result;
    std::atomic<bool> m_aborted = false;
};
