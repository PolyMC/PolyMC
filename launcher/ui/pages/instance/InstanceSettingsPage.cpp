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

#include "InstanceSettingsPage.h"
#include "ui_InstanceSettingsPage.h"

#include <QFileDialog>
#include <QDialog>
#include <QStyle>
#include <QCommandLinkButton>
#include <QFileInfo>
#include <QPixmap>
#include <QSpinBox>

#include <algorithm>
#include <limits>

#include "ui/dialogs/VersionSelectDialog.h"
#include "ui/widgets/CustomCommands.h"

#include "java/JavaInstall.h"
#include "java/JavaInstallList.h"
#include "java/JavaUtils.h"
#include "java/download/JavaRuntime.h"
#include "ui/dialogs/JavaInstallDialog.h"
#include "FileSystem.h"

#include "minecraft/auth/AccountList.h"
#include "minecraft/auth/MinecraftAccount.h"

#include "Application.h"
#include "BuildConfig.h"
#include "SystemInformation.h"

using namespace Qt::StringLiterals;

QIcon InstanceSettingsPage::icon() const
{
    return APPLICATION->getThemedIcon(u"instance-settings"_s);
}

InstanceSettingsPage::InstanceSettingsPage(MinecraftInstance* instance,
                                           QWidget* parent)
    : QWidget(parent), ui(new Ui::InstanceSettingsPage), m_instance(instance)
{
    m_settings = instance->settings();
    m_accounts = APPLICATION->accounts();
    ui->setupUi(this);
    ui->accountComboBox->setPlaceholderText(tr("No account selected"));

    if (const auto system_memory = SystemInformation::getSystemMemoryInMiB();
        system_memory > 0)
    {
        const int max_memory = static_cast<int>(std::min<uint64_t>(
            system_memory,
            static_cast<uint64_t>(std::numeric_limits<int>::max())));
        ui->minMemSpinBox->setMaximum(max_memory);
        ui->maxMemSpinBox->setMaximum(max_memory);
    }
    connect(ui->openGlobalJavaSettingsButton, &QCommandLinkButton::clicked,
            this, &InstanceSettingsPage::globalSettingsButtonClicked);
    connect(APPLICATION, &Application::globalSettingsAboutToOpen, this,
            &InstanceSettingsPage::applySettings);
    connect(APPLICATION, &Application::globalSettingsClosed, this,
            &InstanceSettingsPage::loadSettings);

    // TODO(crueter): add warning theme icons.
    ui->lowMemWarnIcon->setPixmap(
        style()
            ->standardIcon(QStyle::SP_MessageBoxWarning, nullptr, this)
            .pixmap(24));

    connect(ui->minMemSpinBox, &QSpinBox::editingFinished, this,
            &InstanceSettingsPage::normalizeMemory);

    connect(ui->maxMemSpinBox, &QSpinBox::valueChanged, this,
            &InstanceSettingsPage::updateMemoryWarning);

    connect(ui->maxMemSpinBox, &QSpinBox::editingFinished, this,
            &InstanceSettingsPage::normalizeMemory);

    updateMemoryWarning();

    connect(ui->managedJavaComboBox, &QComboBox::activated, this,
            &InstanceSettingsPage::managedJavaSelected);
    connect(ui->javaPathTextBox, &QLineEdit::textChanged, this,
            &InstanceSettingsPage::syncManagedJavaSelection);

    connect(ui->maximizedCheckBox, &QAbstractButton::toggled,
            ui->windowWidthSpinBox, &QWidget::setDisabled);
    connect(ui->maximizedCheckBox, &QAbstractButton::toggled,
            ui->windowHeightSpinBox, &QWidget::setDisabled);
    connect(ui->useNativeGLFWCheck, &QAbstractButton::toggled,
            ui->lineEditGLFWPath, &QWidget::setEnabled);
    connect(ui->useNativeOpenALCheck, &QAbstractButton::toggled,
            ui->lineEditOpenALPath, &QWidget::setEnabled);
    connect(ui->useNativeSDLCheck, &QAbstractButton::toggled,
            ui->lineEditSDLPath, &QWidget::setEnabled);
    connect(m_instance, &MinecraftInstance::runningStatusChanged, this,
            &InstanceSettingsPage::runningStateChanged);

    loadSettings();
    runningStateChanged(m_instance->isRunning());
}

