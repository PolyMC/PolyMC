// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include <QString>
#include <QVector>
#include <QJsonObject>

#include <pmc/Result.h>

namespace TechnicSolder
{

struct Pack
{
    QString recommended;
    QString latest;
    QVector<QString> builds;
};

[[nodiscard]] Result<> loadPack(Pack& pack, const QJsonObject& object) noexcept;

struct PackBuildMod
{
    QString name;
    QString version;
    QString md5;
    QString url;
};

struct PackBuild
{
    QString minecraft;
    QVector<PackBuildMod> mods;
};

[[nodiscard]] Result<> loadPackBuild(PackBuild& build,
                                     const QJsonObject& object) noexcept;

}  // namespace TechnicSolder

Q_DECLARE_TYPEINFO(TechnicSolder::Pack, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(TechnicSolder::PackBuildMod, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(TechnicSolder::PackBuild, Q_RELOCATABLE_TYPE);
