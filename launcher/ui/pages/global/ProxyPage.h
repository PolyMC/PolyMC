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

#pragma once

#include <QAbstractButton>
#include <QWidget>
#include <array>

#include "ui/pages/BasePage.h"

class QGroupBox;
class QLabel;
class QLineEdit;
class QRadioButton;
class QSpinBox;

class ProxyPage : public QWidget, public BasePage
{
    Q_OBJECT

public:
    explicit ProxyPage(QWidget* parent = nullptr);
    ~ProxyPage() override = default;

    QWidget* asWidget() override
    {
        return this;
    }
    QString displayName() const override
    {
        return tr("Proxy");
    }
    QIcon icon() const override;
    QString id() const override
    {
        return QStringLiteral("proxy-settings");
    }
    QString helpPage() const override
    {
        return QStringLiteral("Proxy-settings");
    }
    bool apply() override;
    void retranslate() override;

private Q_SLOTS:
    void proxyGroupChanged(QAbstractButton* button);

private:
    void updateCheckboxStuff();
    void applySettings();
    void loadSettings();

    QLabel* m_launcher_only_label = nullptr;
    QGroupBox* m_type_box = nullptr;
    std::array<QRadioButton*, 4> m_type_buttons = {};
    QGroupBox* m_addr_box = nullptr;
    QLineEdit* m_addr_edit = nullptr;
    QSpinBox* m_port_edit = nullptr;
    QGroupBox* m_auth_box = nullptr;
    QLabel* m_user_label = nullptr;
    QLineEdit* m_user_edit = nullptr;
    QLabel* m_pass_label = nullptr;
    QLineEdit* m_pass_edit = nullptr;
    QLabel* m_plaintext_warning = nullptr;
};