bool InstanceSettingsPage::shouldDisplay() const
{
    return true;
}

void InstanceSettingsPage::runningStateChanged(bool running)
{
    const bool editable = !running;
    ui->javaSettingsGroupBox->setEnabled(editable);
    ui->memoryGroupBox->setEnabled(editable);
    ui->javaArgumentsGroupBox->setEnabled(editable);
    ui->windowSizeGroupBox->setEnabled(editable);
    ui->consoleSettingsBox->setEnabled(editable);
    ui->miscellaneousSettingsBox->setEnabled(editable);
    ui->customCommands->setEnabled(editable);
    ui->nativeWorkaroundsGroupBox->setEnabled(editable);
    ui->perfomanceGroupBox->setEnabled(editable);
    ui->gameTimeGroupBox->setEnabled(editable);
    ui->serverJoinGroupBox->setEnabled(editable);
    ui->accountGroupBox->setEnabled(editable);
    ui->agentGroupBox->setEnabled(editable);
    if (editable)
    {
        loadSettings();
    }
}

InstanceSettingsPage::~InstanceSettingsPage()
{
    delete ui;
}

void InstanceSettingsPage::globalSettingsButtonClicked(bool)
{
    switch (ui->settingsTabs->currentIndex())
    {
        case 0:
            APPLICATION->ShowGlobalSettings(this, u"java-settings"_s);
            return;
        case 2:
            APPLICATION->ShowGlobalSettings(this, u"custom-commands"_s);
            return;
        case 1:
        case 3:
        case 4:
        case 5:
        default:
            APPLICATION->ShowGlobalSettings(this, u"minecraft-settings"_s);
            return;
    }
}

void InstanceSettingsPage::updateMemoryWarning()
{
    const int max_memory = ui->maxMemSpinBox->value();

    if (max_memory < 1024)
    {
        ui->lowMemWarnLabel->setText(
            tr("Allocating less than 1024 MiB may cause performance "
               "issues on newer versions! Use with caution."));
        ui->lowMemWarnWidget->show();
    }
    else
    {
        ui->lowMemWarnWidget->hide();
    }
}

void InstanceSettingsPage::normalizeMemory()
{
    const int min_memory = ui->minMemSpinBox->value();
    const int max_memory = ui->maxMemSpinBox->value();

    if (min_memory > max_memory)
    {
        ui->maxMemSpinBox->setValue(min_memory);
    }
}

bool InstanceSettingsPage::apply()
{
    applySettings();
    return true;
}

