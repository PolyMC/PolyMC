// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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

#include <QFileInfo>
#include <QFileDialog>
#include <QFile>
#include <QMessageBox>
#include <QMimeDatabase>
#include <QPixmap>
#include <QRegularExpression>
#include <QString>
#include <QUrl>
#include <QVariant>

#include <FileSystem.h>
#include <QObjectPtr.h>

#include <minecraft/services/SkinUpload.h>
#include <minecraft/services/CapeChange.h>
#include <tasks/SequentialTask.h>

#include "SkinUploadDialog.h"
#include "ui_SkinUploadDialog.h"
#include "ProgressDialog.h"
#include "CustomMessageBox.h"

using namespace Qt::StringLiterals;

void SkinUploadDialog::on_buttonBox_rejected()
{
    reject();
}

void SkinUploadDialog::on_buttonBox_accepted()
{
    const QString input = ui->skinPathTextBox->text();
    ProgressDialog progress(this);
    SequentialTask skin_upload;
    QString message;
    QMessageBox::Icon icon = QMessageBox::Warning;
    bool succeeded = false;

    do
    {
        if (!input.isEmpty())
        {
            static const QRegularExpression url_prefix_matcher(
                QRegularExpression::anchoredPattern(u"([a-z]+)://.+"_s));
            QString file_name;
            // it has an URL prefix -> it is an URL
            if (url_prefix_matcher.match(input).hasMatch())
            {
                const QUrl file_url(input);
                if (!file_url.isValid())
                {
                    message = tr(
                        "You cannot use an invalid URL for uploading skins.");
                    break;
                }
                // local?
                if (!file_url.isLocalFile())
                {
                    message =
                        tr("Using remote URLs for setting skins is not "
                           "implemented yet.");
                    break;
                }
                file_name = file_url.toLocalFile();
            }
            else
            {
                // just assume it's a path then
                file_name = input;
            }
            if (!QFile::exists(file_name))
            {
                message = tr("Skin file does not exist!");
                break;
            }
            SkinUpload::Model model = SkinUpload::STEVE;
            if (ui->steveBtn->isChecked())
            {
                model = SkinUpload::STEVE;
            }
            else if (ui->alexBtn->isChecked())
            {
                model = SkinUpload::ALEX;
            }
            // FS::read() throws when the file can't be read, for example when
            // it's a folder or locked
            QByteArray skin_data;
            try
            {
                skin_data = FS::read(file_name);
            }
            catch (const FS::FileSystemException&)
            {
                message = tr("Skin file could not be read!");
                break;
            }
            skin_upload.addTask(makeUniqueQObjectPtr<SkinUpload>(
                nullptr, m_acct->accessToken(), skin_data, model));
        }

        const auto selected_cape = ui->capeCombo->currentData().toString();
        if (selected_cape != m_acct->accountData()->minecraftProfile.currentCape)
        {
            skin_upload.addTask(makeUniqueQObjectPtr<CapeChange>(
                nullptr, m_acct->accessToken(), selected_cape));
        }
        if (progress.execWithTask(&skin_upload) != QDialog::Accepted)
        {
            message = tr("Failed to upload skin!");
            break;
        }
        message = tr("Success");
        icon = QMessageBox::Information;
        succeeded = true;
    } while (false);

    CustomMessageBox::selectable(this, tr("Skin Upload"), message, icon)
        ->exec();
    if (succeeded)
    {
        accept();
    }
}

void SkinUploadDialog::on_skinBrowseBtn_clicked()
{
    const auto filter =
        QMimeDatabase().mimeTypeForName(u"image/png"_s).filterString();
    const QString raw_path = QFileDialog::getOpenFileName(
        this, tr("Select Skin Texture"), QString(), filter);
    if (raw_path.isEmpty() || !QFileInfo::exists(raw_path))
    {
        return;
    }
    const QString cooked_path = FS::normalizePath(raw_path);
    ui->skinPathTextBox->setText(cooked_path);
}

SkinUploadDialog::SkinUploadDialog(MinecraftAccountPtr account, QWidget* parent)
    : QDialog(parent), m_acct(account), ui(new Ui::SkinUploadDialog)
{
    ui->setupUi(this);

    // FIXME: add a model for this, download/refresh the capes on demand
    const auto& account_data = *account->accountData();
    int index = 0;
    ui->capeCombo->addItem(tr("No Cape"), QVariant());
    const auto& current_cape = account_data.minecraftProfile.currentCape;
    if (current_cape.isEmpty())
    {
        ui->capeCombo->setCurrentIndex(index);
    }

    for (const auto& cape : account_data.minecraftProfile.capes)
    {
        index++;
        if (!cape.data.isEmpty())
        {
            QPixmap cape_image;
            if (cape_image.loadFromData(cape.data, "PNG"))
            {
                ui->capeCombo->addItem(cape_image.copy(1, 1, 10, 16), cape.alias,
                                       cape.id);
                if (current_cape == cape.id)
                {
                    ui->capeCombo->setCurrentIndex(index);
                }
                continue;
            }
        }
        ui->capeCombo->addItem(cape.alias, cape.id);
        if (current_cape == cape.id)
        {
            ui->capeCombo->setCurrentIndex(index);
        }
    }
}

SkinUploadDialog::~SkinUploadDialog()
{
    delete ui;
}

#include "moc_SkinUploadDialog.cpp"
