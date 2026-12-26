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

#include <QFile>
#include "Logging.h"
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonParseError>
#include <QDebug>
#include <QMap>
#include <QUuid>
#include <QTimer>
#include <utility>

#include "Exception.h"
#include "minecraft/OneSixVersionFormat.h"
#include "FileSystem.h"
#include "meta/JsonFormat.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/VersionFile.h"
#include "minecraft/GradleSpecifier.h"
#include "ProblemProvider.h"
#include "Json.h"

#include "PackProfile.h"
#include "PackProfile_p.h"
#include "ComponentUpdateTask.h"

#include "modplatform/ModAPI.h"

using namespace Qt::StringLiterals;

static const QMap<QString, ModAPI::ModLoaderType> modloaderMapping{
    {u"net.minecraftforge"_s, ModAPI::Forge},
    {u"net.neoforged.neoforge"_s, ModAPI::NeoForge},
    {u"net.fabricmc.fabric-loader"_s, ModAPI::Fabric},
    {u"org.quiltmc.quilt-loader"_s, ModAPI::Quilt}};

PackProfile::PackProfile(MinecraftInstance* instance) : QAbstractListModel()
{
    d.reset(new PackProfileData);
    d->m_instance = instance;
    d->m_saveTimer.setSingleShot(true);
    d->m_saveTimer.setInterval(5000);
    d->interactionDisabled = instance->isRunning();
    connect(d->m_instance, &BaseInstance::runningStatusChanged, this,
            &PackProfile::disableInteraction);
    connect(&d->m_saveTimer, &QTimer::timeout, this,
            &PackProfile::save_internal);
}

PackProfile::~PackProfile()
{
    saveNow();
}

// BEGIN: component file format

static const int currentComponentsFileVersion = 1;

static QJsonObject componentToJsonV1(const Component* component)
{
    QJsonObject obj;
    // critical
    obj.insert(u"uid"_s, component->m_uid);
    Json::writeString(obj, u"version"_s, component->m_version);
    if (component->m_dependencyOnly)
    {
        obj.insert(u"dependencyOnly"_s, true);
    }
    if (component->m_important)
    {
        obj.insert(u"important"_s, true);
    }
    if (component->m_disabled)
    {
        obj.insert(u"disabled"_s, true);
    }

    // cached
    Json::writeString(obj, u"cachedVersion"_s, component->m_cachedVersion);
    Json::writeString(obj, u"cachedName"_s, component->m_cachedName);
    Meta::serializeRequires(obj, &component->m_cachedRequires,
                            u"cachedRequires"_s);
    Meta::serializeRequires(obj, &component->m_cachedConflicts,
                            u"cachedConflicts"_s);
    if (component->m_cachedVolatile)
    {
        obj.insert(u"cachedVolatile"_s, true);
    }
    return obj;
}

static bool isSafeComponentPathPart(const QString& value)
{
    return FS::isSafeFileName(value);
}

static ComponentPtr componentFromJsonV1(PackProfile* parent,
                                        const QString& /*componentJsonPattern*/,
                                        const QJsonObject& obj)
{
    // critical
    auto uid = Json::requireString(obj.value(u"uid"_s));
    // The uid is used as a file name in the patches and meta folders, so it
    // must not be able to point anywhere else
    if (!isSafeComponentPathPart(uid))
    {
        throw JSONValidationError(
            QObject::tr("Invalid component uid: %1").arg(uid));
    }
    auto version = Json::ensureString(obj.value(u"version"_s));
    if (!version.isEmpty() && !isSafeComponentPathPart(version))
    {
        throw JSONValidationError(
            QObject::tr("Invalid component version: %1").arg(version));
    }
    auto component = new Component(parent, uid);
    component->m_version = version;
    component->m_dependencyOnly =
        Json::ensureBoolean(obj.value(u"dependencyOnly"_s), false);
    component->m_important = Json::ensureBoolean(obj.value(u"important"_s), false);

    // cached
    // TODO @RESILIENCE: ignore invalid values/structure here?
    component->m_cachedVersion = Json::ensureString(obj.value(u"cachedVersion"_s));
    component->m_cachedName = Json::ensureString(obj.value(u"cachedName"_s));
    Meta::parseRequires(obj, &component->m_cachedRequires, u"cachedRequires"_s);
    Meta::parseRequires(obj, &component->m_cachedConflicts, u"cachedConflicts"_s);
    component->m_cachedVolatile =
        Json::ensureBoolean(obj.value(u"cachedVolatile"_s), false);
    bool disabled = Json::ensureBoolean(obj.value(u"disabled"_s), false);
    component->setEnabled(!disabled);
    return ComponentPtr(component);
}

