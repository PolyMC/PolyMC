// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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

#include "HttpMetaCache.h"
#include "Logging.h"
#include "Exception.h"
#include "FileSystem.h"
#include "Json.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

#include <QDebug>

#include <utility>

using namespace Qt::StringLiterals;

QString MetaEntry::getFullPath() const
{
    // FIXME: make local?
    return FS::pathCombine(basePath, relativePath);
}

HttpMetaCache::HttpMetaCache(const QString& path) : QObject(), m_index_file(path)
{
    saveBatchingTimer.setSingleShot(true);
    saveBatchingTimer.setTimerType(Qt::VeryCoarseTimer);

    connect(&saveBatchingTimer, &QTimer::timeout, this,
            &HttpMetaCache::SaveNow);
}

HttpMetaCache::~HttpMetaCache()
{
    saveBatchingTimer.stop();
    SaveNow();
}

MetaEntryPtr HttpMetaCache::getEntry(const QString& base,
                                     const QString& path) const
{
    // no base. no base path. can't store
    const auto base_it = m_entries.constFind(base);
    if (base_it == m_entries.cend())
    {
        // TODO: log problem
        return {};
    }

    const auto entry_it = base_it->entry_list.constFind(path);
    if (entry_it != base_it->entry_list.cend())
    {
        return entry_it.value();
    }

    return {};
}

MetaEntryPtr HttpMetaCache::resolveEntry(const QString& base, QString path,
                                         const QString& etag)
{
    // Resource paths are often built from data downloaded from elsewhere, so
    // make sure they can't leave the base folder
    if (!FS::isSafeRelativePath(path))
    {
        qCWarning(lcNet)
            << "Cache resource path" << path
            << "tries to leave its base folder, using a hashed name instead";
        path = u"invalid/"_s +
               QString::fromLatin1(
                   QCryptographicHash::hash(path.toUtf8(),
                                            QCryptographicHash::Sha1)
                       .toHex());
    }

    auto entry = getEntry(base, path);
    // it's not present? generate a default stale entry
    if (!entry)
    {
        return staleEntry(base, path);
    }

    auto& selected_base = m_entries[base];
    const QString real_path = FS::pathCombine(selected_base.base_path, path);
    const QFileInfo file_info(real_path);

    bool fresh = false;
    do
    {
        // is the file really there? if not -> stale
        if (!file_info.isFile() || !file_info.isReadable())
        {
            break;
        }

        if (!etag.isEmpty() && etag != entry->etag)
        {
            break;
        }

        // if the file changed, check md5sum
        const qint64 file_last_changed =
            file_info.lastModified().toUTC().toMSecsSinceEpoch();
        if (file_last_changed != entry->local_changed_timestamp)
        {
            QFile input(real_path);
            if (!input.open(QIODevice::ReadOnly))
            {
                break;
            }
            QCryptographicHash hash(QCryptographicHash::Md5);
            if (!hash.addData(&input))
            {
                break;
            }
            const QString md5sum = QString::fromLatin1(hash.result().toHex());
            if (entry->md5sum != md5sum)
            {
                break;
            }

            // md5sums matched... keep entry and save the new state to file
            entry->local_changed_timestamp = file_last_changed;
            SaveEventually();
        }

        // Mark expired entries stale while keeping validators for HTTP 304
        const auto current_time = QDateTime::currentSecsSinceEpoch();
        const qint64 validated_time = entry->local_validated_timestamp > 0
                                          ? entry->local_validated_timestamp
                                          : (file_last_changed / 1000);
        if (entry->isExpired(current_time - validated_time))
        {
            qCDebug(lcNet) << "Cache entry expired, marking stale for revalidation:"
                     << path;
            entry->basePath = getBasePath(base);
            entry->stale = true;
            return entry;
        }

        fresh = true;
    } while (0);

    if (!fresh)
    {
        selected_base.entry_list.remove(path);
        return staleEntry(base, path);
    }

    // entry passed all the checks we cared about.
    entry->basePath = getBasePath(base);
    return entry;
}

bool HttpMetaCache::updateEntry(MetaEntryPtr entry)
{
    if (!m_entries.contains(entry->baseId))
    {
        qCCritical(lcNet) << "Cannot add entry with unknown base: "
                    << entry->baseId.toLocal8Bit();
        return false;
    }

    if (entry->stale)
    {
        qCCritical(lcNet) << "Cannot add stale entry: "
                    << entry->getFullPath().toLocal8Bit();
        return false;
    }

    m_entries[entry->baseId].entry_list[entry->relativePath] = entry;
    SaveEventually();

    return true;
}

bool HttpMetaCache::evictEntry(MetaEntryPtr entry)
{
    if (!entry)
    {
        return false;
    }

    entry->stale = true;
    SaveEventually();
    return true;
}

MetaEntryPtr HttpMetaCache::staleEntry(const QString& base,
                                       const QString& path) const
{
    auto* entry = new MetaEntry();
    entry->baseId = base;
    entry->basePath = getBasePath(base);
    entry->relativePath = path;
    entry->stale = true;

    return MetaEntryPtr(entry);
}

