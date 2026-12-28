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

#include <utility>

#include "QObjectPtr.h"
#include "launch/LaunchStep.h"

class Update final : public LaunchStep
{
    Q_OBJECT
public:
    Update(LaunchTask* parent, Task::Ptr task)
        : LaunchStep(parent), m_task(std::move(task))
    {
    }
    ~Update() override = default;

    void executeTask() override;
    bool canAbort() const override;
    void proceed() override;

public Q_SLOTS:
    bool abort() override;

private Q_SLOTS:
    void updateFinished();

private:
    Task::Ptr m_task;
    Task::Ptr m_update_task;
    bool m_aborted = false;
};
