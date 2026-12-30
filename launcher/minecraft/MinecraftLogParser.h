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

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringView>

#include <memory>

#include "MessageLevel.h"
#include "PathMatcher.h"

class QXmlStreamReader;

namespace MinecraftLogParser
{

struct Event
{
    QString m_logger;
    QString m_thread;
    QString m_level_text;
    MessageLevel::Enum m_level = MessageLevel::Unknown;
    QDateTime m_timestamp;
    QString m_message;
    QString m_throwable;
};

struct Item
{
    enum class Kind
    {
        PlainText,
        Event
    };

    Kind m_kind = Kind::PlainText;
    QString m_text;
    MinecraftLogParser::Event m_event;
};

struct FormattedLine
{
    MessageLevel::Enum m_level = MessageLevel::Unknown;
    QString m_text;
};

class LogParser
{
public:
    LogParser();
    ~LogParser();
    LogParser(const LogParser&) = delete;
    LogParser& operator=(const LogParser&) = delete;
    LogParser(LogParser&&) noexcept;
    LogParser& operator=(LogParser&&) noexcept;

    void feedLine(QStringView line, QList<Item>& out);
    void flush(QList<Item>& out);
    void clear();

    [[nodiscard]] bool hasPendingData() const noexcept
    {
        return m_in_event;
    }

private:
    enum class Field
    {
        None,
        Message,
        Throwable
    };

    enum class StepStatus
    {
        Incomplete,
        Complete,
        Failed
    };

    StepStatus consumeChunk(QStringView chunk, bool prependnl,
                            qsizetype& consumed);
    bool parseEventAttributes();

    std::unique_ptr<QXmlStreamReader> m_reader;
    QString m_raw;
    Event m_event;
    qint64 m_fed_chars = 0;
    int m_depth = 0;
    Field m_field = Field::None;
    bool m_in_event = false;
    bool m_has_message = false;
};

void formatEvent(const Event& event, QList<FormattedLine>& out);

[[nodiscard]] MessageLevel::Enum guessLevel(
    QStringView line, MessageLevel::Enum previous,
    MessageLevel::Enum fallback = MessageLevel::Unknown);
PathMatcher logFileMatcher();

}  // namespace MinecraftLogParser

Q_DECLARE_TYPEINFO(MinecraftLogParser::Event, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(MinecraftLogParser::Item, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(MinecraftLogParser::FormattedLine, Q_RELOCATABLE_TYPE);
