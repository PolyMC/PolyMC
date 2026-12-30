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
 */

#pragma once

#include <pmc/Result.h>
#include "modplatform/ModIndex.h"

#include <QString>
#include <QUrl>
#include <QVariant>
#include <optional>

class QDir;

namespace Packwiz
{

[[nodiscard]] Result<QString> getRealIndexName(const QDir& dir,
                                               const QString& filename,
                                               bool match = false);

class V1
{
public:
    struct Mod
    {
        QString slug{};
        QString name{};
        QString filename{};
        // FIXME: make side an enum
        QString side{QStringLiteral("both")};

        // [download]
        QString mode{};
        QUrl url{};
        QString hash_format{};
        QString hash{};

        // [update]
        ModPlatform::Provider provider{};
        QVariant file_id{};
        QVariant project_id{};
        // Modrinth-compatible source, empty for official Modrinth
        QString api_url{};
        QString do_updates{QStringLiteral("true")};

    public:
        // This is a totally heuristic, but should work for now.
        bool isValid() const
        {
            return !slug.isEmpty() && !project_id.isNull();
        }
        bool hasDoUpdates() const
        {
            return !do_updates.isNull();
        }

        // Different providers can use different names for the same thing
        // Modrinth-specific
        QVariant& mod_id()
        {
            return project_id;
        }
        const QVariant& mod_id() const
        {
            return project_id;
        }
        QVariant& version()
        {
            return file_id;
        }
        const QVariant& version() const
        {
            return file_id;
        }
    };

    /* Generates the object representing the information in a mod.pw.toml file
     * via its common representation in the launcher, when downloading mods.
     * */
    [[nodiscard]] static Result<Mod> createModFormat(
        const QDir& dir, const ModPlatform::IndexedPack& pack,
        const ModPlatform::IndexedVersion& version);

    /* Updates the mod index for the provided mod.
     * This creates a new index if one does not exist already
     * TODO: Ask the user if they want to override, and delete the old mod's
     * files, or keep the old one.
     * */
    [[nodiscard]] static Result<> updateModIndex(const QDir& dir,
                                                 const Mod& mod);

    /* Deletes the metadata for the mod with the given slug. If the metadata
     * doesn't exist, it does nothing. */
    [[nodiscard]] static Result<> deleteModIndex(const QDir& dir,
                                                 const QString& slug);

    /* Gets the metadata for a mod with a particular file name. */
    [[nodiscard]] static Result<Mod> getIndexForMod(const QDir& dir,
                                                    const QString& slug);

    /* Finds metadata for a mod with a particular project ID.
     * Returns std::nullopt if no matching metadata entry exists. */
    [[nodiscard]] static std::optional<Mod> getIndexForMod(const QDir& dir,
                                                           const QVariant& id);
};

}  // namespace Packwiz
