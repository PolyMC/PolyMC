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

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTest>
#include <QTimeZone>

#include "MessageLevel.h"
#include "minecraft/MinecraftLogParser.h"

using namespace Qt::StringLiterals;

namespace
{

QList<MinecraftLogParser::Item> parseStream(const QStringList& lines,
                                            bool flush = true)
{
    MinecraftLogParser::LogParser parser;
    QList<MinecraftLogParser::Item> items;
    for (const auto& line : lines)
    {
        parser.feedLine(line, items);
    }
    if (flush)
    {
        parser.flush(items);
    }
    return items;
}

QStringList collectMessages(const QStringList& lines)
{
    const auto items = parseStream(lines, false);
    QStringList out;
    for (const auto& item : items)
    {
        if (item.m_kind == MinecraftLogParser::Item::Kind::Event)
        {
            out.append(item.m_event.m_message);
        }
        else
        {
            out.append(item.m_text);
        }
    }
    return out;
}

}  // namespace

class MinecraftLogParserTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void guessLevelTimestampAndFormats()
    {
        using MinecraftLogParser::guessLevel;

        QCOMPARE(guessLevel(u"[21:16:07] [Render thread/INFO]: hello"_s,
                            MessageLevel::Unknown),
                 MessageLevel::Info);
        QCOMPARE(guessLevel(u"[21:16:07] [Server thread/WARN]: short"_s,
                            MessageLevel::Unknown),
                 MessageLevel::Warning);
        QCOMPARE(guessLevel(u"[23Jul2026 18:12:07.877] [main/WARN] "
                            "[Sodium-Workarounds/]: date and millis"_s,
                            MessageLevel::Unknown),
                 MessageLevel::Warning);
        QCOMPARE(guessLevel(u"[25Jul2026 14:10:58.723] [main/ERROR] "
                            "[net.minecraftforge.fml.loading.ModFileParser/"
                            "LOADING]: error"_s,
                            MessageLevel::Unknown),
                 MessageLevel::Error);
        QCOMPARE(guessLevel(u"[12:00:00] [IO/Netty-1/WARN]: slash in thread"_s,
                            MessageLevel::Unknown),
                 MessageLevel::Warning);
        QCOMPARE(guessLevel(u"[12:00:00] [main/TRACE]: trace message"_s,
                            MessageLevel::Unknown),
                 MessageLevel::Debug);
        QCOMPARE(guessLevel(u"[12:00:00] [main/FATAL]: fatal message"_s,
                            MessageLevel::Unknown),
                 MessageLevel::Fatal);

        // Modern INFO lines mentioning "overwriting existing" or exception
        // class names should keep their explicit INFO level.
        QCOMPARE(guessLevel(u"[12:00:00] [main/INFO]: Overwriting existing "
                            "config file"_s,
                            MessageLevel::Unknown),
                 MessageLevel::Info);
        QCOMPARE(guessLevel(u"[12:00:00] [main/INFO]: Caught expected "
                            "java.io.IOException"_s,
                            MessageLevel::Unknown),
                 MessageLevel::Info);

        // Legacy Forge / JUL tags
        QCOMPARE(guessLevel(u"2013-07-01 12:00:00 [INFO] [FML] ready"_s,
                            MessageLevel::Unknown),
                 MessageLevel::Info);
        QCOMPARE(guessLevel(u"2013-07-01 12:00:00 [WARNING] [FML] warn"_s,
                            MessageLevel::Unknown),
                 MessageLevel::Warning);
        QCOMPARE(guessLevel(u"2013-07-01 12:00:00 [SEVERE] [FML] boom"_s,
                            MessageLevel::Unknown),
                 MessageLevel::Error);
        QCOMPARE(guessLevel(u"overwriting existing class"_s,
                            MessageLevel::Unknown),
                 MessageLevel::Fatal);
    }

    void guessLevelExceptionsAndContinuations()
    {
        using MinecraftLogParser::guessLevel;

        QCOMPARE(guessLevel(u"Exception in thread \"main\" "
                            "java.lang.RuntimeException: boom"_s,
                            MessageLevel::Info, MessageLevel::StdErr),
                 MessageLevel::Error);
        QCOMPARE(guessLevel(u"java.lang.NullPointerException"_s,
                            MessageLevel::Info, MessageLevel::StdOut),
                 MessageLevel::Error);
        QCOMPARE(guessLevel(u"Caused by: java.io.IOException: missing"_s,
                            MessageLevel::Info, MessageLevel::StdOut),
                 MessageLevel::Error);

        // Indented continuation inherits prior structured level, not Launcher.
        QCOMPARE(guessLevel(u"    continued warning detail"_s,
                            MessageLevel::Warning, MessageLevel::StdOut),
                 MessageLevel::Warning);
        QCOMPARE(guessLevel(u"    continued info detail"_s, MessageLevel::Info,
                            MessageLevel::StdOut),
                 MessageLevel::Info);
        QCOMPARE(guessLevel(u"    not launcher purple"_s,
                            MessageLevel::Launcher, MessageLevel::StdOut),
                 MessageLevel::StdOut);

        // Modular Java 9+ stack frame without prior error still detects Error.
        QCOMPARE(
            guessLevel(u"\tat TRANSFORMER/minecraft@1.20.1/"
                       "net.minecraft.util.GsonHelper.m_13780_"
                       "(GsonHelper.java:526)"_s,
                       MessageLevel::StdOut, MessageLevel::StdOut),
            MessageLevel::Error);
        QCOMPARE(guessLevel(u"\t... 13 more"_s, MessageLevel::StdOut,
                            MessageLevel::StdOut),
                 MessageLevel::Error);

        // Plain fallback preserves StdErr / StdOut stream distinction.
        QCOMPARE(guessLevel(u"Checking: MC_SLIM"_s, MessageLevel::Launcher,
                            MessageLevel::StdOut),
                 MessageLevel::StdOut);
        QCOMPARE(guessLevel(u"WARNING: incubator module"_s,
                            MessageLevel::Launcher, MessageLevel::StdErr),
                 MessageLevel::StdErr);
    }

    void parseEventTimestampsAndAttributes()
    {
        const QStringList lines = {
            uR"(  <log4j:Event logger="com.mojang.datafixers.DataFixerBuilder" timestamp="1745005148589" level="INFO" thread="Datafixer Bootstrap">)"_s,
            uR"(    <log4j:Message><![CDATA[263 Datafixer optimizations took 906 milliseconds]]></log4j:Message>)"_s,
            uR"(  </log4j:Event>)"_s,
            uR"(  <log4j:Event logger="fjh" timestamp="1745005150587" level="WARN" thread="Render thread">)"_s,
            uR"(    <log4j:Message><![CDATA[Shader warning]]></log4j:Message>)"_s,
            uR"(  </log4j:Event>)"_s,
        };

        const auto items = parseStream(lines, false);
        QCOMPARE(items.size(), 2);

        QCOMPARE(items[0].m_kind, MinecraftLogParser::Item::Kind::Event);
        QCOMPARE(items[0].m_event.m_logger,
                 u"com.mojang.datafixers.DataFixerBuilder"_s);
        QCOMPARE(items[0].m_event.m_thread, u"Datafixer Bootstrap"_s);
        QCOMPARE(items[0].m_event.m_level, MessageLevel::Info);
        QCOMPARE(items[0].m_event.m_level_text, u"INFO"_s);
        QCOMPARE(items[0].m_event.m_timestamp,
                 QDateTime::fromMSecsSinceEpoch(1745005148589));
        QCOMPARE(items[0].m_event.m_timestamp.toUTC().date(),
                 QDate(2025, 4, 18));
        QCOMPARE(items[0].m_event.m_message,
                 u"263 Datafixer optimizations took 906 milliseconds"_s);

        QCOMPARE(items[1].m_kind, MinecraftLogParser::Item::Kind::Event);
        QCOMPARE(items[1].m_event.m_level, MessageLevel::Warning);
        QCOMPARE(items[0].m_event.m_timestamp.msecsTo(
                     items[1].m_event.m_timestamp),
                 qint64{1998});

        // Case-insensitive tags/attributes, missing level defaults to INFO,
        // `>` and entities inside attributes/non-CDATA message, spaces before
        // `>` in closing tag, and ignored sibling tags.
        const QStringList extra = {
            uR"(<LOG4J:EVENT LOGGER="a&amp;b&lt;c&gt;" TIMESTAMP="1745005151000" THREAD="IO&gt;Netty">)"_s,
            uR"(  <log4j:Properties><log4j:Data name="k" value="v"/></log4j:Properties>)"_s,
            uR"(  <log4j:LocationInfo class="Foo" method="bar" file="Foo.java" line="1"/>)"_s,
            uR"(  <LOG4J:MESSAGE>x &lt; y &amp;&amp; &quot;ok&quot;&#10;line2</LOG4J:MESSAGE>)"_s,
            uR"(</LOG4J:EVENT   >)"_s,
        };
        const auto extra_items = parseStream(extra, false);
        QCOMPARE(extra_items.size(), 1);
        QCOMPARE(extra_items[0].m_kind, MinecraftLogParser::Item::Kind::Event);
        QCOMPARE(extra_items[0].m_event.m_logger, u"a&b<c>"_s);
        QCOMPARE(extra_items[0].m_event.m_thread, u"IO>Netty"_s);
        QCOMPARE(extra_items[0].m_event.m_level, MessageLevel::Info);
        QCOMPARE(extra_items[0].m_event.m_level_text, u"INFO"_s);
        QCOMPARE(extra_items[0].m_event.m_message,
                 u"x < y && \"ok\"\nline2"_s);
    }

    void parseThrowableAndMultilineFormatting()
    {
        const QStringList lines = {
            uR"(  <log4j:Event logger="net.minecraft.server.packs.resources.SimpleJsonResourceReloadListener" timestamp="1745005487560" level="ERROR" thread="Worker-ResourceReload-4">)"_s,
            uR"(    <log4j:Message><![CDATA[Couldn't parse data file)"_s,
            uR"(Second line of message]]></log4j:Message>)"_s,
            uR"(    <log4j:NDC><![CDATA[ignored ndc]]></log4j:NDC>)"_s,
            uR"(    <log4j:Throwable><![CDATA[com.google.gson.JsonParseException: malformed)"_s,
            uR"(	at TRANSFORMER/minecraft@1.20.1/net.minecraft.util.GsonHelper.m_13780_(GsonHelper.java:526))"_s,
            uR"(Caused by: com.google.gson.stream.MalformedJsonException: bad)"_s,
            uR"(	... 13 more)"_s,
            uR"(]]></log4j:Throwable>)"_s,
            uR"(  </log4j:Event>)"_s,
        };

        const auto items = parseStream(lines, false);
        QCOMPARE(items.size(), 1);
        QCOMPARE(items[0].m_kind, MinecraftLogParser::Item::Kind::Event);
        QVERIFY(!items[0].m_event.m_throwable.isEmpty());

        QList<MinecraftLogParser::FormattedLine> formatted;
        MinecraftLogParser::formatEvent(items[0].m_event, formatted);
        QCOMPARE(formatted.size(), 6);
        QCOMPARE(formatted[0].m_level, MessageLevel::Error);
        QVERIFY(formatted[0].m_text.endsWith(
            u" [Worker-ResourceReload-4/ERROR] "
            "[net.minecraft.server.packs.resources."
            "SimpleJsonResourceReloadListener]: Couldn't parse data file"_s));
        QCOMPARE(formatted[1].m_text, u"Second line of message"_s);
        QCOMPARE(formatted[2].m_text,
                 u"com.google.gson.JsonParseException: malformed"_s);
        QCOMPARE(formatted[3].m_text,
                 u"\tat TRANSFORMER/minecraft@1.20.1/"
                 "net.minecraft.util.GsonHelper.m_13780_"
                 "(GsonHelper.java:526)"_s);
        QCOMPARE(formatted[4].m_text,
                 u"Caused by: com.google.gson.stream.MalformedJsonException: "
                 "bad"_s);
        QCOMPARE(formatted[5].m_text, u"\t... 13 more"_s);
        for (const auto& line : formatted)
        {
            QCOMPARE(line.m_level, MessageLevel::Error);
        }

        // Info event with an attached throwable promotes the throwable lines to
        // Error while keeping the message itself at Info.
        MinecraftLogParser::Event info_with_ex;
        info_with_ex.m_logger = u"com.%5.Logger"_s;
        info_with_ex.m_thread = u"Thread-%4"_s;
        info_with_ex.m_level_text = u"INFO"_s;
        info_with_ex.m_level = MessageLevel::Info;
        info_with_ex.m_timestamp =
            QDateTime::fromMSecsSinceEpoch(1745005487560);
        info_with_ex.m_message = u"Hello"_s;
        info_with_ex.m_throwable = u"java.lang.Exception: trace\n"_s;

        formatted.clear();
        MinecraftLogParser::formatEvent(info_with_ex, formatted);
        QCOMPARE(formatted.size(), 2);
        QCOMPARE(formatted[0].m_level, MessageLevel::Info);
        // Single-pass QString::arg must not substitute %4/%5 from thread/logger
        QVERIFY(formatted[0].m_text.contains(u"[Thread-%4/INFO]"_s));
        QVERIFY(formatted[0].m_text.contains(u"[com.%5.Logger]: Hello"_s));
        QCOMPARE(formatted[1].m_level, MessageLevel::Error);
        QCOMPARE(formatted[1].m_text, u"java.lang.Exception: trace"_s);

        // Warning and Fatal keep their own level for throwables; Debug promotes
        // throwable lines to Error while keeping message lines at Debug.
        MinecraftLogParser::Event warn_ex = info_with_ex;
        warn_ex.m_level = MessageLevel::Warning;
        warn_ex.m_level_text = u"WARN"_s;
        warn_ex.m_throwable = u"line1\r\nline2\r\n"_s;
        formatted.clear();
        MinecraftLogParser::formatEvent(warn_ex, formatted);
        QCOMPARE(formatted.size(), 3);
        QCOMPARE(formatted[0].m_level, MessageLevel::Warning);
        QCOMPARE(formatted[1].m_level, MessageLevel::Warning);
        QCOMPARE(formatted[1].m_text, u"line1"_s);
        QCOMPARE(formatted[2].m_level, MessageLevel::Warning);
        QCOMPARE(formatted[2].m_text, u"line2"_s);

        MinecraftLogParser::Event fatal_ex = info_with_ex;
        fatal_ex.m_level = MessageLevel::Fatal;
        fatal_ex.m_level_text = u"FATAL"_s;
        formatted.clear();
        MinecraftLogParser::formatEvent(fatal_ex, formatted);
        QCOMPARE(formatted[0].m_level, MessageLevel::Fatal);
        QCOMPARE(formatted[1].m_level, MessageLevel::Fatal);

        MinecraftLogParser::Event debug_ex = info_with_ex;
        debug_ex.m_level = MessageLevel::Debug;
        debug_ex.m_level_text = u"DEBUG"_s;
        formatted.clear();
        MinecraftLogParser::formatEvent(debug_ex, formatted);
        QCOMPARE(formatted[0].m_level, MessageLevel::Debug);
        QCOMPARE(formatted[1].m_level, MessageLevel::Error);

        // Multi-line non-CDATA message and blank lines inside CDATA message
        const QStringList blank_lines = {
            uR"(<log4j:Event logger="multi" timestamp="1745005487561" level="INFO" thread="main">)"_s,
            uR"(<log4j:Message><![CDATA[first)"_s,
            QString(),
            uR"(third]]></log4j:Message>)"_s,
            uR"(</log4j:Event>)"_s,
            uR"(<log4j:Event logger="plain" timestamp="1745005487562" level="INFO" thread="main">)"_s,
            uR"(<log4j:Message>alpha)"_s,
            uR"(beta</log4j:Message>)"_s,
            uR"(</log4j:Event>)"_s,
        };
        const auto blank_items = parseStream(blank_lines, false);
        QCOMPARE(blank_items.size(), 2);
        QCOMPARE(blank_items[0].m_event.m_message, u"first\n\nthird"_s);
        QCOMPARE(blank_items[1].m_event.m_message, u"alpha\nbeta"_s);
    }

    void parseCdataTricksAndControlChars()
    {
        // Embedded </log4j:Event> inside CDATA, split CDATA (]]]]><![CDATA[>),
        // empty message CDATA, and illegal XML 1.0 control byte (0x1B).
        const QStringList lines = {
            uR"(<log4j:Event logger="chat" timestamp="1745005150596" level="INFO" thread="Render thread">)"_s,
            uR"(<log4j:Message><![CDATA[<Player> </log4j:Event> and ]]]]><![CDATA[> end]]></log4j:Message>)"_s,
            uR"(</log4j:Event>)"_s,
            u"<log4j:Event logger=\"ansi\" timestamp=\"1745005150597\" level=\"INFO\" thread=\"main\">"
            "<log4j:Message><![CDATA[\x1B[31mred\x1B[0m]]></log4j:Message></log4j:Event>"_s,
            uR"(<log4j:Event logger="empty" timestamp="1745005150598" level="INFO" thread="main"><log4j:Message><![CDATA[]]></log4j:Message></log4j:Event>)"_s,
        };

        const auto items = parseStream(lines, false);
        QCOMPARE(items.size(), 3);
        QCOMPARE(items[0].m_kind, MinecraftLogParser::Item::Kind::Event);
        QCOMPARE(items[0].m_event.m_message,
                 u"<Player> </log4j:Event> and ]]> end"_s);
        QCOMPARE(items[1].m_kind, MinecraftLogParser::Item::Kind::Event);
        QCOMPARE(items[1].m_event.m_message, u"[31mred[0m"_s);
        QCOMPARE(items[2].m_kind, MinecraftLogParser::Item::Kind::Event);
        QCOMPARE(items[2].m_event.m_message, QString());

        // Two same-line events both containing control chars + trailing text
        // (exercises sanitizeXml scratch buffer non-aliasing across loop steps)
        const QString double_ansi =
            u"<log4j:Event logger=\"a\" timestamp=\"1745005150600\" level=\"INFO\" thread=\"t\">"
            "<log4j:Message><![CDATA[\x1B[31mone]]></log4j:Message></log4j:Event>"
            "<log4j:Event logger=\"b\" timestamp=\"1745005150601\" level=\"WARN\" thread=\"t\">"
            "<log4j:Message><![CDATA[\x1B[32mtwo]]></log4j:Message></log4j:Event> after"_s;
        const auto ansi_items = parseStream({double_ansi}, false);
        QCOMPARE(ansi_items.size(), 3);
        QCOMPARE(ansi_items[0].m_kind, MinecraftLogParser::Item::Kind::Event);
        QCOMPARE(ansi_items[0].m_event.m_message, u"[31mone"_s);
        QCOMPARE(ansi_items[1].m_kind, MinecraftLogParser::Item::Kind::Event);
        QCOMPARE(ansi_items[1].m_event.m_message, u"[32mtwo"_s);
        QCOMPARE(ansi_items[2].m_kind,
                 MinecraftLogParser::Item::Kind::PlainText);
        QCOMPARE(ansi_items[2].m_text, u" after"_s);

        // Non-BMP UTF-16 surrogate pair (emoji) + CRLF line endings + trailing
        // text after closing tag must keep characterOffset slicing exact.
        const QStringList unicode_crlf = {
            u"<log4j:Event logger=\"uni\" timestamp=\"1745005150602\" level=\"INFO\" thread=\"t\">\r"_s,
            u"<log4j:Message><![CDATA[play \U0001F3AE now\r\nnext]]></log4j:Message></log4j:Event> tail"_s,
        };
        const auto uni_items = parseStream(unicode_crlf, false);
        QCOMPARE(uni_items.size(), 2);
        QCOMPARE(uni_items[0].m_kind, MinecraftLogParser::Item::Kind::Event);
        QCOMPARE(uni_items[0].m_event.m_message,
                 u"play \U0001F3AE now\nnext"_s);
        QCOMPARE(uni_items[1].m_kind,
                 MinecraftLogParser::Item::Kind::PlainText);
        QCOMPARE(uni_items[1].m_text, u" tail"_s);
    }

    void parseAngleBracketsAndMixedLines()
    {
        // Non-Log4j angle brackets must pass through immediately without
        // buffering.
        QCOMPARE(collectMessages(
                     {u"[21:16:07] [Render thread/INFO]: happy >w<"_s,
                      u"[21:16:08] [Render thread/INFO]: unrelated"_s}),
                 QStringList({u"[21:16:07] [Render thread/INFO]: happy >w<"_s,
                              u"[21:16:08] [Render thread/INFO]: unrelated"_s}));
        QCOMPARE(collectMessages({u"generics are <log"_s, u"unrelated"_s}),
                 QStringList({u"generics are <log"_s, u"unrelated"_s}));
        QCOMPARE(collectMessages({u"<"_s, u"unrelated"_s}),
                 QStringList({u"<"_s, u"unrelated"_s}));
        QCOMPARE(collectMessages({u"<html>"_s, u"unrelated"_s}),
                 QStringList({u"<html>"_s, u"unrelated"_s}));
        QCOMPARE(
            collectMessages({u"talking about <log4j:eventually"_s,
                             u"unrelated"_s}),
            QStringList({u"talking about <log4j:eventually"_s, u"unrelated"_s}));

        // Multi-line start-tag attributes
        QCOMPARE(
            collectMessages(
                {uR"(  <log4j:Event)"_s,
                 uR"(      logger="fqq" timestamp="1745005150596" level="INFO" thread="Render thread">)"_s,
                 uR"(    <log4j:Message><![CDATA[Setting user: Steve]]></log4j:Message>)"_s,
                 uR"(  </log4j:Event>)"_s}),
            QStringList({u"Setting user: Steve"_s}));

        // Stray prefix, two back-to-back events, and trailing plain text on one
        // line
        const QString combined =
            uR"(prefix <log4j:Event logger="a" timestamp="1745005150596" level="INFO" thread="t"><log4j:Message><![CDATA[one]]></log4j:Message></log4j:Event>)"
            R"(<log4j:Event logger="b" timestamp="1745005150597" level="WARN" thread="t"><log4j:Message><![CDATA[two]]></log4j:Message></log4j:Event> suffix)"_s;
        const auto items = parseStream({combined}, false);
        QCOMPARE(items.size(), 4);
        QCOMPARE(items[0].m_kind, MinecraftLogParser::Item::Kind::PlainText);
        QCOMPARE(items[0].m_text, u"prefix "_s);
        QCOMPARE(items[1].m_kind, MinecraftLogParser::Item::Kind::Event);
        QCOMPARE(items[1].m_event.m_message, u"one"_s);
        QCOMPARE(items[2].m_kind, MinecraftLogParser::Item::Kind::Event);
        QCOMPARE(items[2].m_event.m_message, u"two"_s);
        QCOMPARE(items[3].m_kind, MinecraftLogParser::Item::Kind::PlainText);
        QCOMPARE(items[3].m_text, u" suffix"_s);
    }

    void recoverFromMalformedAndUnclosedEvents()
    {
        // 1. Unclosed fake `<log4j:Event ...>` in chat: missing required
        //    timestamp is rejected immediately on line 1; a valid opening tag
        //    without closing XML flushes immediately when plain text arrives on
        //    line 2.
        {
            MinecraftLogParser::LogParser parser;
            QList<MinecraftLogParser::Item> items;
            parser.feedLine(
                u"[12:00:00] [Render thread/INFO]: <P> <log4j:Event logger=\"fake\">"_s,
                items);
            QVERIFY(!parser.hasPendingData());
            QCOMPARE(items.size(), 2);
            QCOMPARE(items[0].m_text, u"[12:00:00] [Render thread/INFO]: <P> "_s);
            QCOMPARE(items[1].m_text, u"<log4j:Event logger=\"fake\">"_s);

            items.clear();
            parser.feedLine(
                u"[12:00:00] [Render thread/INFO]: <P> <log4j:Event logger=\"fake\" timestamp=\"1\">"_s,
                items);
            QCOMPARE(items.size(), 1);
            QCOMPARE(items[0].m_text, u"[12:00:00] [Render thread/INFO]: <P> "_s);
            QVERIFY(parser.hasPendingData());

            parser.feedLine(u"[12:00:01] [Render thread/INFO]: next line"_s,
                            items);
            QVERIFY(!parser.hasPendingData());
            QCOMPARE(items.size(), 3);
            QCOMPARE(items[1].m_text,
                     u"<log4j:Event logger=\"fake\" timestamp=\"1\">"_s);
            QCOMPARE(items[2].m_text,
                     u"[12:00:01] [Render thread/INFO]: next line"_s);

            // Inline plain text directly after opening tag also rejects on line 1.
            items.clear();
            parser.feedLine(
                u"<log4j:Event logger=\"fake\" timestamp=\"1\"> inline text"_s,
                items);
            QVERIFY(!parser.hasPendingData());
            QCOMPARE(items.size(), 1);
            QCOMPARE(items[0].m_text,
                     u"<log4j:Event logger=\"fake\" timestamp=\"1\"> inline text"_s);
        }

        // 2. Unclosed `<log4j:Event` (no `>`) followed by plain text or a real
        //    event must flush and recover immediately.
        {
            const QStringList lines = {
                u"<log4j:Event broken"_s,
                uR"(  <log4j:Event logger="ok" timestamp="1745005150596" level="INFO" thread="main"><log4j:Message><![CDATA[recovered]]></log4j:Message></log4j:Event>)"_s,
            };
            const auto items = parseStream(lines, false);
            QCOMPARE(items.size(), 2);
            QCOMPARE(items[0].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[0].m_text, u"<log4j:Event broken"_s);
            QCOMPARE(items[1].m_kind, MinecraftLogParser::Item::Kind::Event);
            QCOMPARE(items[1].m_event.m_message, u"recovered"_s);
        }

        // 3. Malformed closed events (missing Message, invalid timestamp) must
        //    fall back to plain text and NEVER get stuck in a parse-error loop.
        {
            const QStringList lines = {
                uR"(<log4j:Event logger="bad" timestamp="1745005150596" level="INFO" thread="main"></log4j:Event>)"_s,
                uR"(<log4j:Event logger="badts" timestamp="notanumber" level="INFO" thread="main"><log4j:Message><![CDATA[x]]></log4j:Message></log4j:Event>)"_s,
                uR"(<log4j:Event logger="good" timestamp="1745005150599" level="INFO" thread="main"><log4j:Message><![CDATA[after errors]]></log4j:Message></log4j:Event>)"_s,
            };
            const auto items = parseStream(lines, false);
            QCOMPARE(items.size(), 3);
            QCOMPARE(items[0].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[1].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[2].m_kind, MinecraftLogParser::Item::Kind::Event);
            QCOMPARE(items[2].m_event.m_message, u"after errors"_s);
        }

        // 4. Truncated event at EOF is flushed cleanly on process exit.
        {
            MinecraftLogParser::LogParser parser;
            QList<MinecraftLogParser::Item> items;
            parser.feedLine(
                uR"(<log4j:Event logger="eof" timestamp="1745005150596" level="INFO" thread="main">)"_s,
                items);
            parser.feedLine(u"  <log4j:Message><![CDATA[truncated"_s, items);
            QVERIFY(items.isEmpty());
            QVERIFY(parser.hasPendingData());

            parser.flush(items);
            QVERIFY(!parser.hasPendingData());
            QCOMPARE(items.size(), 2);
            QCOMPARE(items[0].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[1].m_text, u"  <log4j:Message><![CDATA[truncated"_s);
        }

        // 5. Oversized unclosed event hits the buffer cap and flushes instead
        //    of growing unboundedly.
        {
            MinecraftLogParser::LogParser parser;
            QList<MinecraftLogParser::Item> items;
            parser.feedLine(
                uR"(<log4j:Event logger="huge" timestamp="1745005150596" level="INFO" thread="main">)"_s,
                items);
            const QString huge_chunk =
                u"<log4j:Message><![CDATA["_s + QString(200 * 1024, u'a');
            parser.feedLine(huge_chunk, items);
            QVERIFY(parser.hasPendingData());
            parser.feedLine(QString(100 * 1024, u'b'), items);
            QVERIFY(!parser.hasPendingData());
            QCOMPARE(items.size(), 3);
        }

        // 6. Fake unclosed event with VALID logger+timestamp followed by plain
        //    text or a real event must flush immediately on line 2.
        {
            const QStringList lines = {
                uR"(<log4j:Event logger="fake" timestamp="1745005150596">)"_s,
                u"[12:00:01] [main/INFO]: normal text"_s,
                uR"(<log4j:Event logger="fake2" timestamp="1745005150597">)"_s,
                uR"(<log4j:Event logger="real" timestamp="1745005150598" level="INFO" thread="main"><log4j:Message><![CDATA[ok]]></log4j:Message></log4j:Event>)"_s,
            };
            const auto items = parseStream(lines, false);
            QCOMPARE(items.size(), 4);
            QCOMPARE(items[0].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[1].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[2].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[3].m_kind, MinecraftLogParser::Item::Kind::Event);
            QCOMPARE(items[3].m_event.m_message, u"ok"_s);
        }

        // 7. Same-line bogus or unclosed `<log4j:Event` followed by a real
        //    event on the same line recovers and parses the real event.
        {
            const QStringList lines = {
                uR"(<log4j:Event bad <log4j:Event logger="r1" timestamp="1745005150610" level="INFO" thread="t"><log4j:Message><![CDATA[first]]></log4j:Message></log4j:Event>)"_s,
                uR"(<log4j:Event logger="u" timestamp="1745005150611"><log4j:Event logger="r2" timestamp="1745005150612" level="INFO" thread="t"><log4j:Message><![CDATA[second]]></log4j:Message></log4j:Event>)"_s,
            };
            const auto items = parseStream(lines, false);
            QCOMPARE(items.size(), 4);
            QCOMPARE(items[0].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[0].m_text, u"<log4j:Event bad "_s);
            QCOMPARE(items[1].m_kind, MinecraftLogParser::Item::Kind::Event);
            QCOMPARE(items[1].m_event.m_message, u"first"_s);
            QCOMPARE(items[2].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(
                items[2].m_text,
                uR"(<log4j:Event logger="u" timestamp="1745005150611">)"_s);
            QCOMPARE(items[3].m_kind, MinecraftLogParser::Item::Kind::Event);
            QCOMPARE(items[3].m_event.m_message, u"second"_s);
        }

        // 8. Self-closing event, multi-line missing-message event, mismatched
        //    closing tag case, and mid-event XML syntax error all fall back to
        //    plain text and keep trailing text / subsequent events intact.
        {
            const QStringList lines = {
                uR"(<log4j:Event logger="self" timestamp="1745005150620" level="INFO" thread="t"/> trailing)"_s,
                uR"(<log4j:Event logger="nomsg" timestamp="1745005150621">)"_s,
                uR"(</log4j:Event> after)"_s,
                uR"(<log4j:Event logger="case" timestamp="1745005150622"><log4j:Message>x</log4j:Message></log4j:event>)"_s,
                uR"(<log4j:Event logger="ent" timestamp="1745005150623">)"_s,
                uR"(<log4j:Message>bad &bogus;</log4j:Message></log4j:Event>)"_s,
                uR"(<log4j:Event logger="fin" timestamp="1745005150624" level="INFO" thread="t"><log4j:Message><![CDATA[survived]]></log4j:Message></log4j:Event>)"_s,
            };
            const auto items = parseStream(lines, false);
            QCOMPARE(items.size(), 9);
            QCOMPARE(items[0].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[1].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[1].m_text, u" trailing"_s);
            QCOMPARE(items[2].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[3].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[4].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[4].m_text, u" after"_s);
            QCOMPARE(items[5].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[6].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[7].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
            QCOMPARE(items[8].m_kind, MinecraftLogParser::Item::Kind::Event);
            QCOMPARE(items[8].m_event.m_message, u"survived"_s);
        }

        // 9. Single oversized unclosed line flushes immediately instead of
        //    staying pending.
        {
            MinecraftLogParser::LogParser parser;
            QList<MinecraftLogParser::Item> items;
            const QString huge_line =
                uR"(<log4j:Event logger="huge1" timestamp="1745005150630"><log4j:Message><![CDATA[)"_s +
                QString(270 * 1024, u'z');
            parser.feedLine(huge_line, items);
            QVERIFY(!parser.hasPendingData());
            QCOMPARE(items.size(), 1);
            QCOMPARE(items[0].m_kind,
                     MinecraftLogParser::Item::Kind::PlainText);
        }
    }

    void reuseClearMoveAndHighVolume()
    {
        // clear() mid-event discards pending buffers cleanly.
        MinecraftLogParser::LogParser parser;
        QList<MinecraftLogParser::Item> items;
        parser.feedLine(
            uR"(<log4j:Event logger="half" timestamp="1745005150700">)"_s,
            items);
        QVERIFY(parser.hasPendingData());
        parser.clear();
        QVERIFY(!parser.hasPendingData());

        // Move mid-event preserves streaming state.
        parser.feedLine(
            uR"(<log4j:Event logger="moved" timestamp="1745005150701" level="WARN" thread="t">)"_s,
            items);
        MinecraftLogParser::LogParser moved(std::move(parser));
        QVERIFY(moved.hasPendingData());
        moved.feedLine(
            uR"(<log4j:Message><![CDATA[after move]]></log4j:Message></log4j:Event>)"_s,
            items);
        QVERIFY(!moved.hasPendingData());
        QCOMPARE(items.size(), 1);
        QCOMPARE(items[0].m_kind, MinecraftLogParser::Item::Kind::Event);
        QCOMPARE(items[0].m_event.m_logger, u"moved"_s);
        QCOMPARE(items[0].m_event.m_message, u"after move"_s);

        // High-volume reuse of a single LogParser instance across 1,000 events.
        items.clear();
        for (int i = 0; i < 1000; ++i)
        {
            const QString line =
                uR"(<log4j:Event logger="L%1" timestamp="%2" level="INFO" thread="T"><log4j:Message><![CDATA[msg %1]]></log4j:Message></log4j:Event>)"_s
                    .arg(i)
                    .arg(1745005151000LL + i);
            moved.feedLine(line, items);
        }
        QVERIFY(!moved.hasPendingData());
        QCOMPARE(items.size(), 1000);
        QCOMPARE(items.first().m_event.m_message, u"msg 0"_s);
        QCOMPARE(items.last().m_event.m_message, u"msg 999"_s);
    }
};

QTEST_GUILESS_MAIN(MinecraftLogParserTest)

#include "MinecraftLogParser_test.moc"
