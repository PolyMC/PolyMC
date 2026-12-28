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
#include <QObject>
#include <QPointer>
#include <QString>

#include "minecraft/VersionFilterData.h"
#include "net/Mode.h"
#include "net/NetJob.h"
#include "tasks/Task.h"

class MinecraftInstance;

class MinecraftUpdate : public Task
{
    Q_OBJECT
public:
    // Launching resolves components first, then picks Java, then downloads the
    // files since native library selection depends on the chosen Java arch.
    enum class Part
    {
        All,
        Components,
        Files,
    };

    enum class ComponentMode
    {
        Online,
        Offline,
        OfflineWithOnlineFallback,
    };

    explicit MinecraftUpdate(MinecraftInstance* instance,
                             Part part = Part::All,
                             ComponentMode mode = ComponentMode::Online,
                             QObject* parent = nullptr);
    ~MinecraftUpdate() override = default;

    void executeTask() override;
    bool canAbort() const override;

private Q_SLOTS:
    bool abort() override;
    void onSubtaskSucceeded();
    void onSubtaskFailed(QString error);
    void onSubtaskAborted();

private:
    enum class Phase
    {
        Components,
        Libraries,
        FmlLibraries,
        AssetIndex,
        Assets,
    };

    void clearCurrentTask();
    void runOwnedJob(Phase phase, NetJob::Ptr job);
    void attachTask(Phase phase, Task* task);
    void startComponents(Net::Mode mode);
    void handleComponentsFailure(const QString& error);
    void startLibraries();
    void startFmlLibraries();
    void finishFmlLibraries();
    void startAssetIndex();
    void startAssets();

    MinecraftInstance* m_inst = nullptr;
    Part m_part = Part::All;
    ComponentMode m_component_mode = ComponentMode::Online;
    Phase m_phase = Phase::Components;
    NetJob::Ptr m_owned_job;
    QPointer<Task> m_current_task;
    QList<FMLlib> m_fml_libs_to_process;
    bool m_tried_online_fallback = false;
    bool m_abort = false;
};
