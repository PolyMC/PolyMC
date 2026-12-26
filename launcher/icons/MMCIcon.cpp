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
#include <QIcon>

IconType operator--(IconType& type, int)
{
    const IconType previous = type;
    switch (type)
    {
        case IconType::Builtin:
            type = IconType::ToBeDeleted;
            break;
        case IconType::Transient:
            type = IconType::Builtin;
            break;
        case IconType::FileBased:
            type = IconType::Transient;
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
    if (m_current_type == IconType::ToBeDeleted)
    {
        return QIcon();
    }
    const auto& current_icon = m_images[m_current_type].icon;
    if (!current_icon.isNull())
    {
        return current_icon;
    }
    // FIXME: inject this.
    return QIcon::fromTheme(m_images[m_current_type].key);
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

void MMCIcon::replace(IconType type, const QIcon& icon, const QString& path)
{
    if (type > m_current_type || m_current_type == IconType::ToBeDeleted)
    {
        m_current_type = type;
    }
    m_images[type].icon = icon;
    m_images[type].filename = path;
    m_images[type].key = QString();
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