void InstanceSettingsPage::applySettings()
{
    if (m_instance->isRunning())
    {
        return;
    }

    SettingsObject::Lock lock(m_settings);

    // Miscellaneous
    const bool miscellaneous = ui->miscellaneousSettingsBox->isChecked();
    m_settings->set(u"OverrideMiscellaneous"_s, miscellaneous);
    if (miscellaneous)
    {
        m_settings->set(u"CloseAfterLaunch"_s,
                        ui->closeAfterLaunchCheck->isChecked());
        m_settings->set(u"QuitAfterGameStop"_s,
                        ui->quitAfterGameStopCheck->isChecked());
    }
    else
    {
        m_settings->reset(u"CloseAfterLaunch"_s);
        m_settings->reset(u"QuitAfterGameStop"_s);
    }

    // Console
    const bool console = ui->consoleSettingsBox->isChecked();
    m_settings->set(u"OverrideConsole"_s, console);
    if (console)
    {
        m_settings->set(u"ShowConsole"_s, ui->showConsoleCheck->isChecked());
        m_settings->set(u"AutoCloseConsole"_s,
                        ui->autoCloseConsoleCheck->isChecked());
        m_settings->set(u"ShowConsoleOnError"_s,
                        ui->showConsoleErrorCheck->isChecked());
    }
    else
    {
        m_settings->reset(u"ShowConsole"_s);
        m_settings->reset(u"AutoCloseConsole"_s);
        m_settings->reset(u"ShowConsoleOnError"_s);
    }

    // Window Size
    const bool window = ui->windowSizeGroupBox->isChecked();
    m_settings->set(u"OverrideWindow"_s, window);
    if (window)
    {
        m_settings->set(u"LaunchMaximized"_s, ui->maximizedCheckBox->isChecked());
        m_settings->set(u"MinecraftWinWidth"_s, ui->windowWidthSpinBox->value());
        m_settings->set(u"MinecraftWinHeight"_s, ui->windowHeightSpinBox->value());
    }
    else
    {
        m_settings->reset(u"LaunchMaximized"_s);
        m_settings->reset(u"MinecraftWinWidth"_s);
        m_settings->reset(u"MinecraftWinHeight"_s);
    }

    // Memory
    const bool memory = ui->memoryGroupBox->isChecked();
    m_settings->set(u"OverrideMemory"_s, memory);
    if (memory)
    {
        const int min = ui->minMemSpinBox->value();
        const int max = ui->maxMemSpinBox->value();
        if (min < max)
        {
            m_settings->set(u"MinMemAlloc"_s, min);
            m_settings->set(u"MaxMemAlloc"_s, max);
        }
        else
        {
            m_settings->set(u"MinMemAlloc"_s, max);
            m_settings->set(u"MaxMemAlloc"_s, min);
        }
        m_settings->set(u"PermGen"_s, ui->permGenSpinBox->value());
    }
    else
    {
        m_settings->reset(u"MinMemAlloc"_s);
        m_settings->reset(u"MaxMemAlloc"_s);
        m_settings->reset(u"PermGen"_s);
    }

    // Java Install Settings
    const bool java_install = ui->javaSettingsGroupBox->isChecked();
    m_settings->set(u"OverrideJavaLocation"_s, java_install);
    if (java_install)
    {
        m_settings->set(u"JavaPath"_s, ui->javaPathTextBox->text());
        m_settings->set(u"IgnoreJavaCompatibility"_s,
                        ui->skipCompatibilityCheckbox->isChecked());
        m_settings->set(u"IgnoreJavaSecWarn"_s, ui->secWarnCheckbox->isChecked());
    }
    else
    {
        m_settings->reset(u"JavaPath"_s);
        m_settings->reset(u"IgnoreJavaCompatibility"_s);
        m_settings->reset(u"IgnoreJavaSecWarn"_s);
    }

    // Java arguments
    const bool java_args = ui->javaArgumentsGroupBox->isChecked();
    m_settings->set(u"OverrideJavaArgs"_s, java_args);
    if (java_args)
    {
        m_settings->set(u"JvmArgs"_s,
                        ui->jvmArgsTextBox->toPlainText().replace(u"\n"_s, u" "_s));
    }
    else
    {
        m_settings->reset(u"JvmArgs"_s);
    }

    // old generic 'override both' is removed.
    m_settings->reset(u"OverrideJava"_s);

    // Custom Commands
    const bool custom_commands = ui->customCommands->checked();
    m_settings->set(u"OverrideCommands"_s, custom_commands);
    if (custom_commands)
    {
        m_settings->set(u"PreLaunchCommand"_s,
                        ui->customCommands->prelaunchCommand());
        m_settings->set(u"WrapperCommand"_s,
                        ui->customCommands->wrapperCommand());
        m_settings->set(u"PostExitCommand"_s,
                        ui->customCommands->postexitCommand());
    }

    // Workarounds
    const bool workarounds = ui->nativeWorkaroundsGroupBox->isChecked();
    m_settings->set(u"OverrideNativeWorkarounds"_s, workarounds);
    if (workarounds)
    {
        m_settings->set(u"UseNativeOpenAL"_s,
                        ui->useNativeOpenALCheck->isChecked());
        m_settings->set(u"CustomOpenALPath"_s,
                        ui->lineEditOpenALPath->text().trimmed());
        m_settings->set(u"UseNativeGLFW"_s, ui->useNativeGLFWCheck->isChecked());
        m_settings->set(u"CustomGLFWPath"_s,
                        ui->lineEditGLFWPath->text().trimmed());
        m_settings->set(u"UseNativeSDL"_s, ui->useNativeSDLCheck->isChecked());
        m_settings->set(u"CustomSDLPath"_s,
                        ui->lineEditSDLPath->text().trimmed());
    }
    else
    {
        m_settings->reset(u"UseNativeOpenAL"_s);
        m_settings->reset(u"CustomOpenALPath"_s);
        m_settings->reset(u"UseNativeGLFW"_s);
        m_settings->reset(u"CustomGLFWPath"_s);
        m_settings->reset(u"UseNativeSDL"_s);
        m_settings->reset(u"CustomSDLPath"_s);
    }

    // Performance
    const bool performance = ui->perfomanceGroupBox->isChecked();
    m_settings->set(u"OverridePerformance"_s, performance);
    if (performance)
    {
        m_settings->set(u"EnableFeralGamemode"_s,
                        ui->enableFeralGamemodeCheck->isChecked());
        m_settings->set(u"EnableMangoHud"_s, ui->enableMangoHud->isChecked());
        m_settings->set(u"UseDiscreteGpu"_s, ui->useDiscreteGpuCheck->isChecked());
        m_settings->set(u"UseZink"_s, ui->useZink->isChecked());
    }
    else
    {
        m_settings->reset(u"EnableFeralGamemode"_s);
        m_settings->reset(u"EnableMangoHud"_s);
        m_settings->reset(u"UseDiscreteGpu"_s);
        m_settings->reset(u"UseZink"_s);
    }

    // Game time
    const bool game_time = ui->gameTimeGroupBox->isChecked();
    m_settings->set(u"OverrideGameTime"_s, game_time);
    if (game_time)
    {
        m_settings->set(u"ShowGameTime"_s, ui->showGameTime->isChecked());
        m_settings->set(u"RecordGameTime"_s, ui->recordGameTime->isChecked());
    }
    else
    {
        m_settings->reset(u"ShowGameTime"_s);
        m_settings->reset(u"RecordGameTime"_s);
    }

    // Join server on launch
    const bool join_server_on_launch = ui->serverJoinGroupBox->isChecked();
    m_settings->set(u"JoinServerOnLaunch"_s, join_server_on_launch);
    if (join_server_on_launch)
    {
        m_settings->set(u"JoinServerOnLaunchAddress"_s,
                        ui->serverJoinAddress->text());
    }
    else
    {
        m_settings->reset(u"JoinServerOnLaunchAddress"_s);
    }

    // Account override settings
    const bool account_override = ui->accountGroupBox->isChecked();
    m_settings->set(u"OverrideAccount"_s, account_override);
    if (account_override && ui->accountComboBox->currentData().isValid())
    {
        m_settings->set(u"OverrideAccountProfileId"_s,
                        ui->accountComboBox->currentData().toString());
    }
    else
    {
        m_settings->reset(u"OverrideAccountProfileId"_s);
    }

    const bool agent_override = ui->agentGroupBox->isChecked();
    m_settings->set(u"OverrideAgent"_s, agent_override);
    if (agent_override)
    {
        m_settings->set(u"UseLoki"_s, ui->agentCheckbox->isChecked());
    }
    else
    {
        m_settings->reset(u"UseLoki"_s);
    }

    // FIXME: This should probably be called by a signal instead
    m_instance->updateRuntimeContext();
}

