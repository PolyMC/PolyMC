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
 */

#pragma once

#include <QCoreApplication>
#include <QFlags>
#include <QString>
#include <QStringView>

#include <cstdint>

namespace ModPlatform
{

enum ResourceType
{
    Mod,
    ResourcePack,
    ShaderPack,
    DataPack,
};

enum ModLoaderType
{
    Unspecified = 0,
    Forge = 1 << 0,
    Cauldron = 1 << 1,
    LiteLoader = 1 << 2,
    Fabric = 1 << 3,
    Quilt = 1 << 4,
    NeoForge = 1 << 5,
    Babric = 1 << 6,
    BTABabric = 1 << 7,
    LegacyFabric = 1 << 8,
    Ornithe = 1 << 9,
    Rift = 1 << 10
};
Q_DECLARE_FLAGS(ModLoaderTypes, ModLoaderType)

enum class Side : std::uint8_t
{
    NoSide = 0,
    ClientSide = 1 << 0,
    ServerSide = 1 << 1,
    UniversalSide = ClientSide | ServerSide
};

enum class ReleaseType : std::uint8_t
{
    Unknown = 1 << 0,
    Release = 1 << 1,
    Beta = 1 << 2,
    Alpha = 1 << 3
};
Q_DECLARE_FLAGS(ReleaseTypes, ReleaseType)

struct Category
{
    QString name;
    QString id;
};

inline ReleaseType releaseTypeFromString(QStringView text) noexcept
{
    if (text.compare(QLatin1StringView("release"), Qt::CaseInsensitive) == 0)
    {
        return ReleaseType::Release;
    }
    if (text.compare(QLatin1StringView("beta"), Qt::CaseInsensitive) == 0)
    {
        return ReleaseType::Beta;
    }
    if (text.compare(QLatin1StringView("alpha"), Qt::CaseInsensitive) == 0)
    {
        return ReleaseType::Alpha;
    }
    return ReleaseType::Unknown;
}

inline ReleaseType releaseTypeFromFlame(int value) noexcept
{
    switch (value)
    {
        case 1:
            return ReleaseType::Release;
        case 2:
            return ReleaseType::Beta;
        case 3:
            return ReleaseType::Alpha;
        default:
            return ReleaseType::Unknown;
    }
}

inline QString releaseTypeName(ReleaseType type)
{
    switch (type)
    {
        case ReleaseType::Release:
            return QCoreApplication::translate("ModPlatform", "Release");
        case ReleaseType::Beta:
            return QCoreApplication::translate("ModPlatform", "Beta");
        case ReleaseType::Alpha:
            return QCoreApplication::translate("ModPlatform", "Alpha");
        case ReleaseType::Unknown:
            break;
    }
    return {};
}

}  // namespace ModPlatform

Q_DECLARE_OPERATORS_FOR_FLAGS(ModPlatform::ModLoaderTypes)
Q_DECLARE_OPERATORS_FOR_FLAGS(ModPlatform::ReleaseTypes)
