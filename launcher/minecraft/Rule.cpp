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

#include <QJsonObject>
#include <QJsonArray>
#include <utility>

#include "Rule.h"

using namespace Qt::StringLiterals;

RuleAction RuleAction_fromString(const QString& name)
{
    if (name == "allow"_L1)
    {
        return Allow;
    }
    if (name == "disallow"_L1)
    {
        return Disallow;
    }
    return Defer;
}

QList<std::shared_ptr<Rule>> rulesFromJsonV4(const QJsonObject& object)
{
    QList<std::shared_ptr<Rule>> rules;
    const auto rules_value = object.value(u"rules"_s);
    if (!rules_value.isArray())
    {
        return rules;
    }

    const QJsonArray rule_list = rules_value.toArray();
    for (const auto rule_value : std::as_const(rule_list))
    {
        if (!rule_value.isObject())
        {
            continue;
        }
        const auto rule_object = rule_value.toObject();
        const auto action_value = rule_object.value(u"action"_s);
        if (!action_value.isString())
        {
            continue;
        }
        const auto action = RuleAction_fromString(action_value.toString());
        if (action == Defer)
        {
            continue;
        }

        const auto os_value = rule_object.value(u"os"_s);
        if (!os_value.isObject())
        {
            // add a new implicit action rule
            rules.append(ImplicitRule::create(action));
            continue;
        }

        const auto os_object = os_value.toObject();
        const auto os_name_value = os_object.value(u"name"_s);
        if (!os_name_value.isString())
        {
            continue;
        }
        const QString os_name = os_name_value.toString();
        const QString version_regex = os_object.value(u"version"_s).toString();
        // add a new OS rule
        rules.append(OsRule::create(action, os_name, version_regex));
    }
    return rules;
}

QJsonObject ImplicitRule::toJson()
{
    QJsonObject rule_object;
    rule_object.insert(u"action"_s,
                       m_result == Allow ? u"allow"_s : u"disallow"_s);
    return rule_object;
}

QJsonObject OsRule::toJson()
{
    QJsonObject rule_object;
    rule_object.insert(u"action"_s,
                       m_result == Allow ? u"allow"_s : u"disallow"_s);
    QJsonObject os_object;
    os_object.insert(u"name"_s, m_system);
    if (!m_version_regexp.isEmpty())
    {
        os_object.insert(u"version"_s, m_version_regexp);
    }
    rule_object.insert(u"os"_s, os_object);
    return rule_object;
}
