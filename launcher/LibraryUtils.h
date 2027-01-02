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
 *      Copyright (C) 2022 Jan Drögehoff <sentrycraft123@gmail.com>
 */

#pragma once

#include <QString>

namespace LibraryUtils
{

struct NativeLibraries
{
    QString glfw;
    QString openal;
    QString sdl;
};

[[nodiscard]] NativeLibraries detectNativeLibraries();
[[nodiscard]] bool isGameModeAvailable();
[[nodiscard]] QString detectMangoHud();
[[nodiscard]] QString findMangoHud();
[[nodiscard]] QString find(const QString& name);

}  // namespace LibraryUtils
