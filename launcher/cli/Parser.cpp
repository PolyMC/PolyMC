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

#include "cli/Parser.h"

#include "BuildConfig.h"
#include "cli/Registry.h"
#include "minecraft/launch/MinecraftServerTarget.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QLatin1StringView>
#include <QSet>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace ParserDetail
{

const QList<OptionSpec>& globalOptions()
{
    static const QList<OptionSpec> opts = {
        {u"dir"_s, u'd', u"directory"_s,
         u"Use a custom path as application root (use '.' for current "
         "directory)"_s,
         false},
        {u"json"_s, QChar(), QString(),
         u"Output machine-readable JSON on stdout"_s, false},
        {u"quiet"_s, u'q', QString(),
         u"Suppress non-error output (JSON results are still printed with "
         "--json)"_s,
         false},
        {u"help"_s, u'h', QString(), u"Display help text and exit"_s, false},
        {u"version"_s, u'v', QString(), u"Display program version and exit"_s,
         false},
    };
    return opts;
}

const QList<OptionSpec>& guiOptions()
{
    static const QList<OptionSpec> opts = {
        {u"launch"_s, u'l', u"instance"_s,
         u"Launch the specified instance (by instance ID)"_s, false},
        {u"server"_s, u's', u"address"_s,
         u"Join the specified server on launch (only valid with --launch)"_s,
         false},
        {u"profile"_s, u'a', u"profile"_s,
         u"Use the account specified by its profile name (only valid with "
         "--launch)"_s,
         false},
        {u"import"_s, u'I', u"file"_s,
         u"Import a modpack from a local path or URL headlessly "
         "(alias for 'modpack import')"_s,
         false},
    };
    return opts;
}

void addOptionSpecs(QCommandLineParser& parser, const QList<OptionSpec>& specs,
                    const QSet<QString>* skip_names = nullptr)
{
    for (const OptionSpec& spec : specs)
    {
        QStringList names;
        if (!spec.m_short_name.isNull())
        {
            const QString short_str(spec.m_short_name);
            if (!skip_names || !skip_names->contains(short_str))
            {
                names.append(short_str);
            }
        }
        if (!spec.m_long_name.isEmpty() &&
            (!skip_names || !skip_names->contains(spec.m_long_name)))
        {
            names.append(spec.m_long_name);
        }
        if (!names.isEmpty())
        {
            parser.addOption(QCommandLineOption(names, spec.m_description,
                                                spec.m_value_name));
        }
    }
}

QSet<QString> configureParser(QCommandLineParser& parser, bool include_gui,
                              const QList<OptionSpec>* cmd_opts = nullptr)
{
    QSet<QString> reserved;
    if (cmd_opts)
    {
        addOptionSpecs(parser, *cmd_opts);
        for (const OptionSpec& spec : *cmd_opts)
        {
            if (!spec.m_short_name.isNull())
            {
                reserved.insert(QString(spec.m_short_name));
            }
            if (!spec.m_long_name.isEmpty())
            {
                reserved.insert(spec.m_long_name);
            }
        }
    }

    QSet<QString> skip = reserved;
    skip.insert(u"help"_s);
    skip.insert(u"h"_s);
    skip.insert(u"version"_s);
    skip.insert(u"v"_s);
    addOptionSpecs(parser, globalOptions(), &skip);

    if (!reserved.contains(u"help"_s) && !reserved.contains(u"h"_s))
    {
        parser.addHelpOption();
    }
    else if (!reserved.contains(u"help"_s))
    {
        parser.addOption(QCommandLineOption(
            {u"help"_s}, u"Display help text and exit"_s));
        if (!reserved.contains(u"help-all"_s))
        {
            parser.addOption(QCommandLineOption(
                {u"help-all"_s},
                u"Displays help, including generic Qt options."_s));
        }
    }

    if (!reserved.contains(u"version"_s) && !reserved.contains(u"v"_s))
    {
        parser.addVersionOption();
    }
    else if (!reserved.contains(u"version"_s))
    {
        parser.addOption(QCommandLineOption(
            {u"version"_s}, u"Display program version and exit"_s));
    }

    if (include_gui)
    {
        addOptionSpecs(parser, guiOptions());
    }
    return reserved;
}

void scanJsonAndQuiet(const QStringList& tokens, ParseResult& result)
{
    for (const QString& tok : tokens)
    {
        if (tok == "--"_L1)
        {
            break;
        }
        if (tok == "--json"_L1)
        {
            result.m_json = true;
        }
        else if (tok == "--quiet"_L1 || tok == "-q"_L1)
        {
            result.m_quiet = true;
        }
    }
}

ParseResult makeUsageError(const QString& message, bool json, bool quiet,
                           const QStringList& tail_tokens = {})
{
    ParseResult result;
    result.m_mode = ParseMode::UsageError;
    result.m_message = message;
    result.m_json = json;
    result.m_quiet = quiet;
    scanJsonAndQuiet(tail_tokens, result);
    return result;
}

void validateCommandArgs(const Command& command, ParseResult& result)
{
    const QList<ArgSpec> specs = command.arguments();
    const QStringList& positional = result.m_command_args.m_positional;

    qsizetype required_count = 0;
    bool has_variadic = false;
    for (const ArgSpec& spec : specs)
    {
        if (spec.m_required)
        {
            ++required_count;
        }
        if (spec.m_variadic)
        {
            has_variadic = true;
        }
    }

    if (positional.size() < required_count)
    {
        const QString& missing = specs.at(positional.size()).m_name;
        result.m_mode = ParseMode::UsageError;
        result.m_message =
            u"Missing required argument '<%1>' for '%2'."_s.arg(
                missing, command.fullName());
        return;
    }

    if (!has_variadic && positional.size() > specs.size())
    {
        const QString& extra = positional.at(specs.size());
        result.m_mode = ParseMode::UsageError;
        result.m_message = u"Unexpected argument '%1' for '%2'."_s.arg(
            extra, command.fullName());
        return;
    }

    result.m_mode = ParseMode::Command;
}

QString formatOptionLabel(const OptionSpec& spec)
{
    QString label;
    if (!spec.m_short_name.isNull())
    {
        label = u"-%1, --%2"_s.arg(QString(spec.m_short_name), spec.m_long_name);
    }
    else
    {
        label = u"--%1"_s.arg(spec.m_long_name);
    }
    if (!spec.m_value_name.isEmpty())
    {
        label += u" <%1>"_s.arg(spec.m_value_name);
    }
    return label;
}

void appendOptionSection(QStringList& lines, const QString& heading,
                         const QList<OptionSpec>& specs)
{
    if (specs.isEmpty())
    {
        return;
    }

    QStringList labels;
    labels.reserve(specs.size());
    qsizetype max_width = 0;
    for (const OptionSpec& spec : specs)
    {
        const QString label = formatOptionLabel(spec);
        max_width = qMax(max_width, label.size());
        labels.append(label);
    }

    lines.append(heading);
    for (qsizetype i = 0; i < specs.size(); ++i)
    {
        const QString pad(max_width - labels.at(i).size() + 2, u' ');
        lines.append(u"  "_s + labels.at(i) + pad + specs.at(i).m_description);
    }
}

QString formatQtOptionsNote()
{
    return u"\nQt options:\n"
           "  -platform <platformName[:options]>  Specify the Qt Platform "
           "Abstraction (QPA) plugin\n"
           "  -platformpluginpath <path>          Specify the path to platform "
           "plugins\n"
           "  -platformtheme <platformTheme>      Specify the platform theme\n"
           "  -plugin <plugin>                    Specify additional plugins "
           "to load\n"
           "  -style <style>                      Set the application GUI "
           "style\n"
           "  -stylesheet <file>                  Set the application style "
           "sheet\n"
           "  -reverse                            Set layout direction to "
           "right-to-left\n"
           "  -qmljsdebugger <value>              Activate the QML/JS "
           "debugger"_s;
}

bool isQtValueFlag(const QString& flag)
{
    return flag == "-platform"_L1 || flag == "-platformpluginpath"_L1 ||
           flag == "-platformtheme"_L1 || flag == "-plugin"_L1 ||
           flag == "-style"_L1 || flag == "-stylesheet"_L1 ||
           flag == "-qwindowgeometry"_L1 || flag == "-qwindowtitle"_L1 ||
           flag == "-qwindowicon"_L1 || flag == "-session"_L1 ||
           flag == "-display"_L1 || flag == "-geometry"_L1 ||
           flag == "-title"_L1 || flag == "-icon"_L1 ||
           flag == "-qmljsdebugger"_L1;
}

bool isQtBoolFlag(const QString& flag)
{
    return flag == "-reverse"_L1 || flag == "-widgetcount"_L1 ||
           flag == "-testability"_L1 || flag == "-qdevel"_L1 ||
           flag == "-qdebug"_L1 || flag == "-nograb"_L1 ||
           flag == "-dograb"_L1 || flag == "-sync"_L1 ||
           flag.startsWith("-psn_"_L1);
}

QStringList stripQtArguments(const QStringList& args)
{
    QStringList filtered;
    if (args.isEmpty())
    {
        return filtered;
    }
    filtered.reserve(args.size());
    filtered.append(args.at(0));

    bool after_double_dash = false;
    for (qsizetype i = 1; i < args.size(); ++i)
    {
        const QString& tok = args.at(i);
        if (after_double_dash)
        {
            filtered.append(tok);
            continue;
        }
        if (tok == "--"_L1)
        {
            after_double_dash = true;
            filtered.append(tok);
            continue;
        }
        if (!tok.startsWith(u'-') || tok.size() <= 1)
        {
            filtered.append(tok);
            continue;
        }

        const QString normalized =
            tok.startsWith("--"_L1) ? tok.mid(1) : tok;
        const qsizetype eq_pos = normalized.indexOf(u'=');
        const QString flag_name =
            (eq_pos != -1) ? normalized.left(eq_pos) : normalized;

        if (eq_pos != -1)
        {
            // Qt only accepts '=' syntax for -style=<val> and -stylesheet=<val>.
            if (flag_name == "-style"_L1 || flag_name == "-stylesheet"_L1)
            {
                continue;
            }
            filtered.append(tok);
            continue;
        }
        if (isQtValueFlag(flag_name))
        {
            const bool requires_next_arg = flag_name == "-style"_L1 ||
                                           flag_name == "-stylesheet"_L1 ||
                                           flag_name == "-session"_L1;
            if (i + 1 < args.size())
            {
                ++i;
                continue;
            }
            if (!requires_next_arg)
            {
                continue;
            }
            filtered.append(tok);
            continue;
        }
        if (isQtBoolFlag(flag_name))
        {
            continue;
        }
        filtered.append(tok);
    }
    return filtered;
}

ParseResult parseGuiResult(const QCommandLineParser& probe,
                           const Registry& registry)
{
    ParseResult result;
    result.m_json = probe.isSet("json"_L1);
    result.m_quiet = probe.isSet("quiet"_L1);
    result.m_dir = probe.value("dir"_L1);

    if (probe.isSet("help-all"_L1))
    {
        result.m_mode = ParseMode::Help;
        result.m_message =
            Parser::formatGeneralHelp(registry) + formatQtOptionsNote();
        return result;
    }
    if (probe.isSet("help"_L1))
    {
        result.m_mode = ParseMode::Help;
        result.m_message = Parser::formatGeneralHelp(registry);
        return result;
    }
    if (probe.isSet("version"_L1))
    {
        result.m_mode = ParseMode::Version;
        result.m_message = Parser::formatVersion();
        return result;
    }

    const bool has_launch = probe.isSet("launch"_L1);
    const bool has_server = probe.isSet("server"_L1);
    const bool has_profile = probe.isSet("profile"_L1);
    const bool has_import = probe.isSet("import"_L1);
    result.m_launch_instance = probe.value("launch"_L1);
    result.m_server = probe.value("server"_L1);
    result.m_profile = probe.value("profile"_L1);
    result.m_import_path = probe.value("import"_L1);

    if ((has_server || has_profile) &&
        (!has_launch || result.m_launch_instance.isEmpty()))
    {
        result.m_mode = ParseMode::UsageError;
        result.m_message =
            u"--server and --profile can only be used in combination with "
            "--launch."_s;
        return result;
    }

    if (has_import && result.m_import_path.trimmed().isEmpty())
    {
        result.m_mode = ParseMode::UsageError;
        result.m_message = u"Option '--import' cannot be empty."_s;
        return result;
    }

    if (has_import && has_launch)
    {
        result.m_mode = ParseMode::UsageError;
        result.m_message = u"Cannot combine --import with --launch."_s;
        return result;
    }

    if (has_server)
    {
        const auto server_res =
            MinecraftServerTarget::parseStrict(result.m_server);
        if (!server_res)
        {
            result.m_mode = ParseMode::UsageError;
            result.m_message =
                u"Invalid --server address: %1"_s.arg(server_res.error());
            return result;
        }
    }

    result.m_mode = ParseMode::Gui;
    return result;
}

struct PreCommandGlobals
{
    bool m_json = false;
    bool m_quiet = false;
    bool m_dir_set = false;
    QString m_dir;
    bool m_help = false;
    bool m_version = false;
};

void collectGlobals(const QCommandLineParser& parser, PreCommandGlobals& out)
{
    if (parser.isSet("json"_L1))
    {
        out.m_json = true;
    }
    if (parser.isSet("quiet"_L1))
    {
        out.m_quiet = true;
    }
    if (parser.isSet("dir"_L1))
    {
        out.m_dir_set = true;
        out.m_dir = parser.value("dir"_L1);
    }
    if (parser.isSet("help"_L1) || parser.isSet("help-all"_L1))
    {
        out.m_help = true;
    }
    if (parser.isSet("version"_L1))
    {
        out.m_version = true;
    }
}

ParseResult parseResolvedCommand(const QStringList& tail_args,
                                 const PreCommandGlobals& pre, Command* command)
{
    QCommandLineParser parser;
    parser.setOptionsAfterPositionalArgumentsMode(
        QCommandLineParser::ParseAsOptions);
    const QList<OptionSpec> cmd_opts = command->options();
    const QSet<QString> reserved = configureParser(parser, false, &cmd_opts);

    const bool ok = parser.parse(tail_args);

    ParseResult result;
    result.m_json = pre.m_json;
    result.m_quiet = pre.m_quiet;
    bool dir_set = pre.m_dir_set;
    if (pre.m_dir_set)
    {
        result.m_dir = pre.m_dir;
    }
    if (!reserved.contains(u"json"_s) && parser.isSet("json"_L1))
    {
        result.m_json = true;
    }
    if (!reserved.contains(u"quiet"_s) && parser.isSet("quiet"_L1))
    {
        result.m_quiet = true;
    }
    if (!reserved.contains(u"dir"_s) && parser.isSet("dir"_L1))
    {
        dir_set = true;
        result.m_dir = parser.value("dir"_L1);
    }

    if (!ok)
    {
        result.m_mode = ParseMode::UsageError;
        result.m_message = parser.errorText();
        return result;
    }

    const bool want_help =
        pre.m_help ||
        (!reserved.contains(u"help"_s) &&
         (parser.isSet("help"_L1) ||
          (!reserved.contains(u"help-all"_s) && parser.isSet("help-all"_L1))));
    if (want_help)
    {
        result.m_mode = ParseMode::Help;
        result.m_message = Parser::formatCommandHelp(*command);
        return result;
    }
    const bool want_version =
        pre.m_version ||
        (!reserved.contains(u"version"_s) && parser.isSet("version"_L1));
    if (want_version)
    {
        result.m_mode = ParseMode::Version;
        result.m_message = Parser::formatVersion();
        return result;
    }

    if (dir_set && result.m_dir.isEmpty())
    {
        result.m_mode = ParseMode::UsageError;
        result.m_message = u"Option '--dir' cannot be empty."_s;
        return result;
    }

    result.m_command_args.m_positional = parser.positionalArguments();

    for (const OptionSpec& spec : cmd_opts)
    {
        if (spec.m_value_name.isEmpty())
        {
            if (parser.isSet(spec.m_long_name))
            {
                result.m_command_args.m_options.insert(spec.m_long_name, {});
            }
        }
        else
        {
            const QStringList vals = parser.values(spec.m_long_name);
            if (!vals.isEmpty())
            {
                if (spec.m_repeatable)
                {
                    result.m_command_args.m_options.insert(spec.m_long_name,
                                                           vals);
                }
                else
                {
                    result.m_command_args.m_options.insert(spec.m_long_name,
                                                           {vals.last()});
                }
            }
        }
    }

    result.m_command = command;
    validateCommandArgs(*command, result);
    return result;
}

}  // namespace ParserDetail

