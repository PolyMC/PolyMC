// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2026 crueter <crueter@crueter.xyz>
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
 */

#pragma once

#include "ResourcePack.h"

class DataPack : public ResourcePack
{
    Q_OBJECT
public:
    DataPack(QObject* parent = nullptr) : ResourcePack(parent)
    {
    }
    DataPack(const QFileInfo& file) : ResourcePack(file)
    {
    }
    DataPack(const QDir& dir, const Metadata::ModStruct& metadata)
        : ResourcePack(dir, metadata)
    {
    }

protected:
    PackFormatTable versionTable() const override;
};
