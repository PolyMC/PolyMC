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

#include <QList>
#include <QProcess>
#include <QString>
#include <QStringList>

#include <launch/LaunchStep.h>
#include "minecraft/launch/MinecraftServerTarget.h"

class QByteArray;
class QTimer;

class PrintInstanceInfo : public LaunchStep
{
    Q_OBJECT
public:
    explicit PrintInstanceInfo(LaunchTask* parent,
                               MinecraftServerTargetPtr server);
    ~PrintInstanceInfo() override;

    void executeTask() override;
    bool canAbort() const override
    {
        return true;
    }
    bool abort() override;

private Q_SLOTS:
    void onProbeFinished(int code, QProcess::ExitStatus status);
    void onProbeError(QProcess::ProcessError error);
    void onProbeTimeout();

private:
    struct ProbeCommand
    {
        QString program;
        QStringList arguments;
        void (*parse)(const QByteArray& output, QStringList& log) = nullptr;
    };

    void runNextProbe();
    void stopProbeProcess();
    void finishTask();

    MinecraftServerTargetPtr m_server_to_join;
    QList<ProbeCommand> m_probes;
    QStringList m_log;
    QProcess* m_process = nullptr;
    QTimer* m_timeout = nullptr;
    int m_probe_index = 0;
};
