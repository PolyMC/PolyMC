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

QString MetaEntry::getFullPath()
{
    // FIXME: make local?
    return FS::pathCombine(basePath, relativePath);
}

HttpMetaCache::HttpMetaCache(QString path) : QObject(), m_index_file(path)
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

MetaEntryPtr HttpMetaCache::getEntry(QString base, QString resource_path)
{
    // no base. no base path. can't store
    if (!m_entries.contains(base))
    {
        // TODO: log problem
        return {};
    }

    EntryMap& map = m_entries[base];
    if (map.entry_list.contains(resource_path))
    {
        return map.entry_list[resource_path];
    }

    return {};
}

MetaEntryPtr HttpMetaCache::resolveEntry(QString base, QString resource_path,
                                         QString expected_etag)
{
    // Resource paths are often built from data downloaded from elsewhere, so
    // make sure they can't leave the base folder
    if (!FS::isSafeRelativePath(resource_path))
    {
        qCWarning(lcNet)
            << "Cache resource path" << resource_path
            << "tries to leave its base folder, using a hashed name instead";
        resource_path =
            u"invalid/"_s +
            QString::fromLatin1(
                QCryptographicHash::hash(resource_path.toUtf8(),
                                         QCryptographicHash::Sha1)
                    .toHex());
    }

    auto entry = getEntry(base, resource_path);
    // it's not present? generate a default stale entry
    if (!entry)
    {
        return staleEntry(base, resource_path);
    }

    auto& selected_base = m_entries[base];
    QString real_path = FS::pathCombine(selected_base.base_path, resource_path);
    QFileInfo finfo(real_path);

    bool fresh = false;
    do
    {
        // is the file really there? if not -> stale
        if (!finfo.isFile() || !finfo.isReadable())
        {
            break;
        }

        if (!expected_etag.isEmpty() && expected_etag != entry->etag)
        {
            break;
        }

        // if the file changed, check md5sum
        qint64 file_last_changed =
            finfo.lastModified().toUTC().toMSecsSinceEpoch();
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
            QString md5sum = QString::fromLatin1(hash.result().toHex());
            if (entry->md5sum != md5sum)
            {
                break;
            }

            // md5sums matched... keep entry and save the new state to file
            entry->local_changed_timestamp = file_last_changed;
            SaveEventually();
        }

        // Mark expired entries stale while keeping validators for HTTP 304
        auto current_time = QDateTime::currentSecsSinceEpoch();
        const qint64 validated_time = entry->local_validated_timestamp > 0
                                          ? entry->local_validated_timestamp
                                          : (file_last_changed / 1000);
        if (entry->isExpired(current_time - validated_time))
        {
            qCDebug(lcNet) << "Cache entry expired, marking stale for revalidation:"
                     << resource_path;
            entry->basePath = getBasePath(base);
            entry->stale = true;
            return entry;
        }

        fresh = true;
    } while (0);

    if (!fresh)
    {
        selected_base.entry_list.remove(resource_path);
        return staleEntry(base, resource_path);
    }

    // entry passed all the checks we cared about.
    entry->basePath = getBasePath(base);
    return entry;
}

