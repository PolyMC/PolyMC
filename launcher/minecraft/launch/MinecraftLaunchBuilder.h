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

#include <QMap>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include <memory>

#include "QObjectPtr.h"

struct AuthSession;
class LaunchTask;
class MinecraftInstance;
struct MinecraftServerTarget;

using AuthSessionPtr = std::shared_ptr<AuthSession>;
using MinecraftServerTargetPtr = std::shared_ptr<MinecraftServerTarget>;

namespace MinecraftLaunchBuilder
{

QStringList extraArguments(MinecraftInstance& instance);
QStringList javaArguments(MinecraftInstance& instance,
                          const QString& yggdrasilagent);
QMap<QString, QString> variables(MinecraftInstance& instance);
QProcessEnvironment createEnvironment(MinecraftInstance& instance);
QProcessEnvironment createLaunchEnvironment(MinecraftInstance& instance);
QStringList processMinecraftArgs(const MinecraftInstance& instance,
                                 AuthSessionPtr session,
                                 MinecraftServerTargetPtr target);
QString createLaunchScript(MinecraftInstance& instance, AuthSessionPtr session,
                           MinecraftServerTargetPtr target);
QStringList verboseDescription(MinecraftInstance& instance,
                               MinecraftServerTargetPtr target);
unique_qobject_ptr<LaunchTask> buildLaunchTask(
    MinecraftInstance& instance, AuthSessionPtr session,
    MinecraftServerTargetPtr target, QString& yggdrasilagent);

}  // namespace MinecraftLaunchBuilder
