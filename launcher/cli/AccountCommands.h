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

#pragma once

#include "cli/Command.h"
#include "minecraft/auth/AccountData.h"
#include "minecraft/auth/MinecraftAccount.h"

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>

#include <memory>

class AccountList;
class AccountTask;
class QSocketNotifier;

namespace Cli
{

class Output;
class Registry;

class InterruptWatcher : public QObject
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(InterruptWatcher)

public:
    explicit InterruptWatcher(QObject* parent = nullptr);
    ~InterruptWatcher() override;

    bool install();
    void uninstall();
    [[nodiscard]] bool isInstalled() const noexcept
    {
        return m_installed;
    }

Q_SIGNALS:
    void interrupted();

private Q_SLOTS:
#ifndef Q_OS_WIN
    void onPipeReadable();
#else
    void onWinCtrlEvent();
#endif

private:
    bool m_installed = false;
#ifndef Q_OS_WIN
    int m_read_fd = -1;
    int m_write_fd = -1;
    QSocketNotifier* m_notifier = nullptr;
    struct SavedSignals;
    std::unique_ptr<SavedSignals> m_saved_signals;
#endif
};

class AccountAddMicrosoftCommand : public Command
{
    Q_OBJECT

public:
    explicit AccountAddMicrosoftCommand(AccountList* accounts_override = nullptr,
                                        QObject* parent = nullptr);
    ~AccountAddMicrosoftCommand() override;

    [[nodiscard]] QString group() const override
    {
        return QStringLiteral("account");
    }
    [[nodiscard]] QString action() const override
    {
        return QStringLiteral("add-microsoft");
    }
    [[nodiscard]] QString summary() const override
    {
        return QStringLiteral("Add a Microsoft account using device-code sign-in");
    }
    [[nodiscard]] QString description() const override;
    [[nodiscard]] QList<OptionSpec> options() const override;
    [[nodiscard]] bool changesData() const noexcept override { return true; }

    void start(const Context& context) override;

    void attachLoginTask(Output* output, AccountList* accounts,
                         MinecraftAccountPtr account, AccountTask* task,
                         int timeout_ms);

private Q_SLOTS:
    void onVerificationUriAndCode(const QUrl& uri, const QString& code,
                                  int expires_in);
    void onLoginFinished();
    void onTimeout();
    void onInterrupted();

private:
    void abortWithReason(QLatin1StringView reason_key, const QString& message);
    void cleanup();

    AccountList* m_accounts_override = nullptr;
    AccountList* m_accounts = nullptr;
    Output* m_output = nullptr;
    MinecraftAccountPtr m_account;
    QPointer<AccountTask> m_login_task;
    QTimer m_timeout_timer;
    InterruptWatcher m_interrupt_watcher;
    bool m_aborted = false;
};

[[nodiscard]] QJsonObject accountToJson(const MinecraftAccountPtr& account,
                                        bool is_default, int index = -1);
[[nodiscard]] QJsonObject deviceCodeEventToJson(const QUrl& verification_uri,
                                                const QString& user_code,
                                                int expires_in);
[[nodiscard]] QString plainErrorText(const QString& text);

void registerAccountCommands(Registry& registry,
                             AccountList* accounts_override = nullptr);

}  // namespace Cli
