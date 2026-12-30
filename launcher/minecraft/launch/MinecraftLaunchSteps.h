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

#include <pmc/Result.h>

class LaunchTask;

namespace MinecraftLaunchSteps
{
Result<> createGameFolders(LaunchTask& task);
Result<> claimAccount(LaunchTask& task);
void releaseAccount(LaunchTask& task);
Result<> modMinecraftJar(LaunchTask& task);
void finalizeModMinecraftJar(LaunchTask& task);
Result<> extractNatives(LaunchTask& task);
void finalizeExtractNatives(LaunchTask& task);
Result<> reconstructAssets(LaunchTask& task);
Result<> verifyJavaInstall(LaunchTask& task);
Result<> quitAfterGameStop(LaunchTask& task);
}  // namespace MinecraftLaunchSteps
