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

#include "ShaderPack.h"

void ShaderPack::setPackFormat(ShaderPackFormat format)
{
    QMutexLocker locker(&m_data_lock);
    m_pack_format = format;
}

bool ShaderPack::valid() const
{
    QMutexLocker locker(&m_data_lock);
    return m_pack_format != ShaderPackFormat::INVALID;
}

#include "moc_ShaderPack.cpp"
