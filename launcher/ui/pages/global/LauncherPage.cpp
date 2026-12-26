// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
 *  Copyright (c) 2022 dada513 <dada513@protonmail.com>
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

#include "LauncherPage.h"
#include "ui_LauncherPage.h"

#include <QFileDialog>
#include <QMessageBox>
#include <QDir>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QMenuBar>
#include <QComboBox>
#include <QFontComboBox>
#include <QFont>
#include <QSpinBox>
#include <QList>
#include <QIcon>

#include <algorithm>

#include "updater/ExternalUpdater.h"

#include <FileSystem.h>
#include "Application.h"
#include "MessageLevel.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "settings/SettingsObject.h"
#include "ui/themes/ITheme.h"

using namespace Qt::StringLiterals;

// FIXME: possibly move elsewhere
enum InstSortMode
{
    // Sort alphabetically by name.
    Sort_Name,
    // Sort by which instance was launched most recently.
    Sort_LastLaunch
};

LauncherPage::LauncherPage(QWidget* parent)
    : QWidget(parent), ui(new Ui::LauncherPage)
{
    ui->setupUi(this);
    auto origForeground =
        ui->fontPreview->palette().color(ui->fontPreview->foregroundRole());
    auto origBackground =
        ui->fontPreview->palette().color(ui->fontPreview->backgroundRole());
    m_colors.reset(new LogColorCache(origForeground, origBackground));

    ui->sortingModeGroup->setId(ui->sortByNameBtn, Sort_Name);
    ui->sortingModeGroup->setId(ui->sortLastLaunchedBtn, Sort_LastLaunch);

    defaultFormat = ui->fontPreview->currentCharFormat();

    loadSettings();

    if (!APPLICATION->updater())
    {
        ui->updateSettingsBox->setHidden(true);
    }
    connect(ui->fontSizeBox, &QSpinBox::valueChanged, this,
            &LauncherPage::refreshFontPreview);
    connect(ui->consoleFont, &QFontComboBox::currentFontChanged, this,
            &LauncherPage::refreshFontPreview);
}

LauncherPage::~LauncherPage()
{
    delete ui;
}

bool LauncherPage::apply()
{
    applySettings();
    return true;
}

void LauncherPage::on_instDirBrowseBtn_clicked()
{
    QString raw_dir = QFileDialog::getExistingDirectory(
        this, tr("Instance Folder"), ui->instDirTextBox->text());

    do
    {
        // do not allow current dir - it's dirty. Do not allow dirs that don't
        // exist
        if (raw_dir.isEmpty() || !QDir(raw_dir).exists())
        {
            break;
        }
        QString cooked_dir = FS::normalizePath(raw_dir);
        if (FS::checkProblemticPathJava(QDir(cooked_dir)))
        {
            QMessageBox warning(this);
            warning.setText(
                tr("You're trying to specify an instance folder which\'s path "
                   "contains at least one \'!\'. "
                   "Java is known to cause problems if that is the case, your "
                   "instances (probably) won't start!"));
            warning.setInformativeText(
                tr("Do you really want to use this path? "
                   "Selecting \"No\" will close this and not alter your "
                   "instance path."));
            warning.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
            int result = warning.exec();
            if (result != QMessageBox::Yes)
            {
                break;
            }
        }
        else if (APPLICATION->isFlatpak() && raw_dir.startsWith(u"/run/user"_s))
        {
            QMessageBox warning(this);
            warning.setText(tr(
                "You're trying to specify an instance folder "
                "which was granted temporaily via Flatpak.\n"
                "This is known to cause problems. "
                "After a restart the launcher might break, "
                "because it will no longer have access to that directory.\n\n"
                "Granting PolyMC access to it via Flatseal is recommended."));
            warning.setInformativeText(tr("Do you want to proceed anyway?"));
            warning.setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
            int result = warning.exec();
            if (result != QMessageBox::Ok)
            {
                break;
            }
        }
        ui->instDirTextBox->setText(cooked_dir);
    } while (0);
}

void LauncherPage::on_iconsDirBrowseBtn_clicked()
{
    QString raw_dir = QFileDialog::getExistingDirectory(
        this, tr("Icons Folder"), ui->iconsDirTextBox->text());

    // do not allow current dir - it's dirty. Do not allow dirs that don't exist
    if (!raw_dir.isEmpty() && QDir(raw_dir).exists())
    {
        QString cooked_dir = FS::normalizePath(raw_dir);
        ui->iconsDirTextBox->setText(cooked_dir);
    }
}
void LauncherPage::on_modsDirBrowseBtn_clicked()
{
    QString raw_dir = QFileDialog::getExistingDirectory(
        this, tr("Mods Folder"), ui->modsDirTextBox->text());

    // do not allow current dir - it's dirty. Do not allow dirs that don't exist
    if (!raw_dir.isEmpty() && QDir(raw_dir).exists())
    {
        QString cooked_dir = FS::normalizePath(raw_dir);
        ui->modsDirTextBox->setText(cooked_dir);
    }
}

