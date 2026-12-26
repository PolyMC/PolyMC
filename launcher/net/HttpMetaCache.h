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

#pragma once

#include <QByteArray>
#include <QHash>
#include <QMap>
#include <QObject>
#include <QString>
#include <QTimer>

#include <array>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

class HttpMetaCache;

class MetaEntry
{
    friend class HttpMetaCache;
    friend struct MetaCacheCodec;

    struct PrivateTag
    {
        explicit PrivateTag() = default;
    };

public:
    explicit MetaEntry(PrivateTag) noexcept {}

    [[nodiscard]] bool isStale() const noexcept
    {
        return m_stale;
    }
    void setStale(bool value) noexcept
    {
        m_stale = value;
    }

    [[nodiscard]] QString getFullPath() const;

    [[nodiscard]] const QByteArray& getRemoteChangedTimestamp() const noexcept
    {
        return m_remote_changed_timestamp;
    }
    void setRemoteChangedTimestamp(QByteArray timestamp) noexcept
    {
        m_remote_changed_timestamp = std::move(timestamp);
    }
    void setLocalChangedTimestamp(qint64 timestamp) noexcept
    {
        m_local_changed_timestamp = timestamp;
    }
    [[nodiscard]] qint64 getLocalValidatedTimestamp() const noexcept
    {
        return m_local_validated_timestamp;
    }
    void setLocalValidatedTimestamp(qint64 timestamp) noexcept
    {
        m_local_validated_timestamp = timestamp;
    }

    [[nodiscard]] const QByteArray& getETag() const noexcept
    {
        return m_etag;
    }
    void setETag(QByteArray tag) noexcept
    {
        m_etag = std::move(tag);
    }

    [[nodiscard]] const QByteArray& getMD5Sum() const noexcept
    {
        return m_md5sum;
    }
    void setMD5Sum(QByteArray md5) noexcept
    {
        m_md5sum = std::move(md5);
    }

    /* Whether the entry expires after some time (false) or not (true). */
    void makeEternal(bool eternal) noexcept
    {
        m_is_eternal = eternal;
    }
    [[nodiscard]] bool isEternal() const noexcept
    {
        return m_is_eternal;
    }

    [[nodiscard]] qint64 getCurrentAge() const noexcept
    {
        return m_current_age;
    }
    void setCurrentAge(qint64 age) noexcept
    {
        m_current_age = age;
    }

    [[nodiscard]] qint64 getMaximumAge() const noexcept
    {
        return m_max_age;
    }
    void setMaximumAge(qint64 age) noexcept
    {
        m_max_age = age;
    }

    [[nodiscard]] bool isExpired(qint64 offset) const noexcept
    {
        return !m_is_eternal && (m_current_age >= m_max_age - offset);
    }

private:
    QString m_base_id;
    QString m_base_path;
    QString m_relative_path;
    QByteArray m_md5sum;
    QByteArray m_etag;
    QByteArray m_remote_changed_timestamp;  // RFC 2822 ASCII HTTP date

    qint64 m_local_changed_timestamp = 0;
    qint64 m_local_validated_timestamp = 0;
    qint64 m_current_age = 0;
    qint64 m_max_age = 0;
    bool m_is_eternal = false;
    bool m_stale = true;
};

using MetaEntryPtr = std::shared_ptr<MetaEntry>;

class HttpMetaCache : public QObject
{
    Q_OBJECT
public:
    // supply path to the cache index file
    explicit HttpMetaCache(const QString& path = QString());
    ~HttpMetaCache() override;

    // get the entry solely from the cache
    // you probably don't want this, unless you have some specific caching
    // needs.
    MetaEntryPtr getEntry(const QString& base, const QString& path) const;

    // get the entry from cache and verify that it isn't stale (within reason)
    MetaEntryPtr resolveEntry(const QString& base, QString path,
                              const QString& etag = QString());

    // add a previously resolved stale entry
    bool updateEntry(MetaEntryPtr entry);

    // evict selected entry from cache
    bool evictEntry(MetaEntryPtr entry);

    // clear all cached entries and files for a base
    void clearBase(const QString& base);

    void addBase(const QString& base, const QString& root);

    // (re)start a timer that calls SaveNow later.
    void SaveEventually();
    void Load();

    QString getBasePath(const QString& base) const;

public Q_SLOTS:
    void SaveNow();

private:
    friend struct MetaCacheCodec;

    struct ColdEntry
    {
        enum Flag : uint8_t
        {
            Eternal = 1U << 0,
            HasMd5 = 1U << 1
        };

        qint64 m_local_changed = 0;
        qint64 m_local_validated = 0;
        qint64 m_current_age = 0;
        qint64 m_max_age = 0;
        std::array<uint8_t, 16> m_md5{};
        uint32_t m_path_off = 0;
        uint32_t m_etag_off = 0;
        uint32_t m_remote_changed_off = 0;
        uint16_t m_path_len = 0;
        uint16_t m_etag_len = 0;
        uint16_t m_remote_changed_len = 0;
        uint8_t m_flags = 0;
    };

    struct EntryMap
    {
        QString m_base_path;
        std::vector<ColdEntry> m_cold;
        // Entries touched during this session (nullptr = tombstoned/evicted)
        mutable QHash<QString, MetaEntryPtr> m_active;
    };

    // create a new stale entry, given the parameters
    MetaEntryPtr staleEntry(const QString& base, const QString& path) const;

    std::string_view arenaSlice(uint32_t offset, uint16_t length) const noexcept;
    const ColdEntry* findCold(const EntryMap& group,
                              std::string_view path) const noexcept;
    MetaEntryPtr hydrateCold(const QString& base, const EntryMap& group,
                             const QString& path,
                             const ColdEntry& cold) const;

    std::vector<char> m_arena;
    QMap<QString, EntryMap> m_entries;
    QString m_index_file;
    QTimer m_save_batching_timer;
};
