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

#include <QWidget>
#include <array>

class QCheckBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class SettingsObject;

class GameWindowSettingsWidget : public QWidget
{
    Q_OBJECT

public:
    explicit GameWindowSettingsWidget(QWidget* parent = nullptr);

    void load(SettingsObject* settings);
    void apply(SettingsObject* settings) const;
    void reset(SettingsObject* settings) const;
    void retranslate();

private:
    QCheckBox* m_maximized = nullptr;
    QLabel* m_width_label = nullptr;
    QSpinBox* m_width_spin = nullptr;
    QLabel* m_height_label = nullptr;
    QSpinBox* m_height_spin = nullptr;
};

class NativeLibrariesWidget : public QWidget
{
    Q_OBJECT

public:
    explicit NativeLibrariesWidget(QWidget* parent = nullptr);

    void load(SettingsObject* settings);
    void apply(SettingsObject* settings) const;
    void reset(SettingsObject* settings) const;
    void retranslate();

private:
    struct Entry
    {
        QCheckBox* check = nullptr;
        QLabel* label = nullptr;
        QLineEdit* path = nullptr;
    };

    std::array<Entry, 3> m_entries;
};

class PerformanceSettingsWidget : public QWidget
{
    Q_OBJECT

public:
    explicit PerformanceSettingsWidget(QWidget* parent = nullptr);

    void load(SettingsObject* settings);
    void apply(SettingsObject* settings) const;
    void reset(SettingsObject* settings) const;
    void retranslate();

private:
    QCheckBox* m_gamemode = nullptr;
    QCheckBox* m_mangohud = nullptr;
    QCheckBox* m_discrete_gpu = nullptr;
    QCheckBox* m_zink = nullptr;
};

class MemorySettingsWidget : public QWidget
{
    Q_OBJECT

public:
    explicit MemorySettingsWidget(QWidget* parent = nullptr);

    void load(SettingsObject* settings);
    void apply(SettingsObject* settings) const;
    void reset(SettingsObject* settings) const;
    void retranslate();

    void setShowPermGenNote(bool show);
    void setPermGenVisible(bool visible);
    [[nodiscard]] bool isPermGenVisible() const;

    int minMemory() const;
    int maxMemory() const;
    int permGen() const;

private Q_SLOTS:
    void normalizeMemory();
    void updateMemoryWarning();

private:
    QLabel* m_min_label = nullptr;
    QSpinBox* m_min_spin = nullptr;
    QLabel* m_max_label = nullptr;
    QSpinBox* m_max_spin = nullptr;
    QWidget* m_low_mem_warn_widget = nullptr;
    QLabel* m_low_mem_warn_label = nullptr;
    QLabel* m_permgen_note = nullptr;
    QLabel* m_permgen_label = nullptr;
    QSpinBox* m_permgen_spin = nullptr;
    bool m_show_permgen_note = false;
};
