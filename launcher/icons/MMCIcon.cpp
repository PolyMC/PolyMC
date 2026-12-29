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

#include "MMCIcon.h"

#include <QByteArrayView>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QImage>
#include <QImageReader>
#include <QPixmap>

using namespace Qt::StringLiterals;

namespace
{

bool looksLikeSvg(QByteArrayView header) noexcept
{
    if (header.startsWith("\xEF\xBB\xBF"))
    {
        header = header.sliced(3);
    }
    header = header.trimmed();
    return (header.size() >= 4 &&
            header.first(4).compare("<svg", Qt::CaseInsensitive) == 0) ||
           (header.size() >= 5 &&
            header.first(5).compare("<?xml", Qt::CaseInsensitive) == 0);
}

QByteArray fallbackFormatFromSuffix(const QString& path)
{
    const QString suffix = QFileInfo(path).suffix();
    if (suffix.compare("svg"_L1, Qt::CaseInsensitive) == 0 ||
        suffix.compare("svgz"_L1, Qt::CaseInsensitive) == 0)
    {
        return QByteArrayLiteral("svg");
    }
    if (suffix.compare("tga"_L1, Qt::CaseInsensitive) == 0)
    {
        return QByteArrayLiteral("tga");
    }
    if (suffix.compare("wbmp"_L1, Qt::CaseInsensitive) == 0)
    {
        return QByteArrayLiteral("wbmp");
    }
    if (suffix.compare("xpm"_L1, Qt::CaseInsensitive) == 0)
    {
        return QByteArrayLiteral("xpm");
    }
    return {};
}

}  // namespace

QByteArray sniffIconFormat(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return {};
    }
    char buf[64]{};
    const qint64 len = file.read(buf, sizeof(buf));
    if (len <= 0)
    {
        return {};
    }

    const QByteArrayView hdr(buf, static_cast<qsizetype>(len));
    if (hdr.startsWith("\x89PNG\r\n\x1a\n"))
    {
        return QByteArrayLiteral("png");
    }
    if (hdr.startsWith("\xFF\xD8\xFF"))
    {
        return QByteArrayLiteral("jpeg");
    }
    if (hdr.size() >= 12 && hdr.first(4) == "RIFF" &&
        hdr.sliced(8, 4) == "WEBP")
    {
        return QByteArrayLiteral("webp");
    }
    if (hdr.startsWith("GIF87a") || hdr.startsWith("GIF89a"))
    {
        return QByteArrayLiteral("gif");
    }
    if (hdr.startsWith(QByteArrayView("\x00\x00\x01\x00", 4)))
    {
        return QByteArrayLiteral("ico");
    }
    if (hdr.startsWith("BM"))
    {
        return QByteArrayLiteral("bmp");
    }
    if (hdr.startsWith(QByteArrayView("II\x2A\x00", 4)) ||
        hdr.startsWith(QByteArrayView("MM\x00\x2A", 4)))
    {
        return QByteArrayLiteral("tiff");
    }
    if (hdr.startsWith("icns"))
    {
        return QByteArrayLiteral("icns");
    }
    if (looksLikeSvg(hdr))
    {
        return QByteArrayLiteral("svg");
    }
    return fallbackFormatFromSuffix(path);
}

QIcon loadIconFromFile(const QString& path, const QByteArray& format)
{
    if (format == "svg")
    {
        if (path.endsWith(".svg"_L1, Qt::CaseInsensitive) ||
            path.endsWith(".svgz"_L1, Qt::CaseInsensitive))
        {
            return QIcon(path);
        }
        QImageReader reader(path, QByteArrayLiteral("svg"));
        QSize size = reader.size();
        if (size.isValid() && !size.isEmpty())
        {
            size.scale(256, 256, Qt::KeepAspectRatio);
            reader.setScaledSize(size);
        }
        else
        {
            reader.setScaledSize(QSize(256, 256));
        }
        const QImage img = reader.read();
        if (!img.isNull())
        {
            return QIcon(QPixmap::fromImage(img));
        }
        return {};
    }

    if (!format.isEmpty())
    {
        QImageReader reader(path, format);
        reader.setAutoTransform(true);
        if (format == "ico" && reader.imageCount() > 1)
        {
            QIcon icon;
            const int count = reader.imageCount();
            for (int i = 0; i < count; ++i)
            {
                const QImage img = reader.read();
                if (!img.isNull())
                {
                    icon.addPixmap(QPixmap::fromImage(img));
                }
                if (!reader.jumpToNextImage())
                {
                    break;
                }
            }
            if (!icon.isNull())
            {
                return icon;
            }
            return {};
        }
        const QImage img = reader.read();
        if (!img.isNull())
        {
            return QIcon(QPixmap::fromImage(img));
        }
        return {};
    }

    if (QFileInfo(path).suffix().isEmpty())
    {
        return {};
    }

    const QIcon fallback(path);
    if (fallback.availableSizes().isEmpty())
    {
        return {};
    }
    return fallback;
}

