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

#include <QDir>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>

#include "Resource.h"

enum class ShaderPackFormat
{
    VALID,
    INVALID
};

class ShaderPack : public Resource
{
    Q_OBJECT

public:
    explicit ShaderPack(QObject* parent = nullptr) : Resource(parent)
    {
    }
    explicit ShaderPack(const QFileInfo& file) : Resource(file)
    {
    }
    ShaderPack(const QDir& dir, const Metadata::ModStruct& metadata)
        : Resource(dir, metadata)
    {
    }

    [[nodiscard]] ShaderPackFormat packFormat() const
    {
        QMutexLocker locker(&m_data_lock);
        return m_pack_format;
    }

    /** Thread-safe. */
    void setPackFormat(ShaderPackFormat format);

    [[nodiscard]] bool valid() const override;

protected:
    mutable QMutex m_data_lock;
    ShaderPackFormat m_pack_format = ShaderPackFormat::INVALID;
};
