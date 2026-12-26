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
#include "DirectJavaLaunch.h"

#include <QDir>
#include <QStandardPaths>
#include <QStringList>
#include <memory>

#include <launch/LaunchTask.h>
#include <minecraft/MinecraftInstance.h>
#include <FileSystem.h>
#include <Commandline.h>

#include "Application.h"

using namespace Qt::StringLiterals;

#ifdef Q_OS_LINUX
#include "gamemode_client.h"
#endif

DirectJavaLaunch::DirectJavaLaunch(LaunchTask* parent) : LaunchStep(parent)
{
    connect(&m_process, &LoggedProcess::log, this, &DirectJavaLaunch::logLines);
    connect(&m_process, &LoggedProcess::stateChanged, this,
            &DirectJavaLaunch::on_state);
    connect(&m_process, &LoggedProcess::suspendStateChanged, this,
            &DirectJavaLaunch::suspendStateChanged);
}

void DirectJavaLaunch::executeTask()
{
    const auto instance = m_parent->instance();
    const std::shared_ptr<MinecraftInstance> minecraft_instance =
        std::dynamic_pointer_cast<MinecraftInstance>(instance);
    QStringList args = minecraft_instance->javaArguments();

    args.append(u"-Djava.library.path="_s + minecraft_instance->getNativePath());

    const auto class_path_entries = minecraft_instance->getClassPath();
    args.append(u"-cp"_s);
    args.append(class_path_entries.join(QDir::listSeparator()));
    args.append(minecraft_instance->getMainClass());

    const QString all_args = args.join(u", "_s);
    Q_EMIT logLine(
        u"Java Arguments:\n["_s + m_parent->censorPrivateInfo(all_args) + u"]\n\n"_s,
        MessageLevel::Launcher);

    const auto java_path = FS::resolveExecutable(instance->javaPath());

    m_process.setProcessEnvironment(instance->createLaunchEnvironment());

    // make detachable - this will keep the process running even if the object
    // is destroyed
    m_process.setDetachable(true);

    const auto minecraft_args =
        minecraft_instance->processMinecraftArgs(m_session, m_serverToJoin);
    args.append(minecraft_args);

    const QString wrapper_command_line = instance->getWrapperCommand().trimmed();
    if (!wrapper_command_line.isEmpty())
    {
        auto wrapper_args = Commandline::splitArgs(wrapper_command_line);
        // Something like "" splits into nothing, which then fails to be found
        // below
        const auto wrapper_command =
            wrapper_args.isEmpty() ? QString() : wrapper_args.takeFirst();
        const auto real_wrapper_command =
            QStandardPaths::findExecutable(wrapper_command);
        if (real_wrapper_command.isEmpty())
        {
            const char* reason =
                QT_TR_NOOP("The wrapper command \"%1\" couldn't be found.");
            Q_EMIT logLine(QString::fromUtf8(reason).arg(wrapper_command),
                         MessageLevel::Fatal);
            emitFailed(tr(reason).arg(wrapper_command));
            return;
        }
        Q_EMIT logLine(u"Wrapper command is:\n"_s + wrapper_command_line + u"\n\n"_s,
                     MessageLevel::Launcher);
        args.prepend(java_path);
        m_process.start(wrapper_command, wrapper_args + args);
    }
    else
    {
        m_process.start(java_path, args);
    }

#ifdef Q_OS_LINUX
    if (instance->settings()->get(u"EnableFeralGamemode"_s).toBool() &&
        APPLICATION->capabilities() & Application::SupportsGameMode)
    {
        const auto pid = m_process.processId();
        if (pid)
        {
            gamemode_request_start_for(pid);
        }
    }
#endif
}

void DirectJavaLaunch::on_state(LoggedProcess::State state)
{
    switch (state)
    {
        case LoggedProcess::FailedToStart:
        {
            //: Error message displayed if instance can't start
            const char* reason = QT_TR_NOOP("Could not launch Minecraft!");
            Q_EMIT logLine(QString::fromUtf8(reason), MessageLevel::Fatal);
            emitFailed(tr(reason));
            return;
        }
        case LoggedProcess::Aborted:
        case LoggedProcess::Crashed:
        {
            m_parent->setPid(-1);
            emitFailed(tr("Game crashed."));
            return;
        }
        case LoggedProcess::Finished:
        {
            m_parent->setPid(-1);
            // if the exit code wasn't 0, report this as a crash
            const auto exit_code = m_process.exitCode();
            if (exit_code != 0)
            {
                emitFailed(tr("Game crashed."));
                return;
            }
            // FIXME: make this work again
            //  m_postlaunchprocess.processEnvironment().insert("INST_EXITCODE",
            //  QString(exit_code)); run post-exit
            emitSucceeded();
            break;
        }
        case LoggedProcess::Running:
            Q_EMIT logLine(u"Minecraft process ID: %1\n\n"_s
                             .arg(m_process.processId()),
                         MessageLevel::Launcher);
            m_parent->setPid(m_process.processId());
            m_parent->instance()->setLastLaunch();
            break;
        default:
            break;
    }
}

void DirectJavaLaunch::setWorkingDirectory(const QString& directory)
{
    m_process.setWorkingDirectory(directory);
}

void DirectJavaLaunch::proceed()
{
    // nil
}

bool DirectJavaLaunch::abort()
{
    const auto state = m_process.state();
    if (state == LoggedProcess::Running || state == LoggedProcess::Starting)
    {
        m_process.kill();
    }
    return true;
}

#include "moc_DirectJavaLaunch.cpp"