void InstanceSettingsPage::loadSettings()
{
    // Miscellaneous
    ui->miscellaneousSettingsBox->setChecked(
        m_settings->get(u"OverrideMiscellaneous"_s).toBool());
    ui->closeAfterLaunchCheck->setChecked(
        m_settings->get(u"CloseAfterLaunch"_s).toBool());
    ui->quitAfterGameStopCheck->setChecked(
        m_settings->get(u"QuitAfterGameStop"_s).toBool());

    // Console
    ui->consoleSettingsBox->setChecked(
        m_settings->get(u"OverrideConsole"_s).toBool());
    ui->showConsoleCheck->setChecked(m_settings->get(u"ShowConsole"_s).toBool());
    ui->autoCloseConsoleCheck->setChecked(
        m_settings->get(u"AutoCloseConsole"_s).toBool());
    ui->showConsoleErrorCheck->setChecked(
        m_settings->get(u"ShowConsoleOnError"_s).toBool());

    // Window Size
    ui->windowSizeGroupBox->setChecked(
        m_settings->get(u"OverrideWindow"_s).toBool());
    const bool maximized = m_settings->get(u"LaunchMaximized"_s).toBool();
    ui->maximizedCheckBox->setChecked(maximized);
    ui->windowWidthSpinBox->setDisabled(maximized);
    ui->windowHeightSpinBox->setDisabled(maximized);
    ui->windowWidthSpinBox->setValue(
        m_settings->get(u"MinecraftWinWidth"_s).toInt());
    ui->windowHeightSpinBox->setValue(
        m_settings->get(u"MinecraftWinHeight"_s).toInt());

    // Memory
    ui->memoryGroupBox->setChecked(m_settings->get(u"OverrideMemory"_s).toBool());
    const int min = m_settings->get(u"MinMemAlloc"_s).toInt();
    const int max = m_settings->get(u"MaxMemAlloc"_s).toInt();
    if (min < max)
    {
        ui->minMemSpinBox->setValue(min);
        ui->maxMemSpinBox->setValue(max);
    }
    else
    {
        ui->minMemSpinBox->setValue(max);
        ui->maxMemSpinBox->setValue(min);
    }

    ui->permGenSpinBox->setValue(m_settings->get(u"PermGen"_s).toInt());
    const bool perm_gen_visible = m_settings->get(u"PermGenVisible"_s).toBool();
    ui->permGenSpinBox->setVisible(perm_gen_visible);
    ui->labelPermGen->setVisible(perm_gen_visible);
    ui->labelPermgenNote->setVisible(perm_gen_visible);

    // Java Settings
    const bool override_java = m_settings->get(u"OverrideJava"_s).toBool();
    const bool override_location =
        m_settings->get(u"OverrideJavaLocation"_s).toBool() || override_java;
    const bool override_args =
        m_settings->get(u"OverrideJavaArgs"_s).toBool() || override_java;
    const bool ignore_security_warning =
        m_settings->get(u"IgnoreJavaSecWarn"_s).toBool();

    ui->javaSettingsGroupBox->setChecked(override_location);
    refreshManagedJava();
    ui->javaPathTextBox->setText(m_settings->get(u"JavaPath"_s).toString());
    ui->skipCompatibilityCheckbox->setChecked(
        m_settings->get(u"IgnoreJavaCompatibility"_s).toBool());

    ui->javaArgumentsGroupBox->setChecked(override_args);
    ui->jvmArgsTextBox->setPlainText(m_settings->get(u"JvmArgs"_s).toString());

    ui->secWarnCheckbox->setChecked(ignore_security_warning);
    updateSecWarnVisibility(
        FS::resolveExecutable(m_settings->get(u"JavaPath"_s).toString()));

    // Custom commands
    ui->customCommands->initialize(
        true, m_settings->get(u"OverrideCommands"_s).toBool(),
        m_settings->getStored(u"PreLaunchCommand"_s).toString(),
        m_settings->getStored(u"WrapperCommand"_s).toString(),
        m_settings->getStored(u"PostExitCommand"_s).toString());

    // Workarounds
    ui->nativeWorkaroundsGroupBox->setChecked(
        m_settings->get(u"OverrideNativeWorkarounds"_s).toBool());

    const bool native_glfw = m_settings->get(u"UseNativeGLFW"_s).toBool();
    ui->useNativeGLFWCheck->setChecked(native_glfw);
    ui->lineEditGLFWPath->setEnabled(native_glfw);
    ui->lineEditGLFWPath->setText(
        m_settings->get(u"CustomGLFWPath"_s).toString().trimmed());
    const QString detected_glfw = APPLICATION->detectedGLFWPath();
    ui->lineEditGLFWPath->setPlaceholderText(
        detected_glfw.isEmpty()
            ? tr("Path to %1 library file").arg(BuildConfig.GLFW_LIBRARY_NAME)
            : detected_glfw);

    const bool native_openal = m_settings->get(u"UseNativeOpenAL"_s).toBool();
    ui->useNativeOpenALCheck->setChecked(native_openal);
    ui->lineEditOpenALPath->setEnabled(native_openal);
    ui->lineEditOpenALPath->setText(
        m_settings->get(u"CustomOpenALPath"_s).toString().trimmed());
    const QString detected_openal = APPLICATION->detectedOpenALPath();
    ui->lineEditOpenALPath->setPlaceholderText(
        detected_openal.isEmpty()
            ? tr("Path to %1 library file").arg(BuildConfig.OPENAL_LIBRARY_NAME)
            : detected_openal);

    const bool native_sdl = m_settings->get(u"UseNativeSDL"_s).toBool();
    ui->useNativeSDLCheck->setChecked(native_sdl);
    ui->lineEditSDLPath->setEnabled(native_sdl);
    ui->lineEditSDLPath->setText(
        m_settings->get(u"CustomSDLPath"_s).toString().trimmed());
    const QString detected_sdl = APPLICATION->detectedSDLPath();
    ui->lineEditSDLPath->setPlaceholderText(
        detected_sdl.isEmpty()
            ? tr("Path to %1 library file").arg(BuildConfig.SDL_LIBRARY_NAME)
            : detected_sdl);

    // Performance
    ui->perfomanceGroupBox->setChecked(
        m_settings->get(u"OverridePerformance"_s).toBool());
    ui->enableFeralGamemodeCheck->setChecked(
        m_settings->get(u"EnableFeralGamemode"_s).toBool());
    ui->enableMangoHud->setChecked(m_settings->get(u"EnableMangoHud"_s).toBool());
    ui->useDiscreteGpuCheck->setChecked(
        m_settings->get(u"UseDiscreteGpu"_s).toBool());
    ui->useZink->setChecked(m_settings->get(u"UseZink"_s).toBool());

#if !defined(Q_OS_LINUX)
    ui->settingsTabs->setTabVisible(
        ui->settingsTabs->indexOf(ui->performancePage), false);
#endif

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

    // Miscellanous
    ui->gameTimeGroupBox->setChecked(
        m_settings->get(u"OverrideGameTime"_s).toBool());
    ui->showGameTime->setChecked(m_settings->get(u"ShowGameTime"_s).toBool());
    ui->recordGameTime->setChecked(m_settings->get(u"RecordGameTime"_s).toBool());

    ui->serverJoinGroupBox->setChecked(
        m_settings->get(u"JoinServerOnLaunch"_s).toBool());
    ui->serverJoinAddress->setText(
        m_settings->get(u"JoinServerOnLaunchAddress"_s).toString());

    ui->accountGroupBox->setChecked(
        m_settings->get(u"OverrideAccount"_s).toBool());
    ui->accountComboBox->clear();
    if (m_accounts->count() > 0)
    {
        ui->accountComboBox->setEnabled(true);
        ui->accountComboBox->setPlaceholderText(tr("No account selected"));
        for (int i = 0; i < m_accounts->count(); i++)
        {
            const MinecraftAccountPtr account = m_accounts->at(i);

            const QString profile_label = account->profileName();
            const QString profile_id = account->profileId();
            QString profile_type = account->typeString();
            profile_type[0] = profile_type[0].toUpper();
            const QPixmap profile_face = account->getFace();
            const QIcon profile_icon =
                !profile_face.isNull()
                    ? QIcon(profile_face)
                    : APPLICATION->getThemedIcon(u"noaccount"_s);

            ui->accountComboBox->addItem(
                profile_icon, u"%1 (%2)"_s.arg(profile_label, profile_type),
                profile_id);
        }

        int index = -1;
        if (ui->accountGroupBox->isChecked())
        {
            // Try find the account by the override profile id setting
            // It'll be -1 if the account doesn't exist, which will just
            // Set the combobox to the "no option selected" state
            const QString account_profile_id =
                m_settings->get(u"OverrideAccountProfileId"_s).toString();
            index = ui->accountComboBox->findData(account_profile_id);
        }
        ui->accountComboBox->setCurrentIndex(index);
    }
    else
    {
        ui->accountComboBox->setPlaceholderText(tr("No accounts available"));
        ui->accountComboBox->setCurrentIndex(-1);
        ui->accountComboBox->setDisabled(true);
    }

    // If there isn't a currently selected account, the override should show as
    // disabled
    if (ui->accountComboBox->currentIndex() == -1)
    {
        ui->accountGroupBox->setChecked(false);
    }

    ui->agentGroupBox->setChecked(m_settings->get(u"OverrideAgent"_s).toBool());
    ui->agentCheckbox->setChecked(m_settings->get(u"UseLoki"_s).toBool());
}

