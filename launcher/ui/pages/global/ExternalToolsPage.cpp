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

#include "ExternalToolsPage.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QCoreApplication>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include "Application.h"
#include "FileSystem.h"
#include "settings/SettingsObject.h"
#include "tools/BaseProfiler.h"
#include "tools/MCEditTool.h"

using namespace Qt::StringLiterals;

namespace
{
struct ToolSpec
{
    const char* group_title;
    const char* name;
    QLatin1StringView setting_key;
    QLatin1StringView profiler_id;  // empty means MCEdit
    const char* browse_caption;
    bool pick_directory;
    const char* path_accessible;
    const char* browse_accessible;
    const char* url;
};

constexpr ToolSpec k_tool_specs[3] = {
    {"J&Profiler", "JProfiler", "JProfilerPath"_L1, "jprofiler"_L1,
     QT_TRANSLATE_NOOP("ExternalToolsPage", "JProfiler Folder"), true,
     QT_TRANSLATE_NOOP("ExternalToolsPage", "JProfiler path"),
     QT_TRANSLATE_NOOP("ExternalToolsPage", "Browse JProfiler path"),
     "https://www.ej-technologies.com/products/jprofiler/overview.html"},
    {"J&VisualVM", "JVisualVM", "JVisualVMPath"_L1, "jvisualvm"_L1,
     QT_TRANSLATE_NOOP("ExternalToolsPage", "JVisualVM Executable"), false,
     QT_TRANSLATE_NOOP("ExternalToolsPage", "JVisualVM path"),
     QT_TRANSLATE_NOOP("ExternalToolsPage", "Browse JVisualVM path"),
     "https://visualvm.github.io/"},
    {"&MCEdit", "MCEdit", "MCEditPath"_L1, ""_L1,
#ifdef Q_OS_MACOS
     QT_TRANSLATE_NOOP("ExternalToolsPage", "MCEdit Application"), false,
#else
     QT_TRANSLATE_NOOP("ExternalToolsPage", "MCEdit Folder"), true,
#endif
     QT_TRANSLATE_NOOP("ExternalToolsPage", "MCEdit path"),
     QT_TRANSLATE_NOOP("ExternalToolsPage", "Browse MCEdit path"),
     "https://www.mcedit.net/"},
};

Result<> checkToolInstall(const ToolSpec& spec, const QString& path)
{
    if (spec.profiler_id.isEmpty())
    {
        return APPLICATION->mcedit()->check(path);
    }
    return APPLICATION->profiler(QString(spec.profiler_id))->check(path);
}
}  // namespace

ExternalToolsPage::ExternalToolsPage(QWidget* parent) : QWidget(parent)
{
    auto* root_layout = new QVBoxLayout(this);
    root_layout->setContentsMargins(0, 0, 0, 0);

    auto* tab_widget = new QTabWidget(this);
    auto* tab = new QWidget(tab_widget);
    auto* page_layout = new QVBoxLayout(tab);

    for (size_t i = 0; i < m_tools.size(); ++i)
    {
        const ToolSpec& spec = k_tool_specs[i];
        auto* box = new QGroupBox(QString::fromLatin1(spec.group_title), tab);
        auto* box_layout = new QVBoxLayout(box);

        auto* path_row = new QHBoxLayout();
        m_tools[i].path_edit = new QLineEdit(box);
        m_tools[i].browse_btn = new QPushButton(u"..."_s, box);
        path_row->addWidget(m_tools[i].path_edit);
        path_row->addWidget(m_tools[i].browse_btn);
        box_layout->addLayout(path_row);

        m_tools[i].check_btn = new QPushButton(box);
        box_layout->addWidget(m_tools[i].check_btn);

        const QString url = QString::fromLatin1(spec.url);
        auto* link = new QLabel(u"<a href=\"%1\">%1</a>"_s.arg(url), box);
        link->setWordWrap(true);
        link->setOpenExternalLinks(true);
        box_layout->addWidget(link);

        connect(m_tools[i].browse_btn, &QPushButton::clicked, this,
                &ExternalToolsPage::onToolBrowseClicked);
        connect(m_tools[i].check_btn, &QPushButton::clicked, this,
                &ExternalToolsPage::onToolCheckClicked);

        page_layout->addWidget(box);
    }

    m_editors_box = new QGroupBox(tab);
    auto* editors_layout = new QGridLayout(m_editors_box);
    m_json_editor_label = new QLabel(m_editors_box);
    m_json_editor_edit = new QLineEdit(m_editors_box);
    m_json_editor_edit->setClearButtonEnabled(true);
    m_json_editor_label->setBuddy(m_json_editor_edit);
    m_json_editor_browse_btn = new QToolButton(m_editors_box);
    m_json_editor_browse_btn->setText(u"..."_s);
    editors_layout->addWidget(m_json_editor_label, 0, 0);
    editors_layout->addWidget(m_json_editor_edit, 0, 1);
    editors_layout->addWidget(m_json_editor_browse_btn, 0, 2);
    connect(m_json_editor_browse_btn, &QToolButton::clicked, this,
            &ExternalToolsPage::onJsonEditorBrowseClicked);
    page_layout->addWidget(m_editors_box);

    page_layout->addStretch(1);

    tab_widget->addTab(tab, u"Tab 1"_s);
    tab_widget->tabBar()->hide();
    root_layout->addWidget(tab_widget);

    retranslate();
    loadSettings();
}

