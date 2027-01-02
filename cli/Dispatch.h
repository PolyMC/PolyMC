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

#include <QStringList>

namespace Cli
{

class Runtime;

// Re-entrant in-process command entry point.
// Any command may invoke Cli::dispatch(rt, { ... }) to compose stages cleanly.
[[nodiscard]] int dispatch(Runtime& rt, const QStringList& args);

// Command handlers implemented across cli/*Commands.cpp.
int cmdGui(Runtime& rt, const QStringList& args);
int cmdInfo(Runtime& rt, const QStringList& args);
int cmdList(Runtime& rt, const QStringList& args);
int cmdCreate(Runtime& rt, const QStringList& args);
int cmdCopy(Runtime& rt, const QStringList& args);
int cmdDelete(Runtime& rt, const QStringList& args);
int cmdAccount(Runtime& rt, const QStringList& args);
int cmdFetch(Runtime& rt, const QStringList& args);
int cmdImport(Runtime& rt, const QStringList& args);
int cmdInstall(Runtime& rt, const QStringList& args);
int cmdUpdate(Runtime& rt, const QStringList& args);
int cmdLaunch(Runtime& rt, const QStringList& args);

}  // namespace Cli
