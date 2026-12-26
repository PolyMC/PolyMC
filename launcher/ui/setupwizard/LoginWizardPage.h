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

#include <QPointer>

#include "BaseWizardPage.h"

class AccountList;
class MSALoginDialog;
class QLabel;
class QPushButton;

class LoginWizardPage : public BaseWizardPage
{
    Q_OBJECT

public:
    explicit LoginWizardPage(QWidget* parent = nullptr);
    ~LoginWizardPage() override;

    bool validatePage() override;
    void retranslate() override;

private Q_SLOTS:
    void onAddMicrosoftClicked();
    void onMsaLoginFinished(int result);
    void updateStatus();

private:
    AccountList* m_accounts = nullptr;
    QLabel* m_intro_label = nullptr;
    QLabel* m_avatar_label = nullptr;
    QLabel* m_status_label = nullptr;
    QPushButton* m_add_microsoft_button = nullptr;
    QPointer<MSALoginDialog> m_msa_login_dialog;
};
