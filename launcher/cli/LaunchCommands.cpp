// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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
 */

#include "cli/LaunchCommands.h"

#include "Application.h"
#include "ApplicationMessage.h"
#include "InstanceList.h"
#include "LaunchController.h"
#include "QObjectPtr.h"
#include "cli/InstanceLookup.h"
#include "cli/InterruptWatcher.h"
#include "cli/Output.h"
#include "cli/Registry.h"
#include "launch/LaunchTask.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/auth/AccountList.h"

#include <LocalPeer.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>

#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace LaunchCommandsDetail
{

constexpr int k_peer_timeout_ms = 2000;

bool resolveLaunchTargets(Application& app, Output& output,
                          const LaunchStartOptions& opts,
                          InstancePtr& out_instance,
                          MinecraftAccountPtr& out_account, ExitCode& out_code)
{
    const auto instance_res =
        Cli::resolveInstance(app.instances(), opts.m_instance_id);
    if (!instance_res)
    {
        output.writeError(instance_res.error().m_code,
                          instance_res.error().m_message);
        out_code = instance_res.error().m_code;
        return false;
    }
    out_instance = instance_res.value();

    if (!opts.m_profile.isEmpty())
    {
        if (!app.accounts())
        {
            output.writeError(ExitCode::GeneralFailure,
                              u"Account list is not available."_s);
            out_code = ExitCode::GeneralFailure;
            return false;
        }
        const auto account_res =
            LaunchController::resolveAccount(*app.accounts(), opts.m_profile);
        if (!account_res)
        {
            out_code = account_res.error().kind ==
                               LaunchController::AccountLookupError::Ambiguous
                           ? ExitCode::UsageError
                           : ExitCode::NotFound;
            output.writeError(out_code, account_res.error().message);
            return false;
        }
        out_account = account_res.value();
    }

    return true;
}

bool sendPeerControlRequest(Application& app, Output& output,
                            const ApplicationMessage& msg,
                            const QString& not_connected_message,
                            const QString& fallback_error,
                            ApplicationMessageReply& out_reply,
                            ExitCode& out_code)
{
    const auto status = app.sendPeerRequest(msg, out_reply, k_peer_timeout_ms);
    if (status == LocalPeerRequestStatus::NotConnected)
    {
        output.writeError(ExitCode::AlreadyRunning, not_connected_message);
        out_code = ExitCode::AlreadyRunning;
        return false;
    }
    if (status == LocalPeerRequestStatus::TimedOut)
    {
        output.writeError(
            ExitCode::GeneralFailure,
            u"PolyMC did not answer in time; the request may still be "
            "carried out."_s);
        out_code = ExitCode::GeneralFailure;
        return false;
    }
    if (status == LocalPeerRequestStatus::PeerClosed)
    {
        output.writeError(
            ExitCode::GeneralFailure,
            u"PolyMC closed the connection without answering; the request "
            "may or may not have been carried out."_s);
        out_code = ExitCode::GeneralFailure;
        return false;
    }
    if (status != LocalPeerRequestStatus::Ok)
    {
        output.writeError(
            ExitCode::GeneralFailure,
            u"Failed to receive reply from running PolyMC instance; the "
            "request may still have been carried out."_s);
        out_code = ExitCode::GeneralFailure;
        return false;
    }
    if (!out_reply.ok)
    {
        out_code = out_reply.cliExitCode();
        output.writeError(
            out_code,
            out_reply.message.isEmpty() ? fallback_error : out_reply.message);
        return false;
    }
    return true;
}

class LaunchStartCommand final : public Command
{
    Q_OBJECT

public:
    explicit LaunchStartCommand(QObject* parent = nullptr)
        : Command(parent), m_interrupt_watcher(this)
    {
        m_interrupt_watcher.setOneShot(false);
        connect(&m_interrupt_watcher, &InterruptWatcher::interrupted, this,
                &LaunchStartCommand::onInterrupted);
    }

    QString group() const override
    {
        return u"launch"_s;
    }

    QString action() const override
    {
        return u"start"_s;
    }

    QString summary() const override
    {
        return u"Launch an instance"_s;
    }

    QString description() const override
    {
        return u"Launch a Minecraft instance in online, offline, or demo mode. "
               "When no other PolyMC process is running on the data folder, "
               "the launcher runs headlessly until the game exits and maps the "
               "outcome to PolyMC exit codes (0 on game exit 0, 5 on launch "
               "error or non-zero game exit, with the exact gameExitCode in "
               "output). When another PolyMC GUI is already running, the "
               "launch request is forwarded unless --wait or --log-stdout is "
               "used."_s;
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"instance"_s, u"Instance ID or name to launch"_s, true, false},
        };
    }

    QList<OptionSpec> options() const override
    {
        return {
            {u"profile"_s, u'a', u"account"_s,
             u"Account profile name, profile ID, or gamertag"_s, false},
            {u"server"_s, u's', u"address"_s,
             u"Join server on launch (host, host:port, [ipv6], or [ipv6]:port)"_s,
             false},
            {u"offline"_s, QChar(), QString(),
             u"Launch in offline mode (uses the same account rules as the GUI)"_s,
             false},
            {u"offline-name"_s, QChar(), u"name"_s,
             u"Custom player name for offline or demo mode"_s, false},
            {u"demo"_s, QChar(), QString(),
             u"Launch in demo mode (requires Minecraft 1.3.1+ and an account)"_s,
             false},
            {u"wait"_s, u'w', QString(),
             u"Wait for the game to exit (cannot forward to a running GUI)"_s,
             false},
            {u"log-stdout"_s, QChar(), QString(),
             u"Send censored game/launcher log to stdout (with --json, include "
             "in \"log\" array)"_s,
             false},
        };
    }

    bool changesData() const noexcept override
    {
        return true;
    }

    bool supportsForwarding() const noexcept override
    {
        return true;
    }

    bool handleAlreadyRunning(const Context& context,
                              ExitCode& out_code) override
    {
        if (!context.m_output)
        {
            out_code = ExitCode::GeneralFailure;
            return true;
        }

        const auto parsed_res = parseLaunchStartOptions(context.m_args);
        if (!parsed_res)
        {
            context.m_output->writeError(ExitCode::UsageError,
                                         parsed_res.error());
            out_code = ExitCode::UsageError;
            return true;
        }
        const LaunchStartOptions& opts = parsed_res.value();

        if (opts.m_wait || opts.m_log_stdout)
        {
            context.m_output->writeError(
                ExitCode::AlreadyRunning,
                u"Another PolyMC instance is already running on this data "
                "folder; --wait and --log-stdout require launching directly "
                "without another running PolyMC."_s);
            out_code = ExitCode::AlreadyRunning;
            return true;
        }

        if (!context.m_app)
        {
            context.m_output->writeError(
                ExitCode::GeneralFailure,
                u"Launcher application is not available."_s);
            out_code = ExitCode::GeneralFailure;
            return true;
        }

        // Subsystems are loaded read-only before forwarding; validate target
        // instance, account, and demo eligibility locally before hitting IPC.
        InstancePtr instance;
        MinecraftAccountPtr account;
        if (!resolveLaunchTargets(*context.m_app, *context.m_output, opts,
                                  instance, account, out_code))
        {
            return true;
        }

        const QString resolved_id = instance->id();
        ApplicationMessage msg;
        msg.command = u"launch"_s;
        msg.args.insert(u"id"_s, resolved_id);
        msg.args.insert(u"mode"_s, opts.m_mode);
        msg.args.insert(u"noninteractive"_s, u"true"_s);
        if (!opts.m_server_raw.isEmpty())
        {
            msg.args.insert(u"server"_s, opts.m_server_raw);
        }
        if (!opts.m_profile.isEmpty())
        {
            msg.args.insert(u"profile"_s, opts.m_profile);
        }
        if (!opts.m_offline_name.isEmpty())
        {
            msg.args.insert(u"offlineName"_s, opts.m_offline_name);
        }

        ApplicationMessageReply reply;
        if (!sendPeerControlRequest(
                *context.m_app, *context.m_output, msg,
                u"Another PolyMC process is already using this data folder and "
                "cannot accept launch requests."_s,
                u"Failed to launch instance '%1'."_s.arg(resolved_id), reply,
                out_code))
        {
            return true;
        }

        if (context.m_output->isJson())
        {
            QJsonObject obj;
            obj.insert(u"forwarded"_s, true);
            obj.insert(u"command"_s, u"launch"_s);
            obj.insert(u"instance"_s, resolved_id);
            obj.insert(u"mode"_s, opts.m_mode);
            context.m_output->writeJson(obj);
        }
        else
        {
            context.m_output->writeLine(
                u"Forwarded launch of '%1' (%2 mode) to running PolyMC "
                "instance."_s.arg(resolved_id, opts.m_mode));
        }
        out_code = ExitCode::Success;
        return true;
    }

    void start(const Context& context) override
    {
        if (!context.m_output)
        {
            finish(ExitCode::GeneralFailure);
            return;
        }

        const auto parsed_res = parseLaunchStartOptions(context.m_args);
        if (!parsed_res)
        {
            context.m_output->writeError(ExitCode::UsageError,
                                         parsed_res.error());
            finish(ExitCode::UsageError);
            return;
        }
        if (!context.m_app)
        {
            context.m_output->writeError(
                ExitCode::GeneralFailure,
                u"Launcher application is not available."_s);
            finish(ExitCode::GeneralFailure);
            return;
        }
        const LaunchStartOptions& opts = parsed_res.value();

        InstancePtr instance;
        MinecraftAccountPtr target_account;
        ExitCode err_code = ExitCode::GeneralFailure;
        if (!resolveLaunchTargets(*context.m_app, *context.m_output, opts,
                                  instance, target_account, err_code))
        {
            finish(err_code);
            return;
        }

        const QString resolved_id = instance->id();
        if (!instance->canLaunch())
        {
            context.m_output->writeError(
                ExitCode::LaunchFailure,
                u"Instance '%1' cannot be launched."_s.arg(resolved_id));
            finish(ExitCode::LaunchFailure);
            return;
        }

        m_output = context.m_output;
        m_instance = instance;
        m_instance_id = resolved_id;
        m_mode = opts.m_mode;
        m_log_stdout = opts.m_log_stdout;
        m_max_log_lines = qMax(1, instance->getConsoleMaxLines());
        m_captured_logs = QJsonArray();
        m_logs_truncated = false;
        m_abort_requested = false;
        m_game_stop_requested = false;
        m_post_game_interrupt_seen = false;
        m_pid = -1;
        m_launch_task.clear();

        m_controller = makeUniqueQObjectPtr<LaunchController>();
        m_controller->setHeadless(true);
        m_controller->setInstance(instance);
        m_controller->setOnline(opts.m_online);
        m_controller->setDemo(opts.m_demo);
        m_controller->setServerToJoin(opts.m_server_target);
        m_controller->setAccountToUse(target_account);
        if (!opts.m_offline_name.isEmpty())
        {
            m_controller->setOfflinePlayerName(opts.m_offline_name);
        }

        connect(m_controller.get(), &LaunchController::launchTaskCreated, this,
                &LaunchStartCommand::onLaunchTaskCreated);
        connect(m_controller.get(), &Task::succeeded, this,
                &LaunchStartCommand::onLaunchSucceeded);
        connect(m_controller.get(), &Task::failed, this,
                &LaunchStartCommand::onLaunchFailed);
        connect(m_controller.get(), &Task::aborted, this,
                &LaunchStartCommand::onLaunchAborted);

        m_interrupt_watcher.install();
        m_controller->start();
    }

