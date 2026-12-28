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

#include <QButtonGroup>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QRadioButton>
#include <QSpinBox>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>

#include <cstdint>

#include "Application.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

namespace
{
struct ProxyTypeSpec
{
    QLatin1StringView key;
    const char* label;
    const char* tooltip;
    bool uses_address;
};

constexpr ProxyTypeSpec k_proxy_types[4] = {
    {"Default"_L1, QT_TRANSLATE_NOOP("ProxyPage", "&Default"),
     QT_TRANSLATE_NOOP("ProxyPage",
                       "Uses your system's default proxy settings."),
     false},
    {"None"_L1, QT_TRANSLATE_NOOP("ProxyPage", "&None"), nullptr, false},
    {"SOCKS5"_L1, QT_TRANSLATE_NOOP("ProxyPage", "&SOCKS5"), nullptr, true},
    {"HTTP"_L1, QT_TRANSLATE_NOOP("ProxyPage", "&HTTP"), nullptr, true},
};
}  // namespace

ProxyPage::ProxyPage(QWidget* parent) : QWidget(parent)
{
    auto* root_layout = new QVBoxLayout(this);
    root_layout->setContentsMargins(0, 0, 0, 0);

    auto* tab_widget = new QTabWidget(this);
    auto* tab = new QWidget(tab_widget);
    auto* layout = new QVBoxLayout(tab);

    m_launcher_only_label = new QLabel(tab);
    m_launcher_only_label->setAlignment(Qt::AlignCenter);
    m_launcher_only_label->setWordWrap(true);
    layout->addWidget(m_launcher_only_label);

    m_type_box = new QGroupBox(tab);
    auto* type_layout = new QHBoxLayout(m_type_box);
    auto* proxy_group = new QButtonGroup(this);
    for (size_t i = 0; i < m_type_buttons.size(); ++i)
    {
        m_type_buttons[i] = new QRadioButton(m_type_box);
        proxy_group->addButton(m_type_buttons[i]);
        type_layout->addWidget(m_type_buttons[i]);
    }
    layout->addWidget(m_type_box);

    m_addr_box = new QGroupBox(tab);
    auto* addr_layout = new QHBoxLayout(m_addr_box);
    m_addr_edit = new QLineEdit(m_addr_box);
    m_addr_edit->setPlaceholderText(u"127.0.0.1"_s);
    m_port_edit = new QSpinBox(m_addr_box);
    m_port_edit->setAlignment(Qt::AlignRight | Qt::AlignTrailing |
                              Qt::AlignVCenter);
    m_port_edit->setButtonSymbols(QAbstractSpinBox::PlusMinus);
    m_port_edit->setMaximum(65535);
    m_port_edit->setValue(8080);
    addr_layout->addWidget(m_addr_edit);
    addr_layout->addWidget(m_port_edit);
    layout->addWidget(m_addr_box);

    m_auth_box = new QGroupBox(tab);
    auto* auth_layout = new QGridLayout(m_auth_box);
    m_user_label = new QLabel(m_auth_box);
    m_user_edit = new QLineEdit(m_auth_box);
    m_user_label->setBuddy(m_user_edit);
    m_pass_label = new QLabel(m_auth_box);
    m_pass_edit = new QLineEdit(m_auth_box);
    m_pass_edit->setEchoMode(QLineEdit::Password);
    m_pass_label->setBuddy(m_pass_edit);
    m_plaintext_warning = new QLabel(m_auth_box);
    m_plaintext_warning->setWordWrap(true);
    auth_layout->addWidget(m_user_label, 0, 0);
    auth_layout->addWidget(m_user_edit, 0, 1);
    auth_layout->addWidget(m_pass_label, 1, 0);
    auth_layout->addWidget(m_pass_edit, 1, 1);
    auth_layout->addWidget(m_plaintext_warning, 2, 0, 1, 2);
    layout->addWidget(m_auth_box);

    layout->addStretch(1);

    tab_widget->addTab(tab, QString());
    tab_widget->tabBar()->hide();
    root_layout->addWidget(tab_widget);

    retranslate();
    loadSettings();
    updateCheckboxStuff();

    connect(proxy_group, &QButtonGroup::buttonClicked, this,
            &ProxyPage::proxyGroupChanged);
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
    bool enable_editing = false;
    for (size_t i = 0; i < m_type_buttons.size(); ++i)
    {
        if (m_type_buttons[i]->isChecked() && k_proxy_types[i].uses_address)
        {
            enable_editing = true;
            break;
        }
    }
    m_addr_box->setEnabled(enable_editing);
    m_auth_box->setEnabled(enable_editing);
}

void ProxyPage::proxyGroupChanged(QAbstractButton* /*button*/)
{
    updateCheckboxStuff();
}

void ProxyPage::applySettings()
{
    const auto settings = APPLICATION->settings();

    QString proxy_type = u"None"_s;
    for (size_t i = 0; i < m_type_buttons.size(); ++i)
    {
        if (m_type_buttons[i]->isChecked())
        {
            proxy_type = QString(k_proxy_types[i].key);
            break;
        }
    }

    settings->set(u"ProxyType"_s, proxy_type);
    settings->set(u"ProxyAddr"_s, m_addr_edit->text());
    settings->set(u"ProxyPort"_s, m_port_edit->value());
    settings->set(u"ProxyUser"_s, m_user_edit->text());
    settings->set(u"ProxyPass"_s, m_pass_edit->text());

    APPLICATION->updateProxySettings(proxy_type, m_addr_edit->text(),
                                     m_port_edit->value(), m_user_edit->text(),
                                     m_pass_edit->text());
}

void ProxyPage::loadSettings()
{
    const auto settings = APPLICATION->settings();
    const QString proxy_type = settings->get(u"ProxyType"_s).toString();
    for (size_t i = 0; i < m_type_buttons.size(); ++i)
    {
        if (proxy_type == k_proxy_types[i].key)
        {
            m_type_buttons[i]->setChecked(true);
            break;
        }
    }

    m_addr_edit->setText(settings->get(u"ProxyAddr"_s).toString());
    m_port_edit->setValue(settings->get(u"ProxyPort"_s).value<uint16_t>());
    m_user_edit->setText(settings->get(u"ProxyUser"_s).toString());
    m_pass_edit->setText(settings->get(u"ProxyPass"_s).toString());
}

void ProxyPage::retranslate()
{
    m_launcher_only_label->setText(
        tr("This only applies to the launcher. Minecraft does not accept proxy "
           "settings."));
    m_type_box->setTitle(tr("Type"));
    for (size_t i = 0; i < m_type_buttons.size(); ++i)
    {
        m_type_buttons[i]->setText(tr(k_proxy_types[i].label));
        if (k_proxy_types[i].tooltip)
        {
            m_type_buttons[i]->setToolTip(tr(k_proxy_types[i].tooltip));
        }
    }
    m_addr_box->setTitle(tr("&Address and Port"));
    m_addr_edit->setAccessibleName(tr("Proxy address"));
    m_port_edit->setAccessibleName(tr("Proxy port"));
    m_auth_box->setTitle(tr("Authentication"));
    m_user_label->setText(tr("&Username:"));
    m_pass_label->setText(tr("&Password:"));
    m_plaintext_warning->setText(
        tr("Note: Proxy username and password are stored in plain text inside "
           "the launcher's configuration file!"));
}

#include "moc_ProxyPage.cpp"
