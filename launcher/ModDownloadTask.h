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
#include <QPointer>
#include <QString>
#include <QStringView>

#include "Result.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "modplatform/ModIndex.h"
#include "net/NetJob.h"
#include "net/Request.h"
#include "tasks/SequentialTask.h"

class QNetworkAccessManager;

class ModDownloadTask : public SequentialTask
{
    Q_OBJECT
public:
    explicit ModDownloadTask(const ModPlatform::IndexedPack& mod,
                             const ModPlatform::IndexedVersion& version,
                             ResourceFolderModel* mods, bool indexed = true,
                             QNetworkAccessManager* network = nullptr);
    ~ModDownloadTask() override;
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

public Q_SLOTS:
    bool abort() override;

protected:
    void executeTask() override;
    void startNext() override;

private:
    [[nodiscard]] Result<> commitDownload();
    void cleanupStagedFile();

    ModPlatform::IndexedPack m_mod;
    ModPlatform::IndexedVersion m_mod_version;
    QPointer<ResourceFolderModel> mods;
    QNetworkAccessManager* m_network = nullptr;
    bool m_is_indexed = false;

    QString m_staged_path;
    QPointer<Net::Request> m_download;
};
