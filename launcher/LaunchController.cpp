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

#include "LaunchController.h"
#include "Logging.h"
#include "minecraft/auth/AccountList.h"
#include "Application.h"

#include "ui/MainWindow.h"
#include "ui/InstanceWindow.h"
#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/ProfileSelectDialog.h"
#include "ui/dialogs/ProgressDialog.h"
#include "ui/dialogs/ProfileSetupDialog.h"

#include <QDebug>
#include <QDialog>
#include <QHash>
#include <QLineEdit>
#include <QInputDialog>
#include <QMessageBox>
#include <QStringList>
#include <QHostInfo>
#include <QHostAddress>
#include <QPushButton>

#include <memory>

#include "BuildConfig.h"
#include "JavaCommon.h"
#include "MessageLevel.h"
#include "minecraft/auth/AccountData.h"
#include "minecraft/auth/AccountTask.h"
#include "launch/LaunchStep.h"
#include "launch/steps/SyncLaunchStep.h"

using namespace Qt::StringLiterals;

namespace
{
class ResolveServersStep : public LaunchStep
{
public:
    explicit ResolveServersStep(LaunchTask* parent, QStringList servers)
        : LaunchStep(parent), m_servers(std::move(servers))
    {
    }

    ~ResolveServersStep() override
    {
        abortLookups();
    }

    void executeTask() override
    {
        if (m_servers.isEmpty())
        {
            emitSucceeded();
            return;
        }
        m_results.resize(m_servers.size());
        m_pending = m_servers.size();
        m_lookupIds.reserve(m_servers.size());
        for (qsizetype i = 0; i < m_servers.size(); ++i)
        {
            const int lookup_id = QHostInfo::lookupHost(
                m_servers[i], this, &ResolveServersStep::onHostResolved);
            m_lookupIds.insert(lookup_id, i);
        }
    }

    bool canAbort() const override
    {
        return true;
    }

    bool abort() override
    {
        if (isFinished())
        {
            return true;
        }
        abortLookups();
        emitFailed(QStringLiteral("Aborted."));
        return true;
    }

private:
    void abortLookups()
    {
        for (auto it = m_lookupIds.cbegin(); it != m_lookupIds.cend(); ++it)
        {
            QHostInfo::abortHostLookup(it.key());
        }
        m_lookupIds.clear();
        m_pending = 0;
    }

    void onHostResolved(QHostInfo info)
    {
        if (isFinished())
        {
            return;
        }
        auto it = m_lookupIds.find(info.lookupId());
        if (it == m_lookupIds.end())
        {
            return;
        }
        const qsizetype index = it.value();
        m_lookupIds.erase(it);

        QString entry;
        entry += m_servers[index];
        entry += QLatin1String(" resolves to:\n    [");
        const auto addresses = info.addresses();
        if (!addresses.isEmpty())
        {
            for (qsizetype i = 0; i < addresses.size(); ++i)
            {
                if (i > 0)
                {
                    entry += QLatin1String(", ");
                }
                entry += addresses[i].toString();
            }
        }
        else
        {
            entry += QLatin1String("N/A");
        }
        entry += QLatin1String("]\n\n");
        m_results[index] = std::move(entry);

        if (--m_pending == 0)
        {
            QString resolved;
            for (const auto& part : m_results)
            {
                resolved += part;
            }
            Q_EMIT logLines({resolved}, MessageLevel::Launcher);
            emitSucceeded();
        }
    }

    QStringList m_servers;
    QStringList m_results;
    QHash<int, qsizetype> m_lookupIds;
    qsizetype m_pending = 0;
};
}  // namespace

LaunchController::LaunchController(QObject* parent) : Task(parent)
{
}

void LaunchController::executeTask()
{
    if (!m_instance)
    {
        emitFailed(tr("No instance specified!"));
        return;
    }

    if (!JavaCommon::checkJVMArgs(
            m_instance->settings()->get(u"JvmArgs"_s).toString(), m_parentWidget))
    {
        emitFailed(
            tr("Invalid Java arguments specified. Please fix this first."));
        return;
    }

    login();
}

