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

#include "cli/ServerCommands.h"

#include "Application.h"
#include "InstanceList.h"
#include "cli/Command.h"
#include "cli/InstanceLookup.h"
#include "cli/Output.h"
#include "cli/Registry.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/ServersFile.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QStringView>

#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace ServerDetail
{

bool hasControlChars(QStringView text) noexcept
{
    for (const QChar ch : text)
    {
        const char16_t code = ch.unicode();
        if (code < 0x20 || (code >= 0x7f && code <= 0x9f) || code == 0x2028 ||
            code == 0x2029)
        {
            return true;
        }
    }
    return false;
}

bool isValidServerAddress(QStringView address) noexcept
{
    if (address.isEmpty() || hasControlChars(address))
    {
        return false;
    }
    for (const QChar ch : address)
    {
        if (ch.isSpace())
        {
            return false;
        }
    }
    return true;
}

bool isAsciiUnsignedInt(QStringView text) noexcept
{
    if (text.isEmpty())
    {
        return false;
    }
    for (const QChar ch : text)
    {
        if (ch < u'0' || ch > u'9')
        {
            return false;
        }
    }
    return true;
}

QString acceptsTexturesToString(ServerEntry::AcceptsTextures policy)
{
    switch (policy)
    {
        case ServerEntry::AcceptsTextures::ASK:
            return u"ask"_s;
        case ServerEntry::AcceptsTextures::ALWAYS:
            return u"enabled"_s;
        case ServerEntry::AcceptsTextures::NEVER:
            return u"disabled"_s;
    }
    return u"ask"_s;
}

std::optional<ServerEntry::AcceptsTextures> parseAcceptsTextures(
    QStringView value) noexcept
{
    if (hasControlChars(value))
    {
        return std::nullopt;
    }
    const QStringView trimmed = value.trimmed();
    if (trimmed.compare("ask"_L1, Qt::CaseInsensitive) == 0 ||
        trimmed.compare("prompt"_L1, Qt::CaseInsensitive) == 0)
    {
        return ServerEntry::AcceptsTextures::ASK;
    }
    if (trimmed.compare("enabled"_L1, Qt::CaseInsensitive) == 0 ||
        trimmed.compare("always"_L1, Qt::CaseInsensitive) == 0)
    {
        return ServerEntry::AcceptsTextures::ALWAYS;
    }
    if (trimmed.compare("disabled"_L1, Qt::CaseInsensitive) == 0 ||
        trimmed.compare("never"_L1, Qt::CaseInsensitive) == 0)
    {
        return ServerEntry::AcceptsTextures::NEVER;
    }
    return std::nullopt;
}

QJsonObject serverToJson(qsizetype index, const ServerEntry& entry)
{
    const qint64 json_index = index;
    return QJsonObject{
        {u"index"_s, json_index},
        {u"name"_s, entry.m_name},
        {u"address"_s, entry.m_address},
        {u"resourcePacks"_s, acceptsTexturesToString(entry.m_accepts_textures)},
        {u"hasIcon"_s, !entry.m_icon.isEmpty()},
    };
}

QList<qsizetype> findMatchingServers(const QList<ServerEntry>& servers,
                                     QStringView target)
{
    QList<qsizetype> exact;
    QList<qsizetype> insensitive;
    for (qsizetype i = 0; i < servers.size(); ++i)
    {
        const auto& s = servers.at(i);
        if (s.m_name == target || s.m_address == target)
        {
            exact.append(i);
        }
        else if (s.m_name.compare(target, Qt::CaseInsensitive) == 0 ||
                 s.m_address.compare(target, Qt::CaseInsensitive) == 0)
        {
            insensitive.append(i);
        }
    }
    return exact.isEmpty() ? insensitive : exact;
}

}  // namespace ServerDetail

class ServerCommand : public Command
{
    Q_OBJECT

public:
    explicit ServerCommand(InstanceList* instances = nullptr,
                           QObject* parent = nullptr)
        : Command(parent), m_instances(instances)
    {
    }

