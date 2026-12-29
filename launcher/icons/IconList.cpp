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
#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHash>
#include <QMap>
#include <QMimeData>
#include <QSet>
#include <QUrl>
#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
bool iconKeyLess(const MMCIcon& first, const MMCIcon& second)
{
    return first.m_key.localeAwareCompare(second.m_key) < 0;
}

bool isSupportedIconSuffix(QStringView suffix) noexcept
{
    return suffix.compare("jpeg"_L1, Qt::CaseInsensitive) == 0 ||
           suffix.compare("png"_L1, Qt::CaseInsensitive) == 0 ||
           suffix.compare("jpg"_L1, Qt::CaseInsensitive) == 0 ||
           suffix.compare("ico"_L1, Qt::CaseInsensitive) == 0 ||
           suffix.compare("svg"_L1, Qt::CaseInsensitive) == 0 ||
           suffix.compare("gif"_L1, Qt::CaseInsensitive) == 0 ||
           suffix.compare("webp"_L1, Qt::CaseInsensitive) == 0;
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

IconList::IconList(const QStringList& builtins, const QString& path,
                   QObject* parent, bool read_only)
    : QAbstractListModel(parent), m_read_only(read_only)
{
    QSet<QString> builtin_names;

    // add builtin icons
    for (const auto& builtin_path : builtins)
    {
        const QDir instance_icons(builtin_path);
        const auto file_info_list =
            instance_icons.entryInfoList(QDir::Files, QDir::Name);
        for (const auto& file_info : file_info_list)
        {
            builtin_names.insert(file_info.completeBaseName());
        }
    }

    icons.reserve(builtin_names.size());
    for (const auto& builtin_name : std::as_const(builtin_names))
    {
        MMCIcon mmc_icon;
        mmc_icon.m_name = builtin_name;
        mmc_icon.m_key = builtin_name;
        mmc_icon.replace(Builtin, builtin_name);
        name_index[builtin_name] = static_cast<int>(icons.size());
        icons.push_back(std::move(mmc_icon));
    }

    m_dir.setPath(path);
    if (m_dir.exists() ||
        (!m_read_only && FS::ensureFolderPathExists(m_dir.absolutePath())))
    {
        const auto file_infos = m_dir.entryInfoList(QDir::Files, QDir::Name);
        icons.reserve(icons.size() + file_infos.size());
        for (const auto& file_info : file_infos)
        {
            loadFileIcon(file_info, false);
        }
    }

    std::sort(icons.begin(), icons.end(), iconKeyLess);
    reindex();

    m_watcher = new QFileSystemWatcher(this);
    is_watching = false;
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this,
            &IconList::directoryChanged);
    if (!m_read_only)
    {
        startWatching();
    }
}

