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

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFont>
#include <QFontComboBox>
#include <QIcon>
#include <QList>
#include <QMenuBar>
#include <QMessageBox>
#include <QSpinBox>
#include <QTextCharFormat>
#include <QTextCursor>
#include <array>

#include "updater/ExternalUpdater.h"

#include <FileSystem.h>
#include "Application.h"
#include "MessageLevel.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "ui/pages/modplatform/modrinth/ModrinthSourceIcons.h"
#include "settings/SettingsObject.h"
#include "ui/GuiUtil.h"
#include "ui/themes/Theme.h"
#include "ui/themes/ThemeUtils.h"

using namespace Qt::StringLiterals;

QIcon LauncherPage::icon() const
{
    return APPLICATION->getThemedIcon(u"launcher"_s);
}

namespace
{
enum class InstSortMode : int
{
    // Sort alphabetically by name.
    Name,
    // Sort by which instance was launched most recently.
    LastLaunch
};

constexpr std::array<QLatin1StringView, 10> k_icon_theme_ids = {
    "pe_colored"_L1, "pe_adaptive"_L1, "pe_light"_L1, "pe_dark"_L1,
    "pe_blue"_L1,    "OSX"_L1,         "iOS"_L1,      "flat"_L1,
    "multimc"_L1,    "custom"_L1,
};
}  // namespace

LauncherPage::LauncherPage(QWidget* parent)
    : QWidget(parent), ui(std::make_unique<Ui::LauncherPage>())
{
    ui->setupUi(this);
    connect(ui->instDirBrowseBtn, &QAbstractButton::clicked, this,
            &LauncherPage::onInstDirBrowseClicked);
    connect(ui->modsDirBrowseBtn, &QAbstractButton::clicked, this,
            &LauncherPage::onModsDirBrowseClicked);
    connect(ui->iconsDirBrowseBtn, &QAbstractButton::clicked, this,
            &LauncherPage::onIconsDirBrowseClicked);
    connect(ui->metadataDisableBtn, &QAbstractButton::clicked, this,
            &LauncherPage::onMetadataDisableClicked);
    for (size_t i = 0; i < k_icon_theme_ids.size(); ++i)
    {
        ui->themeComboBox->setItemData(static_cast<int>(i),
                                       QString(k_icon_theme_ids[i]));
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    ui->themeComboBox->addItem(tr("System"), u"system"_s);
#endif
    refreshFontColors();

    ui->sortingModeGroup->setId(ui->sortByNameBtn,
                                static_cast<int>(InstSortMode::Name));
    ui->sortingModeGroup->setId(ui->sortLastLaunchedBtn,
                                static_cast<int>(InstSortMode::LastLaunch));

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
    connect(ui->themeComboBox, &QComboBox::currentIndexChanged, this,
            &LauncherPage::onIconThemeChanged);
    connect(ui->themeComboBoxColors, &QComboBox::currentIndexChanged, this,
            &LauncherPage::onApplicationThemeChanged);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    connect(ui->useSystemAccentCheckBox, &QCheckBox::toggled, this,
            &LauncherPage::onUseSystemAccentToggled);
#else
    ui->useSystemAccentCheckBox->setVisible(false);
#endif
    connect(ui->dynamicAccentCheckBox, &QCheckBox::toggled, this,
            &LauncherPage::onDynamicAccentToggled);
    connect(ui->themeComboBoxCat, &QComboBox::currentIndexChanged, this,
            &LauncherPage::onCatSettingsChanged);
    connect(ui->themeComboBoxCatPosition, &QComboBox::currentIndexChanged, this,
            &LauncherPage::onCatSettingsChanged);
    connect(ui->showCatButtonCheckBox, &QCheckBox::toggled, this,
            &LauncherPage::onCatSettingsChanged);
    m_initialized = true;
}

LauncherPage::~LauncherPage() = default;

bool LauncherPage::apply()
{
    applySettings();
    return true;
}

void LauncherPage::onInstDirBrowseClicked()
{
    const QString raw_dir = QFileDialog::getExistingDirectory(
        this, tr("Instance Folder"), ui->instDirTextBox->text());

    // do not allow current dir - it's dirty. Do not allow dirs that don't
    // exist
    if (raw_dir.isEmpty() || !QDir(raw_dir).exists())
    {
        return;
    }
    const QString cooked_dir = FS::normalizePath(raw_dir);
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
        if (warning.exec() != QMessageBox::Yes)
        {
            return;
        }
    }
    else if (APPLICATION->isFlatpak() && raw_dir.startsWith("/run/user"_L1))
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
        if (warning.exec() != QMessageBox::Ok)
        {
            return;
        }
    }
    ui->instDirTextBox->setText(cooked_dir);
}