private Q_SLOTS:
    void onInterrupted()
    {
        if (!m_controller)
        {
            return;
        }
        const bool game_launched =
            m_launch_task && m_launch_task->gameLaunched();
        const bool game_finished =
            m_launch_task && m_launch_task->gameFinished();

        const QPointer<LaunchStartCommand> self(this);
        if (!game_launched)
        {
            m_abort_requested = true;
            const bool aborted = m_controller->abortNow();
            if (!aborted && self && m_controller && m_output)
            {
                m_output->writeStatus(
                    u"Interrupt received; waiting for launch step to stop..."_s);
            }
            return;
        }

        if (!game_finished)
        {
            if (!m_game_stop_requested)
            {
                m_game_stop_requested = true;
                if (m_controller->requestGameStop())
                {
                    if (self && m_controller && m_output)
                    {
                        m_output->writeStatus(
                            u"Interrupt received; asking game to exit cleanly "
                            "(send again to force kill)..."_s);
                    }
                    return;
                }
            }
            m_abort_requested = true;
            const bool aborted = m_controller->abortNow();
            if (!aborted && self && m_controller && m_output)
            {
                m_output->writeStatus(
                    u"Second interrupt received; waiting for game to stop..."_s);
            }
            return;
        }

        if (!m_post_game_interrupt_seen)
        {
            m_post_game_interrupt_seen = true;
            if (m_output)
            {
                m_output->writeStatus(
                    u"Interrupt received; waiting for post-exit command to "
                    "finish (send again to abort)..."_s);
            }
            return;
        }

        m_abort_requested = true;
        const bool aborted = m_controller->abortNow();
        if (!aborted && self && m_controller && m_output)
        {
            m_output->writeStatus(
                u"Second interrupt received; stopping post-exit command..."_s);
        }
    }

    void onLaunchTaskCreated(LaunchTask* task)
    {
        m_launch_task = task;
        if (!task)
        {
            return;
        }
        connect(task, &LaunchTask::gameStarted, this,
                &LaunchStartCommand::onGameStarted);
        if (m_log_stdout)
        {
            connect(task, &LaunchTask::logLineAdded, this,
                    &LaunchStartCommand::onLogLineAdded);
        }
    }

    void onGameStarted(qint64 pid)
    {
        m_pid = pid;
    }

    void onLogLineAdded(const QString& line, MessageLevel::Enum /*level*/)
    {
        if (!m_output)
        {
            return;
        }
        if (m_output->isJson())
        {
            if (m_captured_logs.size() < m_max_log_lines)
            {
                m_captured_logs.append(line);
            }
            else
            {
                m_logs_truncated = true;
            }
            return;
        }
        m_output->writeLine(line);
    }

    void onLaunchSucceeded()
    {
        const int game_exit_code =
            (m_launch_task && m_launch_task->hasExitCode())
                ? m_launch_task->exitCode()
                : 0;
        cleanupLaunch();

        if (m_output->isJson())
        {
            QJsonObject obj;
            obj.insert(u"instance"_s, m_instance_id);
            obj.insert(u"mode"_s, m_mode);
            obj.insert(u"launched"_s, true);
            obj.insert(u"gameExitCode"_s, game_exit_code);
            if (m_pid > 0)
            {
                obj.insert(u"pid"_s, m_pid);
            }
            if (m_log_stdout)
            {
                obj.insert(u"log"_s, m_captured_logs);
                obj.insert(u"logTruncated"_s, m_logs_truncated);
            }
            m_output->writeJson(obj);
        }
        else if (!m_log_stdout)
        {
            m_output->writeLine(u"Instance '%1' exited with code %2."_s.arg(
                m_instance_id, QString::number(game_exit_code)));
        }

        m_interrupt_watcher.uninstall();
        finish(ExitCode::Success);
    }

    void onLaunchFailed(QString reason)
    {
        finishFailure(std::move(reason), false);
    }

    void onLaunchAborted()
    {
        finishFailure(u"Launch aborted."_s, true);
    }