IconType operator--(IconType& type, int)
{
    const IconType previous = type;
    switch (type)
    {
        case IconType::Builtin:
            type = IconType::ToBeDeleted;
            break;
        case IconType::FileBased:
            type = IconType::Builtin;
            break;
        default:
            break;
    }
    return previous;
}

IconType MMCIcon::type() const
{
    return m_current_type;
}

QString MMCIcon::name() const
{
    if (m_name.size())
    {
        return m_name;
    }
    return m_key;
}

bool MMCIcon::has(IconType type) const
{
    return m_images[type].present();
}

QIcon MMCIcon::icon() const
{
    for (auto candidate = m_current_type; candidate != IconType::ToBeDeleted;
         candidate--)
    {
        const auto& image = m_images[candidate];
        if (!image.icon.isNull())
        {
            return image.icon;
        }
        if (!image.filename.isEmpty() && !image.m_load_failed)
        {
            QIcon loaded = loadIconFromFile(image.filename, image.m_format);
            if (!loaded.isNull())
            {
                image.icon = std::move(loaded);
                return image.icon;
            }
            image.m_load_failed = true;
        }
        if (!image.key.isEmpty())
        {
            // FIXME: inject this.
            return QIcon::fromTheme(image.key);
        }
    }
    return QIcon();
}

void MMCIcon::remove(IconType type)
{
    if (type >= IconType::ICONS_TOTAL)
    {
        return;
    }
    m_images[type].filename = QString();
    m_images[type].icon = QIcon();
    m_images[type].key = QString();
    m_images[type].m_format.clear();
    m_images[type].m_last_modified = 0;
    m_images[type].m_load_failed = false;
    if (type != m_current_type)
    {
        return;
    }
    for (auto candidate = IconType::FileBased;
         candidate != IconType::ToBeDeleted; candidate--)
    {
        if (m_images[candidate].present())
        {
            m_current_type = candidate;
            return;
        }
    }
    m_current_type = IconType::ToBeDeleted;
}

void MMCIcon::replace(IconType type, const QIcon& icon, const QString& path,
                      qint64 lastmodified)
{
    if (type > m_current_type || m_current_type == IconType::ToBeDeleted)
    {
        m_current_type = type;
    }
    m_images[type].icon = icon;
    m_images[type].filename = path;
    m_images[type].key = QString();
    m_images[type].m_format.clear();
    m_images[type].m_last_modified = lastmodified;
    m_images[type].m_load_failed = false;
}

void MMCIcon::replaceFile(IconType type, const QString& path,
                          const QByteArray& format, qint64 lastmodified)
{
    if (type > m_current_type || m_current_type == IconType::ToBeDeleted)
    {
        m_current_type = type;
    }
    m_images[type].icon = QIcon();
    m_images[type].filename = path;
    m_images[type].key = QString();
    m_images[type].m_format = format;
    m_images[type].m_last_modified = lastmodified;
    m_images[type].m_load_failed = false;
}

void MMCIcon::replace(IconType type, const QString& key)
{
    if (type > m_current_type || m_current_type == IconType::ToBeDeleted)
    {
        m_current_type = type;
    }
    m_images[type].icon = QIcon();
    m_images[type].filename = QString();
    m_images[type].key = key;
    m_images[type].m_format.clear();
    m_images[type].m_last_modified = 0;
    m_images[type].m_load_failed = false;
}

QString MMCIcon::getFilePath() const
{
    if (m_current_type == IconType::ToBeDeleted)
    {
        return QString();
    }
    return m_images[m_current_type].filename;
}

bool MMCIcon::isBuiltIn() const
{
    return m_current_type == IconType::Builtin;
}
