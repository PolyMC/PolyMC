// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "ApplicationMessage.h"

#include <QJsonObject>
#include <QStringView>
#include "Json.h"

using namespace Qt::StringLiterals;

namespace ApplicationMessageDetail
{
bool isValidCommandName(QStringView command) noexcept
{
    if (command.isEmpty())
    {
        return false;
    }
    for (const QChar ch : command)
    {
        const char16_t code = ch.unicode();
        if (code <= 0x20 || (code >= 0x7f && code <= 0x9f) || ch.isSpace())
        {
            return false;
        }
    }
    return true;
}

Result<QMap<QString, QString>> parseStringMap(const QJsonValue& value,
                                              QLatin1StringView field_name)
{
    if (!value.isObject())
    {
        return Unexpected(
            u"ApplicationMessage field '%1' must be an object."_s.arg(
                field_name));
    }
    QMap<QString, QString> out;
    const QJsonObject obj = value.toObject();
    for (auto iter = obj.constBegin(); iter != obj.constEnd(); ++iter)
    {
        if (!iter.value().isString())
        {
            return Unexpected(
                u"ApplicationMessage field '%1.%2' must be a string."_s.arg(
                    field_name, iter.key()));
        }
        out.insert(iter.key(), iter.value().toString());
    }
    return out;
}

QJsonObject serializeStringMap(const QMap<QString, QString>& map)
{
    QJsonObject out;
    for (auto iter = map.constBegin(); iter != map.constEnd(); ++iter)
    {
        out.insert(iter.key(), iter.value());
    }
    return out;
}
}  // namespace ApplicationMessageDetail

Result<> ApplicationMessage::parse(const QByteArray& input) noexcept
{
    using namespace ApplicationMessageDetail;

    PTRY_VAR(const auto doc,
             Json::requireDocument(input, "ApplicationMessage"_L1));
    PTRY_VAR(const auto root,
             Json::requireObject(doc, "ApplicationMessage"_L1));

    for (auto iter = root.constBegin(); iter != root.constEnd(); ++iter)
    {
        if (iter.key() != "command"_L1 && iter.key() != "args"_L1)
        {
            return Unexpected(
                u"Unexpected field '%1' in ApplicationMessage."_s.arg(
                    iter.key()));
        }
    }

    PTRY_VAR(const auto parsed_command,
             Json::requireString(root.value("command"_L1),
                                 "ApplicationMessage.command"_L1));
    if (!isValidCommandName(parsed_command))
    {
        return Unexpected(
            u"ApplicationMessage command must be a non-empty token without "
            "whitespace or control characters."_s);
    }

    QMap<QString, QString> parsed_args;
    if (root.contains("args"_L1))
    {
        PTRY_ASSIGN(parsed_args,
                    parseStringMap(root.value("args"_L1), "args"_L1));
    }

    command = parsed_command;
    args = std::move(parsed_args);
    return {};
}

QByteArray ApplicationMessage::serialize() const noexcept
{
    QJsonObject root;
    root.insert(u"command"_s, command);
    root.insert(u"args"_s, ApplicationMessageDetail::serializeStringMap(args));

    return Json::toText(root);
}

Result<> ApplicationMessageReply::parse(const QByteArray& input) noexcept
{
    using namespace ApplicationMessageDetail;

    auto doc = Json::requireDocument(input, "ApplicationMessageReply"_L1);
    if (!doc)
    {
        return Unexpected(std::move(doc).error());
    }
    auto root_res =
        Json::requireObject(doc.value(), "ApplicationMessageReply"_L1);
    if (!root_res)
    {
        return Unexpected(std::move(root_res).error());
    }
    const QJsonObject& root = root_res.value();

    for (auto iter = root.constBegin(); iter != root.constEnd(); ++iter)
    {
        if (iter.key() != "ok"_L1 && iter.key() != "exitCode"_L1 &&
            iter.key() != "message"_L1)
        {
            return Unexpected(
                u"Unexpected field '%1' in ApplicationMessageReply."_s.arg(
                    iter.key()));
        }
    }

    auto ok_res = Json::requireBoolean(root.value("ok"_L1),
                                       "ApplicationMessageReply.ok"_L1);
    if (!ok_res)
    {
        return Unexpected(std::move(ok_res).error());
    }

    auto exit_res = Json::requireInteger(root.value("exitCode"_L1),
                                         "ApplicationMessageReply.exitCode"_L1);
    if (!exit_res)
    {
        return Unexpected(std::move(exit_res).error());
    }
    if (exit_res.value() < 0 || exit_res.value() > 255)
    {
        return Unexpected(
            u"ApplicationMessageReply exitCode out of range (0-255)."_s);
    }

    QString parsed_message;
    if (root.contains("message"_L1))
    {
        auto msg_res = Json::requireString(
            root.value("message"_L1), "ApplicationMessageReply.message"_L1);
        if (!msg_res)
        {
            return Unexpected(std::move(msg_res).error());
        }
        parsed_message = std::move(msg_res).value();
    }

    ok = ok_res.value();
    exit_code = exit_res.value();
    message = std::move(parsed_message);
    return {};
}

Cli::ExitCode ApplicationMessageReply::cliExitCode() const noexcept
{
    if (!ok && exit_code == 0)
    {
        return Cli::ExitCode::GeneralFailure;
    }
    if (exit_code >= 0 &&
        exit_code <= Cli::toInt(Cli::ExitCode::UserActionNeeded))
    {
        return static_cast<Cli::ExitCode>(exit_code);
    }
    return Cli::ExitCode::GeneralFailure;
}

QByteArray ApplicationMessageReply::serialize() const noexcept
{
    QJsonObject root;
    root.insert(u"ok"_s, ok);
    root.insert(u"exitCode"_s, exit_code);
    if (!message.isEmpty())
    {
        root.insert(u"message"_s, message);
    }

    return Json::toText(root);
}
