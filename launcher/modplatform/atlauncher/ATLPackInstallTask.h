// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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
 *      Copyright 2021 Petr Mrazek <peterix@gmail.com>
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

#include <meta/VersionList.h>
#include "ATLPackManifest.h"
#include "ATLShareCode.h"

#include "InstanceTask.h"
#include "QObjectPtr.h"
#include "Result.h"
#include "net/NetJob.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "meta/Version.h"
#include "tasks/Task.h"
#include "tasks/TransferProgress.h"

#include <QFuture>
#include <QFutureWatcher>
#include <QList>
#include <QMap>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>
#include <optional>

class QWidget;

namespace ATLauncher
{

enum class InstallMode
{
    Install,
    Reinstall,
    Update,
};

enum class OptionalModMode
{
    Interactive,
    Defaults,
    Recommended,
    None,
    Explicit,
    ShareCode,
};

struct HeadlessOptions
{
    OptionalModMode optional_mode = OptionalModMode::Interactive;
    QStringList optional_mods;
    QString share_code;
    QString loader_version;
};

class UserInteractionSupport
{
public:
    /**
     * Requests a user interaction to select which optional mods should be
     * installed.
     */
    virtual QVector<QString> chooseOptionalMods(
        const QString& pack, const QString& safename,
        const PackVersion& version, QVector<ATLauncher::VersionMod> mods) = 0;

    /**
     * Requests a user interaction to select a component version from a given
     * version list and constrained to a given Minecraft version.
     */
    virtual QString chooseVersion(Meta::VersionListPtr vlist,
                                  QString minecraft) = 0;

    /**
     * Requests a user interaction to display a message.
     */
    virtual void displayMessage(QString message) = 0;

    [[nodiscard]] virtual QWidget* parentWidget() const
    {
        return nullptr;
    }
};

class PackInstallTask : public InstanceTask
{
    Q_OBJECT

public:
    explicit PackInstallTask(UserInteractionSupport* support,
                             const QString& pack, const QString& version,
                             InstallMode mode = InstallMode::Install);
    virtual ~PackInstallTask();

    bool canAbort() const override
    {
        return true;
    }
    bool abort() override;
    [[nodiscard]] Result<> applyPreCommitChanges() override;
    void applyPostCommitChanges(MinecraftInstance* target) override;

    void setHeadlessOptions(HeadlessOptions options)
    {
        m_headless_options = std::move(options);
    }

    [[nodiscard]] const QVector<QString>& selectedOptionalMods() const noexcept
    {
        return m_selected_optional_mods;
    }

protected:
    virtual void executeTask() override;

private Q_SLOTS:
    void onDownloadSucceeded();
    void onDownloadFailed(QString reason);
    void onDownloadAborted();

    void onModsDownloaded();
    void onModsExtracted();
    void onShareCodeSucceeded();
    void onShareCodeFailed(QString reason);
    void onShareCodeAborted();

private:
    [[nodiscard]] Result<QString> getVersionForLoader(const QString& uid);
    QString detectLibrary(const VersionLibrary& library) const;

    [[nodiscard]] Result<> createLibrariesComponent(const QString& root,
                                                    PackProfile* profile);
    [[nodiscard]] Result<> createPackComponent(const QString& root,
                                               PackProfile* profile);

    QString getPathForBase(const QString& base) const;
    [[nodiscard]] QString deleteTargetRoot() const;
    bool shouldKeep(const VersionKeeps& keeps, const QString& candidate) const;
    bool isInsideInstance(const QString& path) const;

    void onConfigsDownloaded();
    void onJobFailed(QString reason);
    void onJobProgress(qint64 current, qint64 total);
    void onJobAborted();
    void onConfigsExtracted();
    void onExtractCanceled();

    [[nodiscard]] Result<> deleteExistingFiles();
    void preloadMetadata();
    void waitForMetaTasks(const QList<Task*>& tasks,
                          void (PackInstallTask::*callback)());
    void disconnectMetaTasks();
    void onMetaTaskFinished();
    void onMetaListsLoaded();
    void onMetaVersionsLoaded();
    void installConfigs();
    void extractConfigs();
    void downloadMods();
    void startModDownloads(const QVector<QString>& selected_mods);
    void install();

private:
    UserInteractionSupport* m_support;
    HeadlessOptions m_headless_options;
    QVector<QString> m_selected_optional_mods;
    unique_qobject_ptr<ShareCodeFetchTask> m_share_code_task;

    bool abortable = false;

    NetJob::Ptr jobPtr;
    QList<QPointer<Task>> m_meta_tasks;
    int m_meta_tasks_total = 0;
    QList<QPair<QString, QString>> m_meta_versions_to_load;
    void (PackInstallTask::*m_on_meta_loaded)() = nullptr;

    InstallMode m_install_mode;
    bool m_explicit_target = false;
    bool m_pending_rename = false;
    bool m_pending_metadata_update = false;
    InstancePtr m_target_instance;
    QString m_pack_name;
    QString m_pack_safe_name;
    QString m_version_name;
    PackVersion m_version;

    QMap<QString, VersionMod> modsToExtract;
    QMap<QString, VersionMod> modsToDecomp;
    QMap<QString, QString> modsToCopy;

    QString archivePath;
    QStringList jarmods;
    Meta::VersionPtr minecraftVersion;
    QMap<QString, Meta::VersionPtr> componentsToInstall;

    QFuture<Result<>> m_extractFuture;
    QFutureWatcher<Result<>> m_extractFutureWatcher;

    QFuture<Result<>> m_modExtractFuture;
    QFutureWatcher<Result<>> m_modExtractFutureWatcher;
    TransferProgressReporter m_progress_reporter;
};

}  // namespace ATLauncher
