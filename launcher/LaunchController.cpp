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

#include <QCoreApplication>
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

namespace LaunchControllerDetail
{
enum class MatchField
{
    ProfileId,
    ProfileName,
    DisplayString,
};

struct UniqueMatchResult
{
    MinecraftAccountPtr account;
    int count = 0;
};

UniqueMatchResult findAccountsByField(const AccountList& accounts,
                                      const QString& target, MatchField field)
{
    UniqueMatchResult result;
    for (int i = 0; i < accounts.count(); ++i)
    {
        const MinecraftAccountPtr account = accounts.at(i);
        bool matches = false;
        switch (field)
        {
            case MatchField::ProfileId:
                matches = !account->profileId().isEmpty() &&
                          account->profileId() == target;
                break;
            case MatchField::ProfileName:
                matches = account->profileName() == target;
                break;
            case MatchField::DisplayString:
                matches = !account->isOffline() &&
                          account->accountDisplayString() == target;
                break;
        }
        if (matches)
        {
            if (result.count == 0)
            {
                result.account = account;
            }
            ++result.count;
        }
    }
    return result;
}
}  // namespace LaunchControllerDetail

LaunchController::LaunchController(QObject* parent) : Task(parent)
{
}

LaunchController::~LaunchController()
{
    if (m_accountRefreshTask)
    {
        disconnect(m_accountRefreshTask.data(), nullptr, this, nullptr);
    }
}

Result<> LaunchController::validateOfflinePlayerName(QStringView name)
{
    if (name.trimmed().isEmpty())
    {
        return Unexpected(tr("Offline player name cannot be empty."));
    }
    for (const QChar ch : name)
    {
        const char16_t code = ch.unicode();
        if (code < 0x20 || (code >= 0x7f && code <= 0x9f) || code == 0x2028 ||
            code == 0x2029)
        {
            return Unexpected(
                tr("Offline player name cannot contain control characters."));
        }
    }
    return {};
}

Result<MinecraftAccountPtr, LaunchController::AccountLookupFailure>
LaunchController::resolveAccount(const AccountList& accounts,
                                 QStringView identifier)
{
    using namespace LaunchControllerDetail;

    const QString target = identifier.toString();
    if (target.isEmpty())
    {
        return Unexpected(AccountLookupFailure{
            AccountLookupError::NotFound,
            tr("Account identifier cannot be empty.")});
    }

    const MatchField fields[] = {
        MatchField::ProfileId,
        MatchField::ProfileName,
        MatchField::DisplayString,
    };
    for (const MatchField field : fields)
    {
        const auto match = findAccountsByField(accounts, target, field);
        if (match.count == 1)
        {
            return match.account;
        }
        if (match.count > 1)
        {
            const QString msg =
                field == MatchField::ProfileId
                    ? tr("Account \"%1\" matches %2 accounts.")
                          .arg(target)
                          .arg(match.count)
                    : tr("Account \"%1\" matches %2 accounts; specify the "
                         "profile ID instead.")
                          .arg(target)
                          .arg(match.count);
            return Unexpected(
                AccountLookupFailure{AccountLookupError::Ambiguous, msg});
        }
    }

    return Unexpected(AccountLookupFailure{
        AccountLookupError::NotFound,
        tr("Account \"%1\" was not found.").arg(target)});
}

namespace LaunchControllerDetail
{
constexpr const char* k_demo_unsupported_error = QT_TRANSLATE_NOOP(
    "LaunchController",
    "This instance does not support demo mode (requires Minecraft 1.3.1 or "
    "newer).");
}  // namespace LaunchControllerDetail