void LauncherPage::onIconsDirBrowseClicked()
{
    const QString raw_dir = QFileDialog::getExistingDirectory(
        this, tr("Icons Folder"), ui->iconsDirTextBox->text());

    // do not allow current dir - it's dirty. Do not allow dirs that don't exist
    if (!raw_dir.isEmpty() && QDir(raw_dir).exists())
    {
        const QString cooked_dir = FS::normalizePath(raw_dir);
        ui->iconsDirTextBox->setText(cooked_dir);
    }
}
void LauncherPage::onModsDirBrowseClicked()
{
    const QString raw_dir = QFileDialog::getExistingDirectory(
        this, tr("Mods Folder"), ui->modsDirTextBox->text());

    // do not allow current dir - it's dirty. Do not allow dirs that don't exist
    if (!raw_dir.isEmpty() && QDir(raw_dir).exists())
    {
        const QString cooked_dir = FS::normalizePath(raw_dir);
        ui->modsDirTextBox->setText(cooked_dir);
    }
}

void LauncherPage::onMetadataDisableClicked()
{
    ui->metadataWarningLabel->setHidden(!ui->metadataDisableBtn->isChecked());
}

void LauncherPage::onIconThemeChanged(int index)
{
    const QString new_icon_theme = ui->themeComboBox->itemData(index).toString();
    if (new_icon_theme.isEmpty())
    {
        return;
    }

    const auto settings = APPLICATION->settings();
    if (settings->get(u"IconTheme"_s).toString() != new_icon_theme)
    {
        settings->set(u"IconTheme"_s, new_icon_theme);
    }
    APPLICATION->setIconTheme(new_icon_theme);
}

void LauncherPage::onApplicationThemeChanged(int index)
{
    const QString new_app_theme =
        ui->themeComboBoxColors->itemData(index).toString();
    if (new_app_theme.isEmpty())
    {
        return;
    }

    const auto settings = APPLICATION->settings();
    if (settings->get(u"ApplicationTheme"_s).toString() == new_app_theme)
    {
        return;
    }

    settings->set(u"ApplicationTheme"_s, new_app_theme);
    APPLICATION->setApplicationTheme(new_app_theme, false);
    refreshFontColors();
    refreshFontPreview();
}

void LauncherPage::onUseSystemAccentToggled(bool checked)
{
    const auto settings = APPLICATION->settings();
    if (settings->get(u"UseSystemAccent"_s).toBool() == checked)
    {
        return;
    }
    settings->set(u"UseSystemAccent"_s, checked);
    APPLICATION->reapplyApplicationTheme();
    refreshFontColors();
    refreshFontPreview();
}

void LauncherPage::onDynamicAccentToggled(bool checked)
{
    const auto settings = APPLICATION->settings();
    if (settings->get(u"DynamicAccentTinting"_s).toBool() == checked)
    {
        return;
    }
    settings->set(u"DynamicAccentTinting"_s, checked);
    APPLICATION->notifyDynamicAccentChanged();
}