// Save the given component container data to a file
static bool savePackProfile(const QString& filename,
                            const ComponentContainer& container)
{
    QJsonObject obj;
    obj.insert(u"formatVersion"_s, currentComponentsFileVersion);
    QJsonArray orderArray;
    for (const auto& component : container)
    {
        orderArray.append(componentToJsonV1(component.get()));
    }
    obj.insert(u"components"_s, orderArray);
    auto data = QJsonDocument(obj).toJson(QJsonDocument::Indented);
    return FS::writeFile(filename, data);
}

// Read the given file into component containers
static bool loadPackProfile(PackProfile* parent, const QString& filename,
                            const QString& componentJsonPattern,
                            ComponentContainer& container)
{
    QFile componentsFile(filename);
    if (!componentsFile.exists())
    {
        qCWarning(lcMinecraft)
            << "Components file doesn't exist. This should never happen.";
        return false;
    }
    if (!componentsFile.open(QFile::ReadOnly))
    {
        qCCritical(lcMinecraft) << "Couldn't open" << componentsFile.fileName()
                    << " for reading:" << componentsFile.errorString();
        qCWarning(lcMinecraft) << "Ignoring overriden order";
        return false;
    }

    // and it's valid JSON
    QJsonParseError error;
    QJsonDocument doc =
        QJsonDocument::fromJson(componentsFile.readAll(), &error);
    if (error.error != QJsonParseError::NoError)
    {
        qCCritical(lcMinecraft) << "Couldn't parse" << componentsFile.fileName() << ":"
                    << error.errorString();
        qCWarning(lcMinecraft) << "Ignoring overriden order";
        return false;
    }

    // and then read it and process it if all above is true.
    try
    {
        auto obj = Json::requireObject(doc);
        // check order file version.
        auto version = Json::requireInteger(obj.value(u"formatVersion"_s));
        if (version != currentComponentsFileVersion)
        {
            throw JSONValidationError(
                QObject::tr("Invalid component file version, expected %1")
                    .arg(currentComponentsFileVersion));
        }
        auto orderArray = Json::requireArray(obj.value(u"components"_s));
        for (auto item : std::as_const(orderArray))
        {
            auto componentObj =
                Json::requireObject(item, u"Component must be an object."_s);
            container.push_back(componentFromJsonV1(parent,
                                                    componentJsonPattern,
                                                    componentObj));
        }
    }
    catch (const JSONValidationError&)
    {
        qCCritical(lcMinecraft) << "Couldn't parse" << componentsFile.fileName()
                    << ": bad file format";
        container.clear();
        return false;
    }
    return true;
}

// END: component file format

// BEGIN: save/load logic

void PackProfile::saveNow()
{
    if (saveIsScheduled())
    {
        d->m_saveTimer.stop();
        save_internal();
    }
}

bool PackProfile::saveIsScheduled() const
{
    return d->dirty;
}

void PackProfile::buildingFromScratch()
{
    d->loaded = true;
    d->dirty = true;
}

void PackProfile::scheduleSave()
{
    if (!d->loaded)
    {
        qCDebug(lcMinecraft) << "Component list should never save if it didn't "
                    "successfully load, instance:"
                 << d->m_instance->name();
        return;
    }
    if (!d->dirty)
    {
        d->dirty = true;
        qCDebug(lcMinecraft) << "Component list save is scheduled for"
                 << d->m_instance->name();
    }
    d->m_saveTimer.start();
}

RuntimeContext PackProfile::runtimeContext()
{
    return d->m_instance->runtimeContext();
}

QString PackProfile::componentsFilePath() const
{
    return FS::pathCombine(d->m_instance->instanceRoot(), u"mmc-pack.json"_s);
}

QString PackProfile::patchesPattern() const
{
    return FS::pathCombine(d->m_instance->instanceRoot(), u"patches"_s, u"%1.json"_s);
}

QString PackProfile::patchFilePathForUid(const QString& uid) const
{
    // Don't use QString::arg() on the pattern here, the instance path may
    // contain things like %1 itself
    return FS::pathCombine(d->m_instance->instanceRoot(), u"patches"_s,
                           uid + u".json"_s);
}

