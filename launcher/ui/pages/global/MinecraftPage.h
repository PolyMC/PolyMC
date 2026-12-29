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

#include <QWidget>

#include "ui/pages/BasePage.h"

class QCheckBox;
class QTabWidget;
class GameWindowSettingsWidget;
class NativeLibrariesWidget;
class PerformanceSettingsWidget;

class MinecraftPage : public QWidget, public BasePage
{
    Q_OBJECT

public:
    explicit MinecraftPage(QWidget* parent = nullptr);
    ~MinecraftPage() override = default;

    QWidget* asWidget() override
    {
        return this;
    }
    QString displayName() const override
    {
        return QStringLiteral("Minecraft");
    }
    QIcon icon() const override;
    QString id() const override
    {
        return QStringLiteral("minecraft-settings");
    }
    QString helpPage() const override
    {
        return QStringLiteral("Minecraft-settings");
    }
    bool apply() override;
    void retranslate() override;

private:
    void applySettings();
    void loadSettings();

    QTabWidget* m_tabs = nullptr;
    GameWindowSettingsWidget* m_window_widget = nullptr;
    NativeLibrariesWidget* m_native_libs_widget = nullptr;
    PerformanceSettingsWidget* m_performance_widget = nullptr;
    QCheckBox* m_show_game_time = nullptr;
    QCheckBox* m_show_global_game_time = nullptr;
    QCheckBox* m_record_game_time = nullptr;
    QCheckBox* m_close_after_launch = nullptr;
    QCheckBox* m_quit_after_game_stop = nullptr;
    QCheckBox* m_agent_checkbox = nullptr;
};