void LauncherPage::on_metadataDisableBtn_clicked()
{
    ui->metadataWarningLabel->setHidden(!ui->metadataDisableBtn->isChecked());
}

void LauncherPage::applySettings()
{
    auto s = APPLICATION->settings();

    // Updates
    if (auto* updater = APPLICATION->updater())
    {
        updater->setAutomaticallyChecksForUpdates(
            ui->autoUpdateCheckBox->isChecked());
    }

    auto original = s->get(u"IconTheme"_s).toString();
    // FIXME: make generic
    switch (ui->themeComboBox->currentIndex())
    {
        case 0:
            s->set(u"IconTheme"_s, u"pe_colored"_s);
            break;
        case 1:
            s->set(u"IconTheme"_s, u"pe_light"_s);
            break;
        case 2:
            s->set(u"IconTheme"_s, u"pe_dark"_s);
            break;
        case 3:
            s->set(u"IconTheme"_s, u"pe_blue"_s);
            break;
        case 4:
            s->set(u"IconTheme"_s, u"OSX"_s);
            break;
        case 5:
            s->set(u"IconTheme"_s, u"iOS"_s);
            break;
        case 6:
            s->set(u"IconTheme"_s, u"flat"_s);
            break;
        case 7:
            s->set(u"IconTheme"_s, u"multimc"_s);
            break;
        case 8:
            s->set(u"IconTheme"_s, u"custom"_s);
            break;
    }

    if (s->get(u"CatStyle"_s) != ui->themeComboBoxCat->currentText())
    {
        s->set(u"CatStyle"_s, ui->themeComboBoxCat->currentText());
    }

    if (s->get(u"CatPosition"_s) != ui->themeComboBoxCatPosition->currentData())
    {
        s->set(u"CatPosition"_s, ui->themeComboBoxCatPosition->currentData());
    }

    s->set(u"ShowCatButton"_s, ui->showCatButtonCheckBox->isChecked());

    if (original != s->get(u"IconTheme"_s))
    {
        APPLICATION->setIconTheme(s->get(u"IconTheme"_s).toString());
    }

    auto originalAppTheme = s->get(u"ApplicationTheme"_s).toString();
    auto newAppTheme = ui->themeComboBoxColors->currentData().toString();
    if (originalAppTheme != newAppTheme)
    {
        s->set(u"ApplicationTheme"_s, newAppTheme);
        APPLICATION->setApplicationTheme(newAppTheme, false);
    }

    s->set(u"MenuBarInsteadOfToolBar"_s, ui->preferMenuBarCheckBox->isChecked());

    // Console settings
    s->set(u"ShowConsole"_s, ui->showConsoleCheck->isChecked());
    s->set(u"AutoCloseConsole"_s, ui->autoCloseConsoleCheck->isChecked());
    s->set(u"ShowConsoleOnError"_s, ui->showConsoleErrorCheck->isChecked());
    QString consoleFontFamily = ui->consoleFont->currentFont().family();
    s->set(u"ConsoleFont"_s, consoleFontFamily);
    s->set(u"ConsoleFontSize"_s, ui->fontSizeBox->value());
    s->set(u"ConsoleMaxLines"_s, ui->lineLimitSpinBox->value());
    s->set(u"ConsoleOverflowStop"_s,
           ui->checkStopLogging->checkState() != Qt::Unchecked);

    // Folders
    // TODO: Offer to move instances to new instance folder.
    s->set(u"InstanceDir"_s, ui->instDirTextBox->text());
    s->set(u"CentralModsDir"_s, ui->modsDirTextBox->text());
    s->set(u"IconsDir"_s, ui->iconsDirTextBox->text());

    auto sortMode = (InstSortMode)ui->sortingModeGroup->checkedId();
    switch (sortMode)
    {
        case Sort_LastLaunch:
            s->set(u"InstSortMode"_s, u"LastLaunch"_s);
            break;
        case Sort_Name:
        default:
            s->set(u"InstSortMode"_s, u"Name"_s);
            break;
    }

    // Mods
    s->set(u"ModMetadataDisabled"_s, ui->metadataDisableBtn->isChecked());
    // The ID of the page the mod download dialog opens on
    s->set(u"DefaultModPlatform"_s, ui->modPlatform->currentData().toString());
    s->set(u"IgnoreNonModrinthDownloadsWarning"_s,
           !ui->warnNonModrinthDownloadsBtn->isChecked());
}
void LauncherPage::loadSettings()
{
    auto s = APPLICATION->settings();
    // Updates
    if (auto* updater = APPLICATION->updater())
    {
        ui->autoUpdateCheckBox->setChecked(
            updater->getAutomaticallyChecksForUpdates());
    }

    // FIXME: make generic
    auto theme = s->get(u"IconTheme"_s).toString();
    if (theme == "pe_colored"_L1)
    {
        ui->themeComboBox->setCurrentIndex(0);
    }
    else if (theme == "pe_light"_L1)
    {
        ui->themeComboBox->setCurrentIndex(1);
    }
    else if (theme == "pe_dark"_L1)
    {
        ui->themeComboBox->setCurrentIndex(2);
    }
    else if (theme == "pe_blue"_L1)
    {
        ui->themeComboBox->setCurrentIndex(3);
    }
    else if (theme == "OSX"_L1)
    {
        ui->themeComboBox->setCurrentIndex(4);
    }
    else if (theme == "iOS"_L1)
    {
        ui->themeComboBox->setCurrentIndex(5);
    }
    else if (theme == "flat"_L1)
    {
        ui->themeComboBox->setCurrentIndex(6);
    }
    else if (theme == "multimc"_L1)
    {
        ui->themeComboBox->setCurrentIndex(7);
    }
    else if (theme == "custom"_L1)
    {
        ui->themeComboBox->setCurrentIndex(8);
    }

    {
        auto currentTheme = s->get(u"ApplicationTheme"_s).toString();
        auto themes = APPLICATION->getValidApplicationThemes();
        int idx = 0;
        for (auto& appTheme : themes)
        {
            ui->themeComboBoxColors->addItem(appTheme->name(), appTheme->id());
            if (currentTheme == appTheme->id())
            {
                ui->themeComboBoxColors->setCurrentIndex(idx);
            }
            idx++;
        }

        // TODO: Don't make it hardcoded via strings
        auto currentCatStyle = s->get(u"CatStyle"_s).toString();
        ui->themeComboBoxCat->addItem(u"BackgroundCat"_s);
        ui->themeComboBoxCat->addItem(u"Jinx"_s);
        ui->themeComboBoxCat->addItem(u"Floppa"_s);
        ui->themeComboBoxCat->addItem(u"Manul"_s);

        if (currentCatStyle == "Manul"_L1)
        {
            ui->themeComboBoxCat->setCurrentIndex(3);
        }
        else if (currentCatStyle == "Floppa"_L1)
        {
            ui->themeComboBoxCat->setCurrentIndex(2);
        }
        else if (currentCatStyle == "Jinx"_L1)
        {
            ui->themeComboBoxCat->setCurrentIndex(1);
        }
        else
        {
            ui->themeComboBoxCat->setCurrentIndex(0);
        }

        auto currentCatPosition = s->get(u"CatPosition"_s).toString();
        ui->themeComboBoxCatPosition->addItem(tr("Top Left"), u"top left"_s);
        ui->themeComboBoxCatPosition->addItem(tr("Top Right"), u"top right"_s);
        ui->themeComboBoxCatPosition->addItem(tr("Bottom Left"), u"bottom left"_s);
        ui->themeComboBoxCatPosition->addItem(tr("Bottom Right"),
                                              u"bottom right"_s);
        if (currentCatPosition == "top left"_L1)
        {
            ui->themeComboBoxCatPosition->setCurrentIndex(0);
        }
        else if (currentCatPosition == "bottom left"_L1)
        {
            ui->themeComboBoxCatPosition->setCurrentIndex(2);
        }
        else if (currentCatPosition == "bottom right"_L1)
        {
            ui->themeComboBoxCatPosition->setCurrentIndex(3);
        }
        else
        {
            ui->themeComboBoxCatPosition->setCurrentIndex(1);
        }

        ui->showCatButtonCheckBox->setChecked(s->get(u"ShowCatButton"_s).toBool());
    }

    // Toolbar/menu bar settings (not applicable if native menu bar is present)
    const bool nativeMenuBar = QMenuBar().isNativeMenuBar();
    ui->toolsBox->setEnabled(!nativeMenuBar);
#ifdef Q_OS_MACOS
    ui->toolsBox->setVisible(!nativeMenuBar);
#endif
    ui->preferMenuBarCheckBox->setChecked(
        s->get(u"MenuBarInsteadOfToolBar"_s).toBool());

    // Console settings
    ui->showConsoleCheck->setChecked(s->get(u"ShowConsole"_s).toBool());
    ui->autoCloseConsoleCheck->setChecked(s->get(u"AutoCloseConsole"_s).toBool());
    ui->showConsoleErrorCheck->setChecked(
        s->get(u"ShowConsoleOnError"_s).toBool());
    QString fontFamily = APPLICATION->settings()->get(u"ConsoleFont"_s).toString();
    QFont consoleFont(fontFamily);
    ui->consoleFont->setCurrentFont(consoleFont);

    bool conversionOk = true;
    int fontSize =
        APPLICATION->settings()->get(u"ConsoleFontSize"_s).toInt(&conversionOk);
    if (!conversionOk)
    {
        fontSize = 11;
    }
    ui->fontSizeBox->setValue(fontSize);
    refreshFontPreview();
    ui->lineLimitSpinBox->setValue(s->get(u"ConsoleMaxLines"_s).toInt());
    ui->checkStopLogging->setChecked(s->get(u"ConsoleOverflowStop"_s).toBool());

    // Folders
    ui->instDirTextBox->setText(s->get(u"InstanceDir"_s).toString());
    ui->modsDirTextBox->setText(s->get(u"CentralModsDir"_s).toString());
    ui->iconsDirTextBox->setText(s->get(u"IconsDir"_s).toString());

    QString sortMode = s->get(u"InstSortMode"_s).toString();

    if (sortMode == "LastLaunch"_L1)
    {
        ui->sortLastLaunchedBtn->setChecked(true);
    }
    else
    {
        ui->sortByNameBtn->setChecked(true);
    }

    // Mods
    ui->metadataDisableBtn->setChecked(s->get(u"ModMetadataDisabled"_s).toBool());
    ui->metadataWarningLabel->setHidden(!ui->metadataDisableBtn->isChecked());
    ui->modPlatform->clear();
    ui->modPlatform->addItem(APPLICATION->getThemedIcon(u"modrinth"_s), u"Modrinth"_s,
                             u"modrinth"_s);
    ui->modPlatform->addItem(APPLICATION->getThemedIcon(u"flame"_s), u"CurseForge"_s,
                             u"curseforge"_s);
    for (const auto& source : Modrinth::customSources())
    {
        ui->modPlatform->addItem(Modrinth::sourceIcon(source),
                                 source.displayName(), source.key());
    }
    // Older versions saved the display name, which matches the IDs once
    // lowercased
    auto platform_index = ui->modPlatform->findData(
        s->get(u"DefaultModPlatform"_s).toString().toLower());
    ui->modPlatform->setCurrentIndex(std::max(platform_index, 0));
    ui->warnNonModrinthDownloadsBtn->setChecked(
        !s->get(u"IgnoreNonModrinthDownloadsWarning"_s).toBool());
}