void PackProfile::save_internal()
{
    qCDebug(lcMinecraft) << "Component list save performed now for"
             << d->m_instance->name();
    auto filename = componentsFilePath();
    savePackProfile(filename, d->components);
    d->dirty = false;
}

bool PackProfile::load()
{
    auto filename = componentsFilePath();

    // load the new component list and swap it with the current one...
    ComponentContainer newComponents;
    if (!loadPackProfile(this, filename, patchesPattern(), newComponents))
    {
        qCCritical(lcMinecraft) << "Failed to load the component config for instance"
                    << d->m_instance->name();
        return false;
    }
    else
    {
        // FIXME: actually use fine-grained updates, not this...
        beginResetModel();
        // disconnect all the old components
        for (const auto& component : std::as_const(d->components))
        {
            disconnect(component.get(), &Component::dataChanged, this,
                       &PackProfile::componentDataChanged);
        }
        d->components.clear();
        d->componentIndex.clear();
        for (auto& component : newComponents)
        {
            if (d->componentIndex.contains(component->m_uid))
            {
                qCWarning(lcMinecraft) << "Ignoring duplicate component entry"
                           << component->m_uid;
                continue;
            }
            Component* raw = component.get();
            connect(raw, &Component::dataChanged, this,
                    &PackProfile::componentDataChanged);
            d->componentIndex[raw->m_uid] = raw;
            d->components.push_back(std::move(component));
        }
        endResetModel();
        d->loaded = true;
        return true;
    }
}

void PackProfile::reload(Net::Mode netmode)
{
    // Do not reload when the update/resolve task is running. It is in control.
    if (d->m_updateTask)
    {
        return;
    }

    // flush any scheduled saves to not lose state
    saveNow();

    // FIXME: differentiate when a reapply is required by propagating state from
    // components
    invalidateLaunchProfile();

    if (load())
    {
        resolve(netmode);
    }
}

Task* PackProfile::getCurrentTask()
{
    return d->m_updateTask.get();
}

void PackProfile::resolve(Net::Mode netmode)
{
    // A previous resolve may still be running. Its results are outdated now,
    // and they would reset the new task when they come in, so stop listening to
    // it.
    if (d->m_updateTask)
    {
        disconnect(d->m_updateTask.get(), nullptr, this, nullptr);
    }
    auto updateTask = new ComponentUpdateTask(
        ComponentUpdateTask::Mode::Resolution, netmode, this);
    d->m_updateTask.reset(updateTask);
    connect(updateTask, &ComponentUpdateTask::succeeded, this,
            &PackProfile::updateSucceeded);
    connect(updateTask, &ComponentUpdateTask::failed, this,
            &PackProfile::updateFailed);
    connect(updateTask, &ComponentUpdateTask::aborted, this,
            &PackProfile::updateAborted);
    d->m_updateTask->start();
}

void PackProfile::updateSucceeded()
{
    qCDebug(lcMinecraft) << "Component list update/resolve task succeeded for"
             << d->m_instance->name();
    d->m_updateTask.reset();
    invalidateLaunchProfile();
}

void PackProfile::updateAborted()
{
    updateFailed(tr("Aborted"));
}

void PackProfile::updateFailed(const QString& error)
{
    qCDebug(lcMinecraft) << "Component list update/resolve task failed for"
             << d->m_instance->name() << "Reason:" << error;
    d->m_updateTask.reset();
    invalidateLaunchProfile();
}

// END: save/load

void PackProfile::appendComponent(ComponentPtr component)
{
    insertComponent(d->components.size(), std::move(component));
}

void PackProfile::insertComponent(size_t index, ComponentPtr component)
{
    auto id = component->getID();
    if (id.isEmpty())
    {
        qCWarning(lcMinecraft) << "Attempt to add a component with empty ID!";
        return;
    }
    if (d->componentIndex.contains(id))
    {
        qCWarning(lcMinecraft) << "Attempt to add a component that is already present!";
        return;
    }
    if (index > d->components.size())
    {
        index = d->components.size();
    }
    Component* raw = component.get();
    beginInsertRows(QModelIndex(), static_cast<int>(index),
                    static_cast<int>(index));
    d->components.insert(
        d->components.begin() + static_cast<ptrdiff_t>(index),
        std::move(component));
    d->componentIndex[id] = raw;
    endInsertRows();
    connect(raw, &Component::dataChanged, this,
            &PackProfile::componentDataChanged);
    scheduleSave();
}

