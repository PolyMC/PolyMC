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

#include "LoginWizardPage.h"

#include <QDialog>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QStringList>
#include <QVBoxLayout>

#include "Application.h"
#include "ui/GuiUtil.h"
#include "minecraft/auth/AccountList.h"
#include "minecraft/auth/MinecraftAccount.h"
#include "ui/dialogs/MSALoginDialog.h"

using namespace Qt::StringLiterals;

LoginWizardPage::LoginWizardPage(QWidget* parent)
    : BaseWizardPage(parent), m_accounts(APPLICATION->accounts())
{
    setObjectName(QStringLiteral("loginPage"));

    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(12);

    m_intro_label = new QLabel(this);
    m_intro_label->setWordWrap(true);
    layout->addWidget(m_intro_label);

    auto* button_row = new QHBoxLayout();
    m_add_microsoft_button = new QPushButton(this);
    QIcon account_icon = APPLICATION->getThemedIcon(u"accounts"_s);
    if (account_icon.isNull())
    {
        account_icon = APPLICATION->getThemedIcon(u"noaccount"_s);
    }
    if (!account_icon.isNull())
    {
        m_add_microsoft_button->setIcon(account_icon);
    }
    button_row->addWidget(m_add_microsoft_button);
    button_row->addStretch();
    layout->addLayout(button_row);

    auto* status_row = new QHBoxLayout();
    m_avatar_label = new QLabel(this);
    m_avatar_label->setFixedSize(32, 32);
    m_avatar_label->setScaledContents(true);
    m_avatar_label->setVisible(false);
    status_row->addWidget(m_avatar_label);

    m_status_label = new QLabel(this);
    m_status_label->setWordWrap(true);
    status_row->addWidget(m_status_label, 1);
    layout->addLayout(status_row);

    layout->addStretch();

    connect(m_add_microsoft_button, &QPushButton::clicked, this,
            &LoginWizardPage::onAddMicrosoftClicked);
    if (m_accounts)
    {
        connect(m_accounts, &AccountList::listChanged, this,
                &LoginWizardPage::updateStatus);
        connect(m_accounts, &AccountList::defaultAccountChanged, this,
                &LoginWizardPage::updateStatus);
    }

    retranslate();
}

LoginWizardPage::~LoginWizardPage()
{
    if (m_msa_login_dialog)
    {
        m_msa_login_dialog->reject();
    }
}

bool LoginWizardPage::validatePage()
{
    if (m_msa_login_dialog)
    {
        m_msa_login_dialog->reject();
    }
    return true;
}

void LoginWizardPage::retranslate()
{
    setTitle(tr("Account"));
    setSubTitle(
        tr("Sign in with your Microsoft account to play Minecraft, or skip "
           "this step and sign in later."));
    m_intro_label->setText(
        tr("Signing in now is optional. You can add or manage accounts at any "
           "time from the Accounts menu in the main window."));
    m_add_microsoft_button->setText(tr("Add Microsoft Account..."));
    updateStatus();
}

void LoginWizardPage::onAddMicrosoftClicked()
{
    if (m_msa_login_dialog)
    {
        m_msa_login_dialog->raise();
        m_msa_login_dialog->activateWindow();
        return;
    }

    auto* dialog = new MSALoginDialog(this);
    m_msa_login_dialog = dialog;
    connect(dialog, &QDialog::finished, this,
            &LoginWizardPage::onMsaLoginFinished);
    dialog->open();
}

void LoginWizardPage::onMsaLoginFinished(int result)
{
    MSALoginDialog* dialog = m_msa_login_dialog;
    m_msa_login_dialog.clear();
    if (!dialog)
    {
        return;
    }

    if (result == QDialog::Accepted && m_accounts)
    {
        if (const auto account = dialog->account())
        {
            m_accounts->addAccount(account);
            if (m_accounts->count() == 1 || !m_accounts->defaultAccount())
            {
                m_accounts->setDefaultAccount(account);
            }
        }
    }

    dialog->deleteLater();
    updateStatus();
}

void LoginWizardPage::updateStatus()
{
    const int count = m_accounts ? m_accounts->count() : 0;
    if (count <= 0)
    {
        m_avatar_label->setVisible(false);
        m_status_label->setText(
            tr("No account signed in yet. Click Next or Finish to continue "
               "without signing in."));
        return;
    }

    MinecraftAccountPtr primary = m_accounts->defaultAccount();
    if (!primary)
    {
        primary = m_accounts->at(0);
    }

    if (primary)
    {
        const QPixmap face = GuiUtil::accountFacePixmap(*primary);
        if (!face.isNull())
        {
            m_avatar_label->setPixmap(face);
            m_avatar_label->setVisible(true);
        }
        else
        {
            m_avatar_label->setVisible(false);
        }
    }
    else
    {
        m_avatar_label->setVisible(false);
    }

    if (count == 1 && primary)
    {
        m_status_label->setText(
            tr("Signed in as %1.").arg(primary->profileName()));
        return;
    }

    QStringList names;
    names.reserve(count);
    for (int i = 0; i < count; ++i)
    {
        if (const auto account = m_accounts->at(i))
        {
            names.append(account->profileName());
        }
    }
    m_status_label->setText(
        tr("%1 accounts ready: %2").arg(count).arg(names.join(u", "_s)));
}

#include "moc_LoginWizardPage.cpp"
