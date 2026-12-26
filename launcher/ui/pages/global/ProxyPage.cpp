// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "ProxyPage.h"
#include "ui_ProxyPage.h"

#include <QButtonGroup>
#include <QTabBar>

#include <cstdint>

#include "settings/SettingsObject.h"
#include "Application.h"

using namespace Qt::StringLiterals;

ProxyPage::ProxyPage(QWidget* parent) : QWidget(parent), ui(new Ui::ProxyPage)
{
    ui->setupUi(this);
    ui->tabWidget->tabBar()->hide();
    loadSettings();
    updateCheckboxStuff();

    connect(ui->proxyGroup, &QButtonGroup::buttonClicked, this,
            &ProxyPage::proxyGroupChanged);
}

ProxyPage::~ProxyPage()
{
    delete ui;
}

bool ProxyPage::apply()
{
    applySettings();
    return true;
}

void ProxyPage::updateCheckboxStuff()
{
    bool enableEditing =
        ui->proxyHTTPBtn->isChecked() || ui->proxySOCKS5Btn->isChecked();
    ui->proxyAddrBox->setEnabled(enableEditing);
    ui->proxyAuthBox->setEnabled(enableEditing);
}

void ProxyPage::proxyGroupChanged(QAbstractButton* /*button*/)
{
    updateCheckboxStuff();
}

void ProxyPage::applySettings()
{
    auto s = APPLICATION->settings();

    // Proxy
    QString proxyType = u"None"_s;
    if (ui->proxyDefaultBtn->isChecked())
    {
        proxyType = u"Default"_s;
    }
    else if (ui->proxyNoneBtn->isChecked())
    {
        proxyType = u"None"_s;
    }
    else if (ui->proxySOCKS5Btn->isChecked())
    {
        proxyType = u"SOCKS5"_s;
    }
    else if (ui->proxyHTTPBtn->isChecked())
    {
        proxyType = u"HTTP"_s;
    }

    s->set(u"ProxyType"_s, proxyType);
    s->set(u"ProxyAddr"_s, ui->proxyAddrEdit->text());
    s->set(u"ProxyPort"_s, ui->proxyPortEdit->value());
    s->set(u"ProxyUser"_s, ui->proxyUserEdit->text());
    s->set(u"ProxyPass"_s, ui->proxyPassEdit->text());

    APPLICATION->updateProxySettings(
        proxyType, ui->proxyAddrEdit->text(), ui->proxyPortEdit->value(),
        ui->proxyUserEdit->text(), ui->proxyPassEdit->text());
}
void ProxyPage::loadSettings()
{
    auto s = APPLICATION->settings();
    // Proxy
    QString proxyType = s->get(u"ProxyType"_s).toString();
    if (proxyType == "Default"_L1)
    {
        ui->proxyDefaultBtn->setChecked(true);
    }
    else if (proxyType == "None"_L1)
    {
        ui->proxyNoneBtn->setChecked(true);
    }
    else if (proxyType == "SOCKS5"_L1)
    {
        ui->proxySOCKS5Btn->setChecked(true);
    }
    else if (proxyType == "HTTP"_L1)
    {
        ui->proxyHTTPBtn->setChecked(true);
    }

    ui->proxyAddrEdit->setText(s->get(u"ProxyAddr"_s).toString());
    ui->proxyPortEdit->setValue(s->get(u"ProxyPort"_s).value<uint16_t>());
    ui->proxyUserEdit->setText(s->get(u"ProxyUser"_s).toString());
    ui->proxyPassEdit->setText(s->get(u"ProxyPass"_s).toString());
}

void ProxyPage::retranslate()
{
    ui->retranslateUi(this);
}

#include "moc_ProxyPage.cpp"