private:
    void cleanupLaunch()
    {
        if (m_launch_task)
        {
            disconnect(m_launch_task.data(), nullptr, this, nullptr);
            m_launch_task.clear();
        }
        if (m_controller)
        {
            disconnect(m_controller.get(), nullptr, this, nullptr);
            m_controller.reset();
        }
        if (m_instance)
        {
            m_instance->clearLaunchTask();
        }
    }

    void finishFailure(QString reason, bool aborted_signal)
    {
        const auto failure_kind = m_controller
                                      ? m_controller->failureKind()
                                      : LaunchController::FailureKind::Launch;
        const bool launched = m_launch_task && m_launch_task->gameLaunched();
        const bool has_exit_code =
            m_launch_task && m_launch_task->hasExitCode();
        const int game_exit_code =
            has_exit_code ? m_launch_task->exitCode() : -1;
        const bool game_aborted = m_launch_task && m_launch_task->gameAborted();
        const bool was_aborted =
            aborted_signal || m_abort_requested || game_aborted ||
            (m_launch_task && m_launch_task->wasAborted());
        const bool was_crashed =
            !game_aborted && m_launch_task && m_launch_task->processCrashed();

        cleanupLaunch();

        const ExitCode code =
            (aborted_signal || m_abort_requested)
                ? ExitCode::LaunchFailure
                : exitCodeFromFailureKind(failure_kind);

        QJsonObject details;
        details.insert(u"instance"_s, m_instance_id);
        details.insert(u"mode"_s, m_mode);
        details.insert(u"launched"_s, launched);
        if (m_pid > 0)
        {
            details.insert(u"pid"_s, m_pid);
        }
        if (launched && has_exit_code)
        {
            details.insert(u"gameExitCode"_s, game_exit_code);
            details.insert(u"aborted"_s, was_aborted);
            details.insert(u"crashed"_s, was_crashed);
        }
        else if (was_aborted)
        {
            details.insert(u"aborted"_s, true);
        }
        if (m_log_stdout && m_output->isJson())
        {
            details.insert(u"log"_s, m_captured_logs);
            details.insert(u"logTruncated"_s, m_logs_truncated);
        }

        QString message;
        if (launched && game_aborted)
        {
            message = u"Instance '%1' was killed."_s.arg(m_instance_id);
        }
        else if (launched && was_crashed)
        {
            message =
                has_exit_code && game_exit_code != -1
                    ? u"Instance '%1' crashed (exit code %2)."_s.arg(
                          m_instance_id, QString::number(game_exit_code))
                    : u"Instance '%1' crashed."_s.arg(m_instance_id);
        }
        else if (launched && has_exit_code && game_exit_code != 0)
        {
            message = u"Instance '%1' exited with code %2."_s.arg(
                m_instance_id, QString::number(game_exit_code));
        }
        else if (!reason.trimmed().isEmpty())
        {
            message = reason.trimmed();
        }
        else
        {
            message = u"Failed to launch instance '%1'."_s.arg(m_instance_id);
        }

        m_output->writeError(code, message, details);
        m_interrupt_watcher.uninstall();
        finish(code);
    }

    Output* m_output = nullptr;
    InstancePtr m_instance;
    QString m_instance_id;
    QString m_mode;
    bool m_log_stdout = false;
    int m_max_log_lines = 1000;
    QJsonArray m_captured_logs;
    bool m_logs_truncated = false;
    bool m_abort_requested = false;
    bool m_game_stop_requested = false;
    bool m_post_game_interrupt_seen = false;
    qint64 m_pid = -1;
    InterruptWatcher m_interrupt_watcher;
    QPointer<LaunchTask> m_launch_task;
    unique_qobject_ptr<LaunchController> m_controller;
};