void PackProfile::componentDataChanged()
{
    auto objPtr = qobject_cast<Component*>(sender());
    if (!objPtr)
    {
        qCWarning(lcMinecraft)
            << "PackProfile got dataChenged signal from a non-Component!";
        return;
    }
    if (objPtr->getID() == "net.minecraft"_L1)
    {
        Q_EMIT minecraftChanged();
    }
    // figure out which one is it... in a seriously dumb way.
    int index = 0;
    for (const auto& component : std::as_const(d->components))
    {
        if (component.get() == objPtr)
        {
            Q_EMIT dataChanged(
                createIndex(index, 0),
                createIndex(index, columnCount(QModelIndex()) - 1));
            invalidateLaunchProfile();
            scheduleSave();
            return;
        }
        index++;
    }
    qCWarning(lcMinecraft) << "PackProfile got dataChenged signal from a Component which "
                  "does not belong to it!";
}

bool PackProfile::remove(const int index)
{
    if (index < 0 || static_cast<size_t>(index) >= d->components.size())
    {
        return false;
    }
    Component* patch = d->components[static_cast<size_t>(index)].get();
    if (!patch->isRemovable())
    {
        qCWarning(lcMinecraft) << "Patch" << patch->getID() << "is non-removable";
        return false;
    }

    if (!removeComponent_internal(patch))
    {
        qCCritical(lcMinecraft) << "Patch" << patch->getID() << "could not be removed";
        return false;
    }

    const QString patch_id = patch->getID();
    beginRemoveRows(QModelIndex(), index, index);
    d->componentIndex.remove(patch_id);
    d->components.erase(d->components.begin() + index);
    endRemoveRows();
    invalidateLaunchProfile();
    scheduleSave();
    return true;
}

bool PackProfile::remove(const QString id)
{
    int i = 0;
    for (const auto& patch : std::as_const(d->components))
    {
        if (patch->getID() == id)
        {
            return remove(i);
        }
        i++;
    }
    return false;
}

bool PackProfile::customize(int index)
{
    auto patch = getComponent(index);
    if (!patch)
    {
        return false;
    }
    if (!patch->isCustomizable())
    {
        qCDebug(lcMinecraft) << "Patch" << patch->getID() << "is not customizable";
        return false;
    }
    if (!patch->customize())
    {
        qCCritical(lcMinecraft) << "Patch" << patch->getID() << "could not be customized";
        return false;
    }
    invalidateLaunchProfile();
    scheduleSave();
    return true;
}

bool PackProfile::revertToBase(int index)
{
    auto patch = getComponent(index);
    if (!patch)
    {
        return false;
    }
    if (!patch->isRevertible())
    {
        qCDebug(lcMinecraft) << "Patch" << patch->getID() << "is not revertible";
        return false;
    }
    if (!patch->revert())
    {
        qCCritical(lcMinecraft) << "Patch" << patch->getID() << "could not be reverted";
        return false;
    }
    invalidateLaunchProfile();
    scheduleSave();
    return true;
}

Component* PackProfile::getComponent(const QString& id)
{
    auto iter = d->componentIndex.find(id);
    if (iter == d->componentIndex.end())
    {
        return nullptr;
    }
    return *iter;
}

Component* PackProfile::getComponent(int index)
{
    if (index < 0 || static_cast<size_t>(index) >= d->components.size())
    {
        return nullptr;
    }
    return d->components[static_cast<size_t>(index)].get();
}

QVariant PackProfile::data(const QModelIndex& index, int role) const
{
    if (!index.isValid())
    {
        return QVariant();
    }

    int row = index.row();
    int column = index.column();

    if (row < 0 || static_cast<size_t>(row) >= d->components.size())
    {
        return QVariant();
    }

    Component* patch = d->components.at(static_cast<size_t>(row)).get();

    switch (role)
    {
        case Qt::CheckStateRole:
        {
            switch (column)
            {
                case NameColumn:
                {
                    return patch->isEnabled() ? Qt::Checked : Qt::Unchecked;
                }
                default:
                    return QVariant();
            }
        }
        case Qt::DisplayRole:
        {
            switch (column)
            {
                case NameColumn:
                    return patch->getName();
                case VersionColumn:
                {
                    if (patch->isCustom())
                    {
                        return u"%1 (Custom)"_s.arg(patch->getVersion());
                    }
                    else
                    {
                        return patch->getVersion();
                    }
                }
                default:
                    return QVariant();
            }
        }
        case Qt::DecorationRole:
        {
            switch (column)
            {
                case NameColumn:
                {
                    auto severity = patch->getProblemSeverity();
                    switch (severity)
                    {
                        case ProblemSeverity::Warning:
                            return u"warning"_s;
                        case ProblemSeverity::Error:
                            return u"error"_s;
                        default:
                            return QVariant();
                    }
                }
                default:
                {
                    return QVariant();
                }
            }
        }
    }
    return QVariant();
}