ParseResult Parser::parse(const QStringList& args, const Registry& registry)
{
    if (args.isEmpty())
    {
        return {};
    }

    // Step 1: parse top-level options until the first positional token (group).
    QCommandLineParser probe;
    probe.setOptionsAfterPositionalArgumentsMode(
        QCommandLineParser::ParseAsPositionalArguments);
    ParserDetail::configureParser(probe, true);

    const bool probe_ok = probe.parse(args);
    const QStringList pos = probe.positionalArguments();

    if (!probe_ok)
    {
        return ParserDetail::makeUsageError(
            probe.errorText(), probe.isSet("json"_L1), probe.isSet("quiet"_L1),
            pos);
    }

    if (pos.isEmpty())
    {
        return ParserDetail::parseGuiResult(probe, registry);
    }

    const QString& group = pos.at(0);
    if (probe.isSet("launch"_L1) || probe.isSet("server"_L1) ||
        probe.isSet("profile"_L1) || probe.isSet("import"_L1))
    {
        return ParserDetail::makeUsageError(
            u"Cannot combine GUI launch/import options with command '%1'."_s
                .arg(group),
            probe.isSet("json"_L1), probe.isSet("quiet"_L1), pos.mid(1));
    }

    if (!registry.hasGroup(group))
    {
        return ParserDetail::makeUsageError(
            u"Unknown command '%1'. Run 'polymc --help' for usage."_s.arg(
                group),
            probe.isSet("json"_L1), probe.isSet("quiet"_L1), pos.mid(1));
    }

    ParserDetail::PreCommandGlobals pre;
    ParserDetail::collectGlobals(probe, pre);

    QStringList tail_args;
    Command* command = registry.findStandalone(group);
    if (command)
    {
        tail_args.reserve(pos.size());
        tail_args.append(args.at(0));
        tail_args.append(pos.mid(1));
    }
    else
    {
        // Group with actions: parse global options between group and action.
        QStringList after_group;
        after_group.reserve(pos.size());
        after_group.append(args.at(0));
        after_group.append(pos.mid(1));

        QCommandLineParser action_probe;
        action_probe.setOptionsAfterPositionalArgumentsMode(
            QCommandLineParser::ParseAsPositionalArguments);
        ParserDetail::configureParser(action_probe, false);

        const bool act_ok = action_probe.parse(after_group);
        const QStringList act_pos = action_probe.positionalArguments();
        ParserDetail::collectGlobals(action_probe, pre);

        if (!act_ok)
        {
            return ParserDetail::makeUsageError(
                action_probe.errorText(), pre.m_json, pre.m_quiet, act_pos);
        }

        if (act_pos.isEmpty())
        {
            ParseResult result;
            result.m_json = pre.m_json;
            result.m_quiet = pre.m_quiet;
            if (pre.m_help)
            {
                result.m_mode = ParseMode::Help;
                result.m_message = formatGroupHelp(registry, group);
                return result;
            }
            if (pre.m_version)
            {
                result.m_mode = ParseMode::Version;
                result.m_message = formatVersion();
                return result;
            }
            return ParserDetail::makeUsageError(
                u"Missing action for '%1'. Run 'polymc %1 --help' for "
                "available actions."_s.arg(group),
                pre.m_json, pre.m_quiet);
        }

        const QString& action = act_pos.at(0);
        command = registry.find(group, action);
        if (!command)
        {
            return ParserDetail::makeUsageError(
                u"Unknown action '%1' for '%2'. Run 'polymc %2 --help' for "
                "available actions."_s.arg(action, group),
                pre.m_json, pre.m_quiet, act_pos.mid(1));
        }

        tail_args.reserve(act_pos.size());
        tail_args.append(args.at(0));
        tail_args.append(act_pos.mid(1));
    }

    // Step 2: parse only the tokens after the group and action with this
    // command's options and global options (no legacy -l/-s/-a/-I options).
    return ParserDetail::parseResolvedCommand(tail_args, pre, command);
}

