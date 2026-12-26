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
#include "modplatform/ModIndex.h"
#include "modplatform/modrinth/ModrinthSource.h"

using namespace Qt::StringLiterals;

namespace
{
ModPlatform::ProviderCapabilities g_mod_provider_capabilities;
}  // namespace

Mod::Mod(const QFileInfo& file) : Resource(file), m_local_details()
{
    m_enabled = (file.suffix() != "disabled"_L1);
}

Mod::Mod(const QDir& dir, const Metadata::ModStruct& metadata)
    : Mod(dir.absoluteFilePath(metadata.filename))
{
    m_name = metadata.name;
    m_local_details.metadata = std::make_shared<Metadata::ModStruct>(metadata);
}

void Mod::setStatus(ModStatus status)
{
    m_local_details.status = status;
}
void Mod::setMetadata(std::shared_ptr<Metadata::ModStruct>&& metadata)
{
    if (status() == ModStatus::NoMetadata)
    {
        setStatus(ModStatus::Installed);
    }

    m_local_details.metadata = std::move(metadata);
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
        {
            const int compare_result = QString::compare(
                provider(), other_mod->provider(), Qt::CaseInsensitive);
            if (compare_result != 0)
            {
                return {compare_result, true};
            }
            // Mods from the same place are in name order
            return {Resource::compare(other, SortType::NAME).first, false};
        }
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

bool Mod::destroy(QDir& dir, bool preserve)
{
    if (!preserve)
    {
        qCDebug(lcMinecraft)
            << u"Destroying metadata for '%1' on purpose"_s.arg(name());

        if (metadata())
        {
            Metadata::remove(dir, metadata()->slug);
        }
        else
        {
            Metadata::remove(dir, name());
        }
    }

    return Resource::destroy();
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

    if (metadata())
    {
        return metadata()->name;
    }

    return m_name;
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

ModStatus Mod::status() const
{
    return details().status;
}

QString Mod::provider() const
{
    const auto mod_metadata = metadata();
    if (!mod_metadata)
    {
        return {};
    }
    if (mod_metadata->provider != ModPlatform::Provider::MODRINTH)
    {
        return g_mod_provider_capabilities.readableName(mod_metadata->provider);
    }

    auto source = Modrinth::findSource(mod_metadata->api_url);
    if (!source)
    {
        // A source that was removed is still named by its host
        source = Modrinth::Source();
        source->api_url = mod_metadata->api_url;
    }
    return source->displayName();
}

std::shared_ptr<Metadata::ModStruct> Mod::metadata()
{
    return m_local_details.metadata;
}

const std::shared_ptr<Metadata::ModStruct> Mod::metadata() const
{
    return m_local_details.metadata;
}

void Mod::finishResolvingWithDetails(ModDetails&& details)
{
    m_is_resolving = false;
    m_is_resolved = true;

    std::shared_ptr<Metadata::ModStruct> resolved_metadata = details.metadata;
    if (details.status == ModStatus::Unknown)
    {
        details.status = m_local_details.status;
    }

    m_local_details = std::move(details);
    if (resolved_metadata)
    {
        setMetadata(std::move(resolved_metadata));
    }
}

#include "moc_Mod.cpp"
