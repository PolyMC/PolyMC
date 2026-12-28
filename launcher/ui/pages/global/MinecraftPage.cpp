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

#include <QCheckBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include "Application.h"
#include "settings/SettingsObject.h"
#include "ui/widgets/SettingsWidgets.h"

using namespace Qt::StringLiterals;

namespace
{
QWidget* makeTabPage(QTabWidget* tabs, QWidget* child)
{
    auto* page = new QWidget(tabs);
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(child);
    layout->addStretch(1);
    return page;
}
}  // namespace

MinecraftPage::MinecraftPage(QWidget* parent) : QWidget(parent)
{
    auto* root_layout = new QVBoxLayout(this);
    root_layout->setContentsMargins(0, 0, 0, 0);

    m_tabs = new QTabWidget(this);
    root_layout->addWidget(m_tabs);

    m_window_widget = new GameWindowSettingsWidget(m_tabs);
    m_tabs->addTab(makeTabPage(m_tabs, m_window_widget), QString());

    m_native_libs_widget = new NativeLibrariesWidget(m_tabs);
    m_tabs->addTab(makeTabPage(m_tabs, m_native_libs_widget), QString());

    m_performance_widget = new PerformanceSettingsWidget(m_tabs);
    auto* perf_tab = makeTabPage(m_tabs, m_performance_widget);
    const int perf_index = m_tabs->addTab(perf_tab, QString());
#if !defined(Q_OS_LINUX)
    m_tabs->setTabVisible(perf_index, false);
#else
    Q_UNUSED(perf_index);
#endif

    auto* game_time_tab = new QWidget(m_tabs);
    auto* game_time_layout = new QVBoxLayout(game_time_tab);
    m_show_game_time = new QCheckBox(game_time_tab);
    m_show_global_game_time = new QCheckBox(game_time_tab);
    m_record_game_time = new QCheckBox(game_time_tab);
    game_time_layout->addWidget(m_show_game_time);
    game_time_layout->addWidget(m_show_global_game_time);
    game_time_layout->addWidget(m_record_game_time);
    game_time_layout->addStretch(1);
    m_tabs->addTab(game_time_tab, QString());

    auto* misc_tab = new QWidget(m_tabs);
    auto* misc_layout = new QVBoxLayout(misc_tab);
    m_close_after_launch = new QCheckBox(misc_tab);
    m_quit_after_game_stop = new QCheckBox(misc_tab);
    m_agent_checkbox = new QCheckBox(misc_tab);
    misc_layout->addWidget(m_close_after_launch);
    misc_layout->addWidget(m_quit_after_game_stop);
    misc_layout->addWidget(m_agent_checkbox);
    misc_layout->addStretch(1);
    m_tabs->addTab(misc_tab, QString());

    retranslate();
    loadSettings();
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

void MinecraftPage::applySettings()
{
    auto* s = APPLICATION->settings().get();
    m_window_widget->apply(s);
    m_native_libs_widget->apply(s);
    m_performance_widget->apply(s);

    s->set(u"ShowGameTime"_s, m_show_game_time->isChecked());
    s->set(u"ShowGlobalGameTime"_s, m_show_global_game_time->isChecked());
    s->set(u"RecordGameTime"_s, m_record_game_time->isChecked());

    s->set(u"CloseAfterLaunch"_s, m_close_after_launch->isChecked());
    s->set(u"QuitAfterGameStop"_s, m_quit_after_game_stop->isChecked());
    s->set(u"UseLoki"_s, m_agent_checkbox->isChecked());
}

void MinecraftPage::loadSettings()
{
    auto* s = APPLICATION->settings().get();
    m_window_widget->load(s);
    m_native_libs_widget->load(s);
    m_performance_widget->load(s);

    m_show_game_time->setChecked(s->get(u"ShowGameTime"_s).toBool());
    m_show_global_game_time->setChecked(
        s->get(u"ShowGlobalGameTime"_s).toBool());
    m_record_game_time->setChecked(s->get(u"RecordGameTime"_s).toBool());

    m_close_after_launch->setChecked(s->get(u"CloseAfterLaunch"_s).toBool());
    m_quit_after_game_stop->setChecked(
        s->get(u"QuitAfterGameStop"_s).toBool());
    m_agent_checkbox->setChecked(s->get(u"UseLoki"_s).toBool());
}

void MinecraftPage::retranslate()
{
    m_tabs->setTabText(0, tr("Window"));
    m_tabs->setTabText(1, tr("Libraries"));
    m_tabs->setTabText(2, tr("Performance"));
    m_tabs->setTabText(3, tr("Game Time"));
    m_tabs->setTabText(4, tr("Miscellaneous"));

    m_window_widget->retranslate();
    m_native_libs_widget->retranslate();
    m_performance_widget->retranslate();

    m_show_game_time->setText(tr("Show time spent &playing instances"));
    m_show_global_game_time->setText(
        tr("Show time spent playing across &all instances"));
    m_record_game_time->setText(tr("&Record time spent playing instances"));

    m_close_after_launch->setText(
        tr("&Close the launcher after game window opens"));
    m_close_after_launch->setToolTip(
        tr("The launcher will automatically reopen when the game crashes or "
           "exits."));
    m_quit_after_game_stop->setText(
        tr("&Quit the launcher after game window closes"));
    m_quit_after_game_stop->setToolTip(
        tr("The launcher will automatically quit after the game exits or "
           "crashes."));
    m_agent_checkbox->setText(tr("Use Loki instead of authlib-injector"));
    m_agent_checkbox->setToolTip(
        tr("Uses unmojang's Loki instead of authlib-injector (forced on "
           "versions < 1.7.2, preferred on versions < 1.7.6)"));
}

#include "moc_MinecraftPage.cpp"
