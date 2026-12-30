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

#include "SyncLaunchStep.h"

#include <utility>

#include "launch/LaunchTask.h"

using namespace Qt::StringLiterals;

SyncLaunchStep::SyncLaunchStep(LaunchTask* parent, ExecuteFn execute,
                               FinalizeFn finalize, bool abortable)
    : LaunchStep(parent),
      m_execute(execute),
      m_finalize(finalize),
      m_abortable(abortable)
{
}

SyncLaunchStep::SyncLaunchStep(LaunchTask* parent, QString message,
                               MessageLevel::Enum level)
    : LaunchStep(parent),
      m_message(std::move(message)),
      m_level(level),
      m_abortable(true)
{
}

void SyncLaunchStep::executeTask()
{
    if (!m_execute)
    {
        Q_EMIT logLine(m_message, m_level);
        if (m_level == MessageLevel::Fatal)
        {
            emitFailed(m_message.trimmed());
        }
        else
        {
            emitSucceeded();
        }
        return;
    }

    if (const auto res = m_execute(*m_parent); !res)
    {
        emitFailed(res.error());
        return;
    }
    emitSucceeded();
}

void SyncLaunchStep::finalize()
{
    if (m_finalize)
    {
        m_finalize(*m_parent);
    }
}

bool SyncLaunchStep::abort()
{
    if (!m_abortable)
    {
        return false;
    }
    emitFailed(u"Aborted."_s);
    return true;
}

#include "moc_SyncLaunchStep.cpp"
