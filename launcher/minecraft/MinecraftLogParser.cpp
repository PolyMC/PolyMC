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

MessageLevel::Enum guessLevel(QStringView line, MessageLevel::Enum level)
{
    static const QRegularExpression re(
        u"\\[(?<timestamp>[0-9:]+)\\] \\[[^/]+/(?<level>[^\\]]+)\\]"_s);
    const auto match = re.matchView(line);
    if (match.hasMatch())
    {
        // New style logs from log4j
        const QStringView level_name = match.capturedView("level"_L1);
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
        if (line.contains("[INFO]"_L1) || line.contains("[CONFIG]"_L1) ||
            line.contains("[FINE]"_L1) || line.contains("[FINER]"_L1) ||
            line.contains("[FINEST]"_L1))
        {
            level = MessageLevel::Message;
        }
        if (line.contains("[SEVERE]"_L1) || line.contains("[STDERR]"_L1))
        {
            level = MessageLevel::Error;
        }
        if (line.contains("[WARNING]"_L1))
        {
            level = MessageLevel::Warning;
        }
        if (line.contains("[DEBUG]"_L1))
        {
            level = MessageLevel::Debug;
        }
    }
    if (line.contains("overwriting existing"_L1))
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
    if (line.contains("Exception in thread"_L1) ||
        at_java_symbol_re.matchView(line).hasMatch() ||
        caused_by_re.matchView(line).hasMatch() ||
        exception_re.matchView(line).hasMatch() ||
        more_re.matchView(line).hasMatch())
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
