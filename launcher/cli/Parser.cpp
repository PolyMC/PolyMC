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

#include <QLatin1StringView>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace ParserDetail
{

struct ParserState
{
    ParseResult m_result;
    QString m_group;
    bool m_help = false;
    bool m_version = false;
    bool m_has_launch = false;
    bool m_has_server = false;
    bool m_has_profile = false;
    bool m_has_import = false;
    bool m_after_double_dash = false;
};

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
         u"Import instance from specified zip (local path or URL)"_s, false},
    };
    return opts;
}

const OptionSpec* findLongOption(const QList<OptionSpec>& specs,
                                 const QString& name)
{
    for (const OptionSpec& spec : specs)
    {
        if (spec.m_long_name == name)
        {
            return &spec;
        }
    }
    return nullptr;
}

const OptionSpec* findShortOption(const QList<OptionSpec>& specs, QChar ch)
{
    for (const OptionSpec& spec : specs)
    {
        if (!spec.m_short_name.isNull() && spec.m_short_name == ch)
        {
            return &spec;
        }
    }
    return nullptr;
}

void scanJsonAndQuietFlags(const QStringList& args, qsizetype start,
                           ParseResult& result)
{
    for (qsizetype i = start; i < args.size(); ++i)
    {
        const QString& tok = args.at(i);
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

void setUsageError(ParserState& state, const QString& message)
{
    state.m_result.m_mode = ParseMode::UsageError;
    state.m_result.m_message = message;
}

void storeCommandOption(ParsedCommandArgs& parsed, const OptionSpec& spec,
                        const QString& value)
{
    if (spec.m_value_name.isEmpty())
    {
        if (!parsed.m_options.contains(spec.m_long_name))
        {
            parsed.m_options.insert(spec.m_long_name, {});
        }
        return;
    }

    if (spec.m_repeatable)
    {
        parsed.m_options[spec.m_long_name].append(value);
    }
    else
    {
        parsed.m_options[spec.m_long_name] = {value};
    }
}

bool applyGlobalOrGuiOption(ParserState& state, const QString& name,
                            const QString& value)
{
    if (name == "dir"_L1)
    {
        state.m_result.m_dir = value;
        return true;
    }
    if (name == "json"_L1)
    {
        state.m_result.m_json = true;
        return true;
    }
    if (name == "quiet"_L1)
    {
        state.m_result.m_quiet = true;
        return true;
    }
    if (name == "help"_L1)
    {
        state.m_help = true;
        return true;
    }
    if (name == "version"_L1)
    {
        state.m_version = true;
        return true;
    }
    if (name == "launch"_L1)
    {
        state.m_has_launch = true;
        state.m_result.m_launch_instance = value;
        return true;
    }
    if (name == "server"_L1)
    {
        state.m_has_server = true;
        state.m_result.m_server = value;
        return true;
    }
    if (name == "profile"_L1)
    {
        state.m_has_profile = true;
        state.m_result.m_profile = value;
        return true;
    }
    if (name == "import"_L1)
    {
        state.m_has_import = true;
        state.m_result.m_import_path = value;
        return true;
    }
    return false;
}

QString formatUnknownOptionError(const QString& opt, const ParserState& state)
{
    if (state.m_result.m_command)
    {
        return u"Unknown option '%1' for '%2'."_s.arg(
            opt, state.m_result.m_command->fullName());
    }
    if (!state.m_group.isEmpty())
    {
        return u"Unknown option '%1' for '%2'."_s.arg(opt, state.m_group);
    }
    return u"Unknown option '%1'."_s.arg(opt);
}

bool consumeLongOption(const QStringList& args, qsizetype& index,
                       const QList<OptionSpec>* cmdopts, bool allowgui,
                       ParserState& state)
{
    const QString& token = args.at(index);
    const qsizetype eq_pos = token.indexOf(u'=');
    const bool has_eq = (eq_pos != -1);
    const QString name =
        has_eq ? token.mid(2, eq_pos - 2) : token.mid(2);
    const QString eq_val = has_eq ? token.mid(eq_pos + 1) : QString();

    const OptionSpec* spec = nullptr;
    bool is_cmd_opt = false;
    if (cmdopts)
    {
        spec = findLongOption(*cmdopts, name);
        is_cmd_opt = (spec != nullptr);
    }
    if (!spec)
    {
        spec = findLongOption(globalOptions(), name);
    }
    if (!spec && allowgui)
    {
        spec = findLongOption(guiOptions(), name);
    }

    if (!spec)
    {
        setUsageError(state,
                      formatUnknownOptionError(u"--"_s + name, state));
        return false;
    }

    const bool takes_value = !spec->m_value_name.isEmpty();
    QString value;
    if (!takes_value)
    {
        if (has_eq)
        {
            setUsageError(state,
                          u"Option '--%1' does not take a value."_s.arg(name));
            return false;
        }
    }
    else if (has_eq)
    {
        value = eq_val;
    }
    else if (index + 1 < args.size())
    {
        ++index;
        value = args.at(index);
    }
    else
    {
        setUsageError(state, u"Option '--%1' requires a value."_s.arg(name));
        return false;
    }

    if (is_cmd_opt)
    {
        storeCommandOption(state.m_result.m_command_args, *spec, value);
    }
    else
    {
        applyGlobalOrGuiOption(state, spec->m_long_name, value);
    }
    return true;
}

bool consumeShortOption(const QStringList& args, qsizetype& index,
                        const QList<OptionSpec>* cmdopts, bool allowgui,
                        ParserState& state)
{
    const QString& token = args.at(index);
    for (qsizetype k = 1; k < token.size(); ++k)
    {
        const QChar ch = token.at(k);
        const OptionSpec* spec = nullptr;
        bool is_cmd_opt = false;
        if (cmdopts)
        {
            spec = findShortOption(*cmdopts, ch);
            is_cmd_opt = (spec != nullptr);
        }
        if (!spec)
        {
            spec = findShortOption(globalOptions(), ch);
        }
        if (!spec && allowgui)
        {
            spec = findShortOption(guiOptions(), ch);
        }

        if (!spec)
        {
            setUsageError(state,
                          formatUnknownOptionError(u"-"_s + QString(ch),
                                                   state));
            return false;
        }

        const bool takes_value = !spec->m_value_name.isEmpty();
        QString value;
        if (takes_value)
        {
            if (k + 1 < token.size())
            {
                value = token.mid(k + 1);
            }
            else if (index + 1 < args.size())
            {
                ++index;
                value = args.at(index);
            }
            else
            {
                setUsageError(
                    state, u"Option '-%1' requires a value."_s.arg(QString(ch)));
                return false;
            }
            if (is_cmd_opt)
            {
                storeCommandOption(state.m_result.m_command_args, *spec, value);
            }
            else
            {
                applyGlobalOrGuiOption(state, spec->m_long_name, value);
            }
            return true;
        }

        if (is_cmd_opt)
        {
            storeCommandOption(state.m_result.m_command_args, *spec, {});
        }
        else
        {
            applyGlobalOrGuiOption(state, spec->m_long_name, {});
        }
    }
    return true;
}

bool handlePositional(const QString& token, const Registry& registry,
                      ParserState& state)
{
    if (state.m_result.m_command)
    {
        state.m_result.m_command_args.m_positional.append(token);
        return true;
    }

    if (state.m_group.isEmpty())
    {
        if (state.m_has_launch || state.m_has_server || state.m_has_profile ||
            state.m_has_import)
        {
            setUsageError(
                state,
                u"Cannot combine GUI launch/import options with command '%1'."_s
                    .arg(token));
            return false;
        }
        if (!registry.hasGroup(token))
        {
            setUsageError(
                state,
                u"Unknown command '%1'. Run 'polymc --help' for usage."_s.arg(
                    token));
            return false;
        }
        state.m_group = token;
        state.m_result.m_command = registry.findStandalone(token);
        return true;
    }

    Command* cmd = registry.find(state.m_group, token);
    if (!cmd)
    {
        setUsageError(
            state,
            u"Unknown action '%1' for '%2'. Run 'polymc %2 --help' for "
            "available actions."_s.arg(token, state.m_group));
        return false;
    }
    state.m_result.m_command = cmd;
    return true;
}

void validateCommandArgs(const Command& command, ParserState& state)
{
    const QList<ArgSpec> specs = command.arguments();
    const QStringList& positional = state.m_result.m_command_args.m_positional;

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
        setUsageError(state,
                      u"Missing required argument '<%1>' for '%2'."_s.arg(
                          missing, command.fullName()));
        return;
    }

    if (!has_variadic && positional.size() > specs.size())
    {
        const QString& extra = positional.at(specs.size());
        setUsageError(state,
                      u"Unexpected argument '%1' for '%2'."_s.arg(
                          extra, command.fullName()));
        return;
    }

    state.m_result.m_mode = ParseMode::Command;
}

void finalize(const Registry& registry, ParserState& state)
{
    if (state.m_help)
    {
        state.m_result.m_mode = ParseMode::Help;
        if (state.m_result.m_command)
        {
            state.m_result.m_message =
                Parser::formatCommandHelp(*state.m_result.m_command);
        }
        else if (!state.m_group.isEmpty())
        {
            state.m_result.m_message =
                Parser::formatGroupHelp(registry, state.m_group);
        }
        else
        {
            state.m_result.m_message = Parser::formatGeneralHelp(registry);
        }
        return;
    }

    if (state.m_version)
    {
        state.m_result.m_mode = ParseMode::Version;
        state.m_result.m_message = Parser::formatVersion();
        return;
    }

    if (state.m_result.m_command)
    {
        validateCommandArgs(*state.m_result.m_command, state);
        return;
    }

    if (!state.m_group.isEmpty())
    {
        setUsageError(
            state,
            u"Missing action for '%1'. Run 'polymc %1 --help' for available "
            "actions."_s.arg(state.m_group));
        return;
    }

    if ((state.m_has_server || state.m_has_profile) &&
        (!state.m_has_launch || state.m_result.m_launch_instance.isEmpty()))
    {
        setUsageError(
            state,
            u"--server and --profile can only be used in combination with "
            "--launch."_s);
        return;
    }

    state.m_result.m_mode = ParseMode::Gui;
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

bool isQtValueFlag(const QString& flag)
{
    return flag == "-platform"_L1 || flag == "-platformpluginpath"_L1 ||
           flag == "-platformtheme"_L1 || flag == "-style"_L1 ||
           flag == "-stylesheet"_L1 || flag == "-qwindowgeometry"_L1 ||
           flag == "-qwindowtitle"_L1 || flag == "-qwindowicon"_L1 ||
           flag == "-session"_L1 || flag == "-display"_L1 ||
           flag == "-geometry"_L1 || flag == "-title"_L1 ||
           flag == "-icon"_L1 || flag == "-qmljsdebugger"_L1;
}

bool isQtBoolFlag(const QString& flag)
{
    return flag == "-reverse"_L1 || flag == "-widgetcount"_L1 ||
           flag == "-nograb"_L1 || flag == "-dograb"_L1 || flag == "-sync"_L1;
}

QStringList stripQtArguments(int argc, char* argv[])
{
    QStringList filtered;
    if (argc <= 0 || !argv)
    {
        return filtered;
    }
    filtered.append(QString::fromLocal8Bit(argv[0]));

    bool after_double_dash = false;
    for (int i = 1; i < argc; ++i)
    {
        if (!argv[i])
        {
            continue;
        }
        const QString tok = QString::fromLocal8Bit(argv[i]);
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

        if (isQtValueFlag(flag_name))
        {
            if (eq_pos == -1 && i + 1 < argc)
            {
                ++i;
            }
            continue;
        }
        if (eq_pos == -1 && isQtBoolFlag(flag_name))
        {
            continue;
        }
        filtered.append(tok);
    }
    return filtered;
}

}  // namespace ParserDetail

ParseResult Parser::parse(const QStringList& args, const Registry& registry)
{
    ParserDetail::ParserState state;
    QList<OptionSpec> current_cmd_opts;

    for (qsizetype i = 1; i < args.size(); ++i)
    {
        const QString& token = args.at(i);
        if (!state.m_after_double_dash && token == "--"_L1)
        {
            state.m_after_double_dash = true;
            continue;
        }

        if (!state.m_after_double_dash && token.startsWith(u'-') &&
            token.size() > 1)
        {
            const QList<OptionSpec>* cmd_opts = nullptr;
            if (state.m_result.m_command)
            {
                cmd_opts = &current_cmd_opts;
            }
            const bool allow_gui = state.m_group.isEmpty();

            const bool ok =
                token.startsWith("--"_L1)
                    ? ParserDetail::consumeLongOption(args, i, cmd_opts,
                                                      allow_gui, state)
                    : ParserDetail::consumeShortOption(args, i, cmd_opts,
                                                       allow_gui, state);
            if (!ok)
            {
                ParserDetail::scanJsonAndQuietFlags(args, i + 1,
                                                    state.m_result);
                return state.m_result;
            }
            continue;
        }

        const Command* prev_cmd = state.m_result.m_command;
        if (!ParserDetail::handlePositional(token, registry, state))
        {
            ParserDetail::scanJsonAndQuietFlags(args, i + 1, state.m_result);
            return state.m_result;
        }
        if (state.m_result.m_command && state.m_result.m_command != prev_cmd)
        {
            current_cmd_opts = state.m_result.m_command->options();
        }
    }

    ParserDetail::finalize(registry, state);
    return state.m_result;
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

bool wantsOffscreenPlatform(int argc, char* argv[], const Registry& registry)
{
    const QStringList filtered = ParserDetail::stripQtArguments(argc, argv);
    const ParseResult parsed = Parser::parse(filtered, registry);
    return parsed.m_mode != ParseMode::Gui;
}

}  // namespace Cli
