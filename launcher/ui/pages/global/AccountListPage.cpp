// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "AccountListPage.h"
#include "ui_AccountListPage.h"

#include <QItemSelectionModel>
#include <QMenu>
#include <QHeaderView>
#include <QMessageBox>
#include <QPointer>

#include "ui/dialogs/ProgressDialog.h"
#include "ui/dialogs/LoginDialog.h"
#include "ui/dialogs/MSALoginDialog.h"
#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/SkinUploadDialog.h"

#include "tasks/Task.h"
#include "minecraft/auth/AccountData.h"
#include "minecraft/auth/MinecraftAccount.h"
#include "minecraft/services/ProfileServices.h"

#include "Application.h"

QIcon AccountListPage::icon() const
{
    auto icon = APPLICATION->getThemedIcon(QStringLiteral("accounts"));
    if (icon.isNull())
    {
        icon = APPLICATION->getThemedIcon(QStringLiteral("noaccount"));
    }
    return icon;
}

AccountListPage::AccountListPage(QWidget* parent)
    : QMainWindow(parent), ui(std::make_unique<Ui::AccountListPage>())
{
    ui->setupUi(this);
    connect(ui->actionAddAuthlibInjector, &QAction::triggered, this,
            &AccountListPage::onActionAddAuthlibInjectorTriggered);
    connect(ui->actionAddMicrosoft, &QAction::triggered, this,
            &AccountListPage::onActionAddMicrosoftTriggered);
    connect(ui->actionAddOffline, &QAction::triggered, this,
            &AccountListPage::onActionAddOfflineTriggered);
    connect(ui->actionRemove, &QAction::triggered, this,
            &AccountListPage::onActionRemoveTriggered);
    connect(ui->actionRefresh, &QAction::triggered, this,
            &AccountListPage::onActionRefreshTriggered);
    connect(ui->actionSetDefault, &QAction::triggered, this,
            &AccountListPage::onActionSetDefaultTriggered);
    connect(ui->actionNoDefault, &QAction::triggered, this,
            &AccountListPage::onActionNoDefaultTriggered);
    connect(ui->actionUploadSkin, &QAction::triggered, this,
            &AccountListPage::onActionUploadSkinTriggered);
    connect(ui->actionDeleteSkin, &QAction::triggered, this,
            &AccountListPage::onActionDeleteSkinTriggered);
    ui->listView->setEmptyString(
        tr("Welcome!\n"
           "If you're new here, you can click the \"Add\" button to add your "
           "Mojang or Minecraft account."));
    ui->listView->setEmptyMode(VersionListView::String);
    ui->listView->setContextMenuPolicy(Qt::CustomContextMenu);

    m_accounts = APPLICATION->accounts();

    ui->listView->setModel(m_accounts);
    ui->listView->header()->setSectionResizeMode(
        AccountList::VListColumns::ProfileNameColumn, QHeaderView::Stretch);
    ui->listView->header()->setSectionResizeMode(
        AccountList::VListColumns::NameColumn, QHeaderView::Stretch);
    ui->listView->header()->setSectionResizeMode(
        AccountList::VListColumns::TypeColumn, QHeaderView::ResizeToContents);
    ui->listView->header()->setSectionResizeMode(
        AccountList::VListColumns::StatusColumn, QHeaderView::ResizeToContents);
    ui->listView->setSelectionMode(QAbstractItemView::SingleSelection);

    // Expand the account column

    QItemSelectionModel* selection_model = ui->listView->selectionModel();

    connect(selection_model, &QItemSelectionModel::selectionChanged, this,
            &AccountListPage::updateButtonStates);
    connect(ui->listView, &VersionListView::customContextMenuRequested, this,
            &AccountListPage::ShowContextMenu);

    connect(m_accounts, &AccountList::listChanged, this,
            &AccountListPage::listChanged);
    connect(m_accounts, &AccountList::listActivityChanged, this,
            &AccountListPage::listChanged);
    connect(m_accounts, &AccountList::defaultAccountChanged, this,
            &AccountListPage::listChanged);

    updateButtonStates();

    // Xbox authentication won't work without a client identifier, so disable
    // the button if it is missing
    if (!(APPLICATION->capabilities() & Application::SupportsMSA))
    {
        ui->actionAddMicrosoft->setVisible(false);
        ui->actionAddMicrosoft->setToolTip(
            tr("No Microsoft Authentication client ID was set."));
    }
}

AccountListPage::~AccountListPage() = default;

void AccountListPage::retranslate()
{
    ui->retranslateUi(this);
}

void AccountListPage::ShowContextMenu(const QPoint& pos)
{
    QPointer<QMenu> menu =
        ui->toolBar->createContextMenu(this, tr("Context menu"));
    menu->exec(ui->listView->mapToGlobal(pos));
    delete menu.data();
}

void AccountListPage::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::LanguageChange)
    {
        ui->retranslateUi(this);
    }
    QMainWindow::changeEvent(event);
}

QMenu* AccountListPage::createPopupMenu()
{
    QMenu* filtered_menu = QMainWindow::createPopupMenu();
    filtered_menu->removeAction(ui->toolBar->toggleViewAction());
    return filtered_menu;
}

void AccountListPage::listChanged()
{
    updateButtonStates();
}

void AccountListPage::onActionAddAuthlibInjectorTriggered()
{
    if (!m_accounts->drmCheck())
    {
        QMessageBox::warning(
            this, tr("Error"),
            tr("You must add a Microsoft account that owns Minecraft before "
               "you can add an Authlib Injector account."
               "<br><br>"
               "If you have lost your account you can contact Microsoft for "
               "support."));
        return;
    }

    const MinecraftAccountPtr account = LoginDialog::newAccount(
        this,
        tr("Please enter the AuthlibInjector base URL, and enter your account "
           "email and password to add your account."),
        AccountType::AuthlibInjector);

    if (account)
    {
        m_accounts->addAccount(account);
        if (m_accounts->count() == 1)
        {
            m_accounts->setDefaultAccount(account);
        }
    }
}

