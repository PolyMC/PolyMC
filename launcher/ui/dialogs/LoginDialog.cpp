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

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

#include <climits>

#include "minecraft/auth/AccountTask.h"

using namespace Qt::StringLiterals;

LoginDialog::LoginDialog(QWidget* parent, const QString& message,
                         AccountType type)
    : QDialog(parent), m_account_type(type)
{
    setWindowTitle(tr("Add Account"));
    resize(type == AccountType::Offline ? 400 : 421,
           type == AccountType::Offline ? 150 : 198);

    auto* layout = new QVBoxLayout(this);

    m_label = new QLabel(message, this);
    m_label->setTextFormat(Qt::RichText);
    m_label->setWordWrap(true);
    m_label->setTextInteractionFlags(Qt::TextBrowserInteraction |
                                     Qt::LinksAccessibleByKeyboard);
    layout->addWidget(m_label);

    if (m_account_type == AccountType::AuthlibInjector)
    {
        m_base_url_edit = new QLineEdit(this);
        m_base_url_edit->setAccessibleName(tr("AuthlibInjector base URL"));
        m_base_url_edit->setPlaceholderText(
            tr("AuthlibInjector base URL (e.g. ely.by)"));
        connect(m_base_url_edit, &QLineEdit::textEdited, this,
                &LoginDialog::onInputsChanged);
        layout->addWidget(m_base_url_edit);
    }

    m_user_edit = new QLineEdit(this);
    const bool is_offline = (m_account_type == AccountType::Offline);
    m_user_edit->setAccessibleName(is_offline ? tr("Username") : tr("Email"));
    m_user_edit->setPlaceholderText(is_offline ? tr("Username") : tr("Email"));
    if (is_offline)
    {
        m_user_edit->setMaxLength(16);
    }
    connect(m_user_edit, &QLineEdit::textEdited, this,
            &LoginDialog::onInputsChanged);
    layout->addWidget(m_user_edit);

    if (is_offline)
    {
        m_ignore_rules_check = new QCheckBox(tr("Ignore username rules"), this);
        m_ignore_rules_check->setToolTip(
            tr("Normally, Minecraft only allows usernames with alphanumeric "
               "characters.\n"
               "Username length has to be 2 to 16 characters long. "
               "Underscores are allowed."));
        connect(m_ignore_rules_check, &QCheckBox::toggled, this,
                &LoginDialog::onIgnoreUsernameGuidelinesToggled);
        layout->addWidget(m_ignore_rules_check);
    }
    else
    {
        m_pass_edit = new QLineEdit(this);
        m_pass_edit->setAccessibleName(tr("Password"));
        m_pass_edit->setPlaceholderText(tr("Password"));
        m_pass_edit->setEchoMode(QLineEdit::Password);
        connect(m_pass_edit, &QLineEdit::textEdited, this,
                &LoginDialog::onInputsChanged);
        layout->addWidget(m_pass_edit);
    }

    m_progress_bar = new QProgressBar(this);
    m_progress_bar->setTextVisible(false);
    m_progress_bar->setVisible(false);
    layout->addWidget(m_progress_bar);

    m_button_box = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, Qt::Horizontal, this);
    m_button_box->button(QDialogButtonBox::Ok)->setEnabled(false);
    connect(m_button_box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(m_button_box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(m_button_box);

    if (is_offline)
    {
        m_user_edit->setFocus();
    }
}

LoginDialog::~LoginDialog()
{
    abortTask();
}

void LoginDialog::abortTask()
{
    if (m_login_task)
    {
        disconnect(m_login_task.data(), nullptr, this, nullptr);
        if (m_login_task->isRunning())
        {
            m_login_task->abort();
        }
        m_login_task.clear();
    }
}

void LoginDialog::accept()
{
    setUserInputsEnabled(false);
    m_progress_bar->setVisible(true);
    abortTask();

    if (m_account_type == AccountType::AuthlibInjector)
    {
        m_account = MinecraftAccount::createAuthlibInjectorFromUsername(
            m_user_edit->text(), m_base_url_edit->text());
        m_login_task = m_account ? m_account->login(m_pass_edit->text())
                                 : nullptr;
    }
    else if (m_account_type == AccountType::Offline)
    {
        m_account = MinecraftAccount::createOffline(m_user_edit->text());
        m_login_task = m_account ? m_account->loginOffline() : nullptr;
    }

    if (!m_login_task)
    {
        onTaskFailed(tr("Unsupported account type."));
        return;
    }

    connect(m_login_task.data(), &Task::failed, this,
            &LoginDialog::onTaskFailed);
    connect(m_login_task.data(), &Task::succeeded, this,
            &LoginDialog::onTaskSucceeded);
    connect(m_login_task.data(), &Task::status, this,
            &LoginDialog::onTaskStatus);
    connect(m_login_task.data(), &Task::progress, this,
            &LoginDialog::onTaskProgress);
    m_login_task->start();
}

void LoginDialog::setUserInputsEnabled(bool enable)
{
    if (m_base_url_edit)
    {
        m_base_url_edit->setEnabled(enable);
    }
    m_user_edit->setEnabled(enable);
    if (m_pass_edit)
    {
        m_pass_edit->setEnabled(enable);
    }
    if (m_ignore_rules_check)
    {
        m_ignore_rules_check->setEnabled(enable);
    }
    if (auto* ok_button = m_button_box->button(QDialogButtonBox::Ok))
    {
        ok_button->setEnabled(enable);
    }
}

void LoginDialog::onIgnoreUsernameGuidelinesToggled(bool checked)
{
    m_user_edit->setMaxLength(checked ? INT_MAX : 16);
    updateAcceptButton();
}

void LoginDialog::onInputsChanged()
{
    updateAcceptButton();
}

void LoginDialog::updateAcceptButton()
{
    const QString user = m_user_edit->text();
    bool valid = !user.isEmpty();
    if (m_account_type == AccountType::Offline)
    {
        static const QRegularExpression username_regex(
            u"^[a-zA-Z0-9_]{2,16}$"_s);
        valid = valid && (m_ignore_rules_check->isChecked() ||
                          username_regex.matchView(user).hasMatch());
    }
    else
    {
        valid = valid && !m_pass_edit->text().isEmpty();
        if (m_base_url_edit)
        {
            valid = valid && !m_base_url_edit->text().trimmed().isEmpty();
        }
    }
    m_button_box->button(QDialogButtonBox::Ok)->setEnabled(valid);
}

void LoginDialog::onTaskFailed(const QString& reason)
{
    QString processed;
    for (const QStringView line : QStringView(reason).tokenize(u'\n'))
    {
        if (!line.isEmpty())
        {
            processed += u"<font color='red'>"_s +
                         line.toString().toHtmlEscaped() + u"</font><br />"_s;
        }
        else
        {
            processed += u"<br />"_s;
        }
    }
    m_label->setText(processed);
    setUserInputsEnabled(true);
    m_progress_bar->setVisible(false);
}

void LoginDialog::onTaskSucceeded()
{
    QDialog::accept();
}

void LoginDialog::onTaskStatus(const QString& status)
{
    m_label->setText(status);
}

void LoginDialog::onTaskProgress(qint64 current, qint64 total)
{
    m_progress_bar->setMaximum(static_cast<int>(total));
    m_progress_bar->setValue(static_cast<int>(current));
}

MinecraftAccountPtr LoginDialog::newAccount(QWidget* parent,
                                            const QString& message,
                                            AccountType type)
{
    LoginDialog dialog(parent, message, type);
    if (dialog.exec() == QDialog::Accepted)
    {
        return dialog.m_account;
    }
    return nullptr;
}

#include "moc_LoginDialog.cpp"
