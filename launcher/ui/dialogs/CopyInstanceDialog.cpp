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

#include <QDialogButtonBox>
#include <QLayout>
#include <QPushButton>
#include <QSet>

#include "Application.h"
#include "CopyInstanceDialog.h"
#include "ui_CopyInstanceDialog.h"

#include "ui/dialogs/IconPickerDialog.h"

#include "icons/IconList.h"
#include "InstanceList.h"
#include "minecraft/MinecraftInstance.h"

using namespace Qt::StringLiterals;

CopyInstanceDialog::CopyInstanceDialog(InstancePtr original, QWidget* parent)
    : QDialog(parent), ui(std::make_unique<Ui::CopyInstanceDialog>()), m_original(original)
{
    ui->setupUi(this);
    connect(ui->iconButton, &QAbstractButton::clicked, this,
            &CopyInstanceDialog::onIconButtonClicked);
    connect(ui->instNameTextBox, &QLineEdit::textChanged, this,
            &CopyInstanceDialog::updateDialogState);
    setWindowIcon(APPLICATION->getThemedIcon(u"copy"_s));

    InstIconKey = original->iconKey();
    ui->iconButton->setIcon(APPLICATION->icons()->getIcon(InstIconKey));
    ui->instNameTextBox->setText(original->name());
    ui->instNameTextBox->setFocus();
    auto group_list = APPLICATION->instances()->getGroups();
    const QSet<QString> groups(group_list.begin(), group_list.end());
    group_list = groups.values();
    group_list.sort(Qt::CaseInsensitive);
    group_list.removeOne(u""_s);
    group_list.push_front(u""_s);
    ui->groupBox->addItems(group_list);
    int index = group_list.indexOf(
        APPLICATION->instances()->getInstanceGroup(m_original->id()));
    if (index == -1)
    {
        index = 0;
    }
    ui->groupBox->setCurrentIndex(index);
    ui->groupBox->lineEdit()->setPlaceholderText(tr("No group"));
    ui->copySavesCheckbox->setChecked(true);
    ui->keepPlaytimeCheckbox->setChecked(true);
    updateDialogState();
}

CopyInstanceDialog::~CopyInstanceDialog() = default;

void CopyInstanceDialog::updateDialogState()
{
    const bool allow_ok = !instName().isEmpty();
    auto* ok_button = ui->buttonBox->button(QDialogButtonBox::Ok);
    if (ok_button->isEnabled() != allow_ok)
    {
        ok_button->setEnabled(allow_ok);
    }
}

QString CopyInstanceDialog::instName() const
{
    auto result = ui->instNameTextBox->text().trimmed();
    if (!result.isEmpty())
    {
        return result;
    }
    return QString();
}

QString CopyInstanceDialog::iconKey() const
{
    return InstIconKey;
}

QString CopyInstanceDialog::instGroup() const
{
    return ui->groupBox->currentText();
}

void CopyInstanceDialog::onIconButtonClicked()
{
    IconPickerDialog dialog(this);
    dialog.execWithSelection(InstIconKey);

    if (dialog.result() == QDialog::Accepted)
    {
        InstIconKey = dialog.selectedIconKey;
        ui->iconButton->setIcon(APPLICATION->icons()->getIcon(InstIconKey));
    }
}

bool CopyInstanceDialog::shouldCopySaves() const
{
    return ui->copySavesCheckbox->isChecked();
}

bool CopyInstanceDialog::shouldKeepPlaytime() const
{
    return ui->keepPlaytimeCheckbox->isChecked();
}

#include "moc_CopyInstanceDialog.cpp"
