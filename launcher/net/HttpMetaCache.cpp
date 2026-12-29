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
#include "FileSystem.h"
#include "Logging.h"
#include "MetaCacheStore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QFileInfo>

#include <utility>

using namespace Qt::StringLiterals;

QString MetaEntry::getFullPath() const
{
    return FS::pathCombine(m_base_path, m_relative_path);
}

HttpMetaCache::HttpMetaCache(const QString& path)
    : QObject(),
      m_store(std::make_unique<MetaCacheStore>()),
      m_index_file(path)
{
    m_save_batching_timer.setSingleShot(true);
    m_save_batching_timer.setTimerType(Qt::VeryCoarseTimer);

    connect(&m_save_batching_timer, &QTimer::timeout, this,
            &HttpMetaCache::SaveNow);
}

HttpMetaCache::~HttpMetaCache()
{
    m_save_batching_timer.stop();
    if (m_dirty)
    {
        SaveNow();
    }
}

MetaEntryPtr HttpMetaCache::getEntry(const QString& base,
                                     const QString& path) const
{
    return m_store->get(base, path);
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
    if (!entry)
    {
        return staleEntry(base, path);
    }

    const QString base_path = m_store->basePath(base);
    const QString real_path = FS::pathCombine(base_path, path);
    const QFileInfo file_info(real_path);

    bool fresh = false;
    do
    {
        if (!file_info.isFile() || !file_info.isReadable())
        {
            break;
        }

        if (!etag.isEmpty() && etag.toLatin1() != entry->m_etag)
        {
            break;
        }

        const qint64 file_last_changed =
            file_info.lastModified().toUTC().toMSecsSinceEpoch();
        if (file_last_changed != entry->m_local_changed_timestamp)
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
            if (entry->m_md5sum != hash.result().toHex())
            {
                break;
            }

            // md5sums matched... keep entry and save the new state to file
            entry->m_local_changed_timestamp = file_last_changed;
            SaveEventually();
        }

        // Mark expired entries stale while keeping validators for HTTP 304
        const auto current_time = QDateTime::currentSecsSinceEpoch();
        const qint64 validated_time = entry->m_local_validated_timestamp > 0
                                          ? entry->m_local_validated_timestamp
                                          : (file_last_changed / 1000);
        if (entry->isExpired(current_time - validated_time))
        {
            qCDebug(lcNet)
                << "Cache entry expired, marking stale for revalidation:"
                << path;
            entry->m_base_path = base_path;
            entry->m_stale = true;
            return entry;
        }

        fresh = true;
    } while (0);

    if (!fresh)
    {
        m_store->disown(base, path);
        return staleEntry(base, path);
    }

    entry->m_base_path = base_path;
    return entry;
}

bool HttpMetaCache::updateEntry(MetaEntryPtr entry)
{
    if (!m_store->hasBase(entry->m_base_id))
    {
        qCCritical(lcNet) << "Cannot add entry with unknown base: "
                          << entry->m_base_id.toLocal8Bit();
        return false;
    }

    if (entry->m_stale)
    {
        qCCritical(lcNet) << "Cannot add stale entry: "
                          << entry->getFullPath().toLocal8Bit();
        return false;
    }

    const QString base = entry->m_base_id;
    const QString path = entry->m_relative_path;
    m_store->put(base, path, std::move(entry));
    SaveEventually();

    return true;
}

bool HttpMetaCache::evictEntry(MetaEntryPtr entry)
{
    if (!entry)
    {
        return false;
    }

    entry->m_stale = true;
    SaveEventually();
    return true;
}

void HttpMetaCache::clearBase(const QString& base)
{
    QString base_path;
    if (!m_store->clearBase(base, base_path))
    {
        return;
    }

    if (!base_path.isEmpty())
    {
        FS::deletePath(base_path);
        FS::ensureFolderPathExists(base_path);
    }
    SaveNow();
}

MetaEntryPtr HttpMetaCache::staleEntry(const QString& base,
                                       const QString& path) const
{
    auto entry = std::make_shared<MetaEntry>(MetaEntry::PrivateTag{});
    entry->m_base_id = base;
    entry->m_base_path = getBasePath(base);
    entry->m_relative_path = path;
    entry->m_stale = true;

    return entry;
}

void HttpMetaCache::addBase(const QString& base, const QString& root)
{
    m_store->addBase(base, root);
}

QString HttpMetaCache::getBasePath(const QString& base) const
{
    return m_store->basePath(base);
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

    const QByteArray raw = index.readAll();
    index.close();

    const auto status = m_store->load(raw);
    if (status == MetaCacheStore::LoadStatus::Migrated)
    {
        SaveEventually();
    }
    else if (status == MetaCacheStore::LoadStatus::Damaged)
    {
        qCWarning(lcNet) << "The cache index" << m_index_file
                         << "is damaged, ignoring it";
    }
    else if (status == MetaCacheStore::LoadStatus::UnsupportedVersion)
    {
        qCWarning(lcNet) << "The cache index" << m_index_file
                         << "uses an unsupported format version, ignoring it";
    }
}

void HttpMetaCache::SaveEventually()
{
    if (m_read_only)
    {
        return;
    }
    m_dirty = true;
    m_save_batching_timer.start(30000);
}

void HttpMetaCache::SaveNow()
{
    m_save_batching_timer.stop();
    if (m_read_only || m_index_file.isNull())
    {
        m_dirty = false;
        return;
    }

    qsizetype base_count = 0;
    size_t entry_count = 0;
    const QByteArray out = m_store->serialize(base_count, entry_count);

    qCDebug(lcNet) << "[HttpMetaCache] Saving metacache with" << base_count
                   << "bases (" << entry_count << "entries)";

    if (const auto res = FS::write(m_index_file, out); !res)
    {
        qCWarning(lcNet) << res.error();
        return;
    }
    m_dirty = false;
}

#include "moc_HttpMetaCache.cpp"
