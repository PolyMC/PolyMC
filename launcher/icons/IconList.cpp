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

#include "IconList.h"
#include "Logging.h"
#include <FileSystem.h>
#include <QMap>
#include <QFile>
#include <QFileInfo>
#include <QMimeData>
#include <QUrl>
#include <QFileSystemWatcher>
#include <QSet>
#include <QDebug>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

#define MAX_SIZE 1024

namespace
{
bool iconKeyLess(const MMCIcon& first, const MMCIcon& second)
{
    return first.m_key.localeAwareCompare(second.m_key) < 0;
}

bool isSupportedIconSuffix(const QString& suffix)
{
    const QString lower = suffix.toLower();
    return lower == QLatin1String("jpeg") || lower == QLatin1String("png") ||
           lower == QLatin1String("jpg") || lower == QLatin1String("ico") ||
           lower == QLatin1String("svg") || lower == QLatin1String("gif");
}

QString keyFromFileInfo(const QFileInfo& file)
{
    // The icon doesn't have a known image suffix, but it can have other dots in
    // the name, so preserve the full filename as the key
    if (!isSupportedIconSuffix(file.suffix()))
    {
        return file.fileName();
    }
    return file.completeBaseName();
}
}  // namespace

IconList::IconList(const QStringList& builtinPaths, QString path,
                   QObject* parent)
    : QAbstractListModel(parent)
{
    QSet<QString> builtinNames;

    // add builtin icons
    for (auto& builtinPath : builtinPaths)
    {
        QDir instance_icons(builtinPath);
        auto file_info_list =
            instance_icons.entryInfoList(QDir::Files, QDir::Name);
        for (const auto& file_info : std::as_const(file_info_list))
        {
            builtinNames.insert(file_info.completeBaseName());
        }
    }
    for (auto& builtinName : builtinNames)
    {
        addThemeIcon(builtinName);
    }

    m_watcher = new QFileSystemWatcher(this);
    is_watching = false;
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this,
            &IconList::directoryChanged);
    connect(m_watcher, &QFileSystemWatcher::fileChanged, this,
            &IconList::fileChanged);

    directoryChanged(path);
}

void IconList::sortIconList()
{
    qCDebug(lcLauncher) << "Sorting icon list...";
    Q_EMIT layoutAboutToBeChanged();
    const auto persistent = persistentIndexList();
    QList<QPair<QModelIndex, QString>> oldKeys;
    oldKeys.reserve(persistent.size());
    for (const auto& idx : persistent)
    {
        if (idx.isValid() && idx.row() >= 0 && idx.row() < icons.size())
        {
            oldKeys.append({idx, icons[idx.row()].m_key});
        }
    }
    std::sort(icons.begin(), icons.end(), iconKeyLess);
    reindex();
    QModelIndexList from;
    QModelIndexList to;
    from.reserve(oldKeys.size());
    to.reserve(oldKeys.size());
    for (const auto& entry : std::as_const(oldKeys))
    {
        from.append(entry.first);
        int newRow = name_index.value(entry.second, -1);
        to.append(newRow >= 0 ? index(newRow, entry.first.column())
                              : QModelIndex());
    }
    if (!from.isEmpty())
    {
        changePersistentIndexList(from, to);
    }
    Q_EMIT layoutChanged();
}

