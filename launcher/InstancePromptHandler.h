// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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

#include <QList>
#include <QString>
#include <QStringList>

enum class ExistingInstanceAction
{
    CreateNew,
    UpdateExisting,
    Cancel,
};

enum class InstanceNameChange
{
    ShouldChange,
    ShouldKeep,
};

struct BlockedDownload
{
    QString name;
    QString folder;
    QString type;
    QString url;
};

class InstancePromptHandler
{
public:
    virtual ~InstancePromptHandler() = default;

    [[nodiscard]] virtual ExistingInstanceAction askExistingInstanceUpdate(
        const QString& version)
    {
        (void)version;
        return ExistingInstanceAction::CreateNew;
    }

    [[nodiscard]] virtual InstanceNameChange askChangeInstanceName(
        const QString& previous, const QString& updated)
    {
        (void)previous;
        (void)updated;
        return InstanceNameChange::ShouldKeep;
    }

    [[nodiscard]] virtual bool confirmMissingIndexFile()
    {
        return true;
    }

    [[nodiscard]] virtual bool confirmDangerousOverridePath(
        const QString& overridepath, const QString& stagingpath)
    {
        (void)overridepath;
        (void)stagingpath;
        return false;
    }

    [[nodiscard]] virtual bool confirmUntrustedMods(const QStringList& mods)
    {
        (void)mods;
        return true;
    }

    [[nodiscard]] virtual bool confirmNonModrinthDownloads(
        const QString& sourcename, bool isofficial, const QStringList& entries)
    {
        (void)sourcename;
        (void)isofficial;
        (void)entries;
        return true;
    }

    [[nodiscard]] virtual bool confirmBlockedDownloads(
        const QString& title, const QString& summary,
        const QList<BlockedDownload>& items)
    {
        (void)title;
        (void)summary;
        (void)items;
        return false;
    }

    virtual void notifyOptionalModsDisabled()
    {
    }
};
