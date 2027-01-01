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

#include "cli/WorldCommands.h"

#include "Application.h"
#include "InstanceList.h"
#include "cli/Command.h"
#include "cli/InstanceLookup.h"
#include "cli/Output.h"
#include "cli/Registry.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/World.h"
#include "minecraft/WorldList.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>

#include <memory>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace WorldDetail
{

QJsonObject worldToJson(const World& world)
{
    const qint64 size_bytes = world.bytes();
    const qint64 seed = world.seed();
    return QJsonObject{
        {u"folder"_s, world.folderName()},
        {u"name"_s, world.name()},
        {u"gameMode"_s, world.gameType().toLogString()},
        {u"lastPlayed"_s,
         world.lastPlayed().isValid()
             ? QJsonValue(world.lastPlayed().toUTC().toString(Qt::ISODate))
             : QJsonValue::Null},
        {u"sizeBytes"_s, size_bytes},
        {u"seed"_s, seed},
        {u"valid"_s, true},
        {u"onDisk"_s, world.isOnFS()},
        {u"path"_s, world.container().absoluteFilePath()},
    };
}

}  // namespace WorldDetail

class WorldListCommand final : public Command
{
    Q_OBJECT

public:
    explicit WorldListCommand(InstanceList* instances = nullptr,
                              QObject* parent = nullptr)
        : Command(parent), m_instances(instances)
    {
    }

    QString group() const override
    {
        return u"world"_s;
    }

    QString action() const override
    {
        return u"list"_s;
    }

    QString summary() const override
    {
        return u"List worlds in an instance"_s;
    }

    QString description() const override
    {
        return u"Scan the instance saves directory and list discovered "
               "Minecraft worlds."_s;
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"instance"_s, u"Instance ID or name"_s, true, false},
        };
    }

    bool changesData() const noexcept override
    {
        return false;
    }

    void start(const Context& context) override
    {
        const InstanceList* list =
            m_instances ? m_instances
                        : (context.m_app ? context.m_app->instances() : nullptr);
        ExitCode error_code = ExitCode::Success;
        const InstancePtr instance = Cli::resolveInstanceOrWriteError(
            list, context.m_args.m_positional.value(0), *context.m_output,
            error_code);
        if (!instance)
        {
            finish(error_code);
            return;
        }
        if (!instance->isValid())
        {
            context.m_output->writeError(
                ExitCode::GeneralFailure,
                u"Instance '%1' is invalid and cannot be inspected."_s.arg(
                    instance->id()));
            finish(ExitCode::GeneralFailure);
            return;
        }

        const QString raw_world_dir = instance->worldDir();
        if (raw_world_dir.isEmpty())
        {
            context.m_output->writeError(
                ExitCode::GeneralFailure,
                u"Instance '%1' does not have a valid saves directory."_s.arg(
                    instance->id()));
            finish(ExitCode::GeneralFailure);
            return;
        }

        const QString saves_dir = QDir(raw_world_dir).absolutePath();
        const auto worlds_res = WorldList::scanDirectory(saves_dir);
        if (!worlds_res)
        {
            context.m_output->writeError(ExitCode::GeneralFailure,
                                         worlds_res.error());
            finish(ExitCode::GeneralFailure);
            return;
        }
        const QList<World>& worlds = worlds_res.value();

        if (context.m_output->isJson())
        {
            QJsonArray items;
            for (const World& world : worlds)
            {
                items.append(WorldDetail::worldToJson(world));
            }
            context.m_output->writeJson(QJsonObject{
                {u"instance"_s, instance->id()},
                {u"savesDir"_s, saves_dir},
                {u"worlds"_s, items},
            });
        }
        else if (worlds.isEmpty())
        {
            context.m_output->writeLine(u"No worlds found."_s);
        }
        else
        {
            for (const World& world : worlds)
            {
                const QString played =
                    world.lastPlayed().isValid()
                        ? world.lastPlayed().toUTC().toString(Qt::ISODate)
                        : u"-"_s;
                context.m_output->writeLine(
                    u"%1\t%2\t%3\t%4\t%5 B"_s.arg(
                        world.folderName(), world.name(),
                        world.gameType().toLogString(), played,
                        QString::number(world.bytes())));
            }
        }

        finish(ExitCode::Success);
    }

private:
    InstanceList* m_instances = nullptr;
};

void registerWorldCommands(Registry& registry, InstanceList* instances)
{
    registry.addGroup(u"world"_s, u"Inspect instance worlds"_s);
    registry.add(std::make_unique<WorldListCommand>(instances));
}

}  // namespace Cli

#include "WorldCommands.moc"
