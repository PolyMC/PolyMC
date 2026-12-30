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

#include <minecraft/services/ProfileServices.h>
#include <tasks/SequentialTask.h>

#include "SkinUploadDialog.h"
#include "ui_SkinUploadDialog.h"
#include "ProgressDialog.h"
#include "CustomMessageBox.h"

using namespace Qt::StringLiterals;

void SkinUploadDialog::onButtonBoxAccepted()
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
            if (url_prefix_matcher.matchView(input).hasMatch())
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
            ProfileServiceAction::SkinModel model =
                ProfileServiceAction::SkinModel::Steve;
            if (ui->steveBtn->isChecked())
            {
                model = ProfileServiceAction::SkinModel::Steve;
            }
            else if (ui->alexBtn->isChecked())
            {
                model = ProfileServiceAction::SkinModel::Alex;
            }
            const auto skin_data = FS::read(file_name);
            if (!skin_data)
            {
                message = tr("Skin file could not be read!");
                break;
            }
            skin_upload.addTask(ProfileServiceAction::uploadSkin(
                m_acct->accessToken(), skin_data.value(), model));
        }

        const auto selected_cape = ui->capeCombo->currentData().toString();
        const bool cape_changed =
            selected_cape != m_acct->accountData()->minecraftProfile.currentCape;
        if (cape_changed)
        {
            skin_upload.addTask(ProfileServiceAction::changeCape(
                m_acct->accessToken(), selected_cape));
        }
        if (input.isEmpty() && !cape_changed)
        {
            accept();
            return;
        }
        if (progress.execWithTask(&skin_upload) != QDialog::Accepted)
        {
            const QString reason = skin_upload.failReason();
            message = reason.isEmpty()
                          ? tr("Failed to upload skin!")
                          : tr("Failed to upload skin: %1").arg(reason);
            break;
        }
        if (cape_changed)
        {
            m_acct->accountData()->minecraftProfile.currentCape = selected_cape;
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

void SkinUploadDialog::onSkinBrowseClicked()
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
    : QDialog(parent), m_acct(account), ui(std::make_unique<Ui::SkinUploadDialog>())
{
    ui->setupUi(this);
    connect(ui->buttonBox, &QDialogButtonBox::accepted, this,
            &SkinUploadDialog::onButtonBoxAccepted);
    connect(ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(ui->skinBrowseBtn, &QAbstractButton::clicked, this,
            &SkinUploadDialog::onSkinBrowseClicked);

    // FIXME: add a model for this, download/refresh the capes on demand
    const auto& profile = account->accountData()->minecraftProfile;
    int index = 0;
    ui->capeCombo->addItem(tr("No Cape"), QVariant());
    const auto& current_cape = profile.currentCape;
    if (current_cape.isEmpty())
    {
        ui->capeCombo->setCurrentIndex(index);
    }

    for (const auto& cape : profile.capes)
    {
        index++;
        if (!cape.data.isEmpty())
        {
            QPixmap cape_image;
            if (cape_image.loadFromData(cape.data, "PNG") &&
                cape_image.width() >= 11 && cape_image.height() >= 17)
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

SkinUploadDialog::~SkinUploadDialog() = default;

#include "moc_SkinUploadDialog.cpp"
