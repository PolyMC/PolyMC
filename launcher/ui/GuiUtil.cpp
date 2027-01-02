// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Lenny McLennington <lenny@sneed.church>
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

#include "GuiUtil.h"

#include <QClipboard>
#include <QApplication>
#include <QFileDialog>
#include <QPainter>
#include <QPointer>
#include <QStandardPaths>
#include <QFileInfo>
#include <QSet>
#include <QMap>
#include <QList>
#include <QUrl>
#include <QMessageBox>
#include <memory>

#include "minecraft/auth/MinecraftAccount.h"
#include "net/FetchFlameAPIKey.h"
#include "ui/dialogs/ProgressDialog.h"
#include "ui/dialogs/CustomMessageBox.h"
#include "net/PasteUpload.h"

#include "Application.h"
#include <settings/SettingsObject.h>
#include <BuildConfig.h>

using namespace Qt::StringLiterals;

QPixmap GuiUtil::accountFacePixmap(const MinecraftAccount& account)
{
    const AccountData* data = account.accountData();
    if (!data)
    {
        return {};
    }
    QPixmap skin_texture;
    if (!skin_texture.loadFromData(data->minecraftProfile.skin.data, "PNG"))
    {
        return {};
    }
    QPixmap skin(8, 8);
    skin.fill(Qt::transparent);
    {
        QPainter painter(&skin);
        painter.drawPixmap(0, 0, skin_texture, 8, 8, 8, 8);
        painter.drawPixmap(0, 0, skin_texture, 40, 8, 8, 8);
    }
    return skin.scaled(64, 64, Qt::KeepAspectRatio);
}

QFont GuiUtil::consoleFont()
{
    const auto settings = APPLICATION->settings();
    const QString font_family = settings->get(u"ConsoleFont"_s).toString();
    bool conversion_ok = false;
    int font_size =
        settings->get(u"ConsoleFontSize"_s).toInt(&conversion_ok);
    if (!conversion_ok)
    {
        font_size = 11;
    }
    return QFont(font_family, font_size);
}

QString GuiUtil::fetchFlameKey(QWidget* parent)
{
    if (BuildConfig.FLAME_API_KEY_API_URL.empty())
    {
        return u""_s;
    }

    QPointer<QWidget> parent_guard(parent);
    QPointer<ProgressDialog> dialog = new ProgressDialog(parent);
    const auto flame_key_task = std::make_unique<FetchFlameAPIKey>();
    dialog->execWithTask(flame_key_task.get());
    delete dialog;
    if (parent && !parent_guard)
    {
        return QString();
    }

    if (!flame_key_task->wasSuccessful())
    {
        QString message =
            QObject::tr("Fetching the Curseforge API key failed. Reason: %1")
                .arg(flame_key_task->failReason());
        if (!(APPLICATION->capabilities() & Application::SupportsFlame))
        {
            message += u"\n\n"_s + QObject::tr(
                                    "Downloading Curseforge modpacks will not "
                                    "work unless you manually set a valid "
                                    "Curseforge Core API key in the settings.");
        }

        CustomMessageBox::selectable(
            parent, QObject::tr("Failed to fetch Curseforge API key."),
            message, QMessageBox::Critical)
            ->exec();
    }

    return flame_key_task->m_result;
}

QString GuiUtil::uploadPaste(const QString& text, QWidget* parent)
{
    QPointer<QWidget> parent_guard(parent);
    QPointer<ProgressDialog> dialog = new ProgressDialog(parent);
    const auto paste_type = static_cast<PasteUpload::PasteType>(
        APPLICATION->settings()->get(u"PastebinType"_s).toInt());
    const QString paste_custom_api_base =
        APPLICATION->settings()->get(u"PastebinCustomAPIBase"_s).toString();
    const auto paste =
        std::make_unique<PasteUpload>(text, paste_custom_api_base, paste_type);

    dialog->execWithTask(paste.get());
    delete dialog;
    if (parent && !parent_guard)
    {
        return QString();
    }
    if (!paste->wasSuccessful())
    {
        CustomMessageBox::selectable(parent, QObject::tr("Upload failed"),
                                     paste->failReason(), QMessageBox::Critical)
            ->exec();
        return QString();
    }

    const QString link = paste->pasteLink();
    setClipboardText(link);
    CustomMessageBox::selectable(
        parent, QObject::tr("Upload finished"),
        QObject::tr("The <a href=\"%1\">link to the uploaded log</a> has "
                    "been placed in your clipboard.")
            .arg(link.toHtmlEscaped()),
        QMessageBox::Information)
        ->exec();
    return link;
}

void GuiUtil::setClipboardText(const QString& text)
{
    QApplication::clipboard()->setText(text);
}

namespace
{
void addExistingLocation(QSet<QString>& locations,
                         QStandardPaths::StandardLocation kind)
{
    const QString location = QStandardPaths::writableLocation(kind);
    const QFileInfo file_info(location);
    if (!file_info.exists())
    {
        return;
    }
    locations.insert(location);
}
}  // namespace

static QStringList BrowseForFileInternal(const QString& context,
                                         const QString& caption,
                                         const QString& filter,
                                         const QString& path, QWidget* parent,
                                         bool single)
{
    static QMap<QString, QString> saved_paths;

    QFileDialog dialog(parent, caption);
    QSet<QString> locations;
    addExistingLocation(locations, QStandardPaths::DesktopLocation);
    addExistingLocation(locations, QStandardPaths::DocumentsLocation);
    addExistingLocation(locations, QStandardPaths::DownloadLocation);
    addExistingLocation(locations, QStandardPaths::HomeLocation);
    QList<QUrl> urls;
    for (const auto& location : locations)
    {
        urls.append(QUrl::fromLocalFile(location));
    }
    urls.append(QUrl::fromLocalFile(path));

    dialog.setFileMode(single ? QFileDialog::ExistingFile
                              : QFileDialog::ExistingFiles);
    dialog.setAcceptMode(QFileDialog::AcceptOpen);
    dialog.setNameFilter(filter);

    const QString path_to_open = saved_paths.value(context, path);
    if (!path_to_open.isEmpty())
    {
        const QFileInfo file_info(path_to_open);
        if (file_info.exists() && file_info.isDir())
        {
            dialog.setDirectory(file_info.absoluteFilePath());
        }
    }

    dialog.setSidebarUrls(urls);

    if (dialog.exec())
    {
        saved_paths[context] = dialog.directory().absolutePath();
        return dialog.selectedFiles();
    }
    saved_paths[context] = dialog.directory().absolutePath();
    return {};
}

QString GuiUtil::BrowseForFile(const QString& context, const QString& caption,
                               const QString& filter, const QString& path,
                               QWidget* parent)
{
    const QStringList result_list =
        BrowseForFileInternal(context, caption, filter, path, parent, true);
    if (!result_list.isEmpty())
    {
        return result_list[0];
    }
    return QString();
}

QStringList GuiUtil::BrowseForFiles(const QString& context,
                                    const QString& caption,
                                    const QString& filter, const QString& path,
                                    QWidget* parent)
{
    return BrowseForFileInternal(context, caption, filter, path, parent, false);
}
