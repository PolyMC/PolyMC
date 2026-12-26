// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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

#include <QDateTime>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <memory>
#include <vector>

#include "MessageLevel.h"
#include "QObjectPtr.h"
#include "RuntimeContext.h"
#include "net/Mode.h"
#include "settings/SettingsObject.h"
#include "tasks/Task.h"

struct AuthSession;
class JavaVersion;
class LaunchTask;
class MinecraftInstance;
struct MinecraftServerTarget;
class Mod;
class ModFolderModel;
class PackProfile;
class PathMatcher;
class QDir;
class QProcessEnvironment;
class ResourcePackFolderModel;
class ShaderPackFolderModel;
class TexturePackFolderModel;
class WorldList;

using AuthSessionPtr = std::shared_ptr<AuthSession>;
using InstancePtr = std::shared_ptr<MinecraftInstance>;
using MinecraftServerTargetPtr = std::shared_ptr<MinecraftServerTarget>;

class MinecraftInstance
    : public QObject,
      public std::enable_shared_from_this<MinecraftInstance>
{
    Q_OBJECT
public:
    enum class Status
    {
        Present,
        Gone
    };
    Q_ENUM(Status)

    MinecraftInstance(SettingsObjectPtr global, SettingsObjectPtr settings,
                      const QString& root, bool valid = true);
    ~MinecraftInstance() override;

    static InstancePtr createInvalid(SettingsObjectPtr global,
                                     SettingsObjectPtr settings,
                                     const QString& root);

    [[nodiscard]] bool isValid() const noexcept
    {
        return m_valid;
    }

    void saveNow();
    void invalidate();

    [[nodiscard]] QString id() const;

    void setRunning(bool running);
    [[nodiscard]] bool isRunning() const noexcept;
    void setSuspendState(bool suspendable, bool suspended);
    [[nodiscard]] bool canSuspend() const noexcept;
    [[nodiscard]] bool isSuspended() const noexcept;
    [[nodiscard]] int64_t totalTimePlayed() const;
    [[nodiscard]] int64_t lastTimePlayed() const;
    void resetTimePlayed();

    [[nodiscard]] QString instanceType() const;
    [[nodiscard]] QString typeName() const;

    [[nodiscard]] QString instanceRoot() const noexcept;
    [[nodiscard]] QString gameRoot() const;
    [[nodiscard]] QString binRoot() const;
    [[nodiscard]] QString getNativePath() const;
    [[nodiscard]] QString getLocalLibraryPath() const;

    [[nodiscard]] QString jarModsDir() const;
    [[nodiscard]] QString resourcePacksDir() const;
    [[nodiscard]] QString texturePacksDir() const;
    [[nodiscard]] QString shaderPacksDir() const;
    [[nodiscard]] QString modsRoot() const;
    [[nodiscard]] QString coreModsDir() const;
    [[nodiscard]] QString modsCacheLocation() const;
    [[nodiscard]] QString libDir() const;
    [[nodiscard]] QString worldDir() const;
    [[nodiscard]] QString resourcesDir() const;
    [[nodiscard]] QDir jarmodsPath() const;
    [[nodiscard]] QDir librariesPath() const;
    [[nodiscard]] QDir versionsPath() const;
    [[nodiscard]] QString instanceConfigFolder() const;

    [[nodiscard]] QString name() const;
    void setName(const QString& value);
    [[nodiscard]] QString windowTitle() const;

    [[nodiscard]] QString iconKey() const;
    void setIconKey(const QString& value);

    [[nodiscard]] QString notes() const;
    void setNotes(const QString& value);

    [[nodiscard]] QString getPreLaunchCommand();
    [[nodiscard]] QString getPostExitCommand();
    [[nodiscard]] QString getWrapperCommand();

    [[nodiscard]] bool isManagedPack() const;
    [[nodiscard]] QString getManagedPackType() const;
    [[nodiscard]] QString getManagedPackID() const;
    [[nodiscard]] QString getManagedPackName() const;
    [[nodiscard]] QString getManagedPackVersionID() const;
    [[nodiscard]] QString getManagedPackVersionName() const;
    void setManagedPack(const QString& type, const QString& id,
                        const QString& name, const QString& versionid,
                        const QString& version);
    [[nodiscard]] QString getManagedPackSource() const;
    void setManagedPackSource(const QString& url);

    [[nodiscard]] QSet<QString> traits() const;
    [[nodiscard]] bool supportsDemo() const;
    [[nodiscard]] bool supportsQuickPlay() const;

    [[nodiscard]] qint64 lastLaunch() const;
    void setLastLaunch(qint64 value = QDateTime::currentMSecsSinceEpoch());

    SettingsObjectPtr settings();
    bool reloadSettings();
    void loadSpecificSettings();

    [[nodiscard]] QString javaPath();
    void setRuntimeJavaPath(const QString& path) noexcept
    {
        m_runtime_java_path = path;
    }
    [[nodiscard]] JavaVersion getJavaVersion();

    void updateRuntimeContext();
    [[nodiscard]] RuntimeContext runtimeContext() const noexcept
    {
        return m_runtime_context;
    }

    [[nodiscard]] PackProfile* getPackProfile() const noexcept
    {
        return m_components.get();
    }

    [[nodiscard]] ModFolderModel* loaderModList() const;
    [[nodiscard]] ModFolderModel* coreModList() const;
    [[nodiscard]] ResourcePackFolderModel* resourcePackList() const;
    [[nodiscard]] TexturePackFolderModel* texturePackList() const;
    [[nodiscard]] ShaderPackFolderModel* shaderPackList() const;
    [[nodiscard]] WorldList* worldList() const;

    [[nodiscard]] Task::Ptr createUpdateTask(Net::Mode mode);
    LaunchTask* createLaunchTask(AuthSessionPtr session,
                                 MinecraftServerTargetPtr target);
    [[nodiscard]] LaunchTask* getLaunchTask() const noexcept;
    void clearLaunchTask();

    [[nodiscard]] QStringList extraArguments();
    [[nodiscard]] QStringList javaArguments();
    [[nodiscard]] QStringList verboseDescription(
        MinecraftServerTargetPtr target);
    [[nodiscard]] bool hasJarMods() const;
    [[nodiscard]] std::vector<unique_qobject_ptr<Mod>> getJarMods() const;
    [[nodiscard]] QString createLaunchScript(AuthSessionPtr session,
                                             MinecraftServerTargetPtr target);
    [[nodiscard]] QMap<QString, QString> getVariables();
    [[nodiscard]] QProcessEnvironment createEnvironment();
    [[nodiscard]] QProcessEnvironment createLaunchEnvironment();

    [[nodiscard]] QStringList getClassPath();
    [[nodiscard]] QStringList getNativeJars();
    [[nodiscard]] QString getMainClass() const;
    [[nodiscard]] QStringList processMinecraftArgs(
        AuthSessionPtr session, MinecraftServerTargetPtr target) const;

    [[nodiscard]] MessageLevel::Enum guessLevel(const QString& line,
                                                MessageLevel::Enum level);
    [[nodiscard]] PathMatcher getLogFileMatcher();
    [[nodiscard]] QString getLogFileRoot();
    [[nodiscard]] QString getStatusbarDescription();

    [[nodiscard]] bool hasVersionBroken() const noexcept
    {
        return m_has_broken_version;
    }
    void setVersionBroken(bool value)
    {
        if (m_has_broken_version != value)
        {
            m_has_broken_version = value;
            Q_EMIT propertiesChanged(this);
        }
    }

    [[nodiscard]] bool hasUpdateAvailable() const noexcept
    {
        return m_has_update;
    }
    void setUpdateAvailable(bool value)
    {
        if (m_has_update != value)
        {
            m_has_update = value;
            Q_EMIT propertiesChanged(this);
        }
    }

    [[nodiscard]] bool hasCrashed() const noexcept
    {
        return m_crashed;
    }
    void setCrashed(bool value)
    {
        if (m_crashed != value)
        {
            m_crashed = value;
            Q_EMIT propertiesChanged(this);
        }
    }

    [[nodiscard]] bool canLaunch() const noexcept;
    [[nodiscard]] bool canEdit() const noexcept
    {
        return m_valid;
    }
    [[nodiscard]] bool canExport() const noexcept
    {
        return m_valid;
    }

    [[nodiscard]] Status currentStatus() const noexcept;
    [[nodiscard]] int getConsoleMaxLines() const;
    [[nodiscard]] bool shouldStopOnConsoleOverflow() const;

Q_SIGNALS:
    void propertiesChanged(MinecraftInstance* instance);
    void launchTaskChanged(LaunchTask* task);
    void runningStatusChanged(bool running);
    void suspendStatusChanged();
    void statusChanged(Status from, Status to);

private Q_SLOTS:
    void iconUpdated(const QString& key);

private:
    void changeStatus(Status status);
    [[nodiscard]] SettingsObjectPtr globalSettings() const noexcept
    {
        return m_global_settings.lock();
    }

    QString m_root_dir;
    QString m_id;
    SettingsObjectPtr m_settings;
    SettingsObjectWeakPtr m_global_settings;
    QString m_runtime_java_path;
    bool m_valid = true;
    bool m_is_running = false;
    bool m_can_suspend = false;
    bool m_is_suspended = false;
    bool m_crashed = false;
    bool m_has_update = false;
    bool m_has_broken_version = false;
    bool m_specific_settings_loaded = false;
    Status m_status = Status::Present;
    unique_qobject_ptr<LaunchTask> m_launch_process;
    QDateTime m_time_started;
    RuntimeContext m_runtime_context;

    std::unique_ptr<PackProfile> m_components;
    mutable std::unique_ptr<ModFolderModel> m_loader_mod_list;
    mutable std::unique_ptr<ModFolderModel> m_core_mod_list;
    mutable std::unique_ptr<ResourcePackFolderModel> m_resource_pack_list;
    mutable std::unique_ptr<ShaderPackFolderModel> m_shader_pack_list;
    mutable std::unique_ptr<TexturePackFolderModel> m_texture_pack_list;
    mutable std::unique_ptr<WorldList> m_world_list;
    mutable QString m_yggdrasil_javaagent;
};
