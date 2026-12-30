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
#include "Logging.h"

#include <QDebug>
#include <QRegularExpression>
#include <QXmlStreamReader>

#include <type_traits>
#include <utility>

using namespace Qt::StringLiterals;

namespace MinecraftLogParser
{

namespace
{

constexpr auto k_open_tag = "<log4j:event"_L1;
constexpr qsizetype k_max_event_bytes = 256 * 1024;

constexpr qsizetype toSizeType(qint64 value) noexcept
{
    if constexpr (std::is_same_v<qsizetype, qint64>)
    {
        return value;
    }
    else
    {
        return static_cast<qsizetype>(value);
    }
}

qsizetype findEventStart(QStringView text, qsizetype from) noexcept
{
    qsizetype pos = from;
    while (pos < text.size())
    {
        const qsizetype found =
            text.indexOf(k_open_tag, pos, Qt::CaseInsensitive);
        if (found < 0)
        {
            return -1;
        }
        const qsizetype after = found + k_open_tag.size();
        if (after == text.size())
        {
            return found;
        }
        const QChar next = text.at(after);
        if (next.isSpace() || next == u'>' || next == u'/')
        {
            return found;
        }
        pos = after;
    }
    return -1;
}

QStringView sanitizeXml(QStringView xml, QString& scratch)
{
    qsizetype bad = -1;
    for (qsizetype i = 0; i < xml.size(); ++i)
    {
        const char16_t code = xml.at(i).unicode();
        if (code < 0x20 && code != u'\t' && code != u'\n' && code != u'\r')
        {
            bad = i;
            break;
        }
    }
    if (bad < 0)
    {
        return xml;
    }
    scratch.clear();
    scratch.reserve(xml.size());
    scratch.append(xml.first(bad));
    for (qsizetype i = bad; i < xml.size(); ++i)
    {
        const QChar ch = xml.at(i);
        const char16_t code = ch.unicode();
        if (code >= 0x20 || code == u'\t' || code == u'\n' || code == u'\r')
        {
            scratch.append(ch);
        }
    }
    return scratch;
}

QStringView stripTrailingCr(QStringView line) noexcept
{
    if (!line.isEmpty() && line.back() == u'\r')
    {
        return line.first(line.size() - 1);
    }
    return line;
}

void appendSplitLines(QStringView text, MessageLevel::Enum level,
                      QList<FormattedLine>& out)
{
    qsizetype pos = 0;
    while (pos <= text.size())
    {
        const qsizetype nl = text.indexOf(u'\n', pos);
        const QStringView part = stripTrailingCr(
            nl < 0 ? text.sliced(pos) : text.sliced(pos, nl - pos));
        out.append({level, part.toString()});
        if (nl < 0)
        {
            break;
        }
        pos = nl + 1;
    }
}

void emitRawLines(QStringView text, QList<Item>& out)
{
    qsizetype pos = 0;
    while (pos <= text.size())
    {
        const qsizetype nl = text.indexOf(u'\n', pos);
        const QStringView part =
            nl < 0 ? text.sliced(pos) : text.sliced(pos, nl - pos);
        out.append({Item::Kind::PlainText, part.toString(), {}});
        if (nl < 0)
        {
            break;
        }
        pos = nl + 1;
    }
}

QStringView advanceToNextEvent(QStringView text, QList<Item>& out)
{
    if (text.isEmpty())
    {
        return {};
    }
    const qsizetype next_start = findEventStart(text, 0);
    if (next_start < 0)
    {
        if (!text.trimmed().isEmpty())
        {
            out.append({Item::Kind::PlainText, text.toString(), {}});
        }
        return {};
    }
    if (next_start > 0 && !text.first(next_start).trimmed().isEmpty())
    {
        out.append(
            {Item::Kind::PlainText, text.first(next_start).toString(), {}});
    }
    return text.sliced(next_start);
}

}  // namespace

LogParser::LogParser() = default;
LogParser::~LogParser() = default;
LogParser::LogParser(LogParser&&) noexcept = default;
LogParser& LogParser::operator=(LogParser&&) noexcept = default;

void LogParser::clear()
{
    if (m_reader)
    {
        m_reader->clear();
    }
    m_raw.clear();
    m_event = {};
    m_fed_chars = 0;
    m_depth = 0;
    m_field = Field::None;
    m_in_event = false;
    m_has_message = false;
}

void LogParser::flush(QList<Item>& out)
{
    if (!m_in_event)
    {
        return;
    }
    const QString raw = std::move(m_raw);
    clear();
    emitRawLines(raw, out);
}

bool LogParser::parseEventAttributes()
{
    bool has_timestamp = false;
    const auto attrs = m_reader->attributes();
    for (const auto& attr : attrs)
    {
        const QStringView name = attr.name();
        const QStringView value = attr.value().trimmed();
        if (name.compare("logger"_L1, Qt::CaseInsensitive) == 0)
        {
            m_event.m_logger = value.toString();
        }
        else if (name.compare("timestamp"_L1, Qt::CaseInsensitive) == 0)
        {
            bool ok = false;
            const qint64 ms = value.toLongLong(&ok);
            if (!ok)
            {
                return false;
            }
            m_event.m_timestamp = QDateTime::fromMSecsSinceEpoch(ms);
            has_timestamp = true;
        }
        else if (name.compare("level"_L1, Qt::CaseInsensitive) == 0)
        {
            m_event.m_level_text = value.toString();
            m_event.m_level = MessageLevel::getLevel(value);
        }
        else if (name.compare("thread"_L1, Qt::CaseInsensitive) == 0)
        {
            m_event.m_thread = value.toString();
        }
    }

    if (m_event.m_logger.isEmpty() || !has_timestamp)
    {
        return false;
    }
    if (m_event.m_level_text.isEmpty())
    {
        m_event.m_level_text = u"INFO"_s;
        m_event.m_level = MessageLevel::Info;
    }
    return true;
}

LogParser::StepStatus LogParser::consumeChunk(QStringView chunk, bool prependnl,
                                              qsizetype& consumed)
{
    if (!m_reader)
    {
        m_reader = std::make_unique<QXmlStreamReader>();
    }
    if (!m_in_event)
    {
        m_reader->clear();
        m_reader->setNamespaceProcessing(false);
        m_in_event = true;
    }

    if (prependnl)
    {
        m_reader->addData(QStringView(u"\n", 1));
        ++m_fed_chars;
    }
    const qint64 chunk_base = m_fed_chars;
    qint64 depth1_start = m_depth == 1 ? chunk_base : -1;
    if (!chunk.isEmpty())
    {
        m_reader->addData(chunk);
        m_fed_chars += chunk.size();
    }

    while (true)
    {
        const auto token = m_reader->readNext();
        switch (token)
        {
            case QXmlStreamReader::StartElement:
            {
                const QStringView name = m_reader->qualifiedName();
                if (m_depth == 0)
                {
                    if (name.compare("log4j:event"_L1, Qt::CaseInsensitive) !=
                            0 ||
                        !parseEventAttributes())
                    {
                        return StepStatus::Failed;
                    }
                    m_depth = 1;
                    depth1_start = m_reader->characterOffset();
                }
                else
                {
                    if (m_depth == 1)
                    {
                        if (name.compare("log4j:event"_L1,
                                         Qt::CaseInsensitive) == 0)
                        {
                            return StepStatus::Failed;
                        }
                        if (name.compare("log4j:message"_L1,
                                         Qt::CaseInsensitive) == 0)
                        {
                            m_field = Field::Message;
                            m_has_message = true;
                        }
                        else if (name.compare("log4j:throwable"_L1,
                                              Qt::CaseInsensitive) == 0)
                        {
                            m_field = Field::Throwable;
                        }
                    }
                    ++m_depth;
                    depth1_start = -1;
                }
                break;
            }
            case QXmlStreamReader::Characters:
                if (m_field == Field::Message)
                {
                    m_event.m_message.append(m_reader->text());
                }
                else if (m_field == Field::Throwable)
                {
                    m_event.m_throwable.append(m_reader->text());
                }
                else if (m_depth == 1 && !m_reader->isWhitespace())
                {
                    return StepStatus::Failed;
                }
                break;
            case QXmlStreamReader::EndElement:
                if (m_depth == 2)
                {
                    m_field = Field::None;
                    depth1_start = m_reader->characterOffset();
                }
                --m_depth;
                if (m_depth == 0)
                {
                    const qint64 rel = m_reader->characterOffset() - chunk_base;
                    consumed = (rel >= 0 && rel <= chunk.size())
                                   ? toSizeType(rel)
                                   : chunk.size();
                    return StepStatus::Complete;
                }
                break;
            case QXmlStreamReader::Invalid:
                if (m_reader->error() ==
                    QXmlStreamReader::PrematureEndOfDocumentError)
                {
                    if (m_depth == 1 && depth1_start >= chunk_base &&
                        depth1_start <= chunk_base + chunk.size())
                    {
                        const QStringView tail =
                            chunk.sliced(toSizeType(depth1_start - chunk_base))
                                .trimmed();
                        if (!tail.isEmpty() && !tail.startsWith(u'<'))
                        {
                            return StepStatus::Failed;
                        }
                    }
                    return StepStatus::Incomplete;
                }
                return StepStatus::Failed;
            case QXmlStreamReader::EndDocument:
                return StepStatus::Failed;
            default:
                break;
        }
    }
}

void LogParser::feedLine(QStringView line, QList<Item>& out)
{
    if (!m_in_event)
    {
        const qsizetype start = findEventStart(line, 0);
        if (start < 0)
        {
            out.append({Item::Kind::PlainText, line.toString(), {}});
            return;
        }
        if (start > 0 && !line.first(start).trimmed().isEmpty())
        {
            out.append(
                {Item::Kind::PlainText, line.first(start).toString(), {}});
        }
        line = line.sliced(start);
    }
    else if (m_raw.size() + 1 + line.size() > k_max_event_bytes)
    {
        flush(out);
        feedLine(line, out);
        return;
    }

    QString owned;
    QString scratch;
    QStringView current = line;
    while (true)
    {
        const bool continuing = m_in_event;
        const QStringView sanitized = sanitizeXml(current, scratch);
        qsizetype consumed = 0;
        const StepStatus status = consumeChunk(sanitized, continuing, consumed);

        if (status == StepStatus::Incomplete)
        {
            if (!continuing && current.size() > k_max_event_bytes)
            {
                clear();
                out.append({Item::Kind::PlainText, current.toString(), {}});
                return;
            }
            if (continuing)
            {
                m_raw.append(u'\n');
            }
            m_raw.append(current);
            return;
        }

        if (status == StepStatus::Failed)
        {
            qCDebug(lcLaunch)
                << "Invalid Log4j XML event:"
                << (m_reader->hasError() ? m_reader->errorString()
                                         : u"invalid structure"_s);
            if (continuing)
            {
                flush(out);
                current = advanceToNextEvent(current, out);
            }
            else
            {
                clear();
                const qsizetype next_start =
                    findEventStart(current, k_open_tag.size());
                if (next_start < 0)
                {
                    out.append({Item::Kind::PlainText, current.toString(), {}});
                    return;
                }
                out.append({Item::Kind::PlainText,
                            current.first(next_start).toString(), {}});
                current = current.sliced(next_start);
            }
            if (current.isEmpty())
            {
                return;
            }
            continue;
        }

        const bool valid = m_has_message;
        Event finished = std::move(m_event);
        QString raw = std::move(m_raw);
        clear();

        if (valid)
        {
            out.append({Item::Kind::Event, {}, std::move(finished)});
        }
        else
        {
            qCDebug(lcLaunch) << "Log4j XML event missing log4j:Message";
            if (continuing)
            {
                raw.append(u'\n');
                raw.append(sanitized.first(consumed));
                emitRawLines(raw, out);
            }
            else
            {
                out.append({Item::Kind::PlainText,
                            sanitized.first(consumed).toString(), {}});
            }
        }

        if (sanitized.data() == scratch.constData())
        {
            std::swap(owned, scratch);
            current = QStringView(owned).sliced(consumed);
        }
        else
        {
            current = sanitized.sliced(consumed);
        }
        current = advanceToNextEvent(current, out);
        if (current.isEmpty())
        {
            return;
        }
    }
}

void formatEvent(const Event& event, QList<FormattedLine>& out)
{
    const QString time_text = event.m_timestamp.isValid()
                                  ? event.m_timestamp.toString(u"HH:mm:ss"_s)
                                  : QString();
    const QString level_text =
        event.m_level_text.isEmpty() ? u"INFO"_s : event.m_level_text;
    const MessageLevel::Enum base_level =
        event.m_level != MessageLevel::Unknown ? event.m_level
                                               : MessageLevel::Info;

    const QStringView message(event.m_message);
    const qsizetype first_nl = message.indexOf(u'\n');
    const QStringView first_line =
        stripTrailingCr(first_nl < 0 ? message : message.first(first_nl));
    out.append({base_level,
                u"[%1] [%2/%3] [%4]: %5"_s.arg(time_text, event.m_thread,
                                               level_text, event.m_logger,
                                               first_line.toString())});
    if (first_nl >= 0)
    {
        appendSplitLines(message.sliced(first_nl + 1), base_level, out);
    }

    QStringView throwable(event.m_throwable);
    while (!throwable.isEmpty() &&
           (throwable.back() == u'\n' || throwable.back() == u'\r'))
    {
        throwable = throwable.first(throwable.size() - 1);
    }
    if (!throwable.isEmpty())
    {
        const MessageLevel::Enum throwable_level =
            (base_level == MessageLevel::Warning ||
             base_level == MessageLevel::Error ||
             base_level == MessageLevel::Fatal)
                ? base_level
                : MessageLevel::Error;
        appendSplitLines(throwable, throwable_level, out);
    }
}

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
