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

#include "CustomCommandsPage.h"
#include <QVBoxLayout>
#include <QTabWidget>
#include <QTabBar>

#include "Application.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

CustomCommandsPage::CustomCommandsPage(QWidget* parent) : QWidget(parent)
{
    auto vertical_layout = new QVBoxLayout(this);
    vertical_layout->setObjectName(QStringLiteral("verticalLayout"));
    vertical_layout->setContentsMargins(0, 0, 0, 0);

    auto tab_widget = new QTabWidget(this);
    tab_widget->setObjectName(QStringLiteral("tabWidget"));
    commands = new CustomCommands(this);
    commands->setContentsMargins(6, 6, 6, 6);
    tab_widget->addTab(commands, u"Foo"_s);
    tab_widget->tabBar()->hide();
    vertical_layout->addWidget(tab_widget);
    loadSettings();
}

CustomCommandsPage::~CustomCommandsPage() = default;

QIcon CustomCommandsPage::icon() const
{
    return APPLICATION->getThemedIcon(u"custom-commands"_s);
}

bool CustomCommandsPage::apply()
{
    applySettings();
    return true;
}

void CustomCommandsPage::applySettings()
{
    const auto settings = APPLICATION->settings();
    settings->set(u"PreLaunchCommand"_s, commands->prelaunchCommand());
    settings->set(u"WrapperCommand"_s, commands->wrapperCommand());
    settings->set(u"PostExitCommand"_s, commands->postexitCommand());
}

void CustomCommandsPage::loadSettings()
{
    const auto settings = APPLICATION->settings();
    commands->initialize(false, true,
                         settings->get(u"PreLaunchCommand"_s).toString(),
                         settings->get(u"WrapperCommand"_s).toString(),
                         settings->get(u"PostExitCommand"_s).toString());
}

void CustomCommandsPage::retranslate()
{
    commands->retranslate();
}

#include "moc_CustomCommandsPage.cpp"