void InstanceSettingsPage::on_javaDetectBtn_clicked()
{
    if (JavaUtils::getJavaCheckPath().isEmpty())
    {
        JavaCommon::javaCheckNotFound(this);
        return;
    }

    VersionSelectDialog version_dialog(APPLICATION->javalist(),
                                       tr("Select a Java version"), this, true);
    version_dialog.setResizeOn(2);
    version_dialog.exec();

    if (version_dialog.result() == QDialog::Accepted &&
        version_dialog.selectedVersion())
    {
        const JavaInstallPtr java = std::dynamic_pointer_cast<JavaInstall>(
            version_dialog.selectedVersion());
        ui->javaPathTextBox->setText(java->path);

        const bool visible = java->id.requiresPermGen() &&
                             m_settings->get(u"OverrideMemory"_s).toBool();
        ui->permGenSpinBox->setVisible(visible);
        ui->labelPermGen->setVisible(visible);
        ui->labelPermgenNote->setVisible(visible);
        m_settings->set(u"PermGenVisible"_s, visible);

        m_secWarnJavaPath = FS::resolveExecutable(java->path);
        m_secWarnJavaVersion = java->id;
        m_secWarnJavaChecked = true;
        ui->secWarnCheckbox->setVisible(
            m_secWarnJavaVersion.requiresSecBypass());
    }
}

