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

#pragma once

#include <memory>
#include <QString>
#include <QTextCharFormat>
#include <QWidget>

#include "ui/pages/BasePage.h"
#include "ui/ColorCache.h"

class SettingsObject;

namespace Ui
{
class LauncherPage;
}

class LauncherPage : public QWidget, public BasePage
{
    Q_OBJECT

public:
    explicit LauncherPage(QWidget* parent = nullptr);
    ~LauncherPage();

    QWidget* asWidget() override
    {
        return this;
    }
    QString displayName() const override
    {
        return tr("Launcher");
    }
    QIcon icon() const override;
    QString id() const override
    {
        return QStringLiteral("launcher-settings");
    }
    QString helpPage() const override
    {
        return QStringLiteral("Launcher-settings");
    }
    bool apply() override;
    void retranslate() override;

protected:
    void changeEvent(QEvent* event) override;

private:
    void applySettings();
    void loadSettings();
    void refreshFontColors();

private Q_SLOTS:
    void on_instDirBrowseBtn_clicked();
    void on_modsDirBrowseBtn_clicked();
    void on_iconsDirBrowseBtn_clicked();
    void on_metadataDisableBtn_clicked();
    void onIconThemeChanged(int index);
    void onApplicationThemeChanged(int index);
    void onUseSystemAccentToggled(bool checked);
    void onDynamicAccentToggled(bool checked);
    void onCatSettingsChanged();

    /*!
     * Updates the font preview
     */
    void refreshFontPreview();

private:
    Ui::LauncherPage* ui;

    // default format for the font preview...
    QTextCharFormat defaultFormat;

    std::unique_ptr<LogColorCache> m_colors;
    bool m_initialized = false;
};
