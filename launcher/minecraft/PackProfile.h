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

#include <QAbstractListModel>

#include <QString>
#include <QStringList>
#include <memory>

#include "QObjectPtr.h"
#include "RuntimeContext.h"
#include "modplatform/ModTypes.h"
#include "net/Mode.h"

class Component;
class LaunchProfile;
class Library;
class MinecraftInstance;
class Task;
struct PackProfileData;

using ComponentPtr = unique_qobject_ptr<Component>;

class PackProfile : public QAbstractListModel
{
    Q_OBJECT

public:
    enum Columns
    {
        NameColumn = 0,
        VersionColumn,
        NUM_COLUMNS
    };

    explicit PackProfile(MinecraftInstance* instance);
    virtual ~PackProfile();

    virtual QVariant data(const QModelIndex& index,
                          int role = Qt::DisplayRole) const override;
    virtual bool setData(const QModelIndex& index, const QVariant& value,
                         int role = Qt::EditRole) override;
    virtual QVariant headerData(int section, Qt::Orientation orientation,
                                int role) const override;
    virtual int rowCount(
        const QModelIndex& parent = QModelIndex()) const override;
    virtual int columnCount(const QModelIndex& parent) const override;
    virtual Qt::ItemFlags flags(const QModelIndex& index) const override;

    /// call this to explicitly mark the component list as loaded - this is used
    /// to build a new component list from scratch.
    void buildingFromScratch();

    /// install more jar mods
    void installJarMods(const QStringList& files);

    /// install a jar/zip as a replacement for the main jar
    void installCustomJar(const QString& filepath);

    enum MoveDirection
    {
        MoveUp,
        MoveDown
    };
    /// move component file # up or down the list
    void move(const int index, const MoveDirection direction);

    /// remove component file # - including files/records
    bool remove(const int index);

    /// remove component file by id - including files/records
    bool remove(const QString& id);

    bool customize(int index);

    bool revertToBase(int index);

    /// load component metadata from mmc-pack.json without running a resolve
    /// task
    bool ensureLoaded();

    /// reload the list, reload all components, resolve dependencies
    void reload(Net::Mode netmode);

    // reload all components, resolve dependencies
    void resolve(Net::Mode netmode);

    /// get current running task...
    Task* getCurrentTask() const;

    [[nodiscard]] bool lastUpdateSucceeded() const noexcept;
    [[nodiscard]] QString lastUpdateError() const;

    std::shared_ptr<LaunchProfile> getProfile() const;

    // NOTE: used ONLY by MinecraftInstance to provide legacy version mappings
    // from instance config
    void setOldConfigVersion(const QString& uid, const QString& version);

    QString getComponentVersion(const QString& uid) const;

    bool setComponentVersion(const QString& uid, const QString& version,
                             bool important = false);

    bool installEmpty(const QString& uid, const QString& name);

    QString patchFilePathForUid(const QString& uid) const;

    /// if there is a save scheduled, do it now.
    void saveNow();

    /// helper method, returns RuntimeContext of instance
    RuntimeContext runtimeContext() const;

Q_SIGNALS:
    void minecraftChanged();

public:
    /// get the profile component by id
    Component* getComponent(const QString& id) const;

    /// get the profile component by index
    Component* getComponent(int index) const;

    /// Add the component to the internal list of patches
    // todo(merged): is this the best approach
    void appendComponent(ComponentPtr component);

    /// insert component so that its index is ideally the specified one
    void insertComponent(size_t index, ComponentPtr component);

    ModPlatform::ModLoaderTypes getModLoaders() const;

    /// drop the cached launch profile, so getProfile() applies the components
    /// again, e.g. for another runtime context
    void invalidateLaunchProfile();

private:
    void scheduleSave();
    bool saveIsScheduled() const;

    QString componentsFilePath() const;
    QString patchesPattern() const;

private Q_SLOTS:
    void save_internal();
    void updateSucceeded();
    void updateFailed(const QString& error);
    void componentDataChanged();
    void disableInteraction(bool disable);

private:
    bool load();
    bool installJarMods_internal(const QStringList& filepaths);
    bool installCustomJar_internal(const QString& filepath);
    bool removeComponent_internal(Component* patch);
    bool preRemoveJarMod(const std::shared_ptr<Library>& jarmod);
    void updateAborted();

private: /* data */
    std::unique_ptr<PackProfileData> d;
};