void InstanceSettingsPage::on_javaBrowseBtn_clicked()
{
    const QString raw_path =
        QFileDialog::getOpenFileName(this, tr("Find Java executable"));

    // do not allow current dir - it's dirty. Do not allow dirs that don't exist
    if (raw_path.isEmpty())
    {
        return;
    }
    const QString cooked_path = FS::normalizePath(raw_path);

    const QFileInfo java_info(cooked_path);
    if (!java_info.exists() || !java_info.isExecutable())
    {
        return;
    }
    ui->javaPathTextBox->setText(cooked_path);

    // custom Java could be anything... enable perm gen option
    ui->permGenSpinBox->setVisible(true);
    ui->labelPermGen->setVisible(true);
    ui->labelPermgenNote->setVisible(true);

    m_settings->set(u"PermGenVisible"_s, true);

    updateSecWarnVisibility(FS::resolveExecutable(cooked_path));
}

void InstanceSettingsPage::on_javaTestBtn_clicked()
{
    if (checker)
    {
        return;
    }
    checker.reset(new JavaCommon::TestCheck(
        this, ui->javaPathTextBox->text(),
        ui->jvmArgsTextBox->toPlainText().replace(u"\n"_s, u" "_s),
        ui->minMemSpinBox->value(), ui->maxMemSpinBox->value(),
        ui->permGenSpinBox->value()));
    connect(checker.get(), &JavaCommon::TestCheck::finished, this,
            &InstanceSettingsPage::checkerFinished);
    checker->run();
}