    QString group() const override
    {
        return u"server"_s;
    }

protected:
    void fail(const Context& context, ExitCode code, const QString& message,
              const QJsonObject& details = {})
    {
        context.m_output->writeError(code, message, details);
        finish(code);
    }

    [[nodiscard]] bool loadServers(const Context& context, bool writable,
                                   InstancePtr& instance, QString& path,
                                   ServersFile& file)
    {
        const InstanceList* list =
            m_instances ? m_instances
                        : (context.m_app ? context.m_app->instances() : nullptr);
        ExitCode error_code = ExitCode::Success;
        instance = Cli::resolveInstanceOrWriteError(
            list, context.m_args.m_positional.value(0), *context.m_output,
            error_code);
        if (!instance)
        {
            finish(error_code);
            return false;
        }
        if (!instance->isValid())
        {
            fail(context, ExitCode::GeneralFailure,
                 u"Instance '%1' is invalid and cannot be used."_s.arg(
                     instance->id()));
            return false;
        }
        if (writable && instance->isRunning())
        {
            fail(context, ExitCode::AlreadyRunning,
                 u"Cannot modify servers.dat while instance '%1' is running."_s
                     .arg(instance->id()));
            return false;
        }
        const QString game_root = instance->gameRoot();
        if (game_root.isEmpty())
        {
            fail(context, ExitCode::GeneralFailure,
                 u"Instance '%1' does not have a valid game directory."_s.arg(
                     instance->id()));
            return false;
        }
        path = ServersFile::pathForGameRoot(game_root);
        auto loaded = ServersFile::load(path);
        if (!loaded)
        {
            fail(context, ExitCode::GeneralFailure, loaded.error());
            return false;
        }
        file = std::move(loaded).value();
        return true;
    }

    InstanceList* m_instances = nullptr;
};

class ServerListCommand final : public ServerCommand
{
    Q_OBJECT

public:
    explicit ServerListCommand(InstanceList* instances = nullptr,
                               QObject* parent = nullptr)
        : ServerCommand(instances, parent)
    {
    }

    QString action() const override
    {
        return u"list"_s;
    }

    QString summary() const override
    {
        return u"List multiplayer servers from servers.dat"_s;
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
        InstancePtr instance;
        QString path;
        ServersFile file;
        if (!loadServers(context, false, instance, path, file))
        {
            return;
        }

        const auto& servers = file.m_servers;
        if (context.m_output->isJson())
        {
            QJsonArray items;
            for (qsizetype i = 0; i < servers.size(); ++i)
            {
                items.append(ServerDetail::serverToJson(i, servers.at(i)));
            }
            context.m_output->writeJson(QJsonObject{
                {u"instance"_s, instance->id()},
                {u"path"_s, path},
                {u"servers"_s, items},
            });
        }
        else if (servers.isEmpty())
        {
            context.m_output->writeLine(u"No servers found."_s);
        }
        else
        {
            for (qsizetype i = 0; i < servers.size(); ++i)
            {
                const auto& entry = servers.at(i);
                context.m_output->writeLine(
                    u"%1\t%2\t%3\t%4"_s.arg(
                        QString::number(i), entry.m_name, entry.m_address,
                        ServerDetail::acceptsTexturesToString(
                            entry.m_accepts_textures)));
            }
        }

        finish(ExitCode::Success);
    }
};

class ServerAddCommand final : public ServerCommand
{
    Q_OBJECT

public:
    explicit ServerAddCommand(InstanceList* instances = nullptr,
                              QObject* parent = nullptr)
        : ServerCommand(instances, parent)
    {
    }

    QString action() const override
    {
        return u"add"_s;
    }

    QString summary() const override
    {
        return u"Add a server entry to servers.dat"_s;
    }

