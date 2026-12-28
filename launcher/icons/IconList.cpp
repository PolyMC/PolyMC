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
#include "IconUtils.h"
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

bool isSupportedIconSuffix(QStringView suffix) noexcept
{
    return suffix.compare("jpeg"_L1, Qt::CaseInsensitive) == 0 ||
           suffix.compare("png"_L1, Qt::CaseInsensitive) == 0 ||
           suffix.compare("jpg"_L1, Qt::CaseInsensitive) == 0 ||
           suffix.compare("ico"_L1, Qt::CaseInsensitive) == 0 ||
           suffix.compare("svg"_L1, Qt::CaseInsensitive) == 0 ||
           suffix.compare("gif"_L1, Qt::CaseInsensitive) == 0;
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
                   QObject* parent)
    : QAbstractListModel(parent)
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
    for (const auto& builtin_name : std::as_const(builtin_names))
    {
        addThemeIcon(builtin_name);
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
    const auto new_files = m_dir.entryList(QDir::Files, QDir::Name);
    QSet<QString> new_set;
    new_set.reserve(new_files.size());
    for (const auto& file_name : new_files)
    {
        new_set.insert(m_dir.filePath(file_name));
    }

    QSet<QString> current_set;
    for (const auto& entry : std::as_const(icons))
    {
        if (!entry.has(IconType::FileBased))
        {
            continue;
        }
        current_set.insert(entry.m_images[IconType::FileBased].filename);
    }

    QSet<QString> to_remove = current_set;
    to_remove -= new_set;

    QSet<QString> to_add = new_set;
    to_add -= current_set;

    for (const auto& removed_path : std::as_const(to_remove))
    {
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
        }
        else
        {
            dataChanged(index(icon_index), index(icon_index));
        }
        m_watcher->removePath(removed_path);
        Q_EMIT iconUpdated(key);
    }

    for (const auto& added_path : std::as_const(to_add))
    {
        qCDebug(lcLauncher) << "Adding " << added_path;

        const QFileInfo added_file(added_path);
        const QString key = keyFromFileInfo(added_file);

        if (addIcon(key, QString(), added_file.filePath(), IconType::FileBased))
        {
            m_watcher->addPath(added_path);
            Q_EMIT iconUpdated(key);
        }
    }

    sortIconList();
}

void IconList::fileChanged(const QString& path)
{
    qCDebug(lcLauncher) << "Checking " << path;
    const QFileInfo check_file(path);
    if (!check_file.exists())
    {
        return;
    }
    const QString key = keyFromFileInfo(check_file);
    const int icon_index = getIconIndex(key);
    if (icon_index == -1)
    {
        return;
    }
    const QByteArray format = sniffIconFormat(path);
    const QIcon loaded_icon = loadIconFromFile(path, format);
    if (loaded_icon.isNull())
    {
        return;
    }

    auto& image = icons[icon_index].m_images[IconType::FileBased];
    image.icon = loaded_icon;
    image.m_format = format;
    image.m_load_failed = false;
    dataChanged(index(icon_index), index(icon_index));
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
        qCWarning(lcLauncher) << "Refusing to install icon with unsafe name:" << name;
        return;
    }

    FS::ensureFolderPathExists(getDirectory());
    const QString target = FS::pathCombine(getDirectory(), name);

    QFile::copy(file, target);
}

QString IconList::importIcon(const QString& file)
{
    const QFileInfo file_info(file);
    const QString base_key = file_info.completeBaseName();
    const auto content = FS::read(file);
    if (!content)
    {
        return base_key;
    }

    QString key = base_key;
    for (int number = 2;; ++number)
    {
        // Looks at the folder too, because the list is updated later
        const QString existing = IconUtils::findBestIconIn(getDirectory(), key);
        if (existing.isEmpty())
        {
            if (!icon(key))
            {
                break;
            }
        }
        else
        {
            const auto existing_content = FS::read(existing);
            if (existing_content && existing_content.value() == content.value())
            {
                return key;
            }
        }
        key = u"%1_%2"_s.arg(base_key).arg(number);
    }

    installIcon(file, u"%1.%2"_s.arg(key, file_info.suffix()));
    return key;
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

bool IconList::addThemeIcon(const QString& key)
{
    const auto iter = name_index.constFind(key);
    if (iter != name_index.constEnd())
    {
        auto& existing_icon = icons[*iter];
        existing_icon.replace(Builtin, key);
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
    // Sniff magic bytes to validate and record the format lazily without
    // waking up QMimeDatabase or decoding icons that are never displayed.
    const QByteArray format = sniffIconFormat(path);
    QIcon eager_icon;
    if (format.isEmpty())
    {
        const QFileInfo info(path);
        if (!info.isFile() || info.size() <= 0)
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
            existing_icon.replaceFile(type, path, format);
        }
        else
        {
            existing_icon.replace(type, eager_icon, path);
        }
        dataChanged(index(*iter), index(*iter));
        return true;
    }

    // add a new icon
    beginInsertRows(QModelIndex(), icons.size(), icons.size());
    {
        MMCIcon mmc_icon;
        mmc_icon.m_name = name;
        mmc_icon.m_key = key;
        if (!format.isEmpty())
        {
            mmc_icon.replaceFile(type, path, format);
        }
        else
        {
            mmc_icon.replace(type, eager_icon, path);
        }
        icons.push_back(mmc_icon);
        name_index[key] = icons.size() - 1;
    }
    endInsertRows();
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