void LaunchController::decideAccount()
{
    if (m_accountToUse)
    {
        return;
    }

    // Find an account to use.
    auto* accounts = APPLICATION->accounts();
    if (accounts->count() <= 0)
    {
        // Tell the user they need to log in at least one account in order to
        // play.
        const auto reply =
            CustomMessageBox::selectable(
                m_parentWidget, tr("No Accounts"),
                tr("In order to play Minecraft, you must have at least one "
                   "Microsoft or Mojang "
                   "account logged in. Mojang accounts can only be used "
                   "offline. "
                   "Would you like to open the account manager to add an "
                   "account now?"),
                QMessageBox::Information, QMessageBox::Yes | QMessageBox::No)
                ->exec();

        if (reply == QMessageBox::Yes)
        {
            // Open the account manager.
            APPLICATION->ShowGlobalSettings(m_parentWidget, u"accounts"_s);
        }
        else if (reply == QMessageBox::No)
        {
            // Do not open "profile select" dialog.
            return;
        }
    }

    const bool override_account =
        m_instance->settings()->get(u"OverrideAccount"_s).toBool();

    m_accountToUse = accounts->defaultAccount();

    if (override_account)
    {
        const QString override_profile_id =
            m_instance->settings()
                ->get(u"OverrideAccountProfileId"_s)
                .toString();
        const int override_index =
            accounts->findAccountByProfileId(override_profile_id);
        if (override_index != -1)
        {
            m_accountToUse = accounts->at(override_index);
        }
    }

    if (!m_accountToUse)
    {
        // If no default account is set, ask the user which one to use.
        ProfileSelectDialog select_dialog(
            tr("Which account would you like to use?"),
            ProfileSelectDialog::GlobalDefaultCheckbox, m_parentWidget);

        select_dialog.exec();

        // Launch the instance with the selected account.
        m_accountToUse = select_dialog.selectedAccount();

        // If the user said to use the account as default, do that.
        if (select_dialog.useAsGlobalDefault() && m_accountToUse)
        {
            accounts->setDefaultAccount(m_accountToUse);
        }
    }
}

void LaunchController::login()
{
    decideAccount();

    // if no account is selected, we bail
    if (!m_accountToUse)
    {
        emitFailed(tr("No account selected for launch."));
        return;
    }

    // we loop until the user succeeds in logging in or gives up
    bool try_again = true;
    unsigned int tries = 0;

    while (try_again)
    {
        if (tries > 0 && tries % 3 == 0)
        {
            const auto result = QMessageBox::question(
                m_parentWidget, tr("Continue launch?"),
                tr("It looks like we couldn't launch after %1 tries. Do you "
                   "want to continue trying?")
                    .arg(tries));

            if (result == QMessageBox::No)
            {
                emitAborted();
                return;
            }
        }
        tries++;
        m_session = std::make_shared<AuthSession>();
        m_session->wants_online = m_online;
        m_session->demo = m_demo;
        m_accountToUse->fillSession(m_session);

        // Launch immediately in true offline mode
        if (m_accountToUse->isOffline())
        {
            launchInstance();
            return;
        }

        switch (m_accountToUse->accountState())
        {
            case AccountState::Offline:
            {
                m_session->wants_online = false;
                [[fallthrough]];
            }
            case AccountState::Online:
            {
                if (!m_session->wants_online)
                {
                    // we ask the user for a player name
                    bool ok = false;

                    QString message =
                        tr("Choose your offline mode player name.");
                    if (m_session->demo)
                    {
                        message = tr("Choose your demo mode player name.");
                    }

                    const QString last_offline_player_name =
                        APPLICATION->settings()
                            ->get(u"LastOfflinePlayerName"_s)
                            .toString();
                    QString used_name = last_offline_player_name.isEmpty()
                                            ? m_session->player_name
                                            : last_offline_player_name;
                    const QString name = QInputDialog::getText(
                        m_parentWidget, tr("Player name"), message,
                        QLineEdit::Normal, used_name, &ok);
                    if (!ok)
                    {
                        try_again = false;
                        break;
                    }
                    if (name.length())
                    {
                        used_name = name;
                        APPLICATION->settings()->set(u"LastOfflinePlayerName"_s,
                                                     used_name);
                    }
                    m_session->MakeOffline(used_name);
                }
                if (m_accountToUse->ownsMinecraft())
                {
                    if (!m_accountToUse->hasProfile())
                    {
                        // Now handle setting up a profile name here...
                        ProfileSetupDialog dialog(m_accountToUse,
                                                  m_parentWidget);
                        if (dialog.exec() == QDialog::Accepted)
                        {
                            try_again = true;
                            continue;
                        }
                        else
                        {
                            emitFailed(
                                tr("Received undetermined session status "
                                   "during login."));
                            return;
                        }
                    }
                    // we own Minecraft, there is a profile, it's all ready to
                    // go!
                    launchInstance();
                    return;
                }
                else
                {
                    // play demo ?
                    QMessageBox box(m_parentWidget);
                    box.setWindowTitle(tr("Play demo?"));
                    box.setText(
                        tr("This account does not own Minecraft.\nYou need to "
                           "purchase the game first to play it.\n\nDo you want "
                           "to play the demo?"));
                    box.setIcon(QMessageBox::Warning);
                    auto* demo_button = box.addButton(
                        tr("Play Demo"), QMessageBox::ButtonRole::YesRole);
                    auto* cancel_button = box.addButton(
                        tr("Cancel"), QMessageBox::ButtonRole::NoRole);
                    box.setDefaultButton(cancel_button);

                    box.exec();
                    if (box.clickedButton() == demo_button)
                    {
                        // play demo here
                        m_session->MakeDemo();
                        launchInstance();
                    }
                    else
                    {
                        emitFailed(
                            tr("Launch cancelled - account does not own "
                               "Minecraft."));
                    }
                }
                return;
            }
            case AccountState::Errored:
                // This means some sort of soft error that we can fix with a
                // refresh ... so let's refresh.
            case AccountState::Unchecked:
            case AccountState::Queued:
            {
                m_accountToUse->refresh();
                [[fallthrough]];
            }
            case AccountState::Working:
            {
                // refresh is in progress, we need to wait for it to finish to
                // proceed.
                ProgressDialog progress_dialog(m_parentWidget);
                if (m_online)
                {
                    progress_dialog.setSkipButton(true, tr("Play Offline"));
                }
                auto* task = m_accountToUse->currentTask();
                progress_dialog.execWithTask(task);
                continue;
            }
            case AccountState::Expired:
            {
                const QString error_message =
                    tr("The account has expired and needs to be logged into "
                       "manually again.");
                QMessageBox::warning(
                    m_parentWidget, tr("Account refresh failed"), error_message,
                    QMessageBox::StandardButton::Ok,
                    QMessageBox::StandardButton::Ok);
                emitFailed(error_message);
                return;
            }
            case AccountState::Disabled:
            {
                const QString error_message =
                    tr("The launcher's client identification has changed. "
                       "Please remove this account and add it again.");
                QMessageBox::warning(
                    m_parentWidget, tr("Client identification changed"),
                    error_message, QMessageBox::StandardButton::Ok,
                    QMessageBox::StandardButton::Ok);
                emitFailed(error_message);
                return;
            }
            case AccountState::Gone:
            {
                const QString error_message =
                    tr("The account no longer exists on the servers. It may "
                       "have been migrated, in which case please add the new "
                       "account you migrated this one to.");
                QMessageBox::warning(m_parentWidget, tr("Account gone"),
                                     error_message,
                                     QMessageBox::StandardButton::Ok,
                                     QMessageBox::StandardButton::Ok);
                emitFailed(error_message);
                return;
            }
            default:
            {
                qCWarning(lcLaunch) << "Invalid AccountState enum";
            }
        }
    }
    emitFailed(tr("Failed to launch."));
}