    QString description() const override
    {
        return u"Append a multiplayer server entry to the instance's "
               "servers.dat while preserving unknown NBT tags. Refuses to "
               "modify servers.dat while the instance or PolyMC is running."_s;
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"instance"_s, u"Instance ID or name"_s, true, false},
            {u"name"_s, u"Server display name"_s, true, false},
            {u"address"_s, u"Server address (host or host:port)"_s, true, false},
        };
    }

    QList<OptionSpec> options() const override
    {
        return {
            {u"resource-packs"_s, QChar(), u"mode"_s,
             u"Server resource packs policy: ask (default), enabled, or "
             "disabled"_s,
             false},
        };
    }

    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Context& context) override
    {
        const QString raw_name = context.m_args.m_positional.value(1);
        const QString raw_address = context.m_args.m_positional.value(2);
        const QString name = raw_name.trimmed();
        if (name.isEmpty() || ServerDetail::hasControlChars(raw_name))
        {
            return fail(
                context, ExitCode::UsageError,
                u"Server name must be non-empty and must not contain control "
                "characters."_s);
        }
        if (!ServerDetail::isValidServerAddress(raw_address))
        {
            return fail(
                context, ExitCode::UsageError,
                u"Server address must be non-empty and must not contain "
                "whitespace or control characters."_s);
        }
        const QString& address = raw_address;

        ServerEntry::AcceptsTextures policy = ServerEntry::AcceptsTextures::ASK;
        if (context.m_args.hasOption(u"resource-packs"_s))
        {
            const QString raw_policy =
                context.m_args.optionValue(u"resource-packs"_s);
            const auto parsed = ServerDetail::parseAcceptsTextures(raw_policy);
            if (!parsed)
            {
                return fail(
                    context, ExitCode::UsageError,
                    u"Invalid '--resource-packs' value '%1'. Expected 'ask', "
                    "'enabled', or 'disabled'."_s.arg(raw_policy));
            }
            policy = *parsed;
        }

        InstancePtr instance;
        QString path;
        ServersFile file;
        if (!loadServers(context, true, instance, path, file))
        {
            return;
        }

        ServerEntry entry(name, address);
        entry.m_accepts_textures = policy;
        const qsizetype added_index = file.m_servers.size();
        file.m_servers.append(std::move(entry));

        if (const auto saved = ServersFile::save(path, file); !saved)
        {
            return fail(context, ExitCode::GeneralFailure, saved.error());
        }

        const ServerEntry& stored = file.m_servers.at(added_index);
        if (context.m_output->isJson())
        {
            context.m_output->writeJson(QJsonObject{
                {u"instance"_s, instance->id()},
                {u"path"_s, path},
                {u"server"_s, ServerDetail::serverToJson(added_index, stored)},
            });
        }
        else
        {
            context.m_output->writeLine(
                u"Added server '%1' (%2) at index %3."_s.arg(
                    stored.m_name, stored.m_address,
                    QString::number(added_index)));
        }

        finish(ExitCode::Success);
    }
};

class ServerRemoveCommand final : public ServerCommand
{
    Q_OBJECT

public:
    explicit ServerRemoveCommand(InstanceList* instances = nullptr,
                                 QObject* parent = nullptr)
        : ServerCommand(instances, parent)
    {
    }

    QString action() const override
    {
        return u"remove"_s;
    }

    QString summary() const override
    {
        return u"Remove a server entry from servers.dat"_s;
    }