void AccountListPage::onActionAddMicrosoftTriggered()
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
            &AccountListPage::onMsaLoginFinished);
    dialog->open();
}

void AccountListPage::onMsaLoginFinished(int result)
{
    MSALoginDialog* dialog = m_msa_login_dialog;
    m_msa_login_dialog.clear();
    if (!dialog)
    {
        return;
    }

    if (result == QDialog::Accepted)
    {
        if (const auto account = dialog->account())
        {
            m_accounts->addAccount(account);
            if (m_accounts->count() == 1)
            {
                m_accounts->setDefaultAccount(account);
            }
        }
    }
    dialog->deleteLater();
}

void AccountListPage::onActionAddOfflineTriggered()
{
    if (!m_accounts->drmCheck())
    {
        QMessageBox::warning(
            this, tr("Error"),
            tr("You must add a Microsoft account that owns Minecraft before "
               "you can add an offline account."
               "<br><br>"
               "If you have lost your account you can contact Microsoft for "
               "support."));
        return;
    }

    const MinecraftAccountPtr account = LoginDialog::newAccount(
        this,
        tr("Please enter your desired username to add your offline account."),
        AccountType::Offline);

    if (account)
    {
        m_accounts->addAccount(account);
        if (m_accounts->count() == 1)
        {
            m_accounts->setDefaultAccount(account);
        }
    }
}

void AccountListPage::onActionRemoveTriggered()
{
    const QModelIndexList selection =
        ui->listView->selectionModel()->selectedIndexes();
    if (selection.size() > 0)
    {
        const QModelIndex selected = selection.first();
        m_accounts->removeAccount(selected);
    }
}

void AccountListPage::onActionRefreshTriggered()
{
    const QModelIndexList selection =
        ui->listView->selectionModel()->selectedIndexes();
    if (selection.size() > 0)
    {
        const QModelIndex selected = selection.first();
        const MinecraftAccountPtr account =
            selected.data(AccountList::PointerRole)
                .value<MinecraftAccountPtr>();
        if (account)
        {
            m_accounts->requestRefresh(account->internalId());
        }
    }
}

void AccountListPage::onActionSetDefaultTriggered()
{
    const QModelIndexList selection =
        ui->listView->selectionModel()->selectedIndexes();
    if (selection.size() > 0)
    {
        const QModelIndex selected = selection.first();
        const MinecraftAccountPtr account =
            selected.data(AccountList::PointerRole)
                .value<MinecraftAccountPtr>();
        if (account)
        {
            m_accounts->setDefaultAccount(account);
        }
    }
}

void AccountListPage::onActionNoDefaultTriggered()
{
    m_accounts->setDefaultAccount(nullptr);
}

void AccountListPage::updateButtonStates()
{
    // If there is no selection, disable buttons that require something
    // selected.
    const QModelIndexList selection =
        ui->listView->selectionModel()->selectedIndexes();
    bool account_is_ready = false;
    bool account_is_online = false;
    if (!selection.empty())
    {
        const QModelIndex selected = selection.first();
        const MinecraftAccountPtr account =
            selected.data(AccountList::PointerRole)
                .value<MinecraftAccountPtr>();
        if (account)
        {
            account_is_ready = !account->isActive();
            account_is_online = !account->isOffline();
        }
    }
    ui->actionRemove->setEnabled(account_is_ready);
    ui->actionSetDefault->setEnabled(account_is_ready);
    ui->actionUploadSkin->setEnabled(account_is_ready && account_is_online);
    ui->actionDeleteSkin->setEnabled(account_is_ready && account_is_online);
    ui->actionRefresh->setEnabled(account_is_ready && account_is_online);

    if (m_accounts->defaultAccount().get() == nullptr)
    {
        ui->actionNoDefault->setEnabled(false);
        ui->actionNoDefault->setChecked(true);
    }
    else
    {
        ui->actionNoDefault->setEnabled(true);
        ui->actionNoDefault->setChecked(false);
    }
}

void AccountListPage::onActionUploadSkinTriggered()
{
    const QModelIndexList selection =
        ui->listView->selectionModel()->selectedIndexes();
    if (selection.size() > 0)
    {
        const QModelIndex selected = selection.first();
        const MinecraftAccountPtr account =
            selected.data(AccountList::PointerRole)
                .value<MinecraftAccountPtr>();
        if (account)
        {
            SkinUploadDialog dialog(account, this);
            dialog.exec();
        }
    }
}

void AccountListPage::onActionDeleteSkinTriggered()
{
    const QModelIndexList selection =
        ui->listView->selectionModel()->selectedIndexes();
    if (selection.size() <= 0)
    {
        return;
    }

    const QModelIndex selected = selection.first();
    const MinecraftAccountPtr account =
        selected.data(AccountList::PointerRole).value<MinecraftAccountPtr>();
    if (!account)
    {
        return;
    }
    const QPointer<AccountListPage> self(this);
    ProgressDialog progress_dialog(this);
    const auto delete_skin_task =
        ProfileServiceAction::deleteSkin(account->accessToken());
    if (progress_dialog.execWithTask(delete_skin_task.get()) !=
        QDialog::Accepted)
    {
        if (!self)
        {
            return;
        }
        CustomMessageBox::selectable(this, tr("Skin Delete"),
                                     tr("Failed to delete current skin!"),
                                     QMessageBox::Warning)
            ->exec();
        return;
    }
}

#include "moc_AccountListPage.cpp"
