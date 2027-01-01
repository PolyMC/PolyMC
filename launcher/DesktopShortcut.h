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

#include <QString>

#include "Result.h"

class MinecraftInstance;

namespace DesktopShortcut
{

struct Options
{
    QString directory;
    QString executable_path;
    QString data_dir;
    bool is_flatpak = false;
};

[[nodiscard]] QString quoteDesktopExecArg(QString arg);

[[nodiscard]] Result<QString> create(const MinecraftInstance& instance,
                                     const Options& options = {});

}  // namespace DesktopShortcut