    QString description() const override
    {
        return u"Remove a server entry by name, address, or --index from "
               "servers.dat while preserving unknown NBT tags. Requires "
               "'--yes' and refuses while the instance or PolyMC is "
               "running."_s;
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"instance"_s, u"Instance ID or name"_s, true, false},
            {u"target"_s, u"Server name or address (omit when using --index)"_s,
             false, false},
        };
    }

    QList<OptionSpec> options() const override
    {
        return {
            {u"index"_s, QChar(), u"n"_s,
             u"Remove server by 0-based index from 'server list'"_s, false},
            {u"yes"_s, u'y', QString(),
             u"Confirm removing the server entry"_s, false},
        };
    }

    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Context& context) override
    {
        const bool has_index = context.m_args.hasOption(u"index"_s);
        const bool has_target = context.m_args.m_positional.size() >= 2;
        if (has_index == has_target)
        {
            return fail(
                context, ExitCode::UsageError,
                u"Specify either '<target>' or '--index <n>', not both."_s);
        }

        qint64 requested_index = -1;
        bool index_overflow = false;
        QString raw_index;
        QString target;
        if (has_index)
        {
            raw_index = context.m_args.optionValue(u"index"_s);
            if (!ServerDetail::isAsciiUnsignedInt(raw_index))
            {
                return fail(
                    context, ExitCode::UsageError,
                    u"Invalid '--index' value '%1'. Expected a non-negative "
                    "integer."_s.arg(raw_index));
            }
            bool ok = false;
            requested_index = raw_index.toLongLong(&ok, 10);
            if (!ok)
            {
                index_overflow = true;
            }
        }
        else
        {
            target = context.m_args.m_positional.at(1);
            if (target.trimmed().isEmpty() ||
                ServerDetail::hasControlChars(target))
            {
                return fail(
                    context, ExitCode::UsageError,
                    u"Server target must be non-empty and must not contain "
                    "control characters."_s);
            }
        }

        InstancePtr instance;
        QString path;
        ServersFile file;
        if (!loadServers(context, true, instance, path, file))
        {
            return;
        }

        qsizetype remove_index = -1;
        if (has_index)
        {
            const qint64 server_count = file.m_servers.size();
            if (index_overflow || requested_index >= server_count)
            {
                return fail(
                    context, ExitCode::NotFound,
                    u"Server index %1 is out of range (servers.dat has %2 "
                    "entries)."_s.arg(raw_index,
                                      QString::number(server_count)));
            }
            if constexpr (std::is_same_v<qsizetype, qint64>)
            {
                remove_index = requested_index;
            }
            else
            {
                remove_index = static_cast<qsizetype>(requested_index);
            }
        }
        else
        {
            const QList<qsizetype> matches =
                ServerDetail::findMatchingServers(file.m_servers, target);
            if (matches.isEmpty())
            {
                return fail(context, ExitCode::NotFound,
                            u"Server '%1' not found."_s.arg(target));
            }
            if (matches.size() > 1)
            {
                QJsonArray match_array;
                QStringList labels;
                for (const qsizetype idx : matches)
                {
                    const auto& entry = file.m_servers.at(idx);
                    match_array.append(ServerDetail::serverToJson(idx, entry));
                    labels.append(
                        u"[%1] %2 (%3)"_s.arg(QString::number(idx),
                                              entry.m_name, entry.m_address));
                }
                return fail(
                    context, ExitCode::UsageError,
                    u"Server '%1' is ambiguous (%2). Use '--index <n>' to "
                    "select one."_s.arg(target, labels.join(u", "_s)),
                    QJsonObject{{u"matches"_s, match_array}});
            }
            remove_index = matches.front();
        }

        if (!context.m_args.hasOption(u"yes"_s))
        {
            return fail(
                context, ExitCode::UserActionNeeded,
                u"Removing a server entry requires '--yes' to confirm."_s,
                QJsonObject{{u"server"_s,
                             ServerDetail::serverToJson(
                                 remove_index,
                                 file.m_servers.at(remove_index))}});
        }

        const ServerEntry removed = file.m_servers.takeAt(remove_index);
        if (const auto saved = ServersFile::save(path, file); !saved)
        {
            return fail(context, ExitCode::GeneralFailure, saved.error());
        }

        if (context.m_output->isJson())
        {
            context.m_output->writeJson(QJsonObject{
                {u"instance"_s, instance->id()},
                {u"path"_s, path},
                {u"removed"_s,
                 ServerDetail::serverToJson(remove_index, removed)},
            });
        }
        else
        {
            context.m_output->writeLine(
                u"Removed server '%1' (%2) at index %3."_s.arg(
                    removed.m_name, removed.m_address,
                    QString::number(remove_index)));
        }

        finish(ExitCode::Success);
    }
};

void registerServerCommands(Registry& registry, InstanceList* instances)
{
    registry.addGroup(u"server"_s,
                      u"Manage instance multiplayer server list"_s);
    registry.add(std::make_unique<ServerListCommand>(instances));
    registry.add(std::make_unique<ServerAddCommand>(instances));
    registry.add(std::make_unique<ServerRemoveCommand>(instances));
}

}  // namespace Cli

#include "ServerCommands.moc"