LaunchController::LoginDecision LaunchController::evaluateLogin(
    const MinecraftAccountPtr& account, bool online, bool demo,
    bool supports_demo, const QString& offline_player_name, bool interactive,
    const QString& refresh_error, bool refresh_attempted)
{
    LoginDecision decision;
    if (!account)
    {
        decision.failure_kind = FailureKind::Authentication;
        decision.error = tr("No account selected for launch.");
        return decision;
    }

    if (demo && !supports_demo)
    {
        decision.failure_kind = FailureKind::Launch;
        decision.error = tr(LaunchControllerDetail::k_demo_unsupported_error);
        return decision;
    }

    if (!offline_player_name.isEmpty())
    {
        if (online)
        {
            decision.failure_kind = FailureKind::Launch;
            decision.error =
                tr("Offline player name can only be used in offline or demo "
                   "mode.");
            return decision;
        }
        if (const auto res = validateOfflinePlayerName(offline_player_name);
            !res)
        {
            decision.failure_kind = FailureKind::Launch;
            decision.error = res.error();
            return decision;
        }
    }

    auto session = std::make_shared<AuthSession>();
    session->wants_online = online;
    session->demo = demo;
    account->fillSession(session);

    // Launch immediately in true offline mode
    if (account->isOffline())
    {
        if (!online && !offline_player_name.isEmpty())
        {
            session->MakeOffline(offline_player_name);
        }
        decision.action = LoginDecision::Action::Ready;
        decision.session = std::move(session);
        return decision;
    }

    switch (account->accountState())
    {
        case AccountState::Offline:
        {
            if (!interactive && online)
            {
                if (!refresh_attempted)
                {
                    decision.action = LoginDecision::Action::NeedsRefresh;
                    return decision;
                }
                decision.failure_kind = FailureKind::Network;
                decision.error =
                    refresh_error.isEmpty()
                        ? tr("Account is offline and cannot launch in online "
                             "mode.")
                        : refresh_error;
                return decision;
            }
            session->wants_online = false;
            [[fallthrough]];
        }
        case AccountState::Online:
        {
            if (account->ownsMinecraft())
            {
                if (!account->hasProfile())
                {
                    if (interactive)
                    {
                        decision.action =
                            LoginDecision::Action::NeedsProfileSetup;
                        decision.session = std::move(session);
                        return decision;
                    }
                    decision.failure_kind = FailureKind::UserActionNeeded;
                    decision.error =
                        tr("This account has no Minecraft profile set up yet. "
                           "Complete profile setup before launching.");
                    return decision;
                }
                if (!interactive && !session->wants_online)
                {
                    const QString used_name = offline_player_name.isEmpty()
                                                  ? session->player_name
                                                  : offline_player_name;
                    if (used_name.isEmpty())
                    {
                        decision.failure_kind = FailureKind::UserActionNeeded;
                        decision.error =
                            tr("An offline player name is required for this "
                               "account.");
                        return decision;
                    }
                    session->MakeOffline(used_name);
                }
                decision.action = LoginDecision::Action::Ready;
                decision.session = std::move(session);
                return decision;
            }

            if (!interactive && demo)
            {
                session->MakeDemo();
                if (!session->wants_online)
                {
                    const QString used_name = offline_player_name.isEmpty()
                                                  ? u"Player"_s
                                                  : offline_player_name;
                    session->MakeOffline(used_name);
                }
                decision.action = LoginDecision::Action::Ready;
                decision.session = std::move(session);
                return decision;
            }

            if (interactive)
            {
                decision.action = LoginDecision::Action::NeedsDemoConfirmation;
                decision.session = std::move(session);
                return decision;
            }

            decision.failure_kind = FailureKind::Authentication;
            decision.error =
                supports_demo
                    ? tr("This account does not own Minecraft. Purchase the "
                         "game to play, or use demo mode to play the demo.")
                    : tr("This account does not own Minecraft. Purchase the "
                         "game to play.");
            return decision;
        }
        case AccountState::Errored:
        case AccountState::Unchecked:
        case AccountState::Queued:
        case AccountState::Working:
        {
            if (!interactive && refresh_attempted)
            {
                decision.failure_kind = FailureKind::Authentication;
                decision.error =
                    refresh_error.isEmpty()
                        ? tr("Failed to refresh account session.")
                        : refresh_error;
                return decision;
            }
            decision.action = LoginDecision::Action::NeedsRefresh;
            return decision;
        }
        case AccountState::Expired:
        {
            decision.failure_kind = FailureKind::Authentication;
            decision.dialog_title = tr("Account refresh failed");
            decision.error =
                tr("The account has expired and needs to be logged into "
                   "manually again.");
            return decision;
        }
        case AccountState::Disabled:
        {
            decision.failure_kind = FailureKind::Authentication;
            decision.dialog_title = tr("Client identification changed");
            decision.error =
                tr("The launcher's client identification has changed. Please "
                   "remove this account and add it again.");
            return decision;
        }
        case AccountState::Gone:
        {
            decision.failure_kind = FailureKind::Authentication;
            decision.dialog_title = tr("Account gone");
            decision.error =
                tr("The account no longer exists on the servers. It may have "
                   "been migrated, in which case please add the new account "
                   "you migrated this one to.");
            return decision;
        }
    }

    decision.failure_kind = FailureKind::Authentication;
    decision.error = tr("Invalid account state.");
    return decision;
}