class RemoteInstanceControlCommand final : public Command
{
    Q_OBJECT

public:
    enum class Action
    {
        Kill,
        Pause,
        Resume,
    };

    explicit RemoteInstanceControlCommand(Action action,
                                          QObject* parent = nullptr)
        : Command(parent), m_action(action)
    {
    }

    QString group() const override
    {
        return u"launch"_s;
    }

    QString action() const override
    {
        switch (m_action)
        {
            case Action::Kill:
                return u"kill"_s;
            case Action::Pause:
                return u"pause"_s;
            case Action::Resume:
                return u"resume"_s;
        }
        return {};
    }

    QString summary() const override
    {
        switch (m_action)
        {
            case Action::Kill:
                return u"Kill a running instance"_s;
            case Action::Pause:
                return u"Pause a running instance"_s;
            case Action::Resume:
                return u"Resume a paused instance"_s;
        }
        return {};
    }

    QString description() const override
    {
        switch (m_action)
        {
            case Action::Kill:
                return u"Force-terminate a running Minecraft instance managed "
                       "by a running PolyMC process. Requires --yes because "
                       "killing the game can corrupt world data."_s;
            case Action::Pause:
                return u"Suspend a running Minecraft instance managed by a "
                       "running PolyMC process."_s;
            case Action::Resume:
                return u"Resume a paused Minecraft instance managed by a "
                       "running PolyMC process."_s;
        }
        return {};
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"instance"_s, u"Instance ID or name"_s, true, false},
        };
    }

    QList<OptionSpec> options() const override
    {
        if (m_action == Action::Kill)
        {
            return {
                {u"yes"_s, u'y', QString(),
                 u"Confirm killing the running instance"_s, false},
            };
        }
        return {};
    }

    bool changesData() const noexcept override
    {
        return false;
    }

    void start(const Context& context) override
    {
        if (!context.m_output)
        {
            finish(ExitCode::GeneralFailure);
            return;
        }

        const QString id = context.m_args.m_positional.isEmpty()
                               ? QString()
                               : context.m_args.m_positional.first();
        if (id.isEmpty())
        {
            context.m_output->writeError(ExitCode::UsageError,
                                         u"Instance ID cannot be empty."_s);
            finish(ExitCode::UsageError);
            return;
        }

        if (m_action == Action::Kill && !context.m_args.hasOption(u"yes"_s))
        {
            context.m_output->writeError(
                ExitCode::UserActionNeeded,
                u"Killing a running instance can corrupt world data. Pass "
                "--yes to confirm."_s);
            finish(ExitCode::UserActionNeeded);
            return;
        }

        if (!context.m_app)
        {
            context.m_output->writeError(
                ExitCode::GeneralFailure,
                u"Launcher application is not available."_s);
            finish(ExitCode::GeneralFailure);
            return;
        }

        const auto instance_res =
            Cli::resolveInstance(context.m_app->instances(), id);
        if (!instance_res)
        {
            context.m_output->writeError(instance_res.error().m_code,
                                         instance_res.error().m_message);
            finish(instance_res.error().m_code);
            return;
        }
        const QString resolved_id = instance_res.value()->id();

        if (!context.m_other_instance_running)
        {
            context.m_output->writeError(
                ExitCode::GeneralFailure,
                u"Instance '%1' is not running."_s.arg(resolved_id));
            finish(ExitCode::GeneralFailure);
            return;
        }

        ApplicationMessage msg;
        msg.command = action();
        msg.args.insert(u"id"_s, resolved_id);

        ApplicationMessageReply reply;
        ExitCode err_code = ExitCode::GeneralFailure;
        if (!sendPeerControlRequest(
                *context.m_app, *context.m_output, msg,
                u"Another PolyMC process is using this data folder and cannot "
                "accept remote control requests."_s,
                u"Failed to %1 instance '%2'."_s.arg(action(), resolved_id),
                reply, err_code))
        {
            finish(err_code);
            return;
        }

        if (context.m_output->isJson())
        {
            QJsonObject obj;
            obj.insert(u"instance"_s, resolved_id);
            obj.insert(u"action"_s, action());
            if (m_action == Action::Kill)
            {
                obj.insert(u"killed"_s, true);
            }
            else
            {
                obj.insert(u"paused"_s, m_action == Action::Pause);
            }
            context.m_output->writeJson(obj);
        }
        else
        {
            context.m_output->writeLine(
                reply.message.isEmpty()
                    ? u"Completed '%1' for instance '%2'."_s.arg(action(),
                                                                 resolved_id)
                    : reply.message);
        }
        finish(ExitCode::Success);
    }

