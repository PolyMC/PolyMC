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

#include "cli/Output.h"

#include <QIODevice>
#include <QtAssert>

#include <cstdio>

using namespace Qt::StringLiterals;

namespace Cli
{

Output::Output(bool json, bool quiet, QIODevice* out, QIODevice* err) noexcept
    : m_json(json), m_quiet(quiet), m_out(out), m_err(err)
{
}

bool Output::isJson() const noexcept
{
    return m_json;
}

bool Output::isQuiet() const noexcept
{
    return m_quiet;
}

bool Output::hasJsonOutput() const noexcept
{
    return m_json_written;
}

std::optional<ExitCode> Output::lastErrorCode() const noexcept
{
    return m_last_error_code;
}

void Output::writeJson(const QJsonObject& object)
{
    writeJsonDocument(QJsonDocument(object));
}

void Output::writeJson(const QJsonArray& array)
{
    writeJsonDocument(QJsonDocument(array));
}

void Output::writeText(const QString& text)
{
    if (m_json || m_quiet)
    {
        return;
    }
    writeStdoutRaw(text.toUtf8());
}

void Output::writeLine(const QString& line)
{
    if (m_json || m_quiet)
    {
        return;
    }
    QByteArray bytes = line.toUtf8();
    bytes.append('\n');
    writeStdoutRaw(bytes);
}

void Output::writeStatus(const QString& line)
{
    if (m_quiet)
    {
        return;
    }
    QByteArray bytes = line.toUtf8();
    bytes.append('\n');
    writeStderrRaw(bytes);
}

void Output::writeError(ExitCode code, const QString& message,
                        const QJsonObject& details)
{
    m_last_error_code = code;
    if (m_json)
    {
        QJsonObject error_obj;
        error_obj.insert(u"code"_s, QString(exitCodeName(code)));
        error_obj.insert(u"exitCode"_s, toInt(code));
        error_obj.insert(u"message"_s, message);
        if (!details.isEmpty())
        {
            error_obj.insert(u"details"_s, details);
        }
        QJsonObject root;
        root.insert(u"error"_s, error_obj);
        writeJsonDocument(QJsonDocument(root));
    }

    QByteArray bytes = message.toUtf8();
    if (!bytes.endsWith('\n'))
    {
        bytes.append('\n');
    }
    writeStderrRaw(bytes);
}

void Output::writeHelp(const QString& text)
{
    QByteArray bytes = text.toUtf8();
    if (!bytes.isEmpty() && !bytes.endsWith('\n'))
    {
        bytes.append('\n');
    }
    writeStdoutRaw(bytes);
}

void Output::writeJsonDocument(const QJsonDocument& doc)
{
    Q_ASSERT(!m_json_written);
    if (m_json_written)
    {
        return;
    }
    m_json_written = true;
    QByteArray bytes = doc.toJson(QJsonDocument::Compact);
    bytes.append('\n');
    writeStdoutRaw(bytes);
}

void Output::writeStdoutRaw(const QByteArray& data)
{
    if (data.isEmpty())
    {
        return;
    }
    if (m_out)
    {
        m_out->write(data);
        return;
    }
    std::fwrite(data.constData(), 1, static_cast<size_t>(data.size()), stdout);
    std::fflush(stdout);
}

void Output::writeStderrRaw(const QByteArray& data)
{
    if (data.isEmpty())
    {
        return;
    }
    if (m_err)
    {
        m_err->write(data);
        return;
    }
    std::fwrite(data.constData(), 1, static_cast<size_t>(data.size()), stderr);
    std::fflush(stderr);
}

}  // namespace Cli