QString Parser::formatGeneralHelp(const Registry& registry)
{
    QStringList lines;
    lines.append(u"Usage: polymc [options]"_s);
    lines.append(
        u"       polymc [global options] <command> [action] [arguments] "
        "[options]"_s);
    lines.append(QString());

    QList<OptionSpec> top_options = ParserDetail::globalOptions();
    top_options.append(ParserDetail::guiOptions());
    ParserDetail::appendOptionSection(lines, u"Options:"_s, top_options);

    const QStringList groups = registry.groups();
    if (!groups.isEmpty())
    {
        lines.append(QString());
        lines.append(u"Commands:"_s);
        qsizetype max_width = 0;
        for (const QString& group : groups)
        {
            max_width = qMax(max_width, group.size());
        }
        for (const QString& group : groups)
        {
            const QString desc = registry.groupDescription(group);
            if (desc.isEmpty())
            {
                lines.append(u"  "_s + group);
            }
            else
            {
                const QString pad(max_width - group.size() + 2, u' ');
                lines.append(u"  "_s + group + pad + desc);
            }
        }
        lines.append(QString());
        lines.append(
            u"Run 'polymc <command> --help' for details on a command."_s);
    }

    return lines.join(u'\n');
}

QString Parser::formatGroupHelp(const Registry& registry, const QString& group)
{
    if (const Command* standalone = registry.findStandalone(group))
    {
        return formatCommandHelp(*standalone);
    }

    QStringList lines;
    lines.append(
        u"Usage: polymc [global options] %1 <action> [arguments] [options]"_s
            .arg(group));

    const QString desc = registry.groupDescription(group);
    if (!desc.isEmpty())
    {
        lines.append(QString());
        lines.append(desc);
    }

    const QList<Command*> actions = registry.actionsInGroup(group);
    if (!actions.isEmpty())
    {
        lines.append(QString());
        lines.append(u"Actions:"_s);
        qsizetype max_width = 0;
        for (const Command* cmd : actions)
        {
            max_width = qMax(max_width, cmd->action().size());
        }
        for (const Command* cmd : actions)
        {
            const QString act = cmd->action();
            const QString pad(max_width - act.size() + 2, u' ');
            lines.append(u"  "_s + act + pad + cmd->summary());
        }
    }

    lines.append(QString());
    ParserDetail::appendOptionSection(lines, u"Global options:"_s,
                                      ParserDetail::globalOptions());
    lines.append(QString());
    lines.append(
        u"Run 'polymc %1 <action> --help' for details on an action."_s.arg(
            group));

    return lines.join(u'\n');
}

