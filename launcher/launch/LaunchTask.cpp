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
#include "minecraft/MinecraftLogParser.h"
#include "minecraft/auth/AccountList.h"
#include "minecraft/auth/AuthSession.h"
#include "tasks/Task.h"

#include <QCoreApplication>
#include <QPointer>
#include <QProcessEnvironment>
#include <QStringView>

#include <algorithm>
#include <utility>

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
        if (auto* app = qobject_cast<Application*>(QCoreApplication::instance());
            app && app->accounts())
        {
            m_account_to_claim =
                app->accounts()->getAccountByProfileId(session->uuid);
        }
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

void LaunchTask::markGameLaunched()
{
    m_game_launched = true;
    Q_EMIT gameStarted(m_pid);
}

void LaunchTask::executeTask()
{
    if (!isRunning())
    {
        return;
    }
    if (state == LaunchTask::Aborted || m_was_aborted)
    {
        emitFailed(u"Aborted"_s);
        return;
    }
    m_instance->setCrashed(false);
    m_game_launched = false;
    m_game_finished = false;
    m_game_aborted = false;
    m_failed = false;
    m_was_aborted = false;
    m_abort_pending = false;
    m_process_crashed = false;
    m_has_exit_code = false;
    m_exit_code = 0;
    m_fail_reason.clear();
    m_started_steps.clear();
    m_stdout_parser.clear();
    m_stderr_parser.clear();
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
    if (m_was_aborted || m_abort_pending || state == LaunchTask::Aborted)
    {
        return;
    }
    state = LaunchTask::Waiting;
    Q_EMIT readyForLaunch();
}

void LaunchTask::onStepFinished()
{
    flushLogParsers();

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

    if (m_abort_pending || m_was_aborted)
    {
        m_abort_pending = false;
        m_was_aborted = true;
        if (!m_failed)
        {
            m_failed = true;
            m_fail_reason = u"Aborted"_s;
        }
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

    if (m_was_aborted || m_game_aborted)
    {
        state = LaunchTask::Aborted;
    }
    finalizeSteps(false, m_fail_reason);
}

void LaunchTask::finalizeSteps(bool successful, const QString& error)
{
    flushLogParsers();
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
    if (m_was_aborted || m_abort_pending || state == LaunchTask::Aborted)
    {
        return;
    }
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
            if (currentStep < 0 ||
                currentStep >= static_cast<int>(m_steps.size()))
            {
                return false;
            }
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
            m_was_aborted = true;
            state = LaunchTask::Aborted;
            m_instance->setSuspendState(false, false);
            m_instance->setRunning(false);
            if (isRunning())
            {
                emitFailed(u"Aborted"_s);
            }
            return true;
        }
        case LaunchTask::Running:
        case LaunchTask::Waiting:
        {
            if (currentStep < 0 ||
                currentStep >= static_cast<int>(m_steps.size()))
            {
                return false;
            }
            auto* step = m_steps[currentStep].get();
            if (!step->canAbort())
            {
                m_abort_pending = true;
                return false;
            }
            // step->abort() may synchronously emit failed and destroy this
            // LaunchTask before returning; mark aborted first and never touch
            // `this` unless the QPointer confirms it is still alive.
            const QPointer<LaunchTask> self(this);
            const State previous_state = state;
            const bool previous_was_aborted = m_was_aborted;
            const int step_index = currentStep;
            m_was_aborted = true;
            state = LaunchTask::Aborted;
            if (step->abort())
            {
                return true;
            }
            if (!self || isFinished() || currentStep != step_index)
            {
                return false;
            }
            m_was_aborted = previous_was_aborted;
            state = previous_state;
            m_abort_pending = true;
            break;
        }
        default:
            break;
    }
    return false;
}