QIcon ExternalToolsPage::icon() const
{
    auto icon = APPLICATION->getThemedIcon(u"externaltools"_s);
    if (icon.isNull())
    {
        icon = APPLICATION->getThemedIcon(u"loadermods"_s);
    }
    return icon;
}

void ExternalToolsPage::loadSettings()
{
    const auto settings = APPLICATION->settings();
    for (size_t i = 0; i < m_tools.size(); ++i)
    {
        QString tool_path =
            settings->get(QString(k_tool_specs[i].setting_key)).toString();
        if (tool_path.isEmpty() &&
            k_tool_specs[i].setting_key == "JVisualVMPath"_L1)
        {
            tool_path = QStandardPaths::findExecutable(u"jvisualvm"_s);
            if (tool_path.isEmpty())
            {
                tool_path = QStandardPaths::findExecutable(u"visualvm"_s);
            }
        }
        m_tools[i].path_edit->setText(tool_path);
    }
    m_json_editor_edit->setText(settings->get(u"JsonEditor"_s).toString());
}

void ExternalToolsPage::applySettings()
{
    const auto settings = APPLICATION->settings();
    for (size_t i = 0; i < m_tools.size(); ++i)
    {
        settings->set(QString(k_tool_specs[i].setting_key),
                      m_tools[i].path_edit->text());
    }

    QString json_editor = m_json_editor_edit->text();
    if (!json_editor.isEmpty() && (!QFileInfo(json_editor).exists() ||
                                   !QFileInfo(json_editor).isExecutable()))
    {
        const QString found = QStandardPaths::findExecutable(json_editor);
        if (!found.isEmpty())
        {
            json_editor = found;
        }
    }
    settings->set(u"JsonEditor"_s, json_editor);
}

void ExternalToolsPage::onToolBrowseClicked()
{
    for (size_t i = 0; i < m_tools.size(); ++i)
    {
        if (sender() != m_tools[i].browse_btn)
        {
            continue;
        }
        const ToolSpec& spec = k_tool_specs[i];
        QString raw_dir = m_tools[i].path_edit->text();
        while (true)
        {
            const QString caption = QCoreApplication::translate(
                "ExternalToolsPage", spec.browse_caption);
            raw_dir = spec.pick_directory
                          ? QFileDialog::getExistingDirectory(this, caption,
                                                              raw_dir)
                          : QFileDialog::getOpenFileName(this, caption,
                                                         raw_dir);
            if (raw_dir.isEmpty())
            {
                break;
            }
            const QString cooked_dir = FS::normalizePath(raw_dir);
            if (const auto res = checkToolInstall(spec, cooked_dir); !res)
            {
                QMessageBox::critical(
                    this, tr("Error"),
                    tr("Error while checking %1 install:\n%2")
                        .arg(QString::fromLatin1(spec.name), res.error()));
                continue;
            }
            m_tools[i].path_edit->setText(cooked_dir);
            break;
        }
        return;
    }
}

void ExternalToolsPage::onToolCheckClicked()
{
    for (size_t i = 0; i < m_tools.size(); ++i)
    {
        if (sender() != m_tools[i].check_btn)
        {
            continue;
        }
        const ToolSpec& spec = k_tool_specs[i];
        if (const auto res =
                checkToolInstall(spec, m_tools[i].path_edit->text());
            !res)
        {
            QMessageBox::critical(
                this, tr("Error"),
                tr("Error while checking %1 install:\n%2")
                    .arg(QString::fromLatin1(spec.name), res.error()));
        }
        else
        {
            QMessageBox::information(this, tr("OK"),
                                     tr("%1 setup seems to be OK")
                                         .arg(QString::fromLatin1(spec.name)));
        }
        return;
    }
}

void ExternalToolsPage::onJsonEditorBrowseClicked()
{
    const QString raw_file =
        QFileDialog::getOpenFileName(this, tr("JSON Editor"),
                                     m_json_editor_edit->text().isEmpty()
#if defined(Q_OS_LINUX)
                                         ? u"/usr/bin"_s
#else
                                         ? QStandardPaths::standardLocations(
                                               QStandardPaths::
                                                   ApplicationsLocation)
                                               .value(0)
#endif
                                         : m_json_editor_edit->text());

    if (raw_file.isEmpty())
    {
        return;
    }
    const QString cooked_file = FS::normalizePath(raw_file);

    const QFileInfo file_info(cooked_file);
    if (file_info.exists() && file_info.isExecutable())
    {
        m_json_editor_edit->setText(cooked_file);
    }
    else
    {
        QMessageBox::warning(
            this, tr("Invalid"),
            tr("The file chosen does not seem to be an executable"));
    }
}

bool ExternalToolsPage::apply()
{
    applySettings();
    return true;
}

void ExternalToolsPage::retranslate()
{
    for (size_t i = 0; i < m_tools.size(); ++i)
    {
        const ToolSpec& spec = k_tool_specs[i];
        m_tools[i].path_edit->setAccessibleName(QCoreApplication::translate(
            "ExternalToolsPage", spec.path_accessible));
        m_tools[i].browse_btn->setAccessibleName(QCoreApplication::translate(
            "ExternalToolsPage", spec.browse_accessible));
        m_tools[i].check_btn->setText(tr("Check"));
    }
    m_editors_box->setTitle(
        tr("External Editors (leave empty for system default)"));
    m_json_editor_label->setText(tr("&Text Editor:"));
    m_json_editor_browse_btn->setAccessibleName(tr("Browse text editor"));
}

#include "moc_ExternalToolsPage.cpp"
