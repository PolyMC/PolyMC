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
 */

#pragma once

#include <QByteArray>
#include <QFileInfo>
#include <QImage>
#include <QObject>
#include <QString>

#include <atomic>
#include <utility>

#include "minecraft/mod/TexturePack.h"

#include "tasks/Task.h"

namespace TexturePackUtils
{
struct Result
{
    QString description;
    bool has_description = false;

    QImage image;
};

void applyResult(TexturePack& pack, Result&& result);

bool process(ResourceType type, const QFileInfo& file_info, Result& out);
void processZIP(const QFileInfo& file_info, Result& out);
void processFolder(const QFileInfo& file_info, Result& out);
void processPackTXT(Result& out, QByteArray&& raw_data);
void processPackPNG(Result& out, QByteArray&& raw_data);

bool process(TexturePack& pack);

void processZIP(TexturePack& pack);
void processFolder(TexturePack& pack);

void processPackTXT(TexturePack& pack, QByteArray&& raw_data);
void processPackPNG(TexturePack& pack, QByteArray&& raw_data);
}  // namespace TexturePackUtils

class LocalTexturePackParseTask : public Task
{
    Q_OBJECT
public:
    LocalTexturePackParseTask(int token, ResourceType type,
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

    TexturePackUtils::Result takeResult()
    {
        return std::move(m_result);
    }

private:
    int m_token;

    ResourceType m_type;
    QFileInfo m_file_info;
    TexturePackUtils::Result m_result;

    std::atomic<bool> m_aborted = false;
};
