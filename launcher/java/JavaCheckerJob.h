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
#include <QString>
#include <utility>
#include <vector>
#include "JavaChecker.h"
#include "tasks/Task.h"
#include "QObjectPtr.h"

class JavaCheckerJob;
using JavaCheckerJobPtr = unique_qobject_ptr<JavaCheckerJob>;

// FIXME: this just seems horribly redundant
class JavaCheckerJob : public Task
{
    Q_OBJECT
public:
    explicit JavaCheckerJob(const QString& name) : Task(), m_job_name(name) {}
    virtual ~JavaCheckerJob() {}

    bool addJavaCheckerAction(JavaCheckerPtr action)
    {
        auto* checker = action.get();
        javacheckers.push_back(std::move(action));
        // if this is already running, the action needs to be started right
        // away!
        if (isRunning())
        {
            javaresults.append(JavaCheckResult());
            setProgress(num_finished, static_cast<qint64>(javacheckers.size()));
            connect(checker, &JavaChecker::checkFinished, this,
                    &JavaCheckerJob::partFinished);
            checker->performCheck();
        }
        return true;
    }
    QList<JavaCheckResult> getResults() const
    {
        return javaresults;
    }

private Q_SLOTS:
    void partFinished(const JavaCheckResult& result);

protected:
    virtual void executeTask() override;

private:
    QString m_job_name;
    std::vector<JavaCheckerPtr> javacheckers;
    QList<JavaCheckResult> javaresults;
    int num_finished = 0;
};