bool PackProfile::setData(const QModelIndex& index, const QVariant& /*value*/,
                          int role)
{
    if (!index.isValid() || index.row() < 0 || index.row() >= rowCount(index))
    {
        return false;
    }

    if (role == Qt::CheckStateRole)
    {
        Component* component =
            d->components[static_cast<size_t>(index.row())].get();
        if (component->setEnabled(!component->isEnabled()))
        {
            return true;
        }
    }
    return false;
}

QVariant PackProfile::headerData(int section, Qt::Orientation orientation,
                                 int role) const
{
    if (orientation == Qt::Horizontal)
    {
        if (role == Qt::DisplayRole)
        {
            switch (section)
            {
                case NameColumn:
                    return tr("Name");
                case VersionColumn:
                    return tr("Version");
                default:
                    return QVariant();
            }
        }
    }
    return QVariant();
}

// FIXME: zero precision mess
Qt::ItemFlags PackProfile::flags(const QModelIndex& index) const
{
    if (!index.isValid())
    {
        return Qt::NoItemFlags;
    }

    Qt::ItemFlags outFlags = Qt::ItemIsSelectable | Qt::ItemIsEnabled;

    int row = index.row();

    if (row < 0 || static_cast<size_t>(row) >= d->components.size())
    {
        return Qt::NoItemFlags;
    }

    Component* patch = d->components.at(static_cast<size_t>(row)).get();
    // TODO: this will need fine-tuning later...
    if (patch->canBeDisabled() && !d->interactionDisabled)
    {
        outFlags |= Qt::ItemIsUserCheckable;
    }
    return outFlags;
}

int PackProfile::rowCount(const QModelIndex& /*parent*/) const
{
    return static_cast<int>(d->components.size());
}

int PackProfile::columnCount(const QModelIndex& /*parent*/) const
{
    return NUM_COLUMNS;
}

void PackProfile::move(const int index, const MoveDirection direction)
{
    int theirIndex;
    if (direction == MoveUp)
    {
        theirIndex = index - 1;
    }
    else
    {
        theirIndex = index + 1;
    }

    if (index < 0 || static_cast<size_t>(index) >= d->components.size())
    {
        return;
    }
    if (theirIndex >= rowCount())
    {
        theirIndex = rowCount() - 1;
    }
    if (theirIndex < 0)
    {
        theirIndex = 0;
    }
    if (index == theirIndex)
    {
        return;
    }
    int togap = theirIndex > index ? theirIndex + 1 : theirIndex;

    auto from = getComponent(index);
    auto to = getComponent(theirIndex);

    if (!to->isMoveable() || !from->isMoveable())
    {
        return;
    }
    if (!beginMoveRows(QModelIndex(), index, index, QModelIndex(), togap))
    {
        return;
    }
    std::swap(d->components[static_cast<size_t>(index)],
              d->components[static_cast<size_t>(theirIndex)]);
    endMoveRows();
    invalidateLaunchProfile();
    scheduleSave();
}

void PackProfile::invalidateLaunchProfile()
{
    d->m_profile.reset();
}

void PackProfile::installJarMods(QStringList selectedFiles)
{
    installJarMods_internal(selectedFiles);
}

void PackProfile::installCustomJar(QString selectedFile)
{
    installCustomJar_internal(selectedFile);
}

