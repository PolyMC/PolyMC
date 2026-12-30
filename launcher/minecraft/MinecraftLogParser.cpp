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

MessageLevel::Enum guessLevel(QStringView line, MessageLevel::Enum previous,
                              MessageLevel::Enum fallback)
{
    // New style logs from log4j:
    // [12:50:56] [Render thread/INFO]: ...
    // [23Jul2026 18:12:07.877] [main/WARN] [Logger/]: ...
    static const QRegularExpression log4j_re(
        u"^\\[[^\\]]+\\] \\[[^\\]]+/(?<level>[^/\\]]+)\\]"_s);
    if (const auto match = log4j_re.matchView(line); match.hasMatch())
    {
        const auto parsed =
            MessageLevel::getLevel(match.capturedView(u"level"));
        if (parsed != MessageLevel::Unknown)
        {
            return parsed;
        }
    }

    // Old style Forge / JUL logs
    if (line.contains("[INFO]"_L1) || line.contains("[CONFIG]"_L1) ||
        line.contains("[FINE]"_L1) || line.contains("[FINER]"_L1) ||
        line.contains("[FINEST]"_L1))
    {
        return MessageLevel::Info;
    }
    if (line.contains("[SEVERE]"_L1) || line.contains("[STDERR]"_L1))
    {
        return MessageLevel::Error;
    }
    if (line.contains("[WARNING]"_L1))
    {
        return MessageLevel::Warning;
    }
    if (line.contains("[DEBUG]"_L1))
    {
        return MessageLevel::Debug;
    }

    if (line.contains("overwriting existing"_L1))
    {
        return MessageLevel::Fatal;
    }

    if (line.startsWith("Caused by: "_L1) ||
        line.startsWith("Exception in thread"_L1) ||
        line.contains("Exception: "_L1) || line.contains("Throwable: "_L1))
    {
        return MessageLevel::Error;
    }

    // Java class-qualified Exception / Error / Throwable without a trailing
    // colon (e.g. bare "java.lang.NullPointerException")
    static const QRegularExpression exception_re(
        u"([a-zA-Z_$][a-zA-Z\\d_$]*\\.)+[a-zA-Z_$]?[a-zA-Z\\d_$]*"
        "(Exception|Error|Throwable)"_s);
    if (exception_re.matchView(line).hasMatch())
    {
        return MessageLevel::Error;
    }

    if (line.startsWith(u'\t') || line.startsWith(u' '))
    {
        if (previous != MessageLevel::Unknown &&
            previous != MessageLevel::Launcher &&
            previous != MessageLevel::StdOut &&
            previous != MessageLevel::StdErr)
        {
            return previous;
        }
        // Stack frames when no prior structured level is known (supports
        // Java 9+ module/classloader prefixes like
        // "TRANSFORMER/minecraft@1.20.1/net.minecraft...").
        static const QRegularExpression stack_frame_re(
            u"^\\s+at [\\w.$@/-]+\\("_s);
        static const QRegularExpression more_re(
            u"^\\s+\\.\\.\\. \\d+ more$"_s);
        if (stack_frame_re.matchView(line).hasMatch() ||
            more_re.matchView(line).hasMatch())
        {
            return MessageLevel::Error;
        }
    }

    return fallback;
}

PathMatcher logFileMatcher()
{
    return PathMatcher(
        uR"(.*\.log(\.[0-9]*)?(\.gz)?$|crash-.*\.txt|IDMap dump.*\.txt$|ModLoader\.txt(\..*)?$)"_s);
}

}  // namespace MinecraftLogParser
