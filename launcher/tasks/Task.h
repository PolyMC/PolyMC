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

#include <QObject>
#include <QRunnable>
#include <QString>
#include <QStringList>

#include "Logging.h"
#include "QObjectPtr.h"

class Task : public QObject, public QRunnable
{
    Q_OBJECT
public:
    using Ptr = unique_qobject_ptr<Task>;

    enum class State
    {
        Inactive,
        Running,
        Succeeded,
        Failed,
        AbortedByUser
    };
    Q_ENUM(State)

public:
    explicit Task(QObject* parent = nullptr);
    virtual ~Task() = default;

    bool isRunning() const noexcept;
    bool isFinished() const noexcept;
    bool wasSuccessful() const noexcept;

    /*!
     * MultiStep tasks are combinations of multiple tasks into a single logical
     * task. The main usage of this is in SequencialTask.
     */
    virtual bool isMultiStep() const
    {
        return false;
    }

    /*!
     * Returns the string that was passed to emitFailed as the error message
     * when the task failed. If the task hasn't failed, returns an empty string.
     */
    QString failReason() const noexcept;

    virtual QStringList warnings() const;

    virtual bool canAbort() const
    {
        return m_can_abort;
    }

    State getState() const noexcept
    {
        return m_state;
    }

    QString getStatus() const noexcept
    {
        return m_status;
    }
    virtual QString getStepStatus() const
    {
        return m_status;
    }

    qint64 getProgress() const noexcept
    {
        return m_progress;
    }
    qint64 getTotalProgress() const noexcept
    {
        return m_progressTotal;
    }
    virtual qint64 getStepProgress() const
    {
        return 0;
    }
    virtual qint64 getStepTotalProgress() const
    {
        return 100;
    }
    QString getProgressFormat() const noexcept
    {
        return m_progress_format;
    }
    virtual QString getStepProgressFormat() const
    {
        return m_progress_format;
    }

    virtual qint64 expectedSize() const
    {
        return m_expected_size;
    }
    void setExpectedSize(qint64 size) noexcept
    {
        m_expected_size = size > 0 ? size : 0;
        if (m_state == State::Inactive && m_expected_size > 0)
        {
            m_progress = 0;
            m_progressTotal = m_expected_size;
        }
    }
    virtual bool reportsByteProgress() const
    {
        return false;
    }
    virtual bool wasCacheHit() const
    {
        return false;
    }

protected:
    void logWarning(const QString& line);
    virtual const QLoggingCategory& logCategory() const;

private:
    QString describe() const;

Q_SIGNALS:
    void started();
    void progress(qint64 current, qint64 total);
    void finished();
    void succeeded();
    void aborted();
    void failed(QString reason);
    void status(QString status);
    void stepStatus(QString status);
    void details(QString details);
    void progressFormat(QString format);

    /** Emitted when the canAbort() status has changed.
     */
    void abortStatusChanged(bool abortable);

public Q_SLOTS:
    // QRunnable's interface
    void run() override
    {
        start();
    }

    virtual void start();
    virtual bool abort()
    {
        if (canAbort())
        {
            emitAborted();
        }
        return canAbort();
    }

    void setAbortable(bool abortable)
    {
        m_can_abort = abortable;
        Q_EMIT abortStatusChanged(abortable);
    }

protected:
    virtual void executeTask() = 0;

protected Q_SLOTS:
    virtual void emitSucceeded();
    virtual void emitAborted();
    virtual void emitFailed(QString reason = QStringLiteral(""));

public Q_SLOTS:
    void setStatus(const QString& status);
    void setProgress(qint64 current, qint64 total);
    void setProgressFormat(const QString& format);

protected:
    State m_state = State::Inactive;
    QStringList m_Warnings;
    QString m_failReason = QStringLiteral("");
    QString m_status;
    QString m_progress_format;
    // 64 bit like setProgress(), so byte counts of large downloads aren't cut
    // off
    qint64 m_progress = 0;
    qint64 m_progressTotal = 100;
    qint64 m_expected_size = 0;

private:
    // Change using setAbortStatus
    bool m_can_abort = false;
};