void LaunchController::launchInstance()
{
    Q_ASSERT_X(m_instance != NULL, "launchInstance", "instance is NULL");
    Q_ASSERT_X(m_session.get() != nullptr, "launchInstance", "session is NULL");

    if (!m_instance->reloadSettings())
    {
        QMessageBox::critical(m_parentWidget, tr("Error!"),
                              tr("Couldn't load the instance profile."));
        emitFailed(tr("Couldn't load the instance profile."));
        return;
    }

    m_launcher = m_instance->createLaunchTask(m_session, m_serverToJoin);
    if (!m_launcher)
    {
        emitFailed(tr("Couldn't instantiate a launcher."));
        return;
    }

    const auto* console = qobject_cast<InstanceWindow*>(m_parentWidget);
    const bool show_console =
        m_instance->settings()->get(u"ShowConsole"_s).toBool();
    if (!console && show_console)
    {
        APPLICATION->showInstanceWindow(m_instance);
    }
    connect(m_launcher.data(), &LaunchTask::readyForLaunch, this,
            &LaunchController::readyForLaunch);
    connect(m_launcher.data(), &LaunchTask::succeeded, this,
            &LaunchController::onSucceeded);
    connect(m_launcher.data(), &LaunchTask::failed, this,
            &LaunchController::onFailed);
    connect(m_launcher.data(), &LaunchTask::requestProgress, this,
            &LaunchController::onProgressRequested);

    // Prepend Online and Auth Status
    QString online_mode;
    if (m_session->wants_online)
    {
        online_mode = u"online"_s;

        // Prepend Server Status (asynchronous DNS lookup)
        const QStringList servers = {u"session.minecraft.net"_s,
                                     u"textures.minecraft.net"_s,
                                     u"api.mojang.com"_s};
        m_launcher->prependStep(
            makeUniqueQObjectPtr<ResolveServersStep>(m_launcher, servers));
    }
    else
    {
        online_mode = m_demo ? u"demo"_s : u"offline"_s;
    }

    m_launcher->prependStep(makeUniqueQObjectPtr<SyncLaunchStep>(
        m_launcher, u"Launched instance in "_s + online_mode + u" mode\n"_s,
        MessageLevel::Launcher));

    // Prepend Version
    m_launcher->prependStep(makeUniqueQObjectPtr<SyncLaunchStep>(
        m_launcher,
        BuildConfig.LAUNCHER_NAME + u" version: "_s +
            BuildConfig.printableVersionString() + u"\n\n"_s,
        MessageLevel::Launcher));
    m_launcher->start();
}