bool PackProfile::installEmpty(const QString& uid, const QString& name)
{
    QString patchDir =
        FS::pathCombine(d->m_instance->instanceRoot(), u"patches"_s);
    if (!FS::ensureFolderPathExists(patchDir))
    {
        return false;
    }
    auto f = std::make_shared<VersionFile>();
    f->name = name;
    f->uid = uid;
    f->version = u"1"_s;
    QString patchFileName = FS::pathCombine(patchDir, uid + u".json"_s);
    QFile file(patchFileName);
    if (!file.open(QFile::WriteOnly))
    {
        qCCritical(lcMinecraft) << "Error opening" << file.fileName()
                    << "for reading:" << file.errorString();
        return false;
    }
    file.write(OneSixVersionFormat::versionFileToJson(f).toJson());
    file.close();

    appendComponent(ComponentPtr(new Component(this, f->uid, f)));
    scheduleSave();
    invalidateLaunchProfile();
    return true;
}

bool PackProfile::removeComponent_internal(Component* patch)
{
    bool ok = true;
    // first, remove the patch file. this ensures it's not used anymore
    auto fileName = patch->getFilename();
    if (fileName.size())
    {
        QFile patchFile(fileName);
        if (patchFile.exists() && !patchFile.remove())
        {
            qCCritical(lcMinecraft) << "File" << fileName << "could not be removed because:"
                        << patchFile.errorString();
            return false;
        }
    }

    // FIXME: we need a generic way of removing local resources, not just jar
    // mods...
    auto vFile = patch->getVersionFile();
    if (vFile)
    {
        auto& jarMods = vFile->jarMods;
        for (auto& jarmod : jarMods)
        {
            ok &= preRemoveJarMod(jarmod);
        }
    }
    return ok;
}

bool PackProfile::preRemoveJarMod(LibraryPtr jarmod)
{
    if (!jarmod->isLocal())
    {
        return true;
    }
    QStringList jar, temp1, temp2, temp3;
    jarmod->getApplicableFiles(d->m_instance->runtimeContext(), jar, temp1,
                               temp2, temp3,
                               d->m_instance->jarmodsPath().absolutePath());
    // Native libraries only end up in the native lists, leaving this one
    // empty
    if (jar.isEmpty())
    {
        return true;
    }
    QFileInfo finfo(jar[0]);
    if (finfo.exists())
    {
        QFile jarModFile(jar[0]);
        if (!jarModFile.remove())
        {
            qCCritical(lcMinecraft) << "File" << jar[0] << "could not be removed because:"
                        << jarModFile.errorString();
            return false;
        }
        return true;
    }
    return true;
}

bool PackProfile::installJarMods_internal(QStringList filepaths)
{
    QString patchDir =
        FS::pathCombine(d->m_instance->instanceRoot(), u"patches"_s);
    if (!FS::ensureFolderPathExists(patchDir))
    {
        return false;
    }

    if (!FS::ensureFolderPathExists(d->m_instance->jarModsDir()))
    {
        return false;
    }

    for (const auto& filepath : filepaths)
    {
        QFileInfo sourceInfo(filepath);
        QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QString target_filename = id + u".jar"_s;
        QString target_id = u"org.multimc.jarmod."_s + id;
        QString target_name = sourceInfo.completeBaseName() + u" (jar mod)"_s;
        QString finalPath =
            FS::pathCombine(d->m_instance->jarModsDir(), target_filename);

        QFileInfo targetInfo(finalPath);
        if (targetInfo.exists())
        {
            return false;
        }

        if (!QFile::copy(sourceInfo.absoluteFilePath(),
                         QFileInfo(finalPath).absoluteFilePath()))
        {
            return false;
        }

        auto f = std::make_shared<VersionFile>();
        auto jarMod = std::make_shared<Library>();
        jarMod->setRawName(GradleSpecifier(u"org.multimc.jarmods:"_s + id + u":1"_s));
        jarMod->setFilename(target_filename);
        jarMod->setDisplayName(sourceInfo.completeBaseName());
        jarMod->setHint(u"local"_s);
        f->jarMods.append(jarMod);
        f->name = target_name;
        f->uid = target_id;
        QString patchFileName = FS::pathCombine(patchDir, target_id + u".json"_s);

        if (!FS::writeFile(patchFileName,
                           OneSixVersionFormat::versionFileToJson(f).toJson()))
        {
            qCCritical(lcMinecraft) << "Error writing patch file" << patchFileName;
            return false;
        }

        appendComponent(ComponentPtr(new Component(this, f->uid, f)));
    }
    scheduleSave();
    invalidateLaunchProfile();
    return true;
}

