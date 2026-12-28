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

#include "ImportPage.h"
#include "ui_ImportPage.h"

#include <QFileDialog>
#include <QValidator>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>

#include "ui/dialogs/NewInstanceDialog.h"

#include "Application.h"
#include "InstanceImportTask.h"
#include "modplatform/modrinth/ModrinthSource.h"
#ifdef LAUNCHER_ENABLE_IROH
#include "p2p/ModpackShareTask.h"
#endif

using namespace Qt::StringLiterals;

namespace
{
bool isShareCode([[maybe_unused]] const QString& input)
{
#ifdef LAUNCHER_ENABLE_IROH
    return isModpackShareCode(input);
#else
    return false;
#endif
}
}  // namespace

QIcon ImportPage::icon() const
{
    return APPLICATION->getThemedIcon(u"viewfolder"_s);
}

class UrlValidator : public QValidator
{
public:
    using QValidator::QValidator;

    State validate(QString& input, int& /*pos*/) const
    {
        const QUrl url(input);
        if (url.isValid() && !url.isRelative() && !url.isEmpty())
        {
            return Acceptable;
        }
        else if (QFile::exists(input) || isShareCode(input))
        {
            return Acceptable;
        }
        else
        {
            return Intermediate;
        }
    }
};

ImportPage::ImportPage(NewInstanceDialog* dialog, QWidget* parent)
    : QWidget(parent), ui(new Ui::ImportPage), dialog(dialog)
{
    ui->setupUi(this);
    retranslate();
    ui->modpackEdit->setValidator(new UrlValidator(ui->modpackEdit));
    connect(ui->modpackEdit, &QLineEdit::textChanged, this,
            &ImportPage::updateState);
}

ImportPage::~ImportPage()
{
    delete ui;
}

bool ImportPage::shouldDisplay() const
{
    return true;
}

void ImportPage::retranslate()
{
    ui->retranslateUi(this);
#ifdef LAUNCHER_ENABLE_IROH
    ui->modpackLabel->setText(
        tr("Share code, local file or link to a direct download:"));
    ui->modpackEdit->setPlaceholderText(
        tr("Paste a share code or link, or choose a file"));
    ui->label->setText(
        tr("Share codes only work while the other person's "
           "launcher is running.\n\n"
           "The following file types are implemented (both for "
           "local files and URLs):"));
#endif
}

void ImportPage::openedImpl()
{
    updateState();
}

void ImportPage::updateState()
{
    if (!isOpened)
    {
        return;
    }
    if (ui->modpackEdit->hasAcceptableInput())
    {
        QString input = ui->modpackEdit->text();
#ifdef LAUNCHER_ENABLE_IROH
        if (isShareCode(input))
        {
            auto* task = new InstanceImportTask(
                QUrl(),
                dialog->parentWidget() ? dialog->parentWidget() : dialog);
            task->setShareCode(input);
            // Replaced by the actual name once we are connected
            dialog->setSuggestedPack(tr("Shared instance"), task);
            dialog->setSuggestedIcon(u"default"_s);
            return;
        }
#endif
        auto url = QUrl::fromUserInput(input);
        if (url.isLocalFile())
        {
            // FIXME: actually do some validation of what's inside here... this
            // is fake AF
            const QFileInfo file_info(url.toLocalFile());

            // Allow non-latin people to use ZIP files!
            const bool is_zip =
                file_info.suffix().compare("zip"_L1, Qt::CaseInsensitive) == 0;
            // mrpack is a modrinth pack
            const bool is_mrpack =
                file_info.suffix().compare("mrpack"_L1, Qt::CaseInsensitive) ==
                0;

            if (file_info.exists() && file_info.isFile() &&
                (is_zip || is_mrpack))
            {
                QWidget* task_parent =
                    dialog->parentWidget() ? dialog->parentWidget() : dialog;
                dialog->setSuggestedPack(
                    file_info.completeBaseName(),
                    new InstanceImportTask(url, task_parent));
                dialog->setSuggestedIcon(u"default"_s);
            }
            else
            {
                dialog->setSuggestedPack();
            }
        }
        else
        {
            if (input.endsWith("?client=y"_L1))
            {
                input.chop(9);
                input.append(u"/file"_s);
                url = QUrl::fromUserInput(input);
            }
            // hook, line and sinker.
            const QFileInfo file_info(url.fileName());
            QWidget* task_parent =
                dialog->parentWidget() ? dialog->parentWidget() : dialog;
            auto* task = new InstanceImportTask(url, task_parent);
            // A pack linked from a Modrinth-compatible source downloads its
            // files from that source
            if (const auto source = Modrinth::findSourceByHost(url))
            {
                task->setModrinthSource(*source, {});
            }
            dialog->setSuggestedPack(file_info.completeBaseName(), task);
            dialog->setSuggestedIcon(u"default"_s);
        }
    }
    else
    {
        dialog->setSuggestedPack();
    }
}

void ImportPage::setUrl(const QString& url)
{
    ui->modpackEdit->setText(url);
    updateState();
}

void ImportPage::on_modpackBtn_clicked()
{
    const QString filter = tr("Modpacks") + u" (*.zip *.mrpack);;"_s +
                           tr("ZIP archive") + u" (*.zip);;"_s +
                           //: Option for filtering for *.mrpack files when importing
                           tr("Modrinth pack") + u" (*.mrpack)"_s;
    const QUrl url = QFileDialog::getOpenFileUrl(this, tr("Choose modpack"),
                                                 modpackUrl(), filter);
    if (url.isValid())
    {
        if (url.isLocalFile())
        {
            ui->modpackEdit->setText(url.toLocalFile());
        }
        else
        {
            ui->modpackEdit->setText(url.toString());
        }
    }
}

QUrl ImportPage::modpackUrl() const
{
    const QUrl url(ui->modpackEdit->text());
    if (url.isValid() && !url.isRelative() && !url.host().isEmpty())
    {
        return url;
    }
    else
    {
        return QUrl::fromLocalFile(ui->modpackEdit->text());
    }
}

#include "moc_ImportPage.cpp"
