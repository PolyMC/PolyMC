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
#include "ui_ExternalToolsPage.h"

#include <QMessageBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTabBar>

#include "settings/SettingsObject.h"
#include "tools/BaseProfiler.h"
#include <FileSystem.h>
#include "Application.h"
#include <tools/MCEditTool.h>

using namespace Qt::StringLiterals;

ExternalToolsPage::ExternalToolsPage(QWidget* parent)
    : QWidget(parent), ui(new Ui::ExternalToolsPage)
{
    ui->setupUi(this);
    ui->tabWidget->tabBar()->hide();

    ui->jsonEditorTextBox->setClearButtonEnabled(true);

    ui->mceditLink->setOpenExternalLinks(true);
    ui->jvisualvmLink->setOpenExternalLinks(true);
    ui->jprofilerLink->setOpenExternalLinks(true);
    loadSettings();
}

ExternalToolsPage::~ExternalToolsPage()
{
    delete ui;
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
    ui->jprofilerPathEdit->setText(
        settings->get(u"JProfilerPath"_s).toString());
    ui->jvisualvmPathEdit->setText(
        settings->get(u"JVisualVMPath"_s).toString());
    ui->mceditPathEdit->setText(settings->get(u"MCEditPath"_s).toString());

    // Editors
    ui->jsonEditorTextBox->setText(settings->get(u"JsonEditor"_s).toString());
}
void ExternalToolsPage::applySettings()
{
    const auto settings = APPLICATION->settings();

    settings->set(u"JProfilerPath"_s, ui->jprofilerPathEdit->text());
    settings->set(u"JVisualVMPath"_s, ui->jvisualvmPathEdit->text());
    settings->set(u"MCEditPath"_s, ui->mceditPathEdit->text());

    // Editors
    QString json_editor = ui->jsonEditorTextBox->text();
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

void ExternalToolsPage::on_jprofilerPathBtn_clicked()
{
    QString raw_dir = ui->jprofilerPathEdit->text();
    QString error;
    do
    {
        raw_dir = QFileDialog::getExistingDirectory(
            this, tr("JProfiler Folder"), raw_dir);
        if (raw_dir.isEmpty())
        {
            break;
        }
        const QString cooked_dir = FS::normalizePath(raw_dir);
        if (!APPLICATION->profiler(u"jprofiler"_s)->check(cooked_dir, &error))
        {
            QMessageBox::critical(
                this, tr("Error"),
                tr("Error while checking JProfiler install:\n%1").arg(error));
            continue;
        }
        else
        {
            ui->jprofilerPathEdit->setText(cooked_dir);
            break;
        }
    } while (1);
}
void ExternalToolsPage::on_jprofilerCheckBtn_clicked()
{
    QString error;
    if (!APPLICATION->profiler(u"jprofiler"_s)->check(
            ui->jprofilerPathEdit->text(), &error))
    {
        QMessageBox::critical(
            this, tr("Error"),
            tr("Error while checking JProfiler install:\n%1").arg(error));
    }
    else
    {
        QMessageBox::information(this, tr("OK"),
                                 tr("JProfiler setup seems to be OK"));
    }
}

void ExternalToolsPage::on_jvisualvmPathBtn_clicked()
{
    QString raw_dir = ui->jvisualvmPathEdit->text();
    QString error;
    do
    {
        raw_dir = QFileDialog::getOpenFileName(this, tr("JVisualVM Executable"),
                                               raw_dir);
        if (raw_dir.isEmpty())
        {
            break;
        }
        const QString cooked_dir = FS::normalizePath(raw_dir);
        if (!APPLICATION->profiler(u"jvisualvm"_s)->check(cooked_dir, &error))
        {
            QMessageBox::critical(
                this, tr("Error"),
                tr("Error while checking JVisualVM install:\n%1").arg(error));
            continue;
        }
        else
        {
            ui->jvisualvmPathEdit->setText(cooked_dir);
            break;
        }
    } while (1);
}
void ExternalToolsPage::on_jvisualvmCheckBtn_clicked()
{
    QString error;
    if (!APPLICATION->profiler(u"jvisualvm"_s)->check(
            ui->jvisualvmPathEdit->text(), &error))
    {
        QMessageBox::critical(
            this, tr("Error"),
            tr("Error while checking JVisualVM install:\n%1").arg(error));
    }
    else
    {
        QMessageBox::information(this, tr("OK"),
                                 tr("JVisualVM setup seems to be OK"));
    }
}

void ExternalToolsPage::on_mceditPathBtn_clicked()
{
    QString raw_dir = ui->mceditPathEdit->text();
    QString error;
    do
    {
#ifdef Q_OS_MACOS
        raw_dir = QFileDialog::getOpenFileName(this, tr("MCEdit Application"),
                                               raw_dir);
#else
        raw_dir = QFileDialog::getExistingDirectory(this, tr("MCEdit Folder"),
                                                    raw_dir);
#endif
        if (raw_dir.isEmpty())
        {
            break;
        }
        const QString cooked_dir = FS::normalizePath(raw_dir);
        if (!APPLICATION->mcedit()->check(cooked_dir, error))
        {
            QMessageBox::critical(
                this, tr("Error"),
                tr("Error while checking MCEdit install:\n%1").arg(error));
            continue;
        }
        else
        {
            ui->mceditPathEdit->setText(cooked_dir);
            break;
        }
    } while (1);
}
void ExternalToolsPage::on_mceditCheckBtn_clicked()
{
    QString error;
    if (!APPLICATION->mcedit()->check(ui->mceditPathEdit->text(), error))
    {
        QMessageBox::critical(
            this, tr("Error"),
            tr("Error while checking MCEdit install:\n%1").arg(error));
    }
    else
    {
        QMessageBox::information(this, tr("OK"),
                                 tr("MCEdit setup seems to be OK"));
    }
}

void ExternalToolsPage::on_jsonEditorBrowseBtn_clicked()
{
    const QString raw_file =
        QFileDialog::getOpenFileName(this, tr("JSON Editor"),
                                     ui->jsonEditorTextBox->text().isEmpty()
#if defined(Q_OS_LINUX)
                                         ? u"/usr/bin"_s
#else
                                         ? QStandardPaths::standardLocations(
                                               QStandardPaths::
                                                   ApplicationsLocation)
                                               .value(0)
#endif
                                         : ui->jsonEditorTextBox->text());

    if (raw_file.isEmpty())
    {
        return;
    }
    const QString cooked_file = FS::normalizePath(raw_file);

    // it has to exist and be an executable
    const QFileInfo file_info(cooked_file);
    if (file_info.exists() && file_info.isExecutable())
    {
        ui->jsonEditorTextBox->setText(cooked_file);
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
    ui->retranslateUi(this);
}

#include "moc_ExternalToolsPage.cpp"