void IconList::directoryChanged(const QString& path)
{
    QDir new_dir(path);
    if (m_dir.absolutePath() != new_dir.absolutePath())
    {
        m_dir.setPath(path);
        m_dir.refresh();
        if (is_watching)
        {
            stopWatching();
        }
        startWatching();
    }
    if (!m_dir.exists())
    {
        if (!FS::ensureFolderPathExists(m_dir.absolutePath()))
        {
            return;
        }
    }
    m_dir.refresh();
    auto new_list = m_dir.entryList(QDir::Files, QDir::Name);
    for (auto it = new_list.begin(); it != new_list.end(); it++)
    {
        QString& foo = (*it);
        foo = m_dir.filePath(foo);
    }
    QSet<QString> new_set(new_list.begin(), new_list.end());
    QList<QString> current_list;
    for (auto& it : icons)
    {
        if (!it.has(IconType::FileBased))
        {
            continue;
        }
        current_list.push_back(it.m_images[IconType::FileBased].filename);
    }
    QSet<QString> current_set(current_list.begin(), current_list.end());

    QSet<QString> to_remove = current_set;
    to_remove -= new_set;

    QSet<QString> to_add = new_set;
    to_add -= current_set;

    for (const auto& remove : std::as_const(to_remove))
    {
        qCDebug(lcLauncher) << "Removing " << remove;
        QFileInfo rmfile(remove);
        QString key = keyFromFileInfo(rmfile);

        int idx = getIconIndex(key);
        if (idx == -1)
        {
            continue;
        }
        icons[idx].remove(IconType::FileBased);
        if (icons[idx].type() == IconType::ToBeDeleted)
        {
            beginRemoveRows(QModelIndex(), idx, idx);
            icons.remove(idx);
            reindex();
            endRemoveRows();
        }
        else
        {
            dataChanged(index(idx), index(idx));
        }
        m_watcher->removePath(remove);
        Q_EMIT iconUpdated(key);
    }

    for (const auto& add : std::as_const(to_add))
    {
        qCDebug(lcLauncher) << "Adding " << add;

        QFileInfo addfile(add);
        QString key = keyFromFileInfo(addfile);

        if (addIcon(key, QString(), addfile.filePath(), IconType::FileBased))
        {
            m_watcher->addPath(add);
            Q_EMIT iconUpdated(key);
        }
    }

    sortIconList();
}

void IconList::fileChanged(const QString& path)
{
    qCDebug(lcLauncher) << "Checking " << path;
    QFileInfo checkfile(path);
    if (!checkfile.exists())
    {
        return;
    }
    QString key = keyFromFileInfo(checkfile);
    int idx = getIconIndex(key);
    if (idx == -1)
    {
        return;
    }
    QIcon icon(path);
    if (!icon.availableSizes().size())
    {
        return;
    }

    icons[idx].m_images[IconType::FileBased].icon = icon;
    dataChanged(index(idx), index(idx));
    Q_EMIT iconUpdated(key);
}

void IconList::SettingChanged(const Setting& setting, const QVariant& value)
{
    if (setting.id() != "IconsDir"_L1)
    {
        return;
    }

    directoryChanged(value.toString());
}

void IconList::startWatching()
{
    auto abs_path = m_dir.absolutePath();
    FS::ensureFolderPathExists(abs_path);
    is_watching = m_watcher->addPath(abs_path);
    if (is_watching)
    {
        qCDebug(lcLauncher) << "Started watching " << abs_path;
    }
    else
    {
        qCDebug(lcLauncher) << "Failed to start watching " << abs_path;
    }
}

void IconList::stopWatching()
{
    m_watcher->removePaths(m_watcher->files());
    m_watcher->removePaths(m_watcher->directories());
    is_watching = false;
}

QStringList IconList::mimeTypes() const
{
    QStringList types;
    types << u"text/uri-list"_s;
    return types;
}
Qt::DropActions IconList::supportedDropActions() const
{
    return Qt::CopyAction;
}

bool IconList::dropMimeData(const QMimeData* data, Qt::DropAction action,
                            int /*row*/, int /*column*/,
                            const QModelIndex& /*parent*/)
{
    if (action == Qt::IgnoreAction)
    {
        return true;
    }
    // check if the action is supported
    if (!data || !(action & supportedDropActions()))
    {
        return false;
    }

    // files dropped from outside?
    if (data->hasUrls())
    {
        auto urls = data->urls();
        QStringList iconFiles;
        for (const auto& url : std::as_const(urls))
        {
            // only local files may be dropped...
            if (!url.isLocalFile())
            {
                continue;
            }
            iconFiles += url.toLocalFile();
        }
        installIcons(iconFiles);
        return true;
    }
    return false;
}

Qt::ItemFlags IconList::flags(const QModelIndex& index) const
{
    return Qt::ItemIsDropEnabled | QAbstractListModel::flags(index);
}

QVariant IconList::data(const QModelIndex& index, int role) const
{
    if (!index.isValid())
    {
        return QVariant();
    }

    int row = index.row();

    if (row < 0 || row >= icons.size())
    {
        return QVariant();
    }

    switch (role)
    {
        case Qt::DecorationRole:
            return icons[row].icon();
        case Qt::DisplayRole:
            return icons[row].name();
        case Qt::UserRole:
            return icons[row].m_key;
        default:
            return QVariant();
    }
}

int IconList::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : icons.size();
}