Result<MinecraftAccountPtr, LaunchController::PreflightError>
LaunchController::validateNonInteractiveLaunch(
    MinecraftInstance& instance, const AccountList* accounts,
    MinecraftAccountPtr target_account, bool online, bool demo,
    const QString& offline_player_name, bool check_instance_ready)
{
    if (check_instance_ready)
    {
        if (instance.isRunning())
        {
            return Unexpected(PreflightError{
                FailureKind::Launch, true,
                tr("Instance '%1' is already running.").arg(instance.id())});
        }
        if (!instance.canLaunch())
        {
            return Unexpected(PreflightError{
                FailureKind::Launch, false,
                tr("Instance '%1' cannot be launched.").arg(instance.id())});
        }
    }

    const bool supports_demo = instance.supportsDemo();

    if (const auto jvm_res = JavaCommon::validateJVMArgs(
            instance.settings()->get(u"JvmArgs"_s).toString());
        !jvm_res)
    {
        return Unexpected(
            PreflightError{FailureKind::Launch, false, jvm_res.error()});
    }

    if (!target_account)
    {
        if (!accounts || accounts->count() <= 0)
        {
            return Unexpected(PreflightError{
                FailureKind::Authentication, false,
                tr("No accounts are configured. Add an account before "
                   "launching.")});
        }
        target_account = selectAccountForInstance(instance, *accounts);
        if (!target_account)
        {
            return Unexpected(PreflightError{
                FailureKind::UserActionNeeded, false,
                tr("No default account is set. Specify an account or set a "
                   "default account.")});
        }
    }

    const auto decision = evaluateLogin(target_account, online, demo,
                                        supports_demo, offline_player_name);
    if (decision.action == LoginDecision::Action::Failed)
    {
        return Unexpected(PreflightError{decision.failure_kind, false,
                                         decision.error});
    }

    return target_account;
}

AccountList* LaunchController::accountList() const
{
    if (m_accountList)
    {
        return m_accountList;
    }
    if (auto* app = qobject_cast<Application*>(QCoreApplication::instance()))
    {
        return app->accounts();
    }
    return nullptr;
}

MinecraftAccountPtr LaunchController::selectAccountForInstance(
    MinecraftInstance& instance, const AccountList& accounts)
{
    MinecraftAccountPtr selected = accounts.defaultAccount();
    if (instance.settings()->get(u"OverrideAccount"_s).toBool())
    {
        const QString override_profile_id =
            instance.settings()
                ->get(u"OverrideAccountProfileId"_s)
                .toString();
        const int override_index =
            accounts.findAccountByProfileId(override_profile_id);
        if (override_index != -1)
        {
            selected = accounts.at(override_index);
        }
    }
    return selected;
}

void LaunchController::failWith(FailureKind kind, QString reason)
{
    m_failureKind = kind;
    emitFailed(std::move(reason));
}

