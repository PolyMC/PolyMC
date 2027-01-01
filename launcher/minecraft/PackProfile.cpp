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

#include "modplatform/ModTypes.h"

using namespace Qt::StringLiterals;

namespace
{
const QMap<QString, ModPlatform::ModLoaderType> g_modloader_mapping{
    {u"net.minecraftforge"_s, ModPlatform::Forge},
    {u"net.neoforged.neoforge"_s, ModPlatform::NeoForge},
    {u"net.neoforged"_s, ModPlatform::NeoForge},
    {u"com.mumfrey.liteloader"_s, ModPlatform::LiteLoader},
    {u"net.fabricmc.fabric-loader"_s, ModPlatform::Fabric},
    {u"org.quiltmc.quilt-loader"_s, ModPlatform::Quilt}};
}  // namespace

PackProfile::PackProfile(MinecraftInstance* instance) : QAbstractListModel()
{
    d.reset(new PackProfileData);
    d->m_instance = instance;
    d->m_saveTimer.setSingleShot(true);
    d->m_saveTimer.setInterval(5000);
    d->interactionDisabled = instance->isRunning();
    connect(d->m_instance, &MinecraftInstance::runningStatusChanged, this,
            &PackProfile::disableInteraction);
    connect(&d->m_saveTimer, &QTimer::timeout, this,
            &PackProfile::save_internal);
}

PackProfile::~PackProfile()
{
    saveNow();
}

// BEGIN: component file format

namespace
{
constexpr int g_current_components_file_version = 1;

QJsonObject componentToJsonV1(const Component* component)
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

bool isSafeComponentPathPart(const QString& value)
{
    return FS::isSafeFileName(value);
}

[[nodiscard]] Result<ComponentPtr> componentFromJsonV1(
    PackProfile* parent, const QString& /*pattern*/, const QJsonObject& obj)
{
    // critical
    PTRY_VAR(const QString uid, Json::requireString(obj.value("uid"_L1)));
    // The uid is used as a file name in the patches and meta folders, so it
    // must not be able to point anywhere else
    if (!isSafeComponentPathPart(uid))
    {
        return Unexpected(u"Invalid component uid: %1"_s.arg(uid));
    }
    const auto version = Json::ensureString(obj.value("version"_L1));
    if (!version.isEmpty() && !isSafeComponentPathPart(version))
    {
        return Unexpected(u"Invalid component version: %1"_s.arg(version));
    }
    ComponentPtr component(new Component(parent, uid));
    component->m_version = version;
    component->m_dependencyOnly =
        Json::ensureBoolean(obj.value("dependencyOnly"_L1), false);
    component->m_important =
        Json::ensureBoolean(obj.value("important"_L1), false);

    // cached
    // TODO @RESILIENCE: ignore invalid values/structure here?
    component->m_cachedVersion =
        Json::ensureString(obj.value("cachedVersion"_L1));
    component->m_cachedName = Json::ensureString(obj.value("cachedName"_L1));
    PTRY_ASSIGN(component->m_cachedRequires,
                Meta::parseRequires(obj, u"cachedRequires"_s));
    PTRY_ASSIGN(component->m_cachedConflicts,
                Meta::parseRequires(obj, u"cachedConflicts"_s));
    component->m_cachedVolatile =
        Json::ensureBoolean(obj.value("cachedVolatile"_L1), false);
    const bool disabled = Json::ensureBoolean(obj.value("disabled"_L1), false);
    component->setEnabled(!disabled);
    return component;
}

// Save the given component container data to a file
bool savePackProfile(const QString& filename,
                     const ComponentContainer& container,
                     const Component* skip = nullptr)
{
    QJsonObject obj;
    obj.insert(u"formatVersion"_s, g_current_components_file_version);
    QJsonArray components_array;
    for (const auto& component : container)
    {
        if (component.get() == skip)
        {
            continue;
        }
        components_array.append(componentToJsonV1(component.get()));
    }
    obj.insert(u"components"_s, components_array);
    const auto data = QJsonDocument(obj).toJson(QJsonDocument::Indented);
    if (const auto res = FS::write(filename, data); !res)
    {
        qCWarning(lcMinecraft) << res.error();
        return false;
    }
    return true;
}

[[nodiscard]] Result<ComponentContainer> parsePackProfile(
    PackProfile* parent, const QJsonDocument& doc, const QString& pattern)
{
    PTRY_VAR(const auto obj, Json::requireObject(doc));
    // check order file version.
    PTRY_VAR(const auto version,
             Json::requireInteger(obj.value("formatVersion"_L1)));
    if (version != g_current_components_file_version)
    {
        return Unexpected(u"Invalid component file version, expected %1"_s.arg(
            g_current_components_file_version));
    }
    PTRY_VAR(const QJsonArray components_array,
             Json::requireArray(obj.value("components"_L1)));
    ComponentContainer container;
    container.reserve(static_cast<size_t>(components_array.size()));
    for (const auto item : components_array)
    {
        PTRY_VAR(const auto component_obj,
                 Json::requireObject(item, "Component must be an object."_L1));
        PTRY_VAR(auto component,
                 componentFromJsonV1(parent, pattern, component_obj));
        container.push_back(std::move(component));
    }
    return container;
}

// Read the given file into a component container
[[nodiscard]] Result<ComponentContainer> loadPackProfile(
    PackProfile* parent, const QString& filename, const QString& pattern)
{
    if (!QFileInfo::exists(filename))
    {
        return Unexpected(
            u"Components file does not exist: %1"_s.arg(filename));
    }
    PTRY_VAR(const auto raw, FS::read(filename));

    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &error);
    if (error.error != QJsonParseError::NoError)
    {
        return Unexpected(
            u"Couldn't parse %1: %2"_s.arg(filename, error.errorString()));
    }

