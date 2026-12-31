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

#include <QDir>
#include <QString>
#include <QStringView>

#include <memory>

#include "Result.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "net/NetJob.h"
#include "tasks/SequentialTask.h"

#include "modplatform/ModIndex.h"
#include "minecraft/mod/tasks/LocalModUpdateTask.h"

class ModDownloadTask : public SequentialTask
{
    Q_OBJECT
public:
    explicit ModDownloadTask(const ModPlatform::IndexedPack& mod,
                             const ModPlatform::IndexedVersion& version,
                             ResourceFolderModel* mods,
                             bool indexed = true);
    [[nodiscard]] static Result<QString> resolveTargetPath(
        const QDir& target_dir, QStringView file_name) noexcept;
    const QString& getFilename() const
    {
        return m_mod_version.fileName;
    }
    const ModPlatform::IndexedPack& getPack() const
    {
        return m_mod;
    }
    const ModPlatform::IndexedVersion& getVersion() const
    {
        return m_mod_version;
    }
    bool isMultiStep() const override
    {
        return false;
    }
    bool reportsByteProgress() const override
    {
        return true;
    }
    bool wasCacheHit() const override;

protected:
    void executeTask() override;

private:
    ModPlatform::IndexedPack m_mod;
    ModPlatform::IndexedVersion m_mod_version;
    ResourceFolderModel* mods;

    QPointer<Net::Request> m_download;
    bool m_is_indexed = false;

    void downloadSucceeded();

    QString m_old_mod_name;
    QString m_old_mod_filename;

private Q_SLOTS:
    void hasOldMod(QString name, QString filename);
};