void InstanceSettingsPage::refreshManagedJava()
{
    ui->managedJavaComboBox->clear();
    ui->managedJavaComboBox->addItem(tr("Custom path"));
    const auto runtimes = JavaRuntime::installedRuntimes();
    for (const auto& runtime : runtimes)
    {
        ui->managedJavaComboBox->addItem(
            tr("%1 - Java %2").arg(runtime.displayName()).arg(runtime.major),
            runtime.javaPath);
    }
    syncManagedJavaSelection();
}

void InstanceSettingsPage::syncManagedJavaSelection()
{
    // index 0 ("Custom path") has no data, so a path that is not a managed
    // runtime lands there
    const int index =
        ui->managedJavaComboBox->findData(ui->javaPathTextBox->text());
    ui->managedJavaComboBox->setCurrentIndex(index > 0 ? index : 0);
}

void InstanceSettingsPage::managedJavaSelected(int index)
{
    const auto path = ui->managedJavaComboBox->itemData(index).toString();
    if (path.isEmpty())
    {
        return;
    }
    ui->javaPathTextBox->setText(path);
    updateSecWarnVisibility(FS::resolveExecutable(path));
}

void InstanceSettingsPage::on_installJavaBtn_clicked()
{
    const auto runtime = JavaInstallDialog::pickAndInstall(this);
    refreshManagedJava();
    if (!runtime)
    {
        return;
    }
    ui->javaPathTextBox->setText(runtime->javaPath);
    updateSecWarnVisibility(FS::resolveExecutable(runtime->javaPath));
}

