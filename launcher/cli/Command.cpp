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

#include "cli/Command.h"
#include "cli/Output.h"

#include <QJsonObject>

using namespace Qt::StringLiterals;

namespace Cli
{

bool ParsedCommandArgs::hasOption(const QString& name) const
{
    return m_options.contains(name);
}

QString ParsedCommandArgs::optionValue(const QString& name,
                                       const QString& fallback) const
{
    const auto it = m_options.constFind(name);
    if (it == m_options.constEnd() || it.value().isEmpty())
    {
        return fallback;
    }
    return it.value().last();
}

QStringList ParsedCommandArgs::optionValues(const QString& name) const
{
    return m_options.value(name);
}

Command::Command(QObject* parent) : QObject(parent)
{
}

QString Command::action() const
{
    return {};
}

QString Command::description() const
{
    return {};
}

QList<ArgSpec> Command::arguments() const
{
    return {};
}

QList<OptionSpec> Command::options() const
{
    return {};
}

bool Command::changesData(const ParsedCommandArgs& args) const noexcept
{
    Q_UNUSED(args);
    return changesData();
}

bool Command::needsLauncherSubsystems() const noexcept
{
    return true;
}

bool Command::supportsForwarding() const noexcept
{
    return false;
}

bool Command::supportsForwarding(const ParsedCommandArgs& args) const noexcept
{
    Q_UNUSED(args);
    return supportsForwarding();
}

bool Command::handleAlreadyRunning(const Context& context, ExitCode& out_code)
{
    Q_UNUSED(context);
    Q_UNUSED(out_code);
    return false;
}

std::optional<ApplicationMessage> Command::buildForwardMessage(
    const Context& context) const
{
    Q_UNUSED(context);
    return std::nullopt;
}

void Command::onForwarded(const Context& context,
                          const ApplicationMessage& message) const
{
    if (!context.m_output)
    {
        return;
    }
    if (context.m_output->isJson())
    {
        QJsonObject obj;
        obj.insert(u"forwarded"_s, true);
        obj.insert(u"command"_s, message.command);
        context.m_output->writeJson(obj);
    }
    else
    {
        context.m_output->writeLine(
            u"Forwarded '%1' to running PolyMC instance."_s.arg(
                message.command));
    }
}

QString Command::fullName() const
{
    const QString act = action();
    if (act.isEmpty())
    {
        return group();
    }
    return group() + u' ' + act;
}

void Command::finish(ExitCode code)
{
    if (m_finished)
    {
        return;
    }
    m_finished = true;
    Q_EMIT finished(code);
}

}  // namespace Cli