bool PackProfile::installCustomJar_internal(QString filepath)
{
    QString patchDir =
        FS::pathCombine(d->m_instance->instanceRoot(), u"patches"_s);
    if (!FS::ensureFolderPathExists(patchDir))
    {
        return false;
    }

    QString libDir = d->m_instance->getLocalLibraryPath();
    if (!FS::ensureFolderPathExists(libDir))
    {
        return false;
    }

    auto specifier = GradleSpecifier(u"org.multimc:customjar:1"_s);
    QFileInfo sourceInfo(filepath);
    QString target_filename = specifier.getFileName();
    QString target_id = specifier.artifactId();
    QString target_name = sourceInfo.completeBaseName() + u" (custom jar)"_s;
    QString finalPath = FS::pathCombine(libDir, target_filename);

    QFileInfo jarInfo(finalPath);
    if (jarInfo.exists())
    {
        if (!QFile::remove(finalPath))
        {
            return false;
        }
    }
    if (!QFile::copy(filepath, finalPath))
    {
        return false;
    }

    auto f = std::make_shared<VersionFile>();
    auto jarMod = std::make_shared<Library>();
    jarMod->setRawName(specifier);
    jarMod->setDisplayName(sourceInfo.completeBaseName());
    jarMod->setHint(u"local"_s);
    f->mainJar = jarMod;
    f->name = target_name;
    f->uid = target_id;
    QString patchFileName = FS::pathCombine(patchDir, target_id + u".json"_s);

    if (!FS::writeFile(patchFileName,
                       OneSixVersionFormat::versionFileToJson(f).toJson()))
    {
        qCCritical(lcMinecraft) << "Error writing patch file" << patchFileName;
        return false;
    }

    for (size_t i = 0; i < d->components.size(); ++i)
    {
        if (d->components[i]->getID() == f->uid)
        {
            const int row = static_cast<int>(i);
            beginRemoveRows(QModelIndex(), row, row);
            d->componentIndex.remove(f->uid);
            d->components.erase(d->components.begin() + static_cast<ptrdiff_t>(i));
            endRemoveRows();
            break;
        }
    }
    appendComponent(ComponentPtr(new Component(this, f->uid, f)));

    scheduleSave();
    invalidateLaunchProfile();
    return true;
}

std::shared_ptr<LaunchProfile> PackProfile::getProfile() const
{
    if (!d->m_profile)
    {
        auto profile = std::make_shared<LaunchProfile>();
        for (const auto& file : std::as_const(d->components))
        {
            qCDebug(lcMinecraft) << "Applying" << file->getID()
                     << (file->getProblemSeverity() == ProblemSeverity::Error
                             ? "ERROR"
                             : "GOOD");
            file->applyTo(profile.get());
        }
        d->m_profile = profile;
    }
    return d->m_profile;
}

bool PackProfile::setComponentVersion(const QString& uid,
                                      const QString& version, bool important)
{
    auto iter = d->componentIndex.find(uid);
    if (iter != d->componentIndex.end())
    {
        Component* component = *iter;
        // set existing
        if (component->revert())
        {
            component->setVersion(version);
            component->setImportant(important);
            invalidateLaunchProfile();
            return true;
        }
        return false;
    }
    else
    {
        // add new
        ComponentPtr component(new Component(this, uid));
        component->m_version = version;
        component->m_important = important;
        appendComponent(std::move(component));
        invalidateLaunchProfile();
        return true;
    }
}

QString PackProfile::getComponentVersion(const QString& uid) const
{
    const auto iter = d->componentIndex.find(uid);
    if (iter != d->componentIndex.end())
    {
        return (*iter)->getVersion();
    }
    return QString();
}

void PackProfile::disableInteraction(bool disable)
{
    if (d->interactionDisabled != disable)
    {
        d->interactionDisabled = disable;
        auto size = d->components.size();
        if (size)
        {
            Q_EMIT dataChanged(index(0), index(size - 1));
        }
    }
}

ModAPI::ModLoaderTypes PackProfile::getModLoaders()
{
    ModAPI::ModLoaderTypes result = ModAPI::Unspecified;

    for (auto it = modloaderMapping.cbegin(); it != modloaderMapping.cend();
         ++it)
    {
        Component* c = getComponent(it.key());
        if (c != nullptr && c->isEnabled())
        {
            result |= it.value();
        }
    }
    return result;
}

#include "moc_PackProfile.cpp"