    auto parsed = parsePackProfile(parent, doc, pattern);
    if (!parsed)
    {
        return Unexpected(
            u"Couldn't parse %1: %2"_s.arg(filename, parsed.error()));
    }
    return parsed;
}
}  // namespace

// END: component file format

// BEGIN: save/load logic

bool PackProfile::saveNow()
{
    if (saveIsScheduled())
    {
        d->m_saveTimer.stop();
        return save_internal();
    }
    return true;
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
    if (d->m_instance && d->m_instance->settings() &&
        d->m_instance->settings()->isReadOnly())
    {
        return;
    }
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
        qCDebug(lcMinecraft)
            << "Component list save is scheduled for" << d->m_instance->name();
    }
    d->m_saveTimer.start();
}

RuntimeContext PackProfile::runtimeContext() const
{
    return d->m_instance->runtimeContext();
}

QString PackProfile::componentsFilePath() const
{
    return FS::pathCombine(d->m_instance->instanceRoot(), u"mmc-pack.json"_s);
}

QString PackProfile::patchesPattern() const
{
    return FS::pathCombine(d->m_instance->instanceRoot(), u"patches"_s,
                           u"%1.json"_s);
}

QString PackProfile::patchFilePathForUid(const QString& uid) const
{
    // Don't use QString::arg() on the pattern here, the instance path may
    // contain things like %1 itself
    return FS::pathCombine(d->m_instance->instanceRoot(), u"patches"_s,
                           uid + u".json"_s);
}

bool PackProfile::save_internal()
{
    if (d->m_instance && d->m_instance->settings() &&
        d->m_instance->settings()->isReadOnly())
    {
        d->dirty = false;
        return true;
    }
    qCDebug(lcMinecraft) << "Component list save performed now for"
                         << d->m_instance->name();
    const auto filename = componentsFilePath();
    const bool ok = savePackProfile(filename, d->components);
    if (ok)
    {
        d->dirty = false;
    }
    return ok;
}

