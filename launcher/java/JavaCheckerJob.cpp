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

#include "JavaCheckerJob.h"
#include "Logging.h"

#include <QDebug>
#include <utility>

void JavaCheckerJob::partFinished(const JavaCheckResult& result)
{
    num_finished++;
    qCDebug(lcJava) << m_job_name.toLocal8Bit() << "progress:" << num_finished << "/"
             << javacheckers.size();
    setProgress(num_finished, static_cast<qint64>(javacheckers.size()));

    if (result.id >= 0 && result.id < javaresults.size())
    {
        javaresults.replace(result.id, result);
    }

    if (num_finished == static_cast<int>(javacheckers.size()))
    {
        emitSucceeded();
    }
}

void JavaCheckerJob::executeTask()
{
    qCDebug(lcJava) << m_job_name.toLocal8Bit() << " started.";
    // Nothing to check means partFinished() is never called
    if (javacheckers.empty())
    {
        QMetaObject::invokeMethod(this, &JavaCheckerJob::emitSucceeded,
                                  Qt::QueuedConnection);
        return;
    }
    for (const auto& checker : std::as_const(javacheckers))
    {
        javaresults.append(JavaCheckResult());
        connect(checker.get(), &JavaChecker::checkFinished, this,
                &JavaCheckerJob::partFinished);
        checker->performCheck();
    }
}

#include "moc_JavaCheckerJob.cpp"