void LauncherPage::onCatSettingsChanged()
{
    const auto settings = APPLICATION->settings();
    if (settings->get(u"CatStyle"_s) != ui->themeComboBoxCat->currentData())
    {
        settings->set(u"CatStyle"_s, ui->themeComboBoxCat->currentData());
    }
    if (settings->get(u"CatPosition"_s) !=
        ui->themeComboBoxCatPosition->currentData())
    {
        settings->set(u"CatPosition"_s,
                      ui->themeComboBoxCatPosition->currentData());
    }
    settings->set(u"ShowCatButton"_s, ui->showCatButtonCheckBox->isChecked());
    APPLICATION->notifyCatThemeChanged();
}

void LauncherPage::refreshFontColors()
{
    const auto foreground =
        ui->fontPreview->palette().color(ui->fontPreview->foregroundRole());
    const auto background =
        ui->fontPreview->palette().color(ui->fontPreview->backgroundRole());
    m_colors = std::make_unique<LogColorCache>(foreground, background);

    QPalette warn_palette = ui->metadataWarningLabel->palette();
    const QColor warn_bg = warn_palette.color(QPalette::Window);
    const QColor warn_fg =
        ThemeUtils::ensureContrast(QColor(217, 140, 0), warn_bg, 4.5);
    warn_palette.setColor(QPalette::WindowText, warn_fg);
    ui->metadataWarningLabel->setPalette(warn_palette);
}

void LauncherPage::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (!m_initialized)
    {
        return;
    }
    if (event->type() == QEvent::PaletteChange ||
        event->type() == QEvent::ApplicationPaletteChange ||
        event->type() == QEvent::StyleChange)
    {
        refreshFontColors();
        refreshFontPreview();
    }
}