void HttpMetaCache::addBase(const QString& base, const QString& root)
{
    // TODO: report error
    if (m_entries.contains(base))
    {
        return;
    }

    // TODO: check if the base path is valid
    EntryMap entry_map;
    entry_map.base_path = root;
    m_entries[base] = entry_map;
}

QString HttpMetaCache::getBasePath(const QString& base) const
{
    const auto it = m_entries.constFind(base);
    if (it != m_entries.cend())
    {
        return it->base_path;
    }

    return {};
}

void HttpMetaCache::Load()
{
    if (m_index_file.isNull())
    {
        return;
    }

    QFile index(m_index_file);
    if (!index.open(QIODevice::ReadOnly))
    {
        return;
    }

    const QJsonDocument json = QJsonDocument::fromJson(index.readAll());

    // A damaged index (for example after a crash while saving it) just means
    // starting with an empty cache. Nothing catches exceptions at startup, so
    // don't use Json::requireObject() here.
    if (!json.isObject())
    {
        qCWarning(lcNet) << "The cache index" << m_index_file
                   << "is damaged, ignoring it";
        return;
    }
    const auto root = json.object();

    // check file version first
    const auto version = Json::ensureString(root, "version");
    if (version != "1"_L1)
    {
        return;
    }

    // read the entry array
    const auto entries = Json::ensureArray(root, "entries");
    for (const auto element : entries)
    {
        const auto element_object = Json::ensureObject(element);
        const auto base = Json::ensureString(element_object, "base");
        if (!m_entries.contains(base))
        {
            continue;
        }

        auto& entry_map = m_entries[base];

        const QString relative_path =
            Json::ensureString(element_object, "path");
        if (!FS::isSafeRelativePath(relative_path))
        {
            qCWarning(lcNet) << "Ignoring unsafe cached path in metacache index:"
                       << relative_path;
            continue;
        }

        auto* entry = new MetaEntry();
        entry->baseId = base;
        entry->basePath = entry_map.base_path;
        entry->relativePath = relative_path;
        entry->md5sum = Json::ensureString(element_object, "md5sum");
        entry->etag = Json::ensureString(element_object, "etag");
        entry->local_changed_timestamp =
            Json::ensureDouble(element_object, "last_changed_timestamp");
        entry->local_validated_timestamp =
            Json::ensureDouble(element_object, "last_validated_timestamp", 0);
        entry->remote_changed_timestamp =
            Json::ensureString(element_object, "remote_changed_timestamp");

        entry->makeEternal(
            Json::ensureBoolean(element_object, "eternal", false));
        if (!entry->isEternal())
        {
            entry->current_age =
                Json::ensureDouble(element_object, "current_age");
            entry->max_age = Json::ensureDouble(element_object, "max_age");
        }

        // presumed innocent until closer examination
        entry->stale = false;

        entry_map.entry_list[entry->relativePath] = MetaEntryPtr(entry);
    }
}

void HttpMetaCache::SaveEventually()
{
    // reset the save timer
    saveBatchingTimer.start(30000);
}

void HttpMetaCache::SaveNow()
{
    if (m_index_file.isNull())
    {
        return;
    }

    qCDebug(lcNet) << "[HttpMetaCache]" << "Saving metacache with" << m_entries.size()
             << "entries";

    QJsonObject toplevel;
    Json::writeString(toplevel, u"version"_s, u"1"_s);

    QJsonArray entries_array;
    for (const auto& group : std::as_const(m_entries))
    {
        for (const auto& entry : std::as_const(group.entry_list))
        {
            // do not save stale entries. they are dead.
            if (entry->stale)
            {
                continue;
            }

            QJsonObject entry_object;
            Json::writeString(entry_object, u"base"_s, entry->baseId);
            Json::writeString(entry_object, u"path"_s, entry->relativePath);
            Json::writeString(entry_object, u"md5sum"_s, entry->md5sum);
            Json::writeString(entry_object, u"etag"_s, entry->etag);
            entry_object.insert(
                u"last_changed_timestamp"_s,
                QJsonValue(double(entry->local_changed_timestamp)));
            entry_object.insert(
                u"last_validated_timestamp"_s,
                QJsonValue(double(entry->local_validated_timestamp)));
            Json::writeString(entry_object, u"remote_changed_timestamp"_s,
                              entry->remote_changed_timestamp);
            if (entry->isEternal())
            {
                entry_object.insert(u"eternal"_s, true);
            }
            else
            {
                entry_object.insert(u"current_age"_s,
                                    QJsonValue(double(entry->current_age)));
                entry_object.insert(u"max_age"_s,
                                    QJsonValue(double(entry->max_age)));
            }
            entries_array.append(entry_object);
        }
    }
    toplevel.insert(u"entries"_s, entries_array);

    try
    {
        Json::write(toplevel, m_index_file);
    }
    catch (const Exception& e)
    {
        qCWarning(lcNet) << e.what();
    }
}

#include "moc_HttpMetaCache.cpp"
