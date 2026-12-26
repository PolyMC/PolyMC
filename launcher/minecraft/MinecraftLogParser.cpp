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

#include "MinecraftLogParser.h"

#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace MinecraftLogParser
{

MessageLevel::Enum guessLevel(const QString& line, MessageLevel::Enum level)
{
    static const QRegularExpression re(
        u"\\[(?<timestamp>[0-9:]+)\\] \\[[^/]+/(?<level>[^\\]]+)\\]"_s);
    const auto match = re.match(line);
    if (match.hasMatch())
    {
        // New style logs from log4j
        const QString level_name = match.captured(u"level"_s);
        if (level_name == "INFO"_L1)
        {
            level = MessageLevel::Message;
        }
        if (level_name == "WARN"_L1)
        {
            level = MessageLevel::Warning;
        }
        if (level_name == "ERROR"_L1)
        {
            level = MessageLevel::Error;
        }
        if (level_name == "FATAL"_L1)
        {
            level = MessageLevel::Fatal;
        }
        if (level_name == "TRACE"_L1 || level_name == "DEBUG"_L1)
        {
            level = MessageLevel::Debug;
        }
    }
    else
    {
        // Old style forge logs
        if (line.contains(u"[INFO]"_s) || line.contains(u"[CONFIG]"_s) ||
            line.contains(u"[FINE]"_s) || line.contains(u"[FINER]"_s) ||
            line.contains(u"[FINEST]"_s))
        {
            level = MessageLevel::Message;
        }
        if (line.contains(u"[SEVERE]"_s) || line.contains(u"[STDERR]"_s))
        {
            level = MessageLevel::Error;
        }
        if (line.contains(u"[WARNING]"_s))
        {
            level = MessageLevel::Warning;
        }
        if (line.contains(u"[DEBUG]"_s))
        {
            level = MessageLevel::Debug;
        }
    }
    if (line.contains(u"overwriting existing"_s))
    {
        return MessageLevel::Fatal;
    }

    // NOTE: this diverges from the real regexp. no unicode, the first section
    // is + instead of *
    static const QString java_symbol =
        u"([a-zA-Z_$][a-zA-Z\\d_$]*\\.)+[a-zA-Z_$][a-zA-Z\\d_$]*"_s;
    static const QRegularExpression at_java_symbol_re(u"\\s+at "_s +
                                                      java_symbol);
    static const QRegularExpression caused_by_re(u"Caused by: "_s +
                                                 java_symbol);
    static const QRegularExpression exception_re(
        u"([a-zA-Z_$][a-zA-Z\\d_$]*\\.)+[a-zA-Z_$]?[a-zA-Z\\d_$]*"
        "(Exception|Error|Throwable)"_s);
    static const QRegularExpression more_re(u"\\.\\.\\. \\d+ more$"_s);
    if (line.contains(u"Exception in thread"_s) ||
        line.contains(at_java_symbol_re) || line.contains(caused_by_re) ||
        line.contains(exception_re) || line.contains(more_re))
    {
        return MessageLevel::Error;
    }
    return level;
}

PathMatcher logFileMatcher()
{
    return PathMatcher(
        uR"(.*\.log(\.[0-9]*)?(\.gz)?$|crash-.*\.txt|IDMap dump.*\.txt$|ModLoader\.txt(\..*)?$)"_s);
}

}  // namespace MinecraftLogParser