void LauncherPage::applySettings()
{
    const auto settings = APPLICATION->settings();

    // Updates
    if (auto* updater = APPLICATION->updater())
    {
        updater->setAutomaticallyChecksForUpdates(
            ui->autoUpdateCheckBox->isChecked());
    }

    const auto original_icon_theme = settings->get(u"IconTheme"_s).toString();
    const QString new_icon_theme =
        ui->themeComboBox->currentData().toString();
    if (!new_icon_theme.isEmpty())
    {
        settings->set(u"IconTheme"_s, new_icon_theme);
    }

    if (settings->get(u"CatStyle"_s) != ui->themeComboBoxCat->currentData())
    {
        settings->set(u"CatStyle"_s, ui->themeComboBoxCat->currentData());
    }

    if (settings->get(u"CatPosition"_s) !=
        ui->themeComboBoxCatPosition->currentData())
    {
        settings->set(u"CatPosition"_s,
                      ui->themeComboBoxCatPosition->currentData());
    }

    settings->set(u"ShowCatButton"_s, ui->showCatButtonCheckBox->isChecked());

    if (original_icon_theme != settings->get(u"IconTheme"_s))
    {
        APPLICATION->setIconTheme(settings->get(u"IconTheme"_s).toString());
    }

    const auto original_app_theme =
        settings->get(u"ApplicationTheme"_s).toString();
    const auto new_app_theme = ui->themeComboBoxColors->currentData().toString();
    const bool original_system_accent =
        settings->get(u"UseSystemAccent"_s).toBool();
    const bool new_system_accent = ui->useSystemAccentCheckBox->isChecked();
    settings->set(u"UseSystemAccent"_s, new_system_accent);

    const bool original_dynamic_accent =
        settings->get(u"DynamicAccentTinting"_s).toBool();
    const bool new_dynamic_accent = ui->dynamicAccentCheckBox->isChecked();
    settings->set(u"DynamicAccentTinting"_s, new_dynamic_accent);

    if (original_app_theme != new_app_theme ||
        original_system_accent != new_system_accent)
    {
        settings->set(u"ApplicationTheme"_s, new_app_theme);
        APPLICATION->setApplicationTheme(new_app_theme, false);
    }
    if (original_dynamic_accent != new_dynamic_accent)
    {
        APPLICATION->notifyDynamicAccentChanged();
    }

    settings->set(u"MenuBarInsteadOfToolBar"_s,
                  ui->preferMenuBarCheckBox->isChecked());

    // Console settings
    settings->set(u"ShowConsole"_s, ui->showConsoleCheck->isChecked());
    settings->set(u"AutoCloseConsole"_s,
                  ui->autoCloseConsoleCheck->isChecked());
    settings->set(u"ShowConsoleOnError"_s,
                  ui->showConsoleErrorCheck->isChecked());
    const QString console_font_family = ui->consoleFont->currentFont().family();
    settings->set(u"ConsoleFont"_s, console_font_family);
    settings->set(u"ConsoleFontSize"_s, ui->fontSizeBox->value());
    settings->set(u"ConsoleMaxLines"_s, ui->lineLimitSpinBox->value());
    settings->set(u"ConsoleOverflowStop"_s,
                  ui->checkStopLogging->checkState() != Qt::Unchecked);

    // Folders
    // TODO: Offer to move instances to new instance folder.
    settings->set(u"InstanceDir"_s, ui->instDirTextBox->text());
    settings->set(u"CentralModsDir"_s, ui->modsDirTextBox->text());
    settings->set(u"IconsDir"_s, ui->iconsDirTextBox->text());

    const auto sort_mode =
        static_cast<InstSortMode>(ui->sortingModeGroup->checkedId());
    switch (sort_mode)
    {
        case InstSortMode::LastLaunch:
            settings->set(u"InstSortMode"_s, u"LastLaunch"_s);
            break;
        case InstSortMode::Name:
        default:
            settings->set(u"InstSortMode"_s, u"Name"_s);
            break;
    }

    // Mods
    settings->set(u"ModMetadataDisabled"_s,
                  ui->metadataDisableBtn->isChecked());
    // The ID of the page the mod download dialog opens on
    settings->set(u"DefaultModPlatform"_s,
                  ui->modPlatform->currentData().toString());
    settings->set(u"IgnoreNonModrinthDownloadsWarning"_s,
                  !ui->warnNonModrinthDownloadsBtn->isChecked());
}
void LauncherPage::loadSettings()
{
    const auto settings = APPLICATION->settings();
    // Updates
    if (auto* updater = APPLICATION->updater())
    {
        ui->autoUpdateCheckBox->setChecked(
            updater->getAutomaticallyChecksForUpdates());
    }

    const auto icon_theme = settings->get(u"IconTheme"_s).toString();
    if (const int icon_index = ui->themeComboBox->findData(icon_theme);
        icon_index >= 0)
    {
        ui->themeComboBox->setCurrentIndex(icon_index);
    }

    {
        const auto current_theme =
            settings->get(u"ApplicationTheme"_s).toString();
        const auto themes = APPLICATION->getValidApplicationThemes();
        int index = 0;
        for (auto* app_theme : themes)
        {
            ui->themeComboBoxColors->addItem(app_theme->name(),
                                             app_theme->id());
            if (current_theme == app_theme->id())
            {
                ui->themeComboBoxColors->setCurrentIndex(index);
            }
            index++;
        }

        ui->useSystemAccentCheckBox->setChecked(
            settings->get(u"UseSystemAccent"_s).toBool());
        ui->dynamicAccentCheckBox->setChecked(
            settings->get(u"DynamicAccentTinting"_s).toBool());

        const auto current_cat_style = settings->get(u"CatStyle"_s).toString();
        ui->themeComboBoxCat->addItem(tr("Default"), u"BackgroundCat"_s);
        ui->themeComboBoxCat->addItem(u"Jinx"_s, u"Jinx"_s);
        ui->themeComboBoxCat->addItem(u"Floppa"_s, u"Floppa"_s);
        ui->themeComboBoxCat->addItem(u"Manul"_s, u"Manul"_s);

        if (current_cat_style == "Manul"_L1)
        {
            ui->themeComboBoxCat->setCurrentIndex(3);
        }
        else if (current_cat_style == "Floppa"_L1)
        {
            ui->themeComboBoxCat->setCurrentIndex(2);
        }
        else if (current_cat_style == "Jinx"_L1)
        {
            ui->themeComboBoxCat->setCurrentIndex(1);
        }
        else
        {
            ui->themeComboBoxCat->setCurrentIndex(0);
        }

        const auto current_cat_position =
            settings->get(u"CatPosition"_s).toString();
        ui->themeComboBoxCatPosition->addItem(tr("Top Left"), u"top left"_s);
        ui->themeComboBoxCatPosition->addItem(tr("Top Right"), u"top right"_s);
        ui->themeComboBoxCatPosition->addItem(tr("Bottom Left"),
                                              u"bottom left"_s);
        ui->themeComboBoxCatPosition->addItem(tr("Bottom Right"),
                                              u"bottom right"_s);
        if (current_cat_position == "top left"_L1)
        {
            ui->themeComboBoxCatPosition->setCurrentIndex(0);
        }
        else if (current_cat_position == "bottom left"_L1)
        {
            ui->themeComboBoxCatPosition->setCurrentIndex(2);
        }
        else if (current_cat_position == "bottom right"_L1)
        {
            ui->themeComboBoxCatPosition->setCurrentIndex(3);
        }
        else
        {
            ui->themeComboBoxCatPosition->setCurrentIndex(1);
        }

        ui->showCatButtonCheckBox->setChecked(
            settings->get(u"ShowCatButton"_s).toBool());
    }

    // Toolbar/menu bar settings (not applicable if native menu bar is present)
    const bool native_menu_bar = QMenuBar().isNativeMenuBar();
    ui->toolsBox->setEnabled(!native_menu_bar);
#ifdef Q_OS_MACOS
    ui->toolsBox->setVisible(!native_menu_bar);
#endif
    ui->preferMenuBarCheckBox->setChecked(
        settings->get(u"MenuBarInsteadOfToolBar"_s).toBool());

    // Console settings
    ui->showConsoleCheck->setChecked(settings->get(u"ShowConsole"_s).toBool());
    ui->autoCloseConsoleCheck->setChecked(
        settings->get(u"AutoCloseConsole"_s).toBool());
    ui->showConsoleErrorCheck->setChecked(
        settings->get(u"ShowConsoleOnError"_s).toBool());
    const QFont console_font = GuiUtil::consoleFont();
    ui->consoleFont->setCurrentFont(console_font);
    ui->fontSizeBox->setValue(console_font.pointSize());
    refreshFontPreview();
    ui->lineLimitSpinBox->setValue(settings->get(u"ConsoleMaxLines"_s).toInt());
    ui->checkStopLogging->setChecked(
        settings->get(u"ConsoleOverflowStop"_s).toBool());

    // Folders
    ui->instDirTextBox->setText(settings->get(u"InstanceDir"_s).toString());
    ui->modsDirTextBox->setText(settings->get(u"CentralModsDir"_s).toString());
    ui->iconsDirTextBox->setText(settings->get(u"IconsDir"_s).toString());

    const QString sort_mode = settings->get(u"InstSortMode"_s).toString();

    if (sort_mode == "LastLaunch"_L1)
    {
        ui->sortLastLaunchedBtn->setChecked(true);
    }
    else
    {
        ui->sortByNameBtn->setChecked(true);
    }

    // Mods
    ui->metadataDisableBtn->setChecked(
        settings->get(u"ModMetadataDisabled"_s).toBool());
    ui->metadataWarningLabel->setHidden(!ui->metadataDisableBtn->isChecked());
    ui->modPlatform->clear();
    ui->modPlatform->addItem(APPLICATION->getThemedIcon(u"modrinth"_s),
                             u"Modrinth"_s, u"modrinth"_s);
    ui->modPlatform->addItem(APPLICATION->getThemedIcon(u"flame"_s),
                             u"CurseForge"_s, u"curseforge"_s);
    for (const auto& source : Modrinth::customSources())
    {
        ui->modPlatform->addItem(Modrinth::sourceIcon(source),
                                 source.displayName(), source.key());
    }
    // Older versions saved the display name, which matches the IDs once
    // lowercased
    const auto platform_index = ui->modPlatform->findData(
        settings->get(u"DefaultModPlatform"_s).toString().toLower());
    ui->modPlatform->setCurrentIndex(qMax(platform_index, 0));
    ui->warnNonModrinthDownloadsBtn->setChecked(
        !settings->get(u"IgnoreNonModrinthDownloadsWarning"_s).toBool());
}

