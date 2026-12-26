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

QIcon ProxyPage::icon() const
{
    return APPLICATION->getThemedIcon(u"proxy"_s);
}

bool ProxyPage::apply()
{
    applySettings();
    return true;
}

void ProxyPage::updateCheckboxStuff()
{
    const bool enable_editing =
        ui->proxyHTTPBtn->isChecked() || ui->proxySOCKS5Btn->isChecked();
    ui->proxyAddrBox->setEnabled(enable_editing);
    ui->proxyAuthBox->setEnabled(enable_editing);
}

void ProxyPage::proxyGroupChanged(QAbstractButton* /*button*/)
{
    updateCheckboxStuff();
}

void ProxyPage::applySettings()
{
    const auto settings = APPLICATION->settings();

    // Proxy
    QString proxy_type = u"None"_s;
    if (ui->proxyDefaultBtn->isChecked())
    {
        proxy_type = u"Default"_s;
    }
    else if (ui->proxyNoneBtn->isChecked())
    {
        proxy_type = u"None"_s;
    }
    else if (ui->proxySOCKS5Btn->isChecked())
    {
        proxy_type = u"SOCKS5"_s;
    }
    else if (ui->proxyHTTPBtn->isChecked())
    {
        proxy_type = u"HTTP"_s;
    }

    settings->set(u"ProxyType"_s, proxy_type);
    settings->set(u"ProxyAddr"_s, ui->proxyAddrEdit->text());
    settings->set(u"ProxyPort"_s, ui->proxyPortEdit->value());
    settings->set(u"ProxyUser"_s, ui->proxyUserEdit->text());
    settings->set(u"ProxyPass"_s, ui->proxyPassEdit->text());

    APPLICATION->updateProxySettings(
        proxy_type, ui->proxyAddrEdit->text(), ui->proxyPortEdit->value(),
        ui->proxyUserEdit->text(), ui->proxyPassEdit->text());
}
void ProxyPage::loadSettings()
{
    const auto settings = APPLICATION->settings();
    // Proxy
    const QString proxy_type = settings->get(u"ProxyType"_s).toString();
    if (proxy_type == "Default"_L1)
    {
        ui->proxyDefaultBtn->setChecked(true);
    }
    else if (proxy_type == "None"_L1)
    {
        ui->proxyNoneBtn->setChecked(true);
    }
    else if (proxy_type == "SOCKS5"_L1)
    {
        ui->proxySOCKS5Btn->setChecked(true);
    }
    else if (proxy_type == "HTTP"_L1)
    {
        ui->proxyHTTPBtn->setChecked(true);
    }

    ui->proxyAddrEdit->setText(settings->get(u"ProxyAddr"_s).toString());
    ui->proxyPortEdit->setValue(
        settings->get(u"ProxyPort"_s).value<uint16_t>());
    ui->proxyUserEdit->setText(settings->get(u"ProxyUser"_s).toString());
    ui->proxyPassEdit->setText(settings->get(u"ProxyPass"_s).toString());
}

void ProxyPage::retranslate()
{
    ui->retranslateUi(this);
}

#include "moc_ProxyPage.cpp"
