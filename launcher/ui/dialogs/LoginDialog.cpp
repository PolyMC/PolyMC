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

#include "LoginDialog.h"
#include "ui_LoginDialog.h"

#include "minecraft/auth/AccountTask.h"

#include <QtWidgets/QPushButton>
#include <QDialogButtonBox>
#include <utility>

using namespace Qt::StringLiterals;

LoginDialog::LoginDialog(QWidget* parent, AccountType type)
    : QDialog(parent), ui(new Ui::LoginDialog), m_accountType{type}
{
    ui->setupUi(this);
    ui->authlibInjectorBaseTextBox->setVisible(m_accountType ==
                                               AccountType::AuthlibInjector);
    ui->progressBar->setVisible(false);
    ui->buttonBox->button(QDialogButtonBox::Ok)->setEnabled(false);

    connect(ui->buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

LoginDialog::~LoginDialog()
{
    if (m_loginTask)
    {
        disconnect(m_loginTask.data(), nullptr, this, nullptr);
        if (m_loginTask->isRunning())
        {
            m_loginTask->abort();
        }
        m_loginTask.clear();
    }
    delete ui;
}

// Stage 1: User interaction
void LoginDialog::accept()
{
    setUserInputsEnabled(false);
    ui->progressBar->setVisible(true);

    if (m_loginTask)
    {
        disconnect(m_loginTask.data(), nullptr, this, nullptr);
        if (m_loginTask->isRunning())
        {
            m_loginTask->abort();
        }
        m_loginTask.clear();
    }

    // Setup the login task and start it
    if (m_accountType == AccountType::AuthlibInjector)
    {
        m_account = MinecraftAccount::createAuthlibInjectorFromUsername(
            ui->userTextBox->text(), ui->authlibInjectorBaseTextBox->text());
    }
    if (!m_account)
    {
        onTaskFailed(tr("Unsupported account type."));
        return;
    }
    m_loginTask = m_account->login(ui->passTextBox->text());
    connect(m_loginTask.data(), &Task::failed, this, &LoginDialog::onTaskFailed);
    connect(m_loginTask.data(), &Task::succeeded, this,
            &LoginDialog::onTaskSucceeded);
    connect(m_loginTask.data(), &Task::status, this, &LoginDialog::onTaskStatus);
    connect(m_loginTask.data(), &Task::progress, this,
            &LoginDialog::onTaskProgress);
    m_loginTask->start();
}

void LoginDialog::setUserInputsEnabled(bool enable)
{
    ui->authlibInjectorBaseTextBox->setEnabled(enable);
    ui->userTextBox->setEnabled(enable);
    ui->passTextBox->setEnabled(enable);
    ui->buttonBox->setEnabled(enable);
}

// Enable the OK button only when both textboxes contain something.
void LoginDialog::on_userTextBox_textEdited(const QString& text)
{
    ui->buttonBox->button(QDialogButtonBox::Ok)
        ->setEnabled(!text.isEmpty() && !ui->passTextBox->text().isEmpty());
}
void LoginDialog::on_passTextBox_textEdited(const QString& text)
{
    ui->buttonBox->button(QDialogButtonBox::Ok)
        ->setEnabled(!text.isEmpty() && !ui->userTextBox->text().isEmpty());
}

void LoginDialog::onTaskFailed(const QString& reason)
{
    // Set message
    const auto lines = reason.split(u'\n');
    QString processed;
    for (const auto& line : lines)
    {
        if (!line.isEmpty())
        {
            processed +=
                u"<font color='red'>"_s + line.toHtmlEscaped() + u"</font><br />"_s;
        }
        else
        {
            processed += u"<br />"_s;
        }
    }
    ui->label->setText(processed);

    // Re-enable user-interaction
    setUserInputsEnabled(true);
    ui->progressBar->setVisible(false);
}

void LoginDialog::onTaskSucceeded()
{
    QDialog::accept();
}

void LoginDialog::onTaskStatus(const QString& status)
{
    ui->label->setText(status);
}

void LoginDialog::onTaskProgress(qint64 current, qint64 total)
{
    ui->progressBar->setMaximum(total);
    ui->progressBar->setValue(current);
}

MinecraftAccountPtr LoginDialog::newAccount(QWidget* parent,
                                            const QString& message,
                                            AccountType type)
{
    LoginDialog dialog(parent, type);
    dialog.ui->label->setText(message);
    if (dialog.exec() == QDialog::Accepted)
    {
        return dialog.m_account;
    }
    return nullptr;
}

#include "moc_LoginDialog.cpp"