void LauncherPage::refreshFontPreview()
{
    const int font_size = ui->fontSizeBox->value();
    const QString font_family = ui->consoleFont->currentFont().family();
    ui->fontPreview->clear();
    defaultFormat.setFont(QFont(font_family, font_size));
    {
        QTextCharFormat format(defaultFormat);
        format.setForeground(m_colors->getFront(MessageLevel::Error));
        // append a paragraph/line
        auto work_cursor = ui->fontPreview->textCursor();
        work_cursor.movePosition(QTextCursor::End);
        work_cursor.insertText(tr("[Something/ERROR] A spooky error!"), format);
        work_cursor.insertBlock();
    }
    {
        QTextCharFormat format(defaultFormat);
        format.setForeground(m_colors->getFront(MessageLevel::Message));
        // append a paragraph/line
        auto work_cursor = ui->fontPreview->textCursor();
        work_cursor.movePosition(QTextCursor::End);
        work_cursor.insertText(tr("[Test/INFO] A harmless message..."), format);
        work_cursor.insertBlock();
    }
    {
        QTextCharFormat format(defaultFormat);
        format.setForeground(m_colors->getFront(MessageLevel::Warning));
        // append a paragraph/line
        auto work_cursor = ui->fontPreview->textCursor();
        work_cursor.movePosition(QTextCursor::End);
        work_cursor.insertText(tr("[Something/WARN] A not so spooky warning."),
                               format);
        work_cursor.insertBlock();
    }
}

