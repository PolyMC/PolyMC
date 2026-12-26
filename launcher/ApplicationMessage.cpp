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
#include "Json.h"

using namespace Qt::StringLiterals;

Result<> ApplicationMessage::parse(const QByteArray& input) noexcept
{
    auto doc = Json::requireDocument(input, "ApplicationMessage"_L1);
    if (!doc)
    {
        return Unexpected(std::move(doc).error());
    }
    auto root = Json::requireObject(doc.value(), "ApplicationMessage"_L1);
    if (!root)
    {
        return Unexpected(std::move(root).error());
    }

    command = root.value().value("command"_L1).toString();
    args.clear();

    const auto parsed_args = root.value().value("args"_L1).toObject();
    for (auto iter = parsed_args.begin(); iter != parsed_args.end(); ++iter)
    {
        args[iter.key()] = iter.value().toString();
    }
    return {};
}

QByteArray ApplicationMessage::serialize() const noexcept
{
    QJsonObject root;
    root.insert(u"command"_s, command);
    QJsonObject out_args;
    for (auto iter = args.begin(); iter != args.end(); ++iter)
    {
        out_args[iter.key()] = iter.value();
    }
    root.insert(u"args"_s, out_args);

    return Json::toText(root);
}
