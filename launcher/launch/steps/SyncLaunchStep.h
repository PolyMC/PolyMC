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

#include <QString>

#include "MessageLevel.h"
#include <pmc/Result.h>
#include "launch/LaunchStep.h"

class SyncLaunchStep final : public LaunchStep
{
    Q_OBJECT
public:
    using ExecuteFn = Result<> (*)(LaunchTask&);
    using FinalizeFn = void (*)(LaunchTask&);

    SyncLaunchStep(LaunchTask* parent, ExecuteFn execute,
                   FinalizeFn finalize = nullptr, bool abortable = false);
    SyncLaunchStep(LaunchTask* parent, QString message,
                   MessageLevel::Enum level);
    ~SyncLaunchStep() override = default;

    void executeTask() override;
    void finalize() override;
    bool canAbort() const override
    {
        return m_abortable;
    }
    bool abort() override;

private:
    ExecuteFn m_execute = nullptr;
    FinalizeFn m_finalize = nullptr;
    QString m_message;
    MessageLevel::Enum m_level = MessageLevel::Launcher;
    bool m_abortable = false;
};
