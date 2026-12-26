/* Copyright 2013-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include <QString>
#include <utility>

#include <launch/LaunchStep.h>
#include <LoggedProcess.h>
#include <minecraft/auth/AuthSession.h>

#include "MinecraftServerTarget.h"

class DirectJavaLaunch : public LaunchStep
{
    Q_OBJECT
public:
    explicit DirectJavaLaunch(LaunchTask* parent);
    virtual ~DirectJavaLaunch() {};

    virtual void executeTask();
    virtual bool abort();
    virtual void proceed();
    virtual bool canAbort() const
    {
        return true;
    }
    virtual bool canSuspend() const
    {
        return m_process.canSuspend();
    }
    virtual bool isSuspended() const
    {
        return m_process.isSuspended();
    }
    virtual bool suspend()
    {
        return m_process.suspend();
    }
    virtual bool resume()
    {
        return m_process.resume();
    }
    void setWorkingDirectory(const QString& directory);
    void setAuthSession(AuthSessionPtr session)
    {
        m_session = std::move(session);
    }

    void setServerToJoin(MinecraftServerTargetPtr target)
    {
        m_serverToJoin = std::move(target);
    }

private Q_SLOTS:
    void on_state(LoggedProcess::State state);

private:
    LoggedProcess m_process;
    QString m_command;
    AuthSessionPtr m_session;
    MinecraftServerTargetPtr m_serverToJoin;
};