void LaunchController::executeTask()
{
    if (!isRunning())
    {
        return;
    }
    m_failureKind = FailureKind::None;
    m_refreshAttempted = false;
    m_refreshError.clear();

    if (!m_instance)
    {
        failWith(FailureKind::Launch, u"No instance specified!"_s);
        return;
    }

    if (isNonInteractive())
    {
        const auto preflight = validateNonInteractiveLaunch(
            *m_instance, accountList(), m_accountToUse, m_online, m_demo,
            m_offlinePlayerName, false);
        if (!preflight)
        {
            failWith(preflight.error().failure_kind, preflight.error().message);
            return;
        }
        m_accountToUse = preflight.value();
        continueHeadlessLogin();
        return;
    }

    if (m_demo && !m_instance->supportsDemo())
    {
        failWith(FailureKind::Launch,
                 tr(LaunchControllerDetail::k_demo_unsupported_error));
        return;
    }

    const QString jvm_args =
        m_instance->settings()->get(u"JvmArgs"_s).toString();
    if (!JavaCommon::checkJVMArgs(jvm_args, m_parentWidget))
    {
        failWith(
            FailureKind::Launch,
            u"Invalid Java arguments specified. Please fix this first."_s);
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
    auto* accounts = accountList();
    if (accounts->count() <= 0)
    {
        // Tell the user they need to log in at least one account in order to
        // play.
        const auto reply =
            CustomMessageBox::selectable(
                m_parentWidget, tr("No Accounts"),
                tr("In order to play Minecraft, you must have at least one "
                   "account logged in. "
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

    m_accountToUse = selectAccountForInstance(*m_instance, *accounts);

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

void LaunchController::continueHeadlessLogin()
{
    const bool supports_demo = m_instance->supportsDemo();
    auto decision = evaluateLogin(m_accountToUse, m_online, m_demo,
                                  supports_demo, m_offlinePlayerName, false,
                                  m_refreshError, m_refreshAttempted);

    switch (decision.action)
    {
        case LoginDecision::Action::Ready:
            m_session = std::move(decision.session);
            launchInstance();
            return;
        case LoginDecision::Action::NeedsRefresh:
        {
            m_refreshAttempted = true;
            AccountTask* task =
                m_accountToUse->accountState() == AccountState::Working
                    ? m_accountToUse->currentTask()
                    : m_accountToUse->refresh();
            if (!task)
            {
                failWith(FailureKind::Authentication,
                         tr("Failed to start account refresh."));
                return;
            }
            m_accountRefreshTask = task;
            connect(task, &Task::failed, this,
                    &LaunchController::onAccountRefreshFailed);
            connect(task, &Task::finished, this,
                    &LaunchController::onAccountRefreshFinished);
            if (!task->isRunning())
            {
                task->start();
            }
            return;
        }
        case LoginDecision::Action::NeedsProfileSetup:
        case LoginDecision::Action::NeedsDemoConfirmation:
        case LoginDecision::Action::Failed:
            failWith(decision.failure_kind, std::move(decision.error));
            return;
    }
}

void LaunchController::onAccountRefreshFailed(QString reason)
{
    m_refreshError = std::move(reason);
}

void LaunchController::onAccountRefreshFinished()
{
    if (m_accountRefreshTask)
    {
        disconnect(m_accountRefreshTask.data(), nullptr, this, nullptr);
        m_accountRefreshTask.clear();
    }
    if (isFinished())
    {
        return;
    }
    continueHeadlessLogin();
}

void LaunchController::login()
{
    decideAccount();

    // if no account is selected, we bail
    if (!m_accountToUse)
    {
        emitFailed(u"No account selected for launch."_s);
        return;
    }

    const bool supports_demo = m_instance->supportsDemo();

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

        auto decision = evaluateLogin(m_accountToUse, m_online, m_demo,
                                      supports_demo, QString(), true);

        if (decision.action == LoginDecision::Action::NeedsRefresh)
        {
            if (m_accountToUse->accountState() != AccountState::Working)
            {
                m_accountToUse->refresh();
            }
            ProgressDialog progress_dialog(m_parentWidget);
            if (m_online)
            {
                progress_dialog.setSkipButton(true, tr("Play Offline"));
            }
            auto* task = m_accountToUse->currentTask();
            progress_dialog.execWithTask(task);
            continue;
        }

        if (decision.action == LoginDecision::Action::Failed)
        {
            if (!decision.dialog_title.isEmpty())
            {
                QMessageBox::warning(m_parentWidget, decision.dialog_title,
                                     decision.error,
                                     QMessageBox::StandardButton::Ok,
                                     QMessageBox::StandardButton::Ok);
            }
            else
            {
                qCWarning(lcLaunch) << decision.error;
            }
            emitFailed(decision.error);
            return;
        }

        m_session = std::move(decision.session);

        if (!m_accountToUse->isOffline() && !m_session->wants_online)
        {
            // we ask the user for a player name
            bool ok = false;

            QString message = tr("Choose your offline mode player name.");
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
                m_parentWidget, tr("Player name"), message, QLineEdit::Normal,
                used_name, &ok);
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

        if (decision.action == LoginDecision::Action::NeedsProfileSetup)
        {
            ProfileSetupDialog dialog(m_accountToUse, m_parentWidget);
            if (dialog.exec() == QDialog::Accepted)
            {
                try_again = true;
                continue;
            }
            emitFailed(
                u"Received undetermined session status during login."_s);
            return;
        }

        if (decision.action == LoginDecision::Action::NeedsDemoConfirmation)
        {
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
                m_session->MakeDemo();
                launchInstance();
            }
            else
            {
                emitFailed(
                    u"Launch cancelled - account does not own Minecraft."_s);
            }
            return;
        }

        // Action::Ready
        launchInstance();
        return;
    }
    emitFailed(u"Failed to launch."_s);
}

void LaunchController::launchInstance()
{
    Q_ASSERT_X(m_instance != nullptr, "launchInstance", "instance is null");
    Q_ASSERT_X(m_session.get() != nullptr, "launchInstance", "session is null");

    if (!m_instance->reloadSettings())
    {
        if (!isNonInteractive())
        {
            QMessageBox::critical(m_parentWidget, tr("Error!"),
                                  tr("Couldn't load the instance profile."));
        }
        failWith(FailureKind::Launch, u"Couldn't load the instance profile."_s);
        return;
    }

    m_launcher = m_instance->createLaunchTask(m_session, m_serverToJoin);
    if (!m_launcher)
    {
        failWith(FailureKind::Launch, u"Couldn't instantiate a launcher."_s);
        return;
    }
    m_launcher->setHeadless(m_headless);

    const auto* console = qobject_cast<InstanceWindow*>(m_parentWidget.data());
    const bool show_console =
        m_instance->settings()->get(u"ShowConsole"_s).toBool();
    if (!m_headless && !console && show_console)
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
    const QPointer<LaunchController> self(this);
    Q_EMIT launchTaskCreated(m_launcher.data());
    if (!self || !isRunning() || !m_launcher)
    {
        return;
    }
    if (m_launcher->wasAborted())
    {
        disconnect(m_launcher.data(), nullptr, this, nullptr);
        m_failureKind = FailureKind::Launch;
        emitAborted();
        return;
    }
    m_launcher->start();
}

void LaunchController::readyForLaunch()
{
    if (!m_profiler)
    {
        m_launcher->proceed();
        return;
    }

    if (const auto res = m_profiler->check(); !res)
    {
        if (!isNonInteractive())
        {
            QMessageBox::critical(
                m_parentWidget, tr("Error!"),
                tr("Couldn't start profiler: %1").arg(res.error()));
        }
        disconnect(m_launcher.data(), nullptr, this, nullptr);
        m_launcher->abort();
        failWith(FailureKind::Launch, u"Profiler startup failed!"_s);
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
    if (!m_headless &&
        m_instance->settings()->get(u"ShowConsoleOnError"_s).toBool())
    {
        APPLICATION->showInstanceWindow(m_instance, u"console"_s);
    }
    failWith(FailureKind::Launch, std::move(reason));
}

void LaunchController::onProgressRequested(Task* task)
{
    if (isNonInteractive())
    {
        m_launcher->proceed();
        return;
    }
    ProgressDialog progress_dialog(m_parentWidget);
    progress_dialog.setSkipButton(true, tr("Abort"));
    m_launcher->proceed();
    progress_dialog.execWithTask(task);
}

bool LaunchController::requestGameStop()
{
    return m_launcher && m_launcher->requestGameStop();
}

bool LaunchController::abortNow()
{
    if (m_accountRefreshTask)
    {
        const QPointer<LaunchController> self(this);
        auto* task = m_accountRefreshTask.data();
        m_accountRefreshTask.clear();
        disconnect(task, nullptr, this, nullptr);
        m_failureKind = FailureKind::Launch;
        task->abort();
        if (self && isRunning())
        {
            emitAborted();
        }
        return true;
    }
    if (!m_launcher)
    {
        if (isRunning())
        {
            m_failureKind = FailureKind::Launch;
            emitAborted();
        }
        return true;
    }
    if (!m_launcher->isRunning() && !m_launcher->isFinished())
    {
        const QPointer<LaunchController> self(this);
        auto* launcher = m_launcher.data();
        disconnect(launcher, nullptr, this, nullptr);
        m_failureKind = FailureKind::Launch;
        launcher->abort();
        if (self && isRunning())
        {
            emitAborted();
        }
        return true;
    }
    return m_launcher->abort();
}

bool LaunchController::abort()
{
    if (isNonInteractive())
    {
        return abortNow();
    }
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
    if (isNonInteractive())
    {
        if (m_launcher)
        {
            m_launcher->proceed();
        }
        return;
    }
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
    if (!isNonInteractive())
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
    }
    if (m_launcher)
    {
        disconnect(m_launcher.data(), nullptr, this, nullptr);
        m_launcher->abort();
    }
    failWith(FailureKind::Launch, u"Profiler startup failed!"_s);
}

#include "moc_LaunchController.cpp"
