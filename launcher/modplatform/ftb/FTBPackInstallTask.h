// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 flowln <flowlnlnln@gmail.com>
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
 *      Copyright 2020-2021 Jamie Mansfield <jmansfield@cadixdev.org>
 *      Copyright 2020-2021 Petr Mrazek <peterix@gmail.com>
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

#pragma once

#include "FTBPackManifest.h"

#include "InstanceTask.h"
#include "QObjectPtr.h"
#include "Result.h"
#include "minecraft/MinecraftInstance.h"
#include "modplatform/flame/FileResolvingTask.h"
#include "net/NetJob.h"
#include "tasks/TransferProgress.h"

#include <QByteArray>
#include <QFuture>
#include <QFutureWatcher>
#include <QList>
#include <QMap>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <cstdint>
#include <optional>

namespace FTB
{

class PackInstallTask final : public InstanceTask
{
    Q_OBJECT

public:
    explicit PackInstallTask(const Modpack& pack, QString version,
                             QWidget* parent = nullptr,
                             std::optional<int64_t> version_id = std::nullopt);
    ~PackInstallTask() override;

    bool canAbort() const override
    {
        return m_abortable;
    }
    bool abort() override;
    [[nodiscard]] Result<> applyPreCommitChanges() override;
    void applyPostCommitChanges(MinecraftInstance* target) override;

protected:
    void executeTask() override;

private Q_SLOTS:
    void onManifestDownloadSucceeded();
    void onOldManifestDownloadFinished();
    void onFlameKeyFinished();
    void onResolveModsSucceeded();
    void onModDownloadSucceeded();

    void onManifestDownloadFailed(QString reason);
    void onResolveModsFailed(QString reason);
    void onModDownloadFailed(QString reason);
    void onFilesCopied();

private:
    void prepareUpdateDiff();
    void diffAgainstOldVersion(const Version& old_version);
    void resolveMods();
    void startFlameModResolution(const Flame::Manifest& manifest);
    void downloadPack();
    void install();
    void finishInstall();

private:
    bool m_abortable = true;

    NetJob::Ptr m_net_job = nullptr;
    unique_qobject_ptr<ModPlatform::EnsureFlameKeyTask> m_flame_key_task =
        nullptr;
    Flame::Manifest m_pending_flame_manifest;
    unique_qobject_ptr<Flame::FileResolvingTask> m_mod_id_resolver_task =
        nullptr;

    QList<int> m_file_id_map;

    QByteArray m_version_json;

    Modpack m_pack;
    QString m_version_name;
    std::optional<int64_t> m_version_id;
    Version m_version;

    bool m_explicit_target = false;
    bool m_pending_rename = false;
    bool m_pending_metadata_update = false;
    InstancePtr m_target_instance;
    QStringList m_files_to_remove;

    QMap<QString, QString> m_files_to_copy;
    QFuture<Result<>> m_copy_future;
    QFutureWatcher<Result<>> m_copy_future_watcher;
    TransferProgressReporter m_progress_reporter;

    // FIXME: nuke
    QPointer<QWidget> m_parent;
};

}  // namespace FTB
