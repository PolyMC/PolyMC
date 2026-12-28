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

#include <QDialog>
#include <QPointer>
#include <QString>

#include "minecraft/auth/AccountData.h"
#include "minecraft/auth/MinecraftAccount.h"
#include "tasks/Task.h"

class QCheckBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QProgressBar;

class LoginDialog final : public QDialog
{
    Q_OBJECT

public:
    ~LoginDialog() override;

    static MinecraftAccountPtr newAccount(
        QWidget* parent, const QString& message,
        AccountType type = AccountType::AuthlibInjector);

private:
    explicit LoginDialog(QWidget* parent, const QString& message,
                         AccountType type);

    void abortTask();
    void setUserInputsEnabled(bool enable);
    void updateAcceptButton();

protected Q_SLOTS:
    void accept() override;

private Q_SLOTS:
    void onTaskFailed(const QString& reason);
    void onTaskSucceeded();
    void onTaskStatus(const QString& status);
    void onTaskProgress(qint64 current, qint64 total);
    void onInputsChanged();
    void onIgnoreUsernameGuidelinesToggled(bool checked);

private:
    AccountType m_account_type;
    QLabel* m_label = nullptr;
    QLineEdit* m_base_url_edit = nullptr;
    QLineEdit* m_user_edit = nullptr;
    QLineEdit* m_pass_edit = nullptr;
    QCheckBox* m_ignore_rules_check = nullptr;
    QProgressBar* m_progress_bar = nullptr;
    QDialogButtonBox* m_button_box = nullptr;

    MinecraftAccountPtr m_account;
    QPointer<Task> m_login_task;
};