bool HttpMetaCache::updateEntry(MetaEntryPtr stale_entry)
{
    if (!m_entries.contains(stale_entry->baseId))
    {
        qCCritical(lcNet) << "Cannot add entry with unknown base: "
                    << stale_entry->baseId.toLocal8Bit();
        return false;
    }

    if (stale_entry->stale)
    {
        qCCritical(lcNet) << "Cannot add stale entry: "
                    << stale_entry->getFullPath().toLocal8Bit();
        return false;
    }

    m_entries[stale_entry->baseId].entry_list[stale_entry->relativePath] =
        stale_entry;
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

MetaEntryPtr HttpMetaCache::staleEntry(QString base, QString resource_path)
{
    auto foo = new MetaEntry();
    foo->baseId = base;
    foo->basePath = getBasePath(base);
    foo->relativePath = resource_path;
    foo->stale = true;

    return MetaEntryPtr(foo);
}

void HttpMetaCache::addBase(QString base, QString base_root)
{
    // TODO: report error
    if (m_entries.contains(base))
    {
        return;
    }

    // TODO: check if the base path is valid
    EntryMap foo;
    foo.base_path = base_root;
    m_entries[base] = foo;
}

QString HttpMetaCache::getBasePath(QString base)
{
    if (m_entries.contains(base))
    {
        return m_entries[base].base_path;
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

    QJsonDocument json = QJsonDocument::fromJson(index.readAll());

    // A damaged index (for example after a crash while saving it) just means
    // starting with an empty cache. Nothing catches exceptions at startup, so
    // don't use Json::requireObject() here.
    if (!json.isObject())
    {
        qCWarning(lcNet) << "The cache index" << m_index_file
                   << "is damaged, ignoring it";
        return;
    }
    auto root = json.object();

    // check file version first
    auto version_val = Json::ensureString(root, "version");
    if (version_val != "1"_L1)
    {
        return;
    }

    // read the entry array
    auto array = Json::ensureArray(root, "entries");
    for (auto element : std::as_const(array))
    {
        auto element_obj = Json::ensureObject(element);
        auto base = Json::ensureString(element_obj, "base");
        if (!m_entries.contains(base))
        {
            continue;
        }

        auto& entrymap = m_entries[base];

        const QString rel_path = Json::ensureString(element_obj, "path");
        if (!FS::isSafeRelativePath(rel_path))
        {
            qCWarning(lcNet) << "Ignoring unsafe cached path in metacache index:"
                       << rel_path;
            continue;
        }

        auto foo = new MetaEntry();
        foo->baseId = base;
        foo->basePath = entrymap.base_path;
        foo->relativePath = rel_path;
        foo->md5sum = Json::ensureString(element_obj, "md5sum");
        foo->etag = Json::ensureString(element_obj, "etag");
        foo->local_changed_timestamp =
            Json::ensureDouble(element_obj, "last_changed_timestamp");
        foo->local_validated_timestamp =
            Json::ensureDouble(element_obj, "last_validated_timestamp", 0);
        foo->remote_changed_timestamp =
            Json::ensureString(element_obj, "remote_changed_timestamp");

        foo->makeEternal(Json::ensureBoolean(element_obj, "eternal", false));
        if (!foo->isEternal())
        {
            foo->current_age = Json::ensureDouble(element_obj, "current_age");
            foo->max_age = Json::ensureDouble(element_obj, "max_age");
        }

        // presumed innocent until closer examination
        foo->stale = false;

        entrymap.entry_list[foo->relativePath] = MetaEntryPtr(foo);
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

    QJsonArray entriesArr;
    for (const auto& group : std::as_const(m_entries))
    {
        for (const auto& entry : std::as_const(group.entry_list))
        {
            // do not save stale entries. they are dead.
            if (entry->stale)
            {
                continue;
            }

            QJsonObject entryObj;
            Json::writeString(entryObj, u"base"_s, entry->baseId);
            Json::writeString(entryObj, u"path"_s, entry->relativePath);
            Json::writeString(entryObj, u"md5sum"_s, entry->md5sum);
            Json::writeString(entryObj, u"etag"_s, entry->etag);
            entryObj.insert(u"last_changed_timestamp"_s,
                            QJsonValue(double(entry->local_changed_timestamp)));
            entryObj.insert(
                u"last_validated_timestamp"_s,
                QJsonValue(double(entry->local_validated_timestamp)));
            Json::writeString(entryObj, u"remote_changed_timestamp"_s,
                              entry->remote_changed_timestamp);
            if (entry->isEternal())
            {
                entryObj.insert(u"eternal"_s, true);
            }
            else
            {
                entryObj.insert(u"current_age"_s,
                                QJsonValue(double(entry->current_age)));
                entryObj.insert(u"max_age"_s, QJsonValue(double(entry->max_age)));
            }
            entriesArr.append(entryObj);
        }
    }
    toplevel.insert(u"entries"_s, entriesArr);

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
