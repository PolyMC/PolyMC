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

#include "Application.h"
#include "NewInstanceDialog.h"
#include "ui_NewInstanceDialog.h"

#include <icons/IconList.h>
#include <icons/MMCIcon.h>
#include <InstanceList.h>

#include "IconPickerDialog.h"

#include <QLayout>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QIcon>
#include <QSet>
#include <utility>

#include "ui/widgets/PageContainer.h"
#include "ui/pages/modplatform/VanillaPage.h"
#include "ui/pages/modplatform/atlauncher/AtlPage.h"
#include "ui/pages/modplatform/ftb/FtbPage.h"
#include "ui/pages/modplatform/legacy_ftb/Page.h"
#include "ui/pages/modplatform/flame/FlamePage.h"
#include "ui/pages/modplatform/gtnh/GtnhPage.h"
#include "ui/pages/modplatform/ImportPage.h"
#include "ui/pages/modplatform/modrinth/ModrinthPage.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "ui/pages/modplatform/modrinth/ModrinthSourceIcons.h"
#include "ui/pages/modplatform/technic/TechnicPage.h"

using namespace Qt::StringLiterals;

NewInstanceDialog::NewInstanceDialog(const QString& group, const QString& url,
                                     QWidget* parent)
    : QDialog(parent), ui(std::make_unique<Ui::NewInstanceDialog>())
{
    ui->setupUi(this);
    connect(ui->iconButton, &QAbstractButton::clicked, this,
            &NewInstanceDialog::onIconButtonClicked);
    connect(ui->instNameTextBox, &QLineEdit::textChanged, this,
            &NewInstanceDialog::updateDialogState);

    setWindowIcon(APPLICATION->getThemedIcon(u"new"_s));

    InstIconKey = u"default"_s;
    ui->iconButton->setIcon(APPLICATION->icons()->getIcon(InstIconKey));

    auto group_list = APPLICATION->instances()->getGroups();
    auto groups = QSet<QString>(group_list.begin(), group_list.end());
    groups.remove(u""_s);
    if (!group.isEmpty())
    {
        groups.remove(group);
    }
    group_list = groups.values();

    group_list.sort(Qt::CaseInsensitive);
    if (!group.isEmpty())
    {
        group_list.push_front(group);
    }
    group_list.push_front(u""_s);
    ui->groupBox->addItems(group_list);
    int index = group_list.indexOf(group);
    if (index == -1)
    {
        index = 0;
    }
    ui->groupBox->setCurrentIndex(index);
    ui->groupBox->lineEdit()->setPlaceholderText(tr("No group"));

    // NOTE: m_buttons must be initialized before PageContainer, because it
    // indirectly accesses m_buttons through setSuggestedPack! Do not move this
    // below.
    m_buttons =
        new QDialogButtonBox(QDialogButtonBox::Help | QDialogButtonBox::Ok |
                             QDialogButtonBox::Cancel);
    m_buttons->setObjectName(QStringLiteral("buttonBox"));

    m_container = new PageContainer(this);
    m_container->setSizePolicy(QSizePolicy::Policy::Preferred,
                               QSizePolicy::Policy::Expanding);
    m_container->layout()->setContentsMargins(0, 0, 0, 0);
    ui->verticalLayout->insertWidget(2, m_container);

    m_container->addButtons(m_buttons);

    // Bonk Qt over its stupid head and make sure it understands which button is
    // the default one... See:
    // https://stackoverflow.com/questions/24556831/qbuttonbox-set-default-button
    auto* ok_button = m_buttons->button(QDialogButtonBox::Ok);
    ok_button->setObjectName(QStringLiteral("okButton"));
    ok_button->setDefault(true);
    ok_button->setAutoDefault(true);
    connect(ok_button, &QPushButton::clicked, this, &NewInstanceDialog::accept);

    auto* cancel_button = m_buttons->button(QDialogButtonBox::Cancel);
    cancel_button->setObjectName(QStringLiteral("cancelButton"));
    cancel_button->setDefault(false);
    cancel_button->setAutoDefault(false);
    connect(cancel_button, &QPushButton::clicked, this,
            &NewInstanceDialog::reject);

    auto* help_button = m_buttons->button(QDialogButtonBox::Help);
    help_button->setObjectName(QStringLiteral("helpButton"));
    help_button->setDefault(false);
    help_button->setAutoDefault(false);
    connect(help_button, &QPushButton::clicked, m_container,
            &PageContainer::help);

    if (!url.isEmpty())
    {
        m_container->selectPage(u"import"_s);
        importPage->setUrl(url);
    }

    updateDialogState();

    restoreGeometry(QByteArray::fromBase64(
        APPLICATION->settings()->get(u"NewInstanceGeometry"_s).toByteArray()));
}

