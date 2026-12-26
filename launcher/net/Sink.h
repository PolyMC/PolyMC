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

#include "tasks/Task.h"

#include "Validator.h"

namespace Net
{
class Sink
{
public:
    Sink() = default;
    virtual ~Sink() = default;

    virtual Task::State init(QNetworkRequest& request) = 0;
    virtual Task::State write(QByteArray& data) = 0;
    virtual Task::State abort() = 0;
    virtual Task::State finalize(QNetworkReply& reply) = 0;

    virtual bool hasLocalData() = 0;

    QString lastError() const
    {
        return m_last_error;
    }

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
    void setLastError(QString error)
    {
        m_last_error = std::move(error);
    }

    bool initAllValidators(QNetworkRequest& request)
    {
        for (auto& validator : m_validators)
        {
            if (!validator->init(request))
            {
                return false;
            }
        }
        return true;
    }
    bool finalizeAllValidators(QNetworkReply& reply)
    {
        for (auto& validator : m_validators)
        {
            if (!validator->validate(reply))
            {
                return false;
            }
        }
        return true;
    }
    bool failAllValidators()
    {
        bool success = true;
        for (auto& validator : m_validators)
        {
            success &= validator->abort();
        }
        return success;
    }
    bool writeAllValidators(QByteArray& data)
    {
        for (auto& validator : m_validators)
        {
            if (!validator->write(data))
            {
                return false;
            }
        }
        return true;
    }

    std::vector<std::unique_ptr<Validator>> m_validators;
    QString m_last_error;
};
}  // namespace Net
