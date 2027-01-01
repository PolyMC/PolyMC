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

#include "cli/Command.h"

#include <QString>
#include <QStringList>

namespace Cli
{

class Registry;

enum class ParseMode
{
    Gui,
    Command,
    Help,
    Version,
    UsageError,
};

struct ParseResult
{
    ParseMode m_mode = ParseMode::Gui;

    QString m_dir;
    bool m_json = false;
    bool m_quiet = false;

    QString m_launch_instance;
    QString m_server;
    QString m_profile;
    QString m_import_path;

    Command* m_command = nullptr;
    ParsedCommandArgs m_command_args;

    QString m_message;
};

class Parser
{
public:
    [[nodiscard]] static ParseResult parse(const QStringList& args,
                                           const Registry& registry);

    [[nodiscard]] static QString formatGeneralHelp(const Registry& registry);
    [[nodiscard]] static QString formatGroupHelp(const Registry& registry,
                                                 const QString& group);
    [[nodiscard]] static QString formatCommandHelp(const Command& command);
    [[nodiscard]] static QString formatVersion();
};

[[nodiscard]] bool wantsOffscreenPlatform(const QStringList& args,
                                          const Registry& registry);
[[nodiscard]] bool wantsOffscreenPlatform(int argc, char* argv[],
                                          const Registry& registry);

}  // namespace Cli