private:
    Action m_action;
};

}  // namespace LaunchCommandsDetail

ExitCode exitCodeFromFailureKind(LaunchController::FailureKind kind) noexcept
{
    switch (kind)
    {
        case LaunchController::FailureKind::None:
        case LaunchController::FailureKind::Launch:
            return ExitCode::LaunchFailure;
        case LaunchController::FailureKind::Authentication:
            return ExitCode::AuthFailure;
        case LaunchController::FailureKind::Network:
            return ExitCode::NetworkFailure;
        case LaunchController::FailureKind::UserActionNeeded:
            return ExitCode::UserActionNeeded;
    }
    return ExitCode::LaunchFailure;
}

Result<LaunchStartOptions> parseLaunchStartOptions(
    const ParsedCommandArgs& args)
{
    LaunchStartOptions opts;
    if (args.m_positional.isEmpty() || args.m_positional.first().isEmpty())
    {
        return Unexpected(u"Instance ID cannot be empty."_s);
    }
    opts.m_instance_id = args.m_positional.first();

    const bool offline_flag = args.hasOption(u"offline"_s);
    const bool demo_flag = args.hasOption(u"demo"_s);
    if (offline_flag && demo_flag)
    {
        return Unexpected(
            u"Cannot combine --offline and --demo; --demo already launches in "
            "offline demo mode."_s);
    }

    opts.m_demo = demo_flag;
    opts.m_online = !offline_flag && !demo_flag;
    opts.m_mode =
        demo_flag ? u"demo"_s : (offline_flag ? u"offline"_s : u"online"_s);
    opts.m_wait = args.hasOption(u"wait"_s);
    opts.m_log_stdout = args.hasOption(u"log-stdout"_s);

    if (args.hasOption(u"profile"_s))
    {
        opts.m_profile = args.optionValue(u"profile"_s);
        if (opts.m_profile.isEmpty())
        {
            return Unexpected(u"Option '--profile' cannot be empty."_s);
        }
    }

    if (args.hasOption(u"offline-name"_s))
    {
        if (opts.m_online)
        {
            return Unexpected(
                u"--offline-name can only be used with --offline or --demo."_s);
        }
        opts.m_offline_name = args.optionValue(u"offline-name"_s);
        if (const auto name_res =
                LaunchController::validateOfflinePlayerName(opts.m_offline_name);
            !name_res)
        {
            return Unexpected(name_res.error());
        }
    }

    if (args.hasOption(u"server"_s))
    {
        opts.m_server_raw = args.optionValue(u"server"_s);
        const auto server_res =
            MinecraftServerTarget::parseStrict(opts.m_server_raw);
        if (!server_res)
        {
            return Unexpected(
                u"Invalid --server address: %1"_s.arg(server_res.error()));
        }
        opts.m_server_target =
            std::make_shared<MinecraftServerTarget>(server_res.value());
    }

    return opts;
}

void registerLaunchCommands(Registry& registry)
{
    using Control = LaunchCommandsDetail::RemoteInstanceControlCommand;
    registry.addGroup(u"launch"_s, u"Launch and control Minecraft instances"_s);
    registry.add(std::make_unique<LaunchCommandsDetail::LaunchStartCommand>());
    registry.add(std::make_unique<Control>(Control::Action::Kill));
    registry.add(std::make_unique<Control>(Control::Action::Pause));
    registry.add(std::make_unique<Control>(Control::Action::Resume));
}

}  // namespace Cli

#include "LaunchCommands.moc"
