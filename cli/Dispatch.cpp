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

#include "Dispatch.h"
#include "CliRuntime.h"

#include "BuildConfig.h"

#include <QJsonObject>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace
{

using CommandFn = int (*)(Runtime&, const QStringList&);

struct CommandEntry
{
    QLatin1StringView name;
    QLatin1StringView usage;
    QLatin1StringView summary;
    CommandFn run;
};

constexpr CommandEntry k_commands[] = {
    {"gui"_L1, "gui [args...]"_L1, "Launch the PolyMC GUI"_L1, &cmdGui},
    {"info"_L1, "info"_L1, "Show launcher version and data directory"_L1,
     &cmdInfo},
    {"list"_L1, "list [--group <name>]"_L1, "List installed instances"_L1,
     &cmdList},
    {"create"_L1,
     "create <name> --mc <ver> [--loader <name>] [--loader-version <ver>] [--group <name>]"_L1,
     "Create a vanilla or modded instance"_L1, &cmdCreate},
    {"copy"_L1, "copy <source> <name> [--no-saves] [--keep-playtime]"_L1,
     "Copy an existing instance"_L1, &cmdCopy},
    {"delete"_L1, "delete <instance> [--permanent]"_L1, "Delete an instance"_L1,
     &cmdDelete},
    {"account"_L1, "account <list|add-offline|add-microsoft|set-default|remove> ..."_L1,
     "Manage accounts"_L1, &cmdAccount},
    {"fetch"_L1,
     "fetch <url|modrinth:slug[@ver]|curseforge:id|slug[@ver]> -o <file>"_L1,
     "Download a modpack archive to disk"_L1, &cmdFetch},
    {"import"_L1,
     "import <archive> [--name <name>] [--group <name>] [--update <instance>] [--allow-blocked] [--fetch-cf-key]"_L1,
     "Import or update a local MultiMC, Modrinth, or CurseForge archive"_L1,
     &cmdImport},
    {"install"_L1,
     "install <source> [--name <name>] [--group <name>] [--allow-blocked] [--fetch-cf-key]"_L1,
     "Fetch and import a modpack (re-entrant fetch -> import)"_L1, &cmdInstall},
    {"update"_L1,
     "update <instance> <source> [--allow-blocked] [--fetch-cf-key]"_L1,
     "Update an existing instance from a modpack source (preserves saves)"_L1,
     &cmdUpdate},
    {"launch"_L1,
     "launch <instance> [--profile <acc>] [--server <addr>] [--offline] [--offline-name <name>] [--demo]"_L1,
     "Launch an instance headlessly"_L1, &cmdLaunch},
};

const CommandEntry* findCommand(QStringView name) noexcept
{
    for (const CommandEntry& entry : k_commands)
    {
        if (entry.name == name)
        {
            return &entry;
        }
    }
    return nullptr;
}

void printHelp(Runtime& rt)
{
    rt.printLine(u"Usage: polymc [global options] <command> [options]"_s);
    rt.printLine(u""_s);
    rt.printLine(u"Global options:"_s);
    rt.printLine(u"  -d, --dir <path>    Use <path> as the PolyMC data folder"_s);
    rt.printLine(u"  --json              Format output as JSON"_s);
    rt.printLine(u"  -q, --quiet         Suppress non-error output"_s);
    rt.printLine(u"  -h, --help          Show this help text"_s);
    rt.printLine(u"  -v, --version       Show launcher version"_s);
    rt.printLine(u""_s);
    rt.printLine(u"Commands:"_s);
    for (const CommandEntry& entry : k_commands)
    {
        const QString name = QString::fromLatin1(entry.name);
        const QString padded = name.leftJustified(10, u' ');
        rt.printLine(u"  %1  %2"_s.arg(padded, QString::fromLatin1(entry.summary)));
    }
}

void printCommandHelp(Runtime& rt, const CommandEntry& entry)
{
    rt.printLine(
        u"Usage: polymc %1"_s.arg(QString::fromLatin1(entry.usage)));
    rt.printLine(QString::fromLatin1(entry.summary));
}

}  // namespace

