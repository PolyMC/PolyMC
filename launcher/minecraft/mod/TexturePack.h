// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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

class Version;

class TexturePack : public Resource
{
    Q_OBJECT
public:
    using Ptr = unique_qobject_ptr<Resource>;

    TexturePack(QObject* parent = nullptr) : Resource(parent)
    {
    }
    TexturePack(QFileInfo file) : Resource(file)
    {
    }

    /** Gets the description of the texture pack. */
    [[nodiscard]] QString description() const override
    {
        QMutexLocker locker(&m_data_lock);
        return m_description;
    }

    /** Gets the image of the texture pack, converted to a QPixmap for drawing,
     * and scaled to size. */
    [[nodiscard]] QPixmap image(QSize size) override;
    [[nodiscard]] bool usesColorCodedMetadata() const noexcept override
    {
        return true;
    }

    /** Thread-safe. */
    void setDescription(const QString& description);

    /** Thread-safe. */
    void setImage(QImage image);

protected:
    mutable QMutex m_data_lock;

    /** The texture pack's description, as defined in the pack.txt file.
     */
    QString m_description;

    QImage m_pack_image;
    QPixmapCache::Key m_pack_image_cache_key;
};