QString Parser::formatCommandHelp(const Command& command)
{
    const QList<ArgSpec> args = command.arguments();
    const QList<OptionSpec> opts = command.options();

    QString usage = u"Usage: polymc [global options] "_s + command.fullName();
    for (const ArgSpec& arg : args)
    {
        const QString suffix = arg.m_variadic ? u"..."_s : QString();
        if (arg.m_required)
        {
            usage += u" <%1%2>"_s.arg(arg.m_name, suffix);
        }
        else
        {
            usage += u" [%1%2]"_s.arg(arg.m_name, suffix);
        }
    }
    if (!opts.isEmpty())
    {
        usage += u" [options]"_s;
    }

    QStringList lines;
    lines.append(usage);

    const QString summary = command.summary();
    const QString desc = command.description();
    if (!summary.isEmpty())
    {
        lines.append(QString());
        lines.append(summary);
    }
    if (!desc.isEmpty() && desc != summary)
    {
        lines.append(QString());
        lines.append(desc);
    }

    if (!args.isEmpty())
    {
        lines.append(QString());
        lines.append(u"Arguments:"_s);
        qsizetype max_width = 0;
        for (const ArgSpec& arg : args)
        {
            max_width = qMax(max_width, arg.m_name.size());
        }
        for (const ArgSpec& arg : args)
        {
            const QString pad(max_width - arg.m_name.size() + 2, u' ');
            lines.append(u"  "_s + arg.m_name + pad + arg.m_description);
        }
    }

    if (!opts.isEmpty())
    {
        lines.append(QString());
        ParserDetail::appendOptionSection(lines, u"Options:"_s, opts);
    }

    lines.append(QString());
    ParserDetail::appendOptionSection(lines, u"Global options:"_s,
                                      ParserDetail::globalOptions());

    return lines.join(u'\n');
}

QString Parser::formatVersion()
{
    return BuildConfig.LAUNCHER_DISPLAYNAME + u' ' +
           BuildConfig.printableVersionString();
}

bool wantsOffscreenPlatform(const QStringList& args, const Registry& registry)
{
    const QStringList filtered = ParserDetail::stripQtArguments(args);
    const ParseResult parsed = Parser::parse(filtered, registry);
    return parsed.m_mode != ParseMode::Gui || !parsed.m_import_path.isEmpty();
}

bool wantsOffscreenPlatform(int argc, char* argv[], const Registry& registry)
{
    QStringList args;
    if (argc > 0 && argv)
    {
        args.reserve(argc);
        for (int i = 0; i < argc; ++i)
        {
            if (argv[i])
            {
                args.append(QString::fromLocal8Bit(argv[i]));
            }
        }
    }
    return wantsOffscreenPlatform(args, registry);
}

}  // namespace Cli
