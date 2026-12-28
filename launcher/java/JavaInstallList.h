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
#include <QVariant>
#include <vector>

#include "BaseVersion.h"
#include "BaseVersionList.h"
#include "JavaChecker.h"
#include "JavaInstall.h"
#include "QObjectPtr.h"
#include "tasks/Task.h"

class JavaListLoadTask;

class JavaInstallList : public BaseVersionList
{
    Q_OBJECT

public:
    enum class Status
    {
        NotDone,
        InProgress,
        Done
    };
    Q_ENUM(Status)

    explicit JavaInstallList(QObject* parent = nullptr);

    Task* getLoadTask() override;
    bool isLoaded() override;
    const BaseVersionPtr at(int i) const override;
    int count() const override;

    QVariant data(const QModelIndex& index, int role) const override;
    RoleList providesRoles() const override;

public Q_SLOTS:
    void updateListData(QList<BaseVersionPtr> versions) override;

protected:
    void load();
    Task* getCurrentTask() const;
    void sortVersions();

protected:
    Status m_status = Status::NotDone;
    unique_qobject_ptr<JavaListLoadTask> m_loadTask;
    QList<BaseVersionPtr> m_vlist;
    bool prevIgnoreSymlinks;
};

class JavaListLoadTask : public Task
{
    Q_OBJECT

public:
    explicit JavaListLoadTask(JavaInstallList* list);
    ~JavaListLoadTask() override = default;

    void executeTask() override;

private Q_SLOTS:
    void onCheckerFinished(const JavaCheckResult& result);

private:
    void finishDetection();

    QPointer<JavaInstallList> m_list;
    std::vector<JavaCheckerPtr> m_checkers;
    QList<JavaCheckResult> m_results;
    int m_finished_count = 0;
};