void IconList::sortIconList()
{
    qCDebug(lcLauncher) << "Sorting icon list...";
    Q_EMIT layoutAboutToBeChanged();
    const auto persistent = persistentIndexList();
    QList<QPair<QModelIndex, QString>> old_keys;
    old_keys.reserve(persistent.size());
    for (const auto& persistent_index : persistent)
    {
        if (persistent_index.isValid() && persistent_index.row() >= 0 &&
            persistent_index.row() < icons.size())
        {
            old_keys.append(
                {persistent_index, icons[persistent_index.row()].m_key});
        }
    }
    std::sort(icons.begin(), icons.end(), iconKeyLess);
    reindex();
    QModelIndexList from;
    QModelIndexList to;
    from.reserve(old_keys.size());
    to.reserve(old_keys.size());
    for (const auto& entry : std::as_const(old_keys))
    {
        from.append(entry.first);
        const int new_row = name_index.value(entry.second, -1);
        to.append(new_row >= 0 ? index(new_row, entry.first.column())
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
    const QDir new_dir(path);
    if (m_dir.absolutePath() != new_dir.absolutePath())
    {
        m_dir.setPath(path);
        m_dir.refresh();
        if (is_watching)
        {
            stopWatching();
        }
        if (!m_read_only)
        {
            startWatching();
        }
    }
    if (!m_dir.exists())
    {
        if (m_read_only || !FS::ensureFolderPathExists(m_dir.absolutePath()))
        {
            return;
        }
    }
    m_dir.refresh();
    const auto new_files = m_dir.entryInfoList(QDir::Files, QDir::Name);
    QHash<QString, QFileInfo> new_map;
    new_map.reserve(new_files.size());
    for (const auto& file_info : new_files)
    {
        new_map.insert(file_info.filePath(), file_info);
    }

    QSet<QString> current_set;
    QStringList modified_paths;
    for (const auto& entry : std::as_const(icons))
    {
        if (!entry.has(IconType::FileBased))
        {
            continue;
        }
        const auto& image = entry.m_images[IconType::FileBased];
        current_set.insert(image.filename);
        const auto found = new_map.constFind(image.filename);
        if (found != new_map.constEnd() &&
            found->lastModified().toMSecsSinceEpoch() != image.m_last_modified)
        {
            modified_paths.append(image.filename);
        }
    }

    bool structure_changed = false;
    for (const auto& removed_path : std::as_const(current_set))
    {
        if (new_map.contains(removed_path))
        {
            continue;
        }
        qCDebug(lcLauncher) << "Removing " << removed_path;
        const QFileInfo removed_file(removed_path);
        const QString key = keyFromFileInfo(removed_file);

        const int icon_index = getIconIndex(key);
        if (icon_index == -1)
        {
            continue;
        }
        icons[icon_index].remove(IconType::FileBased);
        if (icons[icon_index].type() == IconType::ToBeDeleted)
        {
            beginRemoveRows(QModelIndex(), icon_index, icon_index);
            icons.remove(icon_index);
            reindex();
            endRemoveRows();
            structure_changed = true;
        }
        else
        {
            Q_EMIT dataChanged(index(icon_index), index(icon_index));
        }
        Q_EMIT iconUpdated(key);
    }

    for (const auto& modified_path : std::as_const(modified_paths))
    {
        qCDebug(lcLauncher) << "Reloading " << modified_path;
        const QFileInfo& modified_file = new_map.value(modified_path);
        const QString key = keyFromFileInfo(modified_file);
        if (loadFileIcon(modified_file, true))
        {
            Q_EMIT iconUpdated(key);
        }
    }

    for (const auto& file_info : new_files)
    {
        const QString added_path = file_info.filePath();
        if (current_set.contains(added_path))
        {
            continue;
        }
        qCDebug(lcLauncher) << "Adding " << added_path;
        const QString key = keyFromFileInfo(file_info);
        if (loadFileIcon(file_info, true))
        {
            structure_changed = true;
            Q_EMIT iconUpdated(key);
        }
    }

    if (structure_changed)
    {
        sortIconList();
    }
}

void IconList::startWatching()
{
    if (m_read_only)
    {
        return;
    }
    const QString absolute_path = m_dir.absolutePath();
    FS::ensureFolderPathExists(absolute_path);
    is_watching = m_watcher->addPath(absolute_path);
    if (is_watching)
    {
        qCDebug(lcLauncher) << "Started watching " << absolute_path;
    }
    else
    {
        qCDebug(lcLauncher) << "Failed to start watching " << absolute_path;
    }
}

void IconList::stopWatching()
{
    const QStringList dirs = m_watcher->directories();
    if (!dirs.isEmpty())
    {
        m_watcher->removePaths(dirs);
    }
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
        const auto urls = data->urls();
        QStringList icon_files;
        for (const auto& url : urls)
        {
            // only local files may be dropped...
            if (!url.isLocalFile())
            {
                continue;
            }
            icon_files += url.toLocalFile();
        }
        installIcons(icon_files);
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

    const int row = index.row();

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

void IconList::installIcons(const QStringList& files)
{
    FS::ensureFolderPathExists(getDirectory());
    for (const QString& file : files)
    {
        const QFileInfo file_info(file);
        if (!file_info.isReadable() || !file_info.isFile())
        {
            continue;
        }
        if (!isSupportedIconSuffix(file_info.suffix()))
        {
            continue;
        }
        const QString target =
            FS::pathCombine(getDirectory(), file_info.fileName());

        if (!QFile::copy(file, target))
        {
            continue;
        }
    }
}

void IconList::installIcon(const QString& file, const QString& name)
{
    const QFileInfo file_info(file);
    if (!file_info.isReadable() || !file_info.isFile())
    {
        return;
    }
    if (!FS::isSafeFileName(name))
    {
        qCWarning(lcLauncher)
            << "Refusing to install icon with unsafe name:" << name;
        return;
    }

    FS::ensureFolderPathExists(getDirectory());
    const QString target = FS::pathCombine(getDirectory(), name);

    QFile::copy(file, target);
}

bool IconList::iconFileExists(const QString& key) const
{
    const auto* icon_entry = icon(key);
    if (!icon_entry)
    {
        return false;
    }
    return icon_entry->has(IconType::FileBased);
}

const MMCIcon* IconList::icon(const QString& key) const
{
    const int icon_index = getIconIndex(key);
    if (icon_index == -1)
    {
        return nullptr;
    }
    return &icons[icon_index];
}

bool IconList::deleteIcon(const QString& key)
{
    const int icon_index = getIconIndex(key);
    if (icon_index == -1)
    {
        return false;
    }
    const auto& icon_entry = icons[icon_index];
    if (icon_entry.has(IconType::FileBased))
    {
        return QFile::remove(icon_entry.m_images[IconType::FileBased].filename);
    }
    return false;
}

bool IconList::loadFileIcon(const QFileInfo& file, bool notify)
{
    const QString path = file.filePath();
    const QString key = keyFromFileInfo(file);
    const qint64 mtime = file.lastModified().toMSecsSinceEpoch();

    // Sniff magic bytes to validate and record the format lazily without
    // waking up QMimeDatabase or decoding icons that are never displayed.
    const QByteArray format = sniffIconFormat(path);
    QIcon eager_icon;
    if (format.isEmpty())
    {
        if (!file.isFile() || file.size() <= 0)
        {
            return false;
        }
        eager_icon = loadIconFromFile(path, format);
        if (eager_icon.isNull())
        {
            return false;
        }
    }

    const auto iter = name_index.constFind(key);
    if (iter != name_index.constEnd())
    {
        auto& existing_icon = icons[*iter];
        if (!format.isEmpty())
        {
            existing_icon.replaceFile(IconType::FileBased, path, format, mtime);
        }
        else
        {
            existing_icon.replace(IconType::FileBased, eager_icon, path, mtime);
        }
        if (notify)
        {
            Q_EMIT dataChanged(index(*iter), index(*iter));
        }
        return true;
    }

    const int insert_row = static_cast<int>(icons.size());
    if (notify)
    {
        beginInsertRows(QModelIndex(), insert_row, insert_row);
    }
    MMCIcon mmc_icon;
    mmc_icon.m_key = key;
    if (!format.isEmpty())
    {
        mmc_icon.replaceFile(IconType::FileBased, path, format, mtime);
    }
    else
    {
        mmc_icon.replace(IconType::FileBased, eager_icon, path, mtime);
    }
    icons.push_back(std::move(mmc_icon));
    name_index[key] = insert_row;
    if (notify)
    {
        endInsertRows();
    }
    return true;
}

void IconList::saveIcon(const QString& key, const QString& path,
                        const char* format) const
{
    const auto saved_icon = getIcon(key);
    const auto pixmap = saved_icon.pixmap(128, 128);
    pixmap.save(path, format);
}

void IconList::reindex()
{
    name_index.clear();
    int i = 0;
    for (const auto& entry : std::as_const(icons))
    {
        name_index[entry.m_key] = i;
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
    const auto iter = name_index.find(key == "default"_L1 ? u"grass"_s : key);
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
