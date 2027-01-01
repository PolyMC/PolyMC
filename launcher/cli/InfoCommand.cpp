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

#include "cli/InfoCommand.h"

#include "BuildConfig.h"
#include "cli/Output.h"
#include "cli/Registry.h"

#include <QJsonArray>
#include <QJsonObject>

#include <memory>

using namespace Qt::StringLiterals;

namespace Cli
{

InfoCommand::InfoCommand(QObject* parent) : Command(parent)
{
}

QString InfoCommand::group() const
{
    return u"info"_s;
}

QString InfoCommand::summary() const
{
    return u"Show launcher version, data folder, and running status"_s;
}

QString InfoCommand::description() const
{
    return u"Print PolyMC version, build platform, resolved data folder, and "
           "whether another PolyMC process is already running on that data "
           "folder."_s;
}

bool InfoCommand::changesData() const noexcept
{
    return false;
}

bool InfoCommand::needsLauncherSubsystems() const noexcept
{
    return false;
}

void InfoCommand::start(const Context& context)
{
    if (!context.m_output)
    {
        finish(ExitCode::GeneralFailure);
        return;
    }

    if (context.m_output->isJson())
    {
        QJsonArray arches;
        for (const QString& arch : BuildConfig.BUILD_ARCHITECTURE)
        {
            arches.append(arch);
        }

        QJsonObject obj;
        obj.insert(u"name"_s, BuildConfig.LAUNCHER_DISPLAYNAME);
        obj.insert(u"version"_s, BuildConfig.printableVersionString());
        obj.insert(u"buildPlatform"_s, BuildConfig.BUILD_PLATFORM);
        obj.insert(u"architecture"_s, arches);
        obj.insert(u"gitCommit"_s, BuildConfig.GIT_COMMIT);
        obj.insert(u"dataDir"_s, context.m_data_dir);
        obj.insert(u"running"_s, context.m_other_instance_running);
        context.m_output->writeJson(obj);
    }
    else
    {
        const QString arch_list =
            BuildConfig.BUILD_ARCHITECTURE.join(u", "_s);
        const QString build_str =
            arch_list.isEmpty()
                ? BuildConfig.BUILD_PLATFORM
                : u"%1 (%2)"_s.arg(BuildConfig.BUILD_PLATFORM, arch_list);

        context.m_output->writeLine(
            u"Version:       %1"_s.arg(BuildConfig.printableVersionString()));
        context.m_output->writeLine(u"Build:         %1"_s.arg(build_str));
        if (!BuildConfig.GIT_COMMIT.isEmpty())
        {
            context.m_output->writeLine(
                u"Git commit:    %1"_s.arg(BuildConfig.GIT_COMMIT));
        }
        context.m_output->writeLine(
            u"Data folder:   %1"_s.arg(context.m_data_dir));
        context.m_output->writeLine(
            u"Running:       %1"_s.arg(
                context.m_other_instance_running ? u"yes"_s : u"no"_s));
    }

    finish(ExitCode::Success);
}

void registerInfoCommand(Registry& registry)
{
    registry.add(std::make_unique<InfoCommand>());
}

}  // namespace Cli