void LauncherPage::refreshFontPreview()
{
    int fontSize = ui->fontSizeBox->value();
    QString fontFamily = ui->consoleFont->currentFont().family();
    ui->fontPreview->clear();
    defaultFormat.setFont(QFont(fontFamily, fontSize));
    {
        QTextCharFormat format(defaultFormat);
        format.setForeground(m_colors->getFront(MessageLevel::Error));
        // append a paragraph/line
        auto workCursor = ui->fontPreview->textCursor();
        workCursor.movePosition(QTextCursor::End);
        workCursor.insertText(tr("[Something/ERROR] A spooky error!"), format);
        workCursor.insertBlock();
    }
    {
        QTextCharFormat format(defaultFormat);
        format.setForeground(m_colors->getFront(MessageLevel::Message));
        // append a paragraph/line
        auto workCursor = ui->fontPreview->textCursor();
        workCursor.movePosition(QTextCursor::End);
        workCursor.insertText(tr("[Test/INFO] A harmless message..."), format);
        workCursor.insertBlock();
    }
    {
        QTextCharFormat format(defaultFormat);
        format.setForeground(m_colors->getFront(MessageLevel::Warning));
        // append a paragraph/line
        auto workCursor = ui->fontPreview->textCursor();
        workCursor.movePosition(QTextCursor::End);
        workCursor.insertText(tr("[Something/WARN] A not so spooky warning."),
                              format);
        workCursor.insertBlock();
    }
}

void LauncherPage::retranslate()
{
    ui->retranslateUi(this);
}

#include "moc_LauncherPage.cpp"
