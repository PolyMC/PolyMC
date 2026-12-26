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

#include <QByteArray>
#include <QFileInfo>
#include <QImage>
#include <QObject>
#include <QString>

#include <atomic>
#include <utility>

#include "minecraft/mod/ResourcePack.h"

#include "tasks/Task.h"

namespace ResourcePackUtils
{
struct Result
{
    int pack_format = 0;
    std::pair<int, int> min_format = {0, 0};
    std::pair<int, int> max_format = {0, 0};
    bool has_pack_format = false;

    QString description;
    bool has_description = false;

    QImage image;
};

void applyResult(ResourcePack& pack, Result&& result);

bool process(ResourceType type, const QFileInfo& file_info, Result& out);
void processZIP(const QFileInfo& file_info, Result& out);
void processFolder(const QFileInfo& file_info, Result& out);
void processMCMeta(Result& out, QByteArray&& raw_data);
void processPackPNG(Result& out, QByteArray&& raw_data);

bool process(ResourcePack& pack);

void processZIP(ResourcePack& pack);
void processFolder(ResourcePack& pack);

void processMCMeta(ResourcePack& pack, QByteArray&& raw_data);
void processPackPNG(ResourcePack& pack, QByteArray&& raw_data);
}  // namespace ResourcePackUtils

class LocalResourcePackParseTask : public Task
{
    Q_OBJECT
public:
    LocalResourcePackParseTask(int token, ResourceType type,
                               const QFileInfo& file_info);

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

    [[nodiscard]] int token() const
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
