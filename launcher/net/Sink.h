// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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

#include <QByteArray>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QString>

#include <memory>
#include <utility>
#include <vector>

#include "Result.h"
#include "Validator.h"

namespace Net
{
class Sink
{
public:
    enum class InitStatus
    {
        Running,
        CacheHit,
    };

    Sink() = default;
    virtual ~Sink() = default;

    [[nodiscard]] virtual Result<InitStatus> init(QNetworkRequest& request) = 0;
    [[nodiscard]] virtual Result<> write(QByteArray& data) = 0;
    virtual void abort() = 0;
    [[nodiscard]] virtual Result<> finalize(QNetworkReply& reply) = 0;

    virtual bool hasLocalData() = 0;

    void addValidator(std::unique_ptr<Validator> validator)
    {
        if (validator)
        {
            m_validators.push_back(std::move(validator));
        }
    }

    void addValidator(Validator* validator)
    {
        addValidator(std::unique_ptr<Validator>(validator));
    }

protected:
    [[nodiscard]] Result<> initAllValidators(QNetworkRequest& request)
    {
        for (auto& validator : m_validators)
        {
            if (auto res = validator->init(request); !res)
            {
                return res;
            }
        }
        return {};
    }
    [[nodiscard]] Result<> finalizeAllValidators(QNetworkReply& reply)
    {
        for (auto& validator : m_validators)
        {
            if (auto res = validator->validate(reply); !res)
            {
                return res;
            }
        }
        return {};
    }
    void failAllValidators()
    {
        for (auto& validator : m_validators)
        {
            validator->abort();
        }
    }
    [[nodiscard]] Result<> writeAllValidators(QByteArray& data)
    {
        for (auto& validator : m_validators)
        {
            if (auto res = validator->write(data); !res)
            {
                return res;
            }
        }
        return {};
    }

    std::vector<std::unique_ptr<Validator>> m_validators;
};
}  // namespace Net
