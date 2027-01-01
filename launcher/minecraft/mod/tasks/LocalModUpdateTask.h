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

#include <QDir>
#include <QString>

#include <optional>

#include "QObjectPtr.h"
#include "minecraft/mod/MetadataHandler.h"
#include "modplatform/ModIndex.h"
#include "tasks/Task.h"

class LocalModUpdateTask : public Task
{
    Q_OBJECT
public:
    using Ptr = unique_qobject_ptr<LocalModUpdateTask>;

    explicit LocalModUpdateTask(QDir dir, ModPlatform::IndexedPack mod,
                                ModPlatform::IndexedVersion version);

    [[nodiscard]] static std::optional<Metadata::ModStruct> findExisting(
        const QDir& dir, const ModPlatform::IndexedPack& mod);

    bool canAbort() const override
    {
        return true;
    }
    bool abort() override;

protected Q_SLOTS:
    //! Entry point for tasks.
    void executeTask() override;

Q_SIGNALS:
    void hasOldMod(QString name, QString filename);

private:
    QDir m_index_dir;
    ModPlatform::IndexedPack m_mod;
    ModPlatform::IndexedVersion m_mod_version;
};
