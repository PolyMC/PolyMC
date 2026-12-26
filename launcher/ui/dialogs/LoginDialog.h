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

#include <QtWidgets/QDialog>
#include <QPointer>
#include <QString>

#include "minecraft/auth/AccountData.h"
#include "minecraft/auth/MinecraftAccount.h"
#include "tasks/Task.h"

namespace Ui
{
class LoginDialog;
}

class LoginDialog : public QDialog
{
    Q_OBJECT

public:
    ~LoginDialog();

    /*
     * @param type: AuthlibInjector
     */
    static MinecraftAccountPtr newAccount(
        QWidget* parent, const QString& message,
        AccountType type = AccountType::AuthlibInjector);

private:
    explicit LoginDialog(QWidget* parent = nullptr,
                         AccountType type = AccountType::AuthlibInjector);

    void setUserInputsEnabled(bool enable);

protected Q_SLOTS:
    void accept();

    void onTaskFailed(const QString& reason);
    void onTaskSucceeded();
    void onTaskStatus(const QString& status);
    void onTaskProgress(qint64 current, qint64 total);

    void on_userTextBox_textEdited(const QString& text);
    void on_passTextBox_textEdited(const QString& text);

private:
    Ui::LoginDialog* ui;
    MinecraftAccountPtr m_account;
    QPointer<Task> m_loginTask;
    AccountType m_accountType;
};
