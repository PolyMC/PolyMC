// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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

#include "MinecraftPage.h"
#include "ui_MinecraftPage.h"

#include "settings/SettingsObject.h"
#include "Application.h"

using namespace Qt::StringLiterals;

MinecraftPage::MinecraftPage(QWidget* parent)
    : QWidget(parent), ui(new Ui::MinecraftPage)
{
    ui->setupUi(this);
    loadSettings();
    updateCheckboxStuff();
}

MinecraftPage::~MinecraftPage()
{
    delete ui;
}

QIcon MinecraftPage::icon() const
{
    return APPLICATION->getThemedIcon(u"minecraft"_s);
}

bool MinecraftPage::apply()
{
    applySettings();
    return true;
}

void MinecraftPage::updateCheckboxStuff()
{
    ui->windowWidthSpinBox->setEnabled(!ui->maximizedCheckBox->isChecked());
    ui->windowHeightSpinBox->setEnabled(!ui->maximizedCheckBox->isChecked());
}

void MinecraftPage::on_maximizedCheckBox_clicked(bool /*checked*/)
{
    updateCheckboxStuff();
}

void MinecraftPage::applySettings()
{
    auto s = APPLICATION->settings();

    // Window Size
    s->set(u"LaunchMaximized"_s, ui->maximizedCheckBox->isChecked());
    s->set(u"MinecraftWinWidth"_s, ui->windowWidthSpinBox->value());
    s->set(u"MinecraftWinHeight"_s, ui->windowHeightSpinBox->value());

    // Native library workarounds
    s->set(u"UseNativeOpenAL"_s, ui->useNativeOpenALCheck->isChecked());
    s->set(u"UseNativeGLFW"_s, ui->useNativeGLFWCheck->isChecked());

    // Peformance related options
    s->set(u"EnableFeralGamemode"_s, ui->enableFeralGamemodeCheck->isChecked());
    s->set(u"EnableMangoHud"_s, ui->enableMangoHud->isChecked());
    s->set(u"UseDiscreteGpu"_s, ui->useDiscreteGpuCheck->isChecked());

    // Game time
    s->set(u"ShowGameTime"_s, ui->showGameTime->isChecked());
    s->set(u"ShowGlobalGameTime"_s, ui->showGlobalGameTime->isChecked());
    s->set(u"RecordGameTime"_s, ui->recordGameTime->isChecked());

    // Miscellaneous
    s->set(u"CloseAfterLaunch"_s, ui->closeAfterLaunchCheck->isChecked());
    s->set(u"QuitAfterGameStop"_s, ui->quitAfterGameStopCheck->isChecked());
    s->set(u"UseLoki"_s, ui->agentCheckbox->isChecked());
}

void MinecraftPage::loadSettings()
{
    auto s = APPLICATION->settings();

    // Window Size
    ui->maximizedCheckBox->setChecked(s->get(u"LaunchMaximized"_s).toBool());
    ui->windowWidthSpinBox->setValue(s->get(u"MinecraftWinWidth"_s).toInt());
    ui->windowHeightSpinBox->setValue(s->get(u"MinecraftWinHeight"_s).toInt());

    ui->useNativeOpenALCheck->setChecked(s->get(u"UseNativeOpenAL"_s).toBool());
    ui->useNativeGLFWCheck->setChecked(s->get(u"UseNativeGLFW"_s).toBool());

    ui->enableFeralGamemodeCheck->setChecked(
        s->get(u"EnableFeralGamemode"_s).toBool());
    ui->enableMangoHud->setChecked(s->get(u"EnableMangoHud"_s).toBool());
    ui->useDiscreteGpuCheck->setChecked(s->get(u"UseDiscreteGpu"_s).toBool());

    if (!(APPLICATION->capabilities() & Application::SupportsGameMode))
    {
        ui->enableFeralGamemodeCheck->setDisabled(true);
        ui->enableFeralGamemodeCheck->setToolTip(tr(
            "Feral Interactive's GameMode could not be found on your system."));
    }

    if (!(APPLICATION->capabilities() & Application::SupportsMangoHud))
    {
        ui->enableMangoHud->setDisabled(true);
        ui->enableMangoHud->setToolTip(
            tr("MangoHud could not be found on your system."));
    }

    ui->showGameTime->setChecked(s->get(u"ShowGameTime"_s).toBool());
    ui->showGlobalGameTime->setChecked(s->get(u"ShowGlobalGameTime"_s).toBool());
    ui->recordGameTime->setChecked(s->get(u"RecordGameTime"_s).toBool());

    ui->closeAfterLaunchCheck->setChecked(s->get(u"CloseAfterLaunch"_s).toBool());
    ui->quitAfterGameStopCheck->setChecked(
        s->get(u"QuitAfterGameStop"_s).toBool());
    ui->agentCheckbox->setChecked(s->get(u"UseLoki"_s).toBool());
}

void MinecraftPage::retranslate()
{
    ui->retranslateUi(this);
}

#include "moc_MinecraftPage.cpp"