void IconList::installIcons(const QStringList& iconFiles)
{
    FS::ensureFolderPathExists(getDirectory());
    for (const QString& file : iconFiles)
    {
        QFileInfo fileinfo(file);
        if (!fileinfo.isReadable() || !fileinfo.isFile())
        {
            continue;
        }
        if (!isSupportedIconSuffix(fileinfo.suffix()))
        {
            continue;
        }
        QString target = FS::pathCombine(getDirectory(), fileinfo.fileName());

        if (!QFile::copy(file, target))
        {
            continue;
        }
    }
}

void IconList::installIcon(const QString& file, const QString& name)
{
    QFileInfo fileinfo(file);
    if (!fileinfo.isReadable() || !fileinfo.isFile())
    {
        return;
    }
    if (!FS::isSafeFileName(name))
    {
        qCWarning(lcLauncher) << "Refusing to install icon with unsafe name:" << name;
        return;
    }

    FS::ensureFolderPathExists(getDirectory());
    QString target = FS::pathCombine(getDirectory(), name);

    QFile::copy(file, target);
}

bool IconList::iconFileExists(const QString& key) const
{
    auto iconEntry = icon(key);
    if (!iconEntry)
    {
        return false;
    }
    return iconEntry->has(IconType::FileBased);
}

const MMCIcon* IconList::icon(const QString& key) const
{
    int iconIdx = getIconIndex(key);
    if (iconIdx == -1)
    {
        return nullptr;
    }
    return &icons[iconIdx];
}

bool IconList::deleteIcon(const QString& key)
{
    int iconIdx = getIconIndex(key);
    if (iconIdx == -1)
    {
        return false;
    }
    auto& iconEntry = icons[iconIdx];
    if (iconEntry.has(IconType::FileBased))
    {
        return QFile::remove(iconEntry.m_images[IconType::FileBased].filename);
    }
    return false;
}

bool IconList::addThemeIcon(const QString& key)
{
    auto iter = name_index.find(key);
    if (iter != name_index.end())
    {
        auto& oldOne = icons[*iter];
        oldOne.replace(Builtin, key);
        dataChanged(index(*iter), index(*iter));
        return true;
    }
    else
    {
        // add a new icon
        beginInsertRows(QModelIndex(), icons.size(), icons.size());
        {
            MMCIcon mmc_icon;
            mmc_icon.m_name = key;
            mmc_icon.m_key = key;
            mmc_icon.replace(Builtin, key);
            icons.push_back(mmc_icon);
            name_index[key] = icons.size() - 1;
        }
        endInsertRows();
        return true;
    }
}

bool IconList::addIcon(const QString& key, const QString& name,
                       const QString& path, const IconType type)
{
    // replace the icon even? is the input valid?
    QIcon icon(path);
    if (icon.isNull())
    {
        return false;
    }
    auto iter = name_index.find(key);
    if (iter != name_index.end())
    {
        auto& oldOne = icons[*iter];
        oldOne.replace(type, icon, path);
        dataChanged(index(*iter), index(*iter));
        return true;
    }
    else
    {
        // add a new icon
        beginInsertRows(QModelIndex(), icons.size(), icons.size());
        {
            MMCIcon mmc_icon;
            mmc_icon.m_name = name;
            mmc_icon.m_key = key;
            mmc_icon.replace(type, icon, path);
            icons.push_back(mmc_icon);
            name_index[key] = icons.size() - 1;
        }
        endInsertRows();
        return true;
    }
}

void IconList::saveIcon(const QString& key, const QString& path,
                        const char* format) const
{
    auto icon = getIcon(key);
    auto pixmap = icon.pixmap(128, 128);
    pixmap.save(path, format);
}

void IconList::reindex()
{
    name_index.clear();
    int i = 0;
    for (auto& iter : icons)
    {
        name_index[iter.m_key] = i;
        i++;
    }
}

QIcon IconList::getIcon(const QString& key) const
{
    int icon_index = getIconIndex(key);

    if (icon_index != -1)
    {
        return icons[icon_index].icon();
    }

    // Fallback for icons that don't exist.
    icon_index = getIconIndex(u"grass"_s);

    if (icon_index != -1)
    {
        return icons[icon_index].icon();
    }
    return QIcon();
}

int IconList::getIconIndex(const QString& key) const
{
    auto iter = name_index.find(key == "default"_L1 ? u"grass"_s : key);
    if (iter != name_index.end())
    {
        return *iter;
    }

    return -1;
}

QString IconList::getDirectory() const
{
    return m_dir.absolutePath();
}

// #include "IconList.moc"

#include "moc_IconList.cpp"