Result<> PackProfile::load()
{
    const auto filename = componentsFilePath();

    // load the new component list and swap it with the current one...
    auto new_components_res = loadPackProfile(this, filename, patchesPattern());
    if (!new_components_res)
    {
        qCCritical(lcMinecraft)
            << "Failed to load the component config for instance"
            << d->m_instance->name() << ":" << new_components_res.error();
        return Unexpected(
            tr("Failed to load the component config for instance %1: %2")
                .arg(d->m_instance->name(), new_components_res.error()));
    }

    ComponentContainer new_components = std::move(new_components_res).value();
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
    for (auto& component : new_components)
    {
        if (d->componentIndex.contains(component->m_uid))
        {
            qCWarning(lcMinecraft)
                << "Ignoring duplicate component entry" << component->m_uid;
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
    return {};
}

Result<> PackProfile::ensureLoaded()
{
    if (d->loaded)
    {
        return {};
    }
    if (d->m_updateTask)
    {
        return Unexpected(tr("Component update is already in progress."));
    }
    if (auto res = load(); !res)
    {
        return res;
    }
    for (const auto& component : d->components)
    {
        if (!component->m_loaded)
        {
            component->loadLocalPatch(false);
        }
    }
    return {};
}

void PackProfile::discardPendingSaveAndReload()
{
    d->m_saveTimer.stop();
    d->dirty = false;
    invalidateLaunchProfile();
    if (d->m_updateTask)
    {
        return;
    }
    if (const auto res = load(); !res)
    {
        qCWarning(lcMinecraft)
            << "Failed to reload component list after save failure:"
            << res.error();
        beginResetModel();
        for (const auto& component : std::as_const(d->components))
        {
            disconnect(component.get(), &Component::dataChanged, this,
                       &PackProfile::componentDataChanged);
        }
        d->components.clear();
        d->componentIndex.clear();
        d->loaded = false;
        endResetModel();
        return;
    }
    for (const auto& component : d->components)
    {
        if (!component->m_loaded)
        {
            component->loadLocalPatch(false);
        }
    }
}

Result<> PackProfile::reload(Net::Mode netmode)
{
    // Do not reload when the update/resolve task is running. It is in control.
    if (d->m_updateTask)
    {
        return {};
    }

    // flush any scheduled saves to not lose state
    saveNow();

    // FIXME: differentiate when a reapply is required by propagating state from
    // components
    invalidateLaunchProfile();

    PTRY(load());
    return resolve(netmode);
}

Task* PackProfile::getCurrentTask() const
{
    return d->m_updateTask.get();
}

Result<> PackProfile::resolve(Net::Mode netmode)
{
    // A previous resolve may still be running. Its results are outdated now,
    // and they would reset the new task when they come in, so stop listening to
    // it.
    if (d->m_updateTask)
    {
        disconnect(d->m_updateTask.get(), nullptr, this, nullptr);
    }
    auto* update_task = new ComponentUpdateTask(netmode, this);
    const QPointer<ComponentUpdateTask> task_guard(update_task);
    d->m_updateTask.reset(update_task);
    connect(update_task, &ComponentUpdateTask::succeeded, this,
            &PackProfile::updateSucceeded);
    connect(update_task, &ComponentUpdateTask::failed, this,
            &PackProfile::updateFailed);
    connect(update_task, &ComponentUpdateTask::aborted, this,
            &PackProfile::updateAborted);
    update_task->start();
    if (!d->m_updateTask && task_guard && !task_guard->wasSuccessful())
    {
        return Unexpected(task_guard->failReason());
    }
    return {};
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
    updateFailed(u"Aborted"_s);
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
    const auto id = component->getID();
    if (id.isEmpty())
    {
        qCWarning(lcMinecraft) << "Attempt to add a component with empty ID!";
        return;
    }
    if (d->componentIndex.contains(id))
    {
        qCWarning(lcMinecraft)
            << "Attempt to add a component that is already present!";
        return;
    }
    if (index > d->components.size())
    {
        index = d->components.size();
    }
    Component* raw = component.get();
    beginInsertRows(QModelIndex(), static_cast<int>(index),
                    static_cast<int>(index));
    d->components.insert(d->components.begin() + static_cast<ptrdiff_t>(index),
                         std::move(component));
    d->componentIndex[id] = raw;
    endInsertRows();
    connect(raw, &Component::dataChanged, this,
            &PackProfile::componentDataChanged);
    scheduleSave();
}

void PackProfile::componentDataChanged()
{
    auto* sender_component = qobject_cast<Component*>(sender());
    if (!sender_component)
    {
        qCWarning(lcMinecraft)
            << "PackProfile got dataChenged signal from a non-Component!";
        return;
    }
    if (sender_component->getID() == "net.minecraft"_L1)
    {
        Q_EMIT minecraftChanged();
    }
    // figure out which one is it... in a seriously dumb way.
    int index = 0;
    for (const auto& component : std::as_const(d->components))
    {
        if (component.get() == sender_component)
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
    qCWarning(lcMinecraft)
        << "PackProfile got dataChenged signal from a Component which "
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
        qCWarning(lcMinecraft)
            << "Patch" << patch->getID() << "is non-removable";
        return false;
    }

    const QString patch_id = patch->getID();
    const bool read_only = d->m_instance && d->m_instance->settings() &&
                           d->m_instance->settings()->isReadOnly();
    if (d->loaded && !read_only)
    {
        if (!savePackProfile(componentsFilePath(), d->components, patch))
        {
            qCCritical(lcMinecraft)
                << "Patch" << patch_id
                << "could not be removed: failed to save component list";
            return false;
        }
        d->m_saveTimer.stop();
        d->dirty = false;
    }

    ComponentPtr removed;
    beginRemoveRows(QModelIndex(), index, index);
    d->componentIndex.remove(patch_id);
    removed = std::move(d->components[static_cast<size_t>(index)]);
    d->components.erase(d->components.begin() + index);
    endRemoveRows();
    invalidateLaunchProfile();

    if (!read_only && !removeComponent_internal(removed.get()))
    {
        qCCritical(lcMinecraft)
            << "Patch" << patch_id << "could not be removed";
        return false;
    }
    return true;
}

bool PackProfile::remove(const QString& id)
{
    int index = 0;
    for (const auto& patch : std::as_const(d->components))
    {
        if (patch->getID() == id)
        {
            return remove(index);
        }
        index++;
    }
    return false;
}

bool PackProfile::customize(int index)
{
    auto* patch = getComponent(index);
    if (!patch)
    {
        return false;
    }
    if (!patch->isCustomizable())
    {
        qCDebug(lcMinecraft)
            << "Patch" << patch->getID() << "is not customizable";
        return false;
    }
    if (!patch->customize())
    {
        qCCritical(lcMinecraft)
            << "Patch" << patch->getID() << "could not be customized";
        return false;
    }
    invalidateLaunchProfile();
    scheduleSave();
    return true;
}

bool PackProfile::revertToBase(int index)
{
    auto* patch = getComponent(index);
    if (!patch)
    {
        return false;
    }
    if (!patch->isRevertible())
    {
        qCDebug(lcMinecraft)
            << "Patch" << patch->getID() << "is not revertible";
        return false;
    }
    if (!patch->revert())
    {
        qCCritical(lcMinecraft)
            << "Patch" << patch->getID() << "could not be reverted";
        return false;
    }
    invalidateLaunchProfile();
    scheduleSave();
    return true;
}

Component* PackProfile::getComponent(const QString& id) const
{
    const auto iter = d->componentIndex.constFind(id);
    if (iter == d->componentIndex.cend())
    {
        return nullptr;
    }
    return iter.value();
}

Component* PackProfile::getComponent(int index) const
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

    const int row = index.row();
    const int column = index.column();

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
                        return tr("%1 (Custom)").arg(patch->getVersion());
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
                    const auto severity = patch->getProblemSeverity();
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

    if (role == Qt::CheckStateRole && index.column() == NameColumn)
    {
        Component* component =
            d->components[static_cast<size_t>(index.row())].get();
        return component->setEnabled(!component->isEnabled());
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

    Qt::ItemFlags out_flags = Qt::ItemIsSelectable | Qt::ItemIsEnabled;

    const int row = index.row();

    if (row < 0 || static_cast<size_t>(row) >= d->components.size())
    {
        return Qt::NoItemFlags;
    }

    Component* patch = d->components.at(static_cast<size_t>(row)).get();
    if (index.column() == NameColumn && patch->canBeDisabled() &&
        !d->interactionDisabled)
    {
        out_flags |= Qt::ItemIsUserCheckable;
    }
    return out_flags;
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
    int target_index = direction == MoveUp ? index - 1 : index + 1;

    if (index < 0 || static_cast<size_t>(index) >= d->components.size())
    {
        return;
    }
    if (target_index >= rowCount())
    {
        target_index = rowCount() - 1;
    }
    if (target_index < 0)
    {
        target_index = 0;
    }
    if (index == target_index)
    {
        return;
    }
    const int target_gap =
        target_index > index ? target_index + 1 : target_index;

    auto* from = getComponent(index);
    auto* to = getComponent(target_index);

    if (!to->isMoveable() || !from->isMoveable())
    {
        return;
    }
    if (!beginMoveRows(QModelIndex(), index, index, QModelIndex(), target_gap))
    {
        return;
    }
    std::swap(d->components[static_cast<size_t>(index)],
              d->components[static_cast<size_t>(target_index)]);
    endMoveRows();
    invalidateLaunchProfile();
    scheduleSave();
}

void PackProfile::invalidateLaunchProfile()
{
    d->m_profile.reset();
}

void PackProfile::installJarMods(const QStringList& files)
{
    installJarMods_internal(files);
}

void PackProfile::installCustomJar(const QString& filepath)
{
    installCustomJar_internal(filepath);
}

bool PackProfile::installEmpty(const QString& uid, const QString& name)
{
    const QString patch_dir =
        FS::pathCombine(d->m_instance->instanceRoot(), u"patches"_s);
    if (!FS::ensureFolderPathExists(patch_dir))
    {
        return false;
    }
    auto version_file = std::make_shared<VersionFile>();
    version_file->name = name;
    version_file->uid = uid;
    version_file->version = u"1"_s;
    const QString patch_filename = FS::pathCombine(patch_dir, uid + u".json"_s);
    if (const auto res = FS::write(
            patch_filename,
            OneSixVersionFormat::versionFileToJson(version_file).toJson());
        !res)
    {
        qCCritical(lcMinecraft) << "Error writing patch file" << patch_filename
                                << ":" << res.error();
        return false;
    }

    appendComponent(
        ComponentPtr(new Component(this, version_file->uid, version_file)));
    scheduleSave();
    invalidateLaunchProfile();
    return true;
}

namespace
{
bool removeLocalLibraryFiles(const RuntimeContext& context,
                             const QString& basepath, const LibraryPtr& lib)
{
    if (!lib || !lib->isLocal())
    {
        return true;
    }
    QStringList jars;
    QStringList native_jars;
    QStringList native32;
    QStringList native64;
    lib->getApplicableFiles(context, jars, native_jars, native32, native64,
                            basepath);
    bool removed = true;
    for (const QString& path : jars)
    {
        if (QFileInfo::exists(path) && !QFile::remove(path))
        {
            qCCritical(lcMinecraft)
                << "File" << path << "could not be removed.";
            removed = false;
        }
    }
    return removed;
}
}  // namespace

bool PackProfile::removeComponent_internal(Component* patch)
{
    bool ok = true;
    // first, remove the patch file. this ensures it's not used anymore
    const auto filename = patch->getFilename();
    if (filename.size())
    {
        QFile patch_file(filename);
        if (patch_file.exists() && !patch_file.remove())
        {
            qCCritical(lcMinecraft)
                << "File" << filename
                << "could not be removed because:" << patch_file.errorString();
            return false;
        }
    }

    const auto version_file = patch->getVersionFile();
    if (version_file)
    {
        const auto& jar_mods = version_file->jarMods;
        for (const auto& jarmod : jar_mods)
        {
            ok &= preRemoveJarMod(jarmod);
        }

        const RuntimeContext& context = d->m_instance->runtimeContext();
        const QString local_lib_path = d->m_instance->getLocalLibraryPath();
        if (version_file->mainJar)
        {
            ok &= removeLocalLibraryFiles(context, local_lib_path,
                                          version_file->mainJar);
        }
        for (const auto& lib : version_file->libraries)
        {
            ok &= removeLocalLibraryFiles(context, local_lib_path, lib);
        }
    }
    return ok;
}

bool PackProfile::preRemoveJarMod(const std::shared_ptr<Library>& jarmod)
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
    const QFileInfo file_info(jar[0]);
    if (file_info.exists())
    {
        QFile jar_mod_file(jar[0]);
        if (!jar_mod_file.remove())
        {
            qCCritical(lcMinecraft)
                << "File" << jar[0] << "could not be removed because:"
                << jar_mod_file.errorString();
            return false;
        }
        return true;
    }
    return true;
}

bool PackProfile::installJarMods_internal(const QStringList& filepaths)
{
    const QString patch_dir =
        FS::pathCombine(d->m_instance->instanceRoot(), u"patches"_s);
    if (!FS::ensureFolderPathExists(patch_dir))
    {
        return false;
    }

    if (!FS::ensureFolderPathExists(d->m_instance->jarModsDir()))
    {
        return false;
    }

    for (const auto& filepath : filepaths)
    {
        const QFileInfo source_info(filepath);
        const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QString target_filename = id + u".jar"_s;
        const QString target_id = u"org.multimc.jarmod."_s + id;
        const QString target_name =
            source_info.completeBaseName() + u" (jar mod)"_s;
        const QString final_path =
            FS::pathCombine(d->m_instance->jarModsDir(), target_filename);

        const QFileInfo target_info(final_path);
        if (target_info.exists())
        {
            return false;
        }

        if (!QFile::copy(source_info.absoluteFilePath(),
                         target_info.absoluteFilePath()))
        {
            return false;
        }

        auto version_file = std::make_shared<VersionFile>();
        auto jar_mod = std::make_shared<Library>();
        jar_mod->setRawName(
            GradleSpecifier(u"org.multimc.jarmods:"_s + id + u":1"_s));
        jar_mod->setFilename(target_filename);
        jar_mod->setDisplayName(source_info.completeBaseName());
        jar_mod->setHint(u"local"_s);
        version_file->jarMods.append(jar_mod);
        version_file->name = target_name;
        version_file->uid = target_id;
        const QString patch_filename =
            FS::pathCombine(patch_dir, target_id + u".json"_s);

        if (const auto res = FS::write(
                patch_filename,
                OneSixVersionFormat::versionFileToJson(version_file).toJson());
            !res)
        {
            qCCritical(lcMinecraft)
                << "Error writing patch file" << patch_filename << ":"
                << res.error();
            return false;
        }

        appendComponent(
            ComponentPtr(new Component(this, version_file->uid, version_file)));
    }
    scheduleSave();
    invalidateLaunchProfile();
    return true;
}

bool PackProfile::installCustomJar_internal(const QString& filepath)
{
    const QString patch_dir =
        FS::pathCombine(d->m_instance->instanceRoot(), u"patches"_s);
    if (!FS::ensureFolderPathExists(patch_dir))
    {
        return false;
    }

    const QString lib_dir = d->m_instance->getLocalLibraryPath();
    if (!FS::ensureFolderPathExists(lib_dir))
    {
        return false;
    }

    const auto specifier = GradleSpecifier(u"org.multimc:customjar:1"_s);
    const QFileInfo source_info(filepath);
    const QString target_filename = specifier.getFileName();
    const QString target_id = specifier.artifactId();
    const QString target_name =
        source_info.completeBaseName() + u" (custom jar)"_s;
    const QString final_path = FS::pathCombine(lib_dir, target_filename);

    const QFileInfo jar_info(final_path);
    if (jar_info.exists() && !QFile::remove(final_path))
    {
        return false;
    }
    if (!QFile::copy(filepath, final_path))
    {
        return false;
    }

    auto version_file = std::make_shared<VersionFile>();
    auto custom_jar = std::make_shared<Library>();
    custom_jar->setRawName(specifier);
    custom_jar->setDisplayName(source_info.completeBaseName());
    custom_jar->setHint(u"local"_s);
    version_file->mainJar = custom_jar;
    version_file->name = target_name;
    version_file->uid = target_id;
    const QString patch_filename =
        FS::pathCombine(patch_dir, target_id + u".json"_s);

    if (const auto res = FS::write(
            patch_filename,
            OneSixVersionFormat::versionFileToJson(version_file).toJson());
        !res)
    {
        qCCritical(lcMinecraft)
            << "Error writing patch file" << patch_filename << ":"
            << res.error();
        return false;
    }

    for (size_t i = 0; i < d->components.size(); ++i)
    {
        if (d->components[i]->getID() == version_file->uid)
        {
            const int row = static_cast<int>(i);
            beginRemoveRows(QModelIndex(), row, row);
            d->componentIndex.remove(version_file->uid);
            d->components.erase(d->components.begin() +
                                static_cast<ptrdiff_t>(i));
            endRemoveRows();
            break;
        }
    }
    appendComponent(
        ComponentPtr(new Component(this, version_file->uid, version_file)));

    scheduleSave();
    invalidateLaunchProfile();
    return true;
}

std::shared_ptr<LaunchProfile> PackProfile::getProfile() const
{
    if (!d->m_profile)
    {
        auto profile = std::make_shared<LaunchProfile>();
        for (const auto& component : std::as_const(d->components))
        {
            qCDebug(lcMinecraft)
                << "Applying" << component->getID()
                << (component->getProblemSeverity() == ProblemSeverity::Error
                        ? "ERROR"
                        : "GOOD");
            component->applyTo(profile.get());
        }
        d->m_profile = profile;
    }
    return d->m_profile;
}

bool PackProfile::setComponentVersion(const QString& uid,
                                      const QString& version, bool important)
{
    bool updated = false;
    const auto iter = d->componentIndex.constFind(uid);
    if (iter != d->componentIndex.cend())
    {
        Component* component = iter.value();
        // set existing
        if (component->revert())
        {
            component->setVersion(version);
            component->setImportant(important);
            invalidateLaunchProfile();
            updated = true;
        }
    }
    else
    {
        // add new
        ComponentPtr component(new Component(this, uid));
        component->m_version = version;
        component->m_important = important;
        appendComponent(std::move(component));
        invalidateLaunchProfile();
        updated = true;
    }

    if (updated && uid == "net.minecraft"_L1)
    {
        for (const QString& mapping_uid :
             {u"net.fabricmc.intermediary"_s, u"org.quiltmc.hashed"_s})
        {
            const auto mapping_it = d->componentIndex.constFind(mapping_uid);
            if (mapping_it != d->componentIndex.cend())
            {
                Component* mapping = mapping_it.value();
                if (!mapping->isCustom() && mapping->getVersion() != version)
                {
                    mapping->setVersion(version);
                }
            }
        }
    }

    return updated;
}

QString PackProfile::getComponentVersion(const QString& uid) const
{
    const auto iter = d->componentIndex.constFind(uid);
    if (iter != d->componentIndex.cend())
    {
        return iter.value()->getVersion();
    }
    return QString();
}

void PackProfile::disableInteraction(bool disable)
{
    if (d->interactionDisabled != disable)
    {
        d->interactionDisabled = disable;
        const auto size = d->components.size();
        if (size)
        {
            Q_EMIT dataChanged(index(0), index(static_cast<int>(size - 1)));
        }
    }
}

ModPlatform::ModLoaderTypes PackProfile::getModLoaders() const
{
    ModPlatform::ModLoaderTypes result = ModPlatform::Unspecified;

    for (auto it = g_modloader_mapping.cbegin();
         it != g_modloader_mapping.cend(); ++it)
    {
        Component* component = getComponent(it.key());
        if (component != nullptr && component->isEnabled())
        {
            result |= it.value();
        }
    }
    return result;
}

#include "moc_PackProfile.cpp"
