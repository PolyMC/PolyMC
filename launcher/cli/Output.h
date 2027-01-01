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

#include "cli/ExitCode.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

#include <optional>

class QIODevice;

namespace Cli
{

class Output
{
public:
    Output(bool json, bool quiet, QIODevice* out = nullptr,
           QIODevice* err = nullptr) noexcept;

    [[nodiscard]] bool isJson() const noexcept;
    [[nodiscard]] bool isQuiet() const noexcept;
    [[nodiscard]] bool hasJsonOutput() const noexcept;
    [[nodiscard]] std::optional<ExitCode> lastErrorCode() const noexcept;

    void writeJson(const QJsonObject& object);
    void writeJson(const QJsonArray& array);

    void writeText(const QString& text);
    void writeLine(const QString& line);

    void writeStatus(const QString& line);

    void writeError(ExitCode code, const QString& message,
                    const QJsonObject& details = {});

    void writeHelp(const QString& text);

private:
    void writeStdoutRaw(const QByteArray& data);
    void writeStderrRaw(const QByteArray& data);
    void writeJsonDocument(const QJsonDocument& doc);

    bool m_json = false;
    bool m_quiet = false;
    bool m_json_written = false;
    std::optional<ExitCode> m_last_error_code;
    QIODevice* m_out = nullptr;
    QIODevice* m_err = nullptr;
};

}  // namespace Cli
