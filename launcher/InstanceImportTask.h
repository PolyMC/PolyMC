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

#pragma once

#include "InstanceTask.h"
#include "QObjectPtr.h"
#include "Result.h"
#include "net/NetJob.h"
#include "tasks/TransferProgress.h"
#include <QUrl>
#include <QFuture>
#include <QFutureWatcher>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>
#include "modplatform/flame/PackManifest.h"
#include "modplatform/modrinth/ModrinthSource.h"

#include <optional>
#include <utility>

class InstanceCreationTask;
namespace Flame
{
class FileResolvingTask;
}

class InstanceImportTask : public InstanceTask
{
    Q_OBJECT
public:
    explicit InstanceImportTask(const QUrl& url, QWidget* parent = nullptr,
                                bool trusted = false);
    ~InstanceImportTask() override;

    bool abort() override;
    [[nodiscard]] Result<> applyPreCommitChanges() override;
    void applyPostCommitChanges(MinecraftInstance* target) override;
    // The Modrinth source, project, and optional API version ID a Modrinth
    // pack is installed from
    void setModrinthSource(Modrinth::Source source, QString project,
                           QString version_id = {})
    {
        m_modrinth_source = std::move(source);
        m_modrinth_project = std::move(project);
        m_modrinth_version_id = std::move(version_id);
    }

    // The CurseForge project ID and file ID a Flame pack is installed from
    void setFlamePack(QString project_id, QString version_id = {})
    {
        m_flame_project = std::move(project_id);
        m_flame_version_id = std::move(version_id);
    }

    // Managed pack metadata to stamp on a MultiMC-format archive import and
    // track installed files for clean in-place updates (e.g. GTNH).
    void setManagedMultiMCPack(QString type, QString id, QString name,
                               QString version_id, QString source = {})
    {
        m_managed_multimc = {std::move(type), std::move(id), std::move(name),
                             std::move(version_id), std::move(source)};
    }

    // Force treating the archive as a single-zip Technic pack with a known
    // Minecraft version instead of probing the archive for other formats.
    void setTechnicSingleZip(QString mcversion)
    {
        m_force_technic = true;
        m_technic_minecraft_version = std::move(mcversion);
    }

protected:
    //! Entry point for tasks.
    virtual void executeTask() override;

private:
    void processZipPack();
    void processMultiMC();
    void processTechnic();
    void processFlame();
    void processModrinth();
    void alignStagedGameDir();
    void onCreationTaskSucceeded();
    void onCreationTaskFailed(QString reason);
    void onCreationTaskAborted();
    void runCreationTask(InstanceCreationTask* task);

private Q_SLOTS:
    void downloadSucceeded();
    void downloadFailed(QString reason);
    void downloadProgressChanged(qint64 current, qint64 total);
    void downloadAborted();
    void extractFinished();
    void extractAborted();

private: /* data */
    NetJob::Ptr m_filesNetJob;
    QUrl m_sourceUrl;
    QString m_archivePath;
    bool m_downloadRequired = false;
    QFuture<Result<>> m_extractFuture;
    QFutureWatcher<Result<>> m_extractFutureWatcher;
    TransferProgressReporter m_progress_reporter;
    Modrinth::Source m_modrinth_source;
    QString m_modrinth_project;
    QString m_modrinth_version_id;
    QString m_flame_project;
    QString m_flame_version_id;
    struct ManagedMultiMCPack
    {
        QString type;
        QString id;
        QString name;
        QString version_id;
        QString source;
    } m_managed_multimc;
    enum class ModpackType
    {
        Unknown,
        MultiMC,
        Technic,
        Flame,
        Modrinth,
    } m_modpackType = ModpackType::Unknown;

    // FIXME: nuke
    QPointer<QWidget> m_parent;
    bool m_trusted_source = false;
    bool m_force_technic = false;
    QString m_technic_minecraft_version;
    QStringList m_pending_files_to_remove;
    bool m_pending_rename = false;
    bool m_pending_multimc_metadata = false;
    unique_qobject_ptr<InstanceCreationTask> m_creation_task;
};
