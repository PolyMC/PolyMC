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

#include "Mod.h"
#include "Logging.h"

#include <QDebug>
#include <QDir>
#include <QString>
#include <QRegularExpression>

#include "MetadataHandler.h"
#include "Version.h"

using namespace Qt::StringLiterals;

Mod::Mod(const QFileInfo& file) : Resource(file), m_local_details()
{
    m_enabled = (file.suffix() != "disabled"_L1);
}

Mod::Mod(const QDir& dir, const Metadata::ModStruct& metadata)
    : Resource(dir, metadata), m_local_details()
{
    m_enabled = (m_file_info.suffix() != "disabled"_L1);
}

std::pair<int, bool> Mod::compare(const Resource& other, SortType type) const
{
    const auto* other_mod = qobject_cast<const Mod*>(&other);
    if (!other_mod)
    {
        return Resource::compare(other, type);
    }

    switch (type)
    {
        case SortType::PROVIDER:
            return Resource::compare(other, type);
        default:
        case SortType::ENABLED:
        case SortType::NAME:
        case SortType::DO_UPDATES:
        case SortType::DATE:
        {
            const auto result = Resource::compare(other, type);
            if (result.first != 0)
            {
                return result;
            }
            // FIXME: Determine if this is a legitimate fallthrough
            [[fallthrough]];
        }
        case SortType::VERSION:
        {
            const auto this_version = Version(version());
            const auto other_version = Version(other_mod->version());
            if (this_version > other_version)
            {
                return {1, type == SortType::VERSION};
            }
            if (this_version < other_version)
            {
                return {-1, type == SortType::VERSION};
            }
        }
    }
    return {0, false};
}

bool Mod::applyFilter(QRegularExpression filter) const
{
    if (filter.matchView(description()).hasMatch())
    {
        return true;
    }

    const auto author_list = authors();
    for (const auto& author : author_list)
    {
        if (filter.matchView(author).hasMatch())
        {
            return true;
        }
    }

    return Resource::applyFilter(filter);
}

const ModDetails& Mod::details() const
{
    return m_local_details;
}

QString Mod::name() const
{
    const QString& details_name = details().name;
    if (!details_name.isEmpty())
    {
        return details_name;
    }

    return Resource::name();
}

QString Mod::version() const
{
    return details().version;
}

QString Mod::homeurl() const
{
    return details().homeurl;
}

QString Mod::description() const
{
    return details().description;
}

QStringList Mod::authors() const
{
    return details().authors;
}

void Mod::finishResolvingWithDetails(ModDetails&& details)
{
    m_is_resolving = false;
    m_is_resolved = true;

    std::shared_ptr<Metadata::ModStruct> resolved_metadata = details.metadata;
    if (details.status != ModStatus::Unknown)
    {
        setStatus(details.status);
    }

    m_local_details = std::move(details);
    if (resolved_metadata)
    {
        setMetadata(std::move(resolved_metadata));
    }
}

#include "moc_Mod.cpp"
