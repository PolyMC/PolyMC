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

#include "Task.h"
#include <pmc/BitCast.h>
#include "Logging.h"

#include <QDebug>
#include <QTextStream>

using namespace Qt::StringLiterals;

Task::Task(QObject* parent) : QObject(parent)
{
    setAutoDelete(false);
}

const QLoggingCategory& Task::logCategory() const
{
    return lcTask();
}

void Task::setStatus(const QString& status)
{
    if (m_status != status)
    {
        m_status = status;
        Q_EMIT this->status(m_status);
    }
}

void Task::setProgress(qint64 current, qint64 total)
{
    m_progress = current;
    m_progressTotal = total;
    Q_EMIT progress(m_progress, m_progressTotal);
}

void Task::setProgressFormat(const QString& format)
{
    if (m_progress_format != format)
    {
        m_progress_format = format;
        Q_EMIT progressFormat(m_progress_format);
    }
}

void Task::start()
{
    switch (m_state)
    {
        case State::Inactive:
        {
            qCDebug(logCategory())
                << "Task" << describe() << "starting for the first time";
            break;
        }
        case State::AbortedByUser:
        {
            qCDebug(logCategory())
                << "Task" << describe()
                << "restarting for after being aborted by user";
            break;
        }
        case State::Failed:
        {
            qCDebug(logCategory()) << "Task" << describe()
                                   << "restarting for after failing at first";
            break;
        }
        case State::Succeeded:
        {
            qCDebug(logCategory())
                << "Task" << describe()
                << "restarting for after succeeding at first";
            break;
        }
        case State::Running:
        {
            qCWarning(logCategory()) << "The launcher tried to start task"
                                     << describe()
                                     << "while it was already running!";
            return;
        }
    }
    // NOTE: only fall thorugh to here in end states
    m_state = State::Running;
    Q_EMIT started();
    executeTask();
}

void Task::emitFailed(QString reason)
{
    // Don't fail twice.
    if (!isRunning())
    {
        qCCritical(logCategory())
            << "Task" << describe()
            << "failed while not running!!!!: " << reason;
        return;
    }
    m_state = State::Failed;
    m_failReason = reason;
    qCCritical(logCategory()) << "Task" << describe() << "failed: " << reason;
    Q_EMIT failed(reason);
    Q_EMIT finished();
}

void Task::emitAborted()
{
    // Don't abort twice.
    if (!isRunning())
    {
        qCCritical(logCategory())
            << "Task" << describe() << "aborted while not running!!!!";
        return;
    }
    m_state = State::AbortedByUser;
    m_failReason = tr("Aborted.");
    qCDebug(logCategory()) << "Task" << describe() << "aborted.";
    Q_EMIT aborted();
    Q_EMIT finished();
}

void Task::emitSucceeded()
{
    // Don't succeed twice.
    if (!isRunning())
    {
        qCCritical(logCategory())
            << "Task" << describe() << "succeeded while not running!!!!";
        return;
    }
    m_state = State::Succeeded;
    qCDebug(logCategory()) << "Task" << describe() << "succeeded";
    Q_EMIT succeeded();
    Q_EMIT finished();
}

QString Task::describe() const
{
    QString description;
    QTextStream out(&description);
    out << metaObject()->className() << QChar(u'(');
    const QString name = objectName();
    if (name.isEmpty())
    {
        out << u"0x%1"_s.arg(pmc::bitCast<uintptr_t>(this), 0, 16);
    }
    else
    {
        out << name;
    }
    out << QChar(u')');
    out.flush();
    return description;
}

bool Task::isRunning() const noexcept
{
    return m_state == State::Running;
}

bool Task::isFinished() const noexcept
{
    return m_state != State::Running && m_state != State::Inactive;
}

bool Task::wasSuccessful() const noexcept
{
    return m_state == State::Succeeded;
}

QString Task::failReason() const noexcept
{
    return m_failReason;
}

void Task::logWarning(const QString& line)
{
    qCWarning(lcTask) << line;
    m_Warnings.append(line);
}

QStringList Task::warnings() const
{
    return m_Warnings;
}

#include "moc_Task.cpp"