int dispatch(Runtime& rt, const QStringList& args)
{
    QStringList positional;
    QString legacy_launch;
    QString legacy_profile;
    QString legacy_server;
    QString legacy_import;
    bool saw_help = false;
    bool saw_version = false;
    bool passthrough = false;

    for (qsizetype i = 0; i < args.size(); ++i)
    {
        const QString& arg = args.at(i);
        if (passthrough)
        {
            positional.append(arg);
            continue;
        }
        // `gui` forwards all trailing flags directly to polymc-qt.
        if (!positional.isEmpty() && positional.first() == "gui"_L1)
        {
            positional.append(arg);
            continue;
        }
        if (arg == "--"_L1)
        {
            passthrough = true;
            continue;
        }
        if (arg == "-d"_L1 || arg == "--dir"_L1)
        {
            if (i + 1 >= args.size())
            {
                return rt.fail(u"Missing value for --dir"_s, 2);
            }
            rt.setDataDir(args.at(++i));
        }
        else if (arg.startsWith("--dir="_L1))
        {
            rt.setDataDir(arg.sliced(6));
        }
        else if (arg == "--json"_L1)
        {
            rt.setJson(true);
        }
        else if (arg == "-q"_L1 || arg == "--quiet"_L1)
        {
            rt.setQuiet(true);
        }
        else if (arg == "-v"_L1 || arg == "--version"_L1)
        {
            saw_version = true;
        }
        else if (arg == "-h"_L1 || arg == "--help"_L1)
        {
            saw_help = true;
        }
        else if (positional.isEmpty() &&
                 (arg == "-l"_L1 || arg == "--launch"_L1))
        {
            if (i + 1 >= args.size())
            {
                return rt.fail(u"Missing value for --launch"_s, 2);
            }
            legacy_launch = args.at(++i);
        }
        else if (positional.isEmpty() &&
                 (arg == "-a"_L1 || arg == "--profile"_L1))
        {
            if (i + 1 >= args.size())
            {
                return rt.fail(u"Missing value for --profile"_s, 2);
            }
            legacy_profile = args.at(++i);
        }
        else if (positional.isEmpty() &&
                 (arg == "-s"_L1 || arg == "--server"_L1))
        {
            if (i + 1 >= args.size())
            {
                return rt.fail(u"Missing value for --server"_s, 2);
            }
            legacy_server = args.at(++i);
        }
        else if (positional.isEmpty() &&
                 (arg == "-I"_L1 || arg == "--import"_L1))
        {
            if (i + 1 >= args.size())
            {
                return rt.fail(u"Missing value for --import"_s, 2);
            }
            legacy_import = args.at(++i);
        }
        else
        {
            positional.append(arg);
        }
    }

    if (saw_version && positional.isEmpty())
    {
        const QString version = u"%1 %2"_s.arg(
            QString::fromUtf8(BuildConfig.LAUNCHER_DISPLAYNAME),
            QString::fromUtf8(BuildConfig.printableVersionString()));
        if (rt.json())
        {
            QJsonObject obj;
            obj[u"name"_s] = QString::fromUtf8(BuildConfig.LAUNCHER_DISPLAYNAME);
            obj[u"version"_s] = QString::fromUtf8(BuildConfig.printableVersionString());
            rt.printJson(obj);
        }
        else
        {
            rt.printLine(version);
        }
        return 0;
    }

    // Re-entrant shorthand handling for legacy flags (-l / -I).
    if (!legacy_launch.isEmpty())
    {
        QStringList fwd = {u"launch"_s, legacy_launch};
        if (!legacy_profile.isEmpty())
        {
            fwd << u"--profile"_s << legacy_profile;
        }
        if (!legacy_server.isEmpty())
        {
            fwd << u"--server"_s << legacy_server;
        }
        return dispatch(rt, fwd);
    }
    if (!legacy_import.isEmpty())
    {
        return dispatch(rt, {u"install"_s, legacy_import});
    }

    if (positional.isEmpty() || (saw_help && positional.first() == "help"_L1))
    {
        printHelp(rt);
        return 0;
    }

    const QString& cmd_name = positional.first();
    if (cmd_name == "help"_L1)
    {
        if (positional.size() > 1)
        {
            if (const CommandEntry* target = findCommand(positional.at(1)))
            {
                printCommandHelp(rt, *target);
                return 0;
            }
            return rt.fail(u"Unknown command: %1"_s.arg(positional.at(1)), 2);
        }
        printHelp(rt);
        return 0;
    }

    const CommandEntry* entry = findCommand(cmd_name);
    if (!entry)
    {
        return rt.fail(
            u"Unknown command: %1 (run 'polymc --help')"_s.arg(cmd_name), 2);
    }

    if (saw_help)
    {
        printCommandHelp(rt, *entry);
        return 0;
    }

    return entry->run(rt, positional.sliced(1));
}

}  // namespace Cli
