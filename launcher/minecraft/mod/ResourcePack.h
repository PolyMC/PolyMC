// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (c) 2026 crueter <crueter@crueter.xyz>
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
 */

#pragma once

#include "Resource.h"

#include <QImage>
#include <QMutex>
#include <QMutexLocker>
#include <QPixmap>
#include <QPixmapCache>
#include <QSize>
#include <QString>

#include <utility>

class Version;

struct PackFormatVersions
{
    int m_major;
    int m_minor;
    const char* m_first;
    const char* m_last;
};

struct PackFormatTable
{
    const PackFormatVersions* m_rows;
    qsizetype m_count;
};

constexpr bool packFormatsAscend(const PackFormatVersions* rows,
                                 qsizetype count)
{
    bool ascending = true;
    for (qsizetype i = 1; i < count && ascending; ++i)
    {
        const PackFormatVersions& previous = rows[i - 1];
        const PackFormatVersions& current = rows[i];
        ascending = previous.m_major < current.m_major ||
                    (previous.m_major == current.m_major &&
                     previous.m_minor < current.m_minor);
    }
    return ascending;
}

class ResourcePack : public Resource
{
    Q_OBJECT
public:
    enum class Kind
    {
        Resource,
        Data,
        Texture,
    };

    using Ptr = unique_qobject_ptr<Resource>;

    explicit ResourcePack(Kind kind = Kind::Resource, QObject* parent = nullptr)
        : Resource(parent), m_kind(kind)
    {
    }
    explicit ResourcePack(const QFileInfo& file, Kind kind = Kind::Resource)
        : Resource(file), m_kind(kind)
    {
    }

    [[nodiscard]] Kind kind() const noexcept
    {
        return m_kind;
    }

    /** Gets the numerical ID of the pack format. */
    [[nodiscard]] int packFormat() const
    {
        QMutexLocker locker(&m_data_lock);
        return m_pack_format;
    }

    /** Get a human-readable display of the pack format. */
    [[nodiscard]] QString toString() const;

    /** Gets the lower and upper versions supported by the pack format. */
    [[nodiscard]] std::pair<Version, Version> compatibleVersions() const;

    [[nodiscard]] QString description() const override
    {
        QMutexLocker locker(&m_data_lock);
        return m_description;
    }

    [[nodiscard]] QPixmap image(QSize size) override;
    [[nodiscard]] bool usesColorCodedMetadata() const noexcept override
    {
        return true;
    }

    /** Thread-safe. */
    void setPackFormat(int format, std::pair<int, int> min,
                       std::pair<int, int> max);

    /** Thread-safe. */
    void setDescription(const QString& description);

    /** Thread-safe. */
    void setImage(QImage image);

    [[nodiscard]] std::pair<int, bool> compare(Resource const& other,
                                               SortType type) const override;
    [[nodiscard]] bool applyFilter(QRegularExpression filter) const override;

private:
    [[nodiscard]] PackFormatTable versionTable() const;

    Kind m_kind = Kind::Resource;
    mutable QMutex m_data_lock;

    int m_pack_format = 0;
    std::pair<int, int> m_min_format = {0, 0};
    std::pair<int, int> m_max_format = {0, 0};

    QString m_description;
    QImage m_pack_image;
    QPixmapCache::Key m_pack_image_cache_key;
};
