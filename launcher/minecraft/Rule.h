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

#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QTypeInfo>
#include <utility>
#include "RuntimeContext.h"

class Library;

enum RuleAction
{
    Allow,
    Disallow,
    Defer
};

class Rule
{
public:
    static Rule createImplicit(RuleAction result) noexcept
    {
        return Rule(result);
    }

    static Rule createOs(RuleAction result, QString system,
                         QString regexp = {}) noexcept
    {
        return Rule(result, std::move(system), std::move(regexp));
    }

    [[nodiscard]] RuleAction apply(const Library* parent,
                                   const RuntimeContext& context) const
    {
        if (applies(parent, context))
        {
            return m_result;
        }
        return Defer;
    }

    [[nodiscard]] QJsonObject toJson() const;

private:
    explicit Rule(RuleAction result) noexcept : m_result(result)
    {
    }

    Rule(RuleAction result, QString system, QString regexp) noexcept
        : m_result(result),
          m_system(std::move(system)),
          m_version_regexp(std::move(regexp)),
          m_has_os(true)
    {
    }

    [[nodiscard]] bool applies(const Library* /*parent*/,
                               const RuntimeContext& context) const
    {
        return !m_has_os || context.classifierMatches(m_system);
    }

    RuleAction m_result = Defer;
    QString m_system;
    QString m_version_regexp;
    bool m_has_os = false;
};

Q_DECLARE_TYPEINFO(Rule, Q_RELOCATABLE_TYPE);

QList<Rule> rulesFromJsonV4(const QJsonObject& object);