void LaunchController::readyForLaunch()
{
    if (!m_profiler)
    {
        m_launcher->proceed();
        return;
    }

    QString error;
    if (!m_profiler->check(&error))
    {
        QMessageBox::critical(m_parentWidget, tr("Error!"),
                              tr("Couldn't start profiler: %1").arg(error));
        disconnect(m_launcher.data(), nullptr, this, nullptr);
        m_launcher->abort();
        emitFailed(u"Profiler startup failed!"_s);
        return;
    }
    BaseProfiler* profiler_instance =
        m_profiler->createProfiler(m_launcher->instance(), this);

    connect(profiler_instance, &BaseProfiler::readyToLaunch, this,
            &LaunchController::onProfilerReady);
    connect(profiler_instance, &BaseProfiler::abortLaunch, this,
            &LaunchController::onProfilerAborted);
    profiler_instance->beginProfiling(m_launcher);
}

void LaunchController::onSucceeded()
{
    emitSucceeded();
}

void LaunchController::onFailed(QString reason)
{
    if (m_instance->settings()->get(u"ShowConsoleOnError"_s).toBool())
    {
        APPLICATION->showInstanceWindow(m_instance, u"console"_s);
    }
    emitFailed(reason);
}

void LaunchController::onProgressRequested(Task* task)
{
    ProgressDialog progress_dialog(m_parentWidget);
    progress_dialog.setSkipButton(true, tr("Abort"));
    m_launcher->proceed();
    progress_dialog.execWithTask(task);
}

bool LaunchController::abort()
{
    if (!m_launcher)
    {
        return true;
    }
    if (!m_launcher->canAbort())
    {
        return false;
    }
    QPointer<LaunchController> self(this);
    const auto response =
        CustomMessageBox::selectable(
            m_parentWidget, tr("Kill Minecraft?"),
            tr("This can cause the instance to get corrupted and "
               "should only be used if Minecraft "
               "is frozen for some reason"),
            QMessageBox::Question, QMessageBox::Yes | QMessageBox::No,
            QMessageBox::Yes)
            ->exec();
    if (!self || !m_launcher)
    {
        return true;
    }
    if (response == QMessageBox::Yes)
    {
        return m_launcher->abort();
    }
    return false;
}

void LaunchController::onProfilerReady(const QString& message)
{
    QPointer<LaunchController> self(this);
    QMessageBox message_box;
    message_box.setText(tr("The game launch is delayed until you press the "
                           "button. This is the right time to setup the "
                           "profiler, as the "
                           "profiler server is running now.\n\n%1")
                            .arg(message));
    message_box.setWindowTitle(tr("Waiting."));
    message_box.setIcon(QMessageBox::Information);
    message_box.addButton(tr("Launch"), QMessageBox::AcceptRole);
    message_box.setModal(true);
    message_box.exec();
    if (self && m_launcher)
    {
        m_launcher->proceed();
    }
}

void LaunchController::onProfilerAborted(const QString& message)
{
    QPointer<LaunchController> self(this);
    QMessageBox message_box;
    message_box.setText(tr("Couldn't start the profiler: %1").arg(message));
    message_box.setWindowTitle(tr("Error"));
    message_box.setIcon(QMessageBox::Critical);
    message_box.addButton(QMessageBox::Ok);
    message_box.setModal(true);
    message_box.exec();
    if (!self)
    {
        return;
    }
    if (m_launcher)
    {
        disconnect(m_launcher.data(), nullptr, this, nullptr);
        m_launcher->abort();
    }
    emitFailed(u"Profiler startup failed!"_s);
}

#include "moc_LaunchController.cpp"