void NewInstanceDialog::reject()
{
    APPLICATION->settings()->set(u"NewInstanceGeometry"_s,
                                 saveGeometry().toBase64());
    QDialog::reject();
}

void NewInstanceDialog::accept()
{
    APPLICATION->settings()->set(u"NewInstanceGeometry"_s,
                                 saveGeometry().toBase64());
    importIconNow();
    QDialog::accept();
}

QList<BasePage*> NewInstanceDialog::getPages()
{
    QList<BasePage*> pages;

    importPage = new ImportPage(this);

    pages.append(new VanillaPage(this));
    pages.append(importPage);
    pages.append(new AtlPage(this));
    if (APPLICATION->capabilities() & Application::SupportsFlame)
    {
        pages.append(new FlamePage(this));
    }
    pages.append(new ModrinthPage(this));
    for (const auto& source : Modrinth::customSources())
    {
        Modrinth::fetchSourceIcon(source);
        pages.append(new ModrinthPage(this, source));
    }
    pages.append(new TechnicPage(this));
    pages.append(new FtbPage(this));
    pages.append(new LegacyFTB::Page(this));
    pages.append(new GtnhPage(this));

    return pages;
}

QString NewInstanceDialog::dialogTitle()
{
    return tr("New Instance");
}

NewInstanceDialog::~NewInstanceDialog() = default;

void NewInstanceDialog::setSuggestedPack(const QString& name,
                                         InstanceTask* task)
{
    setSuggestedPack(name, QString(), task);
}

void NewInstanceDialog::setSuggestedPack(const QString& name, QString version,
                                         InstanceTask* task)
{
    creationTask.reset(task);

    ui->instNameTextBox->setPlaceholderText(name);
    importVersion = std::move(version);

    if (!task)
    {
        InstIconKey = u"default"_s;
        ui->iconButton->setIcon(APPLICATION->icons()->getIcon(InstIconKey));
        importIcon = false;
    }

    const bool allow_ok = task && !instName().isEmpty();
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(allow_ok);
}

void NewInstanceDialog::setSuggestedIconFromFile(const QString& path,
                                                 const QString& name)
{
    importIcon = true;
    importIconPath = path;
    importIconName = name;

    // Hmm, for some reason they can be to small
    ui->iconButton->setIcon(loadIconFromFile(path, sniffIconFormat(path)));
}

void NewInstanceDialog::setSuggestedIcon(const QString& key)
{
    InstIconKey = key;
    const auto icon = APPLICATION->icons()->getIcon(key);
    importIcon = false;

    ui->iconButton->setIcon(icon);
}

InstanceTask* NewInstanceDialog::extractTask()
{
    InstanceTask* extracted = creationTask.release();
    if (!extracted)
    {
        return nullptr;
    }

    InstanceName instance_name(ui->instNameTextBox->placeholderText().trimmed(),
                               importVersion);
    instance_name.setName(ui->instNameTextBox->text().trimmed());
    extracted->setName(instance_name);

    extracted->setGroup(instGroup());
    extracted->setIcon(iconKey());
    return extracted;
}

void NewInstanceDialog::updateDialogState()
{
    const bool allow_ok = creationTask && !instName().isEmpty();
    auto* ok_button = m_buttons->button(QDialogButtonBox::Ok);
    if (ok_button->isEnabled() != allow_ok)
    {
        ok_button->setEnabled(allow_ok);
    }
}

QString NewInstanceDialog::instName() const
{
    auto result = ui->instNameTextBox->text().trimmed();
    if (result.size())
    {
        return result;
    }
    result = ui->instNameTextBox->placeholderText().trimmed();
    if (result.size())
    {
        return result;
    }
    return QString();
}

QString NewInstanceDialog::instGroup() const
{
    return ui->groupBox->currentText();
}
QString NewInstanceDialog::iconKey() const
{
    return InstIconKey;
}

void NewInstanceDialog::onIconButtonClicked()
{
    importIconNow();  // so the user can switch back
    IconPickerDialog dialog(this);
    dialog.execWithSelection(InstIconKey);

    if (dialog.result() == QDialog::Accepted)
    {
        InstIconKey = dialog.selectedIconKey;
        ui->iconButton->setIcon(APPLICATION->icons()->getIcon(InstIconKey));
        importIcon = false;
    }
}

void NewInstanceDialog::importIconNow()
{
    if (importIcon)
    {
        APPLICATION->icons()->installIcon(importIconPath, importIconName);
        InstIconKey = importIconName;
        importIcon = false;
    }
}

#include "moc_NewInstanceDialog.cpp"
