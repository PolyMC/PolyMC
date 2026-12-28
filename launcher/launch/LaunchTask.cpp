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
 *      Authors: Orochimarufan <orochimarufan.x3@gmail.com>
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

#include "launch/LaunchTask.h"
#include "Application.h"
#include "MessageLevel.h"
#include "minecraft/auth/AccountList.h"
#include "minecraft/auth/AuthSession.h"
#include "tasks/Task.h"

#include <QProcessEnvironment>
#include <QStringView>

#include <algorithm>

using namespace Qt::StringLiterals;

void LaunchTask::init()
{
    m_instance->setRunning(true);
}

unique_qobject_ptr<LaunchTask> LaunchTask::create(InstancePtr instance)
{
    unique_qobject_ptr<LaunchTask> task(new LaunchTask(instance));
    task->init();
    return task;
}

LaunchTask::LaunchTask(InstancePtr instance) : m_instance(instance)
{
}

LaunchTask::~LaunchTask()
{
    releaseSessionAccount();
}

void LaunchTask::setSessionAccountToClaim(AuthSessionPtr session)
{
    if (session && session->status == AuthSession::Status::PlayableOnline &&
        !session->demo)
    {
        m_account_to_claim =
            APPLICATION->accounts()->getAccountByProfileId(session->uuid);
    }
}

void LaunchTask::claimSessionAccount()
{
    if (m_account_to_claim && !m_account_claimed)
    {
        m_account_to_claim->incrementUses();
        m_account_claimed = true;
    }
}

void LaunchTask::releaseSessionAccount()
{
    if (m_account_claimed && m_account_to_claim)
    {
        m_account_claimed = false;
        m_account_to_claim->decrementUses();
    }
}

void LaunchTask::appendStep(unique_qobject_ptr<LaunchStep> step)
{
    m_steps.push_back(std::move(step));
}

void LaunchTask::prependStep(unique_qobject_ptr<LaunchStep> step)
{
    m_steps.push_front(std::move(step));
}

void LaunchTask::executeTask()
{
    m_instance->setCrashed(false);
    m_game_launched = false;
    m_failed = false;
    m_was_aborted = false;
    m_has_exit_code = false;
    m_exit_code = 0;
    m_fail_reason.clear();
    m_started_steps.clear();
    currentStep = -1;
    if (m_steps.empty())
    {
        state = LaunchTask::Finished;
        emitSucceeded();
        return;
    }
    state = LaunchTask::Running;
    onStepFinished();
}

void LaunchTask::onReadyForLaunch()
{
    state = LaunchTask::Waiting;
    Q_EMIT readyForLaunch();
}

void LaunchTask::onStepFinished()
{
    // initial -> just start the first step
    if (currentStep == -1)
    {
        currentStep = 0;
        m_started_steps.push_back(currentStep);
        m_steps[currentStep]->start();
        return;
    }

    auto* step = m_steps[currentStep].get();
    if (!step->wasSuccessful() && !m_failed)
    {
        m_failed = true;
        m_fail_reason = step->failReason();
    }

    if (!m_failed)
    {
        // end?
        if (currentStep == static_cast<int>(m_steps.size()) - 1)
        {
            finalizeSteps(true, QString());
        }
        else
        {
            currentStep++;
            m_started_steps.push_back(currentStep);
            m_steps[currentStep]->start();
        }
        return;
    }

    if (m_game_launched)
    {
        for (int next = currentStep + 1;
             next < static_cast<int>(m_steps.size()); ++next)
        {
            if (m_steps[next]->runAfterGameExit())
            {
                currentStep = next;
                state = LaunchTask::Running;
                m_started_steps.push_back(currentStep);
                m_steps[currentStep]->start();
                return;
            }
        }
    }

    if (m_was_aborted)
    {
        state = LaunchTask::Aborted;
    }
    finalizeSteps(false, m_fail_reason);
}

void LaunchTask::finalizeSteps(bool successful, const QString& error)
{
    for (auto it = m_started_steps.rbegin(); it != m_started_steps.rend(); ++it)
    {
        m_steps[*it]->finalize();
    }
    if (successful)
    {
        emitSucceeded();
    }
    else
    {
        emitFailed(error);
    }
}

void LaunchTask::onProgressReportingRequested()
{
    state = LaunchTask::Waiting;
    Q_EMIT requestProgress(m_steps[currentStep].get());
}

void LaunchTask::setCensorFilter(QMap<QString, QString> filter)
{
    m_censorFilter = std::move(filter);
}

QString LaunchTask::censorPrivateInfo(QString in) const
{
    auto iter = m_censorFilter.cbegin();
    while (iter != m_censorFilter.cend())
    {
        in.replace(iter.key(), iter.value());
        iter++;
    }
    return in;
}

void LaunchTask::proceed()
{
    if (state != LaunchTask::Waiting)
    {
        return;
    }
    state = LaunchTask::Running;
    m_steps[currentStep]->proceed();
}

bool LaunchTask::canAbort() const
{
    switch (state)
    {
        case LaunchTask::Aborted:
        case LaunchTask::Failed:
        case LaunchTask::Finished:
            return false;
        case LaunchTask::NotStarted:
            return true;
        case LaunchTask::Running:
        case LaunchTask::Waiting:
        {
            const auto* step = m_steps[currentStep].get();
            return step->canAbort();
        }
    }
    return false;
}