void LauncherPage::retranslate()
{
    ui->retranslateUi(this);
    if (const int sys_index = ui->themeComboBox->findData(u"system"_s);
        sys_index >= 0)
    {
        ui->themeComboBox->setItemText(sys_index, tr("System"));
    }
    for (auto* app_theme : APPLICATION->getValidApplicationThemes())
    {
        if (const int idx = ui->themeComboBoxColors->findData(app_theme->id());
            idx >= 0)
        {
            ui->themeComboBoxColors->setItemText(idx, app_theme->name());
        }
    }
    if (const int cat_index =
            ui->themeComboBoxCat->findData(u"BackgroundCat"_s);
        cat_index >= 0)
    {
        ui->themeComboBoxCat->setItemText(cat_index, tr("Default"));
    }
    if (const int idx = ui->themeComboBoxCatPosition->findData(u"top left"_s);
        idx >= 0)
    {
        ui->themeComboBoxCatPosition->setItemText(idx, tr("Top Left"));
    }
    if (const int idx = ui->themeComboBoxCatPosition->findData(u"top right"_s);
        idx >= 0)
    {
        ui->themeComboBoxCatPosition->setItemText(idx, tr("Top Right"));
    }
    if (const int idx =
            ui->themeComboBoxCatPosition->findData(u"bottom left"_s);
        idx >= 0)
    {
        ui->themeComboBoxCatPosition->setItemText(idx, tr("Bottom Left"));
    }
    if (const int idx =
            ui->themeComboBoxCatPosition->findData(u"bottom right"_s);
        idx >= 0)
    {
        ui->themeComboBoxCatPosition->setItemText(idx, tr("Bottom Right"));
    }
    if (m_initialized)
    {
        refreshFontPreview();
    }
}

#include "moc_LauncherPage.cpp"