void InstanceSettingsPage::checkerFinished()
{
    checker.reset();
}

// only show the security errors checkbox if java <= 8
void InstanceSettingsPage::updateSecWarnVisibility(const QString& path)
{
    if (path.isEmpty() || JavaUtils::getJavaCheckPath().isEmpty())
    {
        m_secWarnJavaPath.clear();
        m_secWarnJavaChecked = false;
        m_secWarnJavaVersion = JavaVersion();
        ui->secWarnCheckbox->setVisible(false);
        return;
    }

    if (path == m_secWarnJavaPath)
    {
        ui->secWarnCheckbox->setVisible(
            m_secWarnJavaChecked && m_secWarnJavaVersion.requiresSecBypass());
        return;
    }

    m_secWarnJavaPath = path;
    m_secWarnJavaChecked = false;
    m_secWarnJavaVersion = JavaVersion();
    ui->secWarnCheckbox->setVisible(false);

    if (!m_secWarnChecker)
    {
        m_secWarnChecker.reset(new JavaChecker());
        connect(m_secWarnChecker.get(), &JavaChecker::checkFinished, this,
                &InstanceSettingsPage::secWarnCheckFinished);
        m_secWarnChecker->m_path = path;
        m_secWarnChecker->performCheck();
    }
}

void InstanceSettingsPage::secWarnCheckFinished(const JavaCheckResult& result)
{
    m_secWarnChecker.reset();

    if (m_secWarnJavaChecked)
    {
        return;
    }

    if (result.path != m_secWarnJavaPath)
    {
        const auto wanted_path = m_secWarnJavaPath;
        m_secWarnJavaPath.clear();
        updateSecWarnVisibility(wanted_path);
        return;
    }

    if (result.validity == JavaCheckResult::Validity::Valid)
    {
        m_secWarnJavaVersion = result.javaVersion;
        m_secWarnJavaChecked = true;
    }

    ui->secWarnCheckbox->setVisible(m_secWarnJavaChecked &&
                                    m_secWarnJavaVersion.requiresSecBypass());
}

void InstanceSettingsPage::retranslate()
{
    ui->retranslateUi(this);
    ui->customCommands
        ->retranslate();  // TODO: why is this seperate from the others?
}

#include "moc_InstanceSettingsPage.cpp"