bool LaunchTask::requestGameStop()
{
    if (state != LaunchTask::Running && state != LaunchTask::Waiting)
    {
        return false;
    }
    if (currentStep < 0 || currentStep >= static_cast<int>(m_steps.size()))
    {
        return false;
    }
    return m_steps[currentStep]->requestGracefulStop();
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
            QStringLiteral(
                "Stopped watching the game log because the log length surpassed "
                "%1 lines.\n"
                "You may have to fix your mods because the game is still "
                "logging to files and likely wasting harddrive space at an "
                "alarming rate!")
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

void LaunchTask::appendParsedItems(
    const QList<MinecraftLogParser::Item>& items,
    MessageLevel::Enum streamlevel)
{
    if (items.isEmpty())
    {
        return;
    }

    auto* model = getLogModel();
    QList<MinecraftLogParser::FormattedLine> formatted;
    for (const auto& item : items)
    {
        if (item.m_kind == MinecraftLogParser::Item::Kind::Event)
        {
            formatted.clear();
            MinecraftLogParser::formatEvent(item.m_event, formatted);
            for (const auto& line : std::as_const(formatted))
            {
                const QString censored = censorPrivateInfo(line.m_text);
                model->append(line.m_level, censored);
                Q_EMIT logLineAdded(censored, line.m_level);
            }
            continue;
        }

        QString text = item.m_text;
        MessageLevel::Enum resolved = MessageLevel::fromLine(text);
        if (resolved == MessageLevel::Unknown)
        {
            resolved = MinecraftLogParser::guessLevel(
                text, model->previousLevel(), streamlevel);
        }
        const QString censored = censorPrivateInfo(std::move(text));
        model->append(resolved, censored);
        Q_EMIT logLineAdded(censored, resolved);
    }
}

void LaunchTask::flushLogParsers()
{
    if (m_stdout_parser.hasPendingData())
    {
        QList<MinecraftLogParser::Item> items;
        m_stdout_parser.flush(items);
        appendParsedItems(items, MessageLevel::StdOut);
    }
    if (m_stderr_parser.hasPendingData())
    {
        QList<MinecraftLogParser::Item> items;
        m_stderr_parser.flush(items);
        appendParsedItems(items, MessageLevel::StdErr);
    }
}

void LaunchTask::onLogLines(const QStringList& lines, MessageLevel::Enum level)
{
    if (level == MessageLevel::StdOut || level == MessageLevel::StdErr)
    {
        auto& parser =
            level == MessageLevel::StdErr ? m_stderr_parser : m_stdout_parser;
        QList<MinecraftLogParser::Item> items;
        items.reserve(lines.size());
        for (const auto& line : lines)
        {
            parser.feedLine(line, items);
        }
        appendParsedItems(items, level);
        return;
    }

    for (const auto& line : lines)
    {
        onLogLine(line, level);
    }
}

void LaunchTask::onLogLine(QString line, MessageLevel::Enum level)
{
    if (level == MessageLevel::StdOut || level == MessageLevel::StdErr)
    {
        auto& parser =
            level == MessageLevel::StdErr ? m_stderr_parser : m_stdout_parser;
        QList<MinecraftLogParser::Item> items;
        parser.feedLine(line, items);
        appendParsedItems(items, level);
        return;
    }

    // if the launcher part set a log level, use it
    const auto inner_level = MessageLevel::fromLine(line);
    if (inner_level != MessageLevel::Unknown)
    {
        level = inner_level;
    }

    auto* model = getLogModel();

    // If the level is still undetermined, guess level
    if (level == MessageLevel::Unknown)
    {
        level = MinecraftLogParser::guessLevel(line, model->previousLevel(),
                                               level);
    }

    // censor private user info
    line = censorPrivateInfo(std::move(line));

    model->append(level, line);
    Q_EMIT logLineAdded(line, level);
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
    const bool aborted = (state == LaunchTask::Aborted) || m_game_aborted;
    state = aborted ? LaunchTask::Aborted : LaunchTask::Failed;
    m_instance->setSuspendState(false, false);
    m_instance->setRunning(false);
    if (!aborted)
    {
        m_instance->setCrashed(true);
    }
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

#include "moc_LaunchTask.cpp"