bool LaunchTask::abort()
{
    switch (state)
    {
        case LaunchTask::Aborted:
        case LaunchTask::Failed:
        case LaunchTask::Finished:
            return true;
        case LaunchTask::NotStarted:
        {
            state = LaunchTask::Aborted;
            emitFailed(u"Aborted"_s);
            return true;
        }
        case LaunchTask::Running:
        case LaunchTask::Waiting:
        {
            auto* step = m_steps[currentStep].get();
            if (!step->canAbort())
            {
                return false;
            }
            if (step->abort())
            {
                m_was_aborted = true;
                state = LaunchTask::Aborted;
                return true;
            }
        }
        default:
            break;
    }
    return false;
}

bool LaunchTask::canSuspend() const
{
    return currentStep >= 0 && currentStep < static_cast<int>(m_steps.size()) &&
           m_steps[currentStep]->canSuspend();
}

bool LaunchTask::isSuspended() const
{
    return canSuspend() && m_steps[currentStep]->isSuspended();
}

bool LaunchTask::suspend()
{
    return canSuspend() && m_steps[currentStep]->suspend();
}

bool LaunchTask::resume()
{
    return canSuspend() && m_steps[currentStep]->resume();
}

void LaunchTask::onSuspendStateChanged()
{
    m_instance->setSuspendState(canSuspend(), isSuspended());
}

LogModel* LaunchTask::getLogModel()
{
    if (!m_logModel)
    {
        m_logModel.reset(new LogModel());
        m_logModel->setMaxLines(m_instance->getConsoleMaxLines());
        m_logModel->setStopOnOverflow(
            m_instance->shouldStopOnConsoleOverflow());
        // FIXME: should this really be here?
        m_logModel->setOverflowMessage(
            tr("Stopped watching the game log because the log length surpassed "
               "%1 lines.\n"
               "You may have to fix your mods because the game is still "
               "logging to files and"
               " likely wasting harddrive space at an alarming rate!")
                .arg(m_logModel->getMaxLines()));
    }
    return m_logModel.get();
}

void LaunchTask::clearLog()
{
    if (m_logModel)
    {
        m_logModel->clear();
        m_logModel.reset();
    }
}

void LaunchTask::onLogLines(const QStringList& lines, MessageLevel::Enum level)
{
    for (const auto& line : lines)
    {
        onLogLine(line, level);
    }
}

void LaunchTask::onLogLine(QString line, MessageLevel::Enum level)
{
    // if the launcher part set a log level, use it
    const auto inner_level = MessageLevel::fromLine(line);
    if (inner_level != MessageLevel::Unknown)
    {
        level = inner_level;
    }

    // If the level is still undetermined, guess level
    if (level == MessageLevel::StdErr || level == MessageLevel::StdOut ||
        level == MessageLevel::Unknown)
    {
        level = m_instance->guessLevel(line, level);
    }

    // censor private user info
    line = censorPrivateInfo(line);

    auto& model = *getLogModel();
    model.append(level, line);
}

void LaunchTask::emitSucceeded()
{
    state = LaunchTask::Finished;
    m_instance->setSuspendState(false, false);
    m_instance->setRunning(false);
    Task::emitSucceeded();
}

void LaunchTask::emitFailed(QString reason)
{
    if (state != LaunchTask::Aborted)
    {
        state = LaunchTask::Failed;
    }
    m_instance->setSuspendState(false, false);
    m_instance->setRunning(false);
    m_instance->setCrashed(true);
    Task::emitFailed(reason);
}

namespace
{
bool longerStringFirst(const QString& a, const QString& b)
{
    return a.size() > b.size();
}

QStringList sortedEnvironmentKeys(const QProcessEnvironment& env)
{
    QStringList keys = env.keys();
    std::sort(keys.begin(), keys.end(), &longerStringFirst);
    return keys;
}

void substituteVariablesInString(QString& str, const QProcessEnvironment& env,
                                 const QStringList& keys)
{
    if (!str.contains(u'$'))
    {
        return;
    }

    QString out;
    out.reserve(str.size());
    qsizetype pos = 0;
    while (pos < str.size())
    {
        const qsizetype dollar = str.indexOf(u'$', pos);
        if (dollar == -1)
        {
            out.append(QStringView(str).sliced(pos));
            break;
        }
        out.append(QStringView(str).sliced(pos, dollar - pos));

        const QStringView after_dollar = QStringView(str).sliced(dollar + 1);
        bool matched = false;
        for (const QString& key : keys)
        {
            if (!key.isEmpty() && after_dollar.startsWith(key))
            {
                out.append(env.value(key));
                pos = dollar + 1 + key.size();
                matched = true;
                break;
            }
        }
        if (!matched)
        {
            out.append(u'$');
            pos = dollar + 1;
        }
    }
    str = std::move(out);
}
}  // namespace

void LaunchTask::substituteVariables(QStringList& args) const
{
    auto env = m_instance->createEnvironment();
    if (m_has_exit_code)
    {
        env.insert(u"INST_EXITCODE"_s, QString::number(m_exit_code));
    }
    const QStringList keys = sortedEnvironmentKeys(env);
    for (QString& arg : args)
    {
        substituteVariablesInString(arg, env, keys);
    }
}

void LaunchTask::substituteVariables(QString& cmd) const
{
    auto env = m_instance->createEnvironment();
    if (m_has_exit_code)
    {
        env.insert(u"INST_EXITCODE"_s, QString::number(m_exit_code));
    }
    const QStringList keys = sortedEnvironmentKeys(env);
    substituteVariablesInString(cmd, env, keys);
}

#include "moc_LaunchTask.cpp"
