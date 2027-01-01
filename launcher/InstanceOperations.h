// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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

#include <QLatin1StringView>
#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVariant>

#include "BaseVersion.h"
#include "InstanceGroups.h"
#include "Result.h"
#include "minecraft/MinecraftInstance.h"
#include "modplatform/ModTypes.h"

class IconList;
class InstanceList;

namespace Meta
{
class VersionList;
}

namespace InstanceOperations
{

struct ModLoaderDescriptor
{
    QLatin1StringView name;
    QLatin1StringView uid;
    ModPlatform::ModLoaderType type;
    bool filter_by_minecraft;
};

[[nodiscard]] const ModLoaderDescriptor* findModLoader(
    QStringView name_or_uid) noexcept;
[[nodiscard]] bool isLoaderCompatibleWithMinecraft(
    const ModLoaderDescriptor& loader, const QString& mc_version);
[[nodiscard]] Result<BaseVersionPtr> selectComponentVersion(
    const Meta::VersionList& list, QStringView uid, const QString& mc_version,
    const QString& requested_version = QString());

enum class ErrorKind
{
    InvalidInput,
    NotFound,
    AlreadyExists,
    NotRemovable,
    InvalidInstance,
    Failed
};

struct OperationError
{
    ErrorKind kind = ErrorKind::Failed;
    QString message;
};

template <typename T = void>
using OpResult = Expected<T, OperationError>;

[[nodiscard]] Result<QString> validateInstanceName(QStringView name);
[[nodiscard]] Result<QString> validateGroupName(QStringView group);
[[nodiscard]] OpResult<> validateIconKey(const IconList& icons,
                                         const QString& key);

[[nodiscard]] OpResult<QString> renameInstance(MinecraftInstance& instance,
                                               QStringView new_name);
[[nodiscard]] OpResult<QString> setInstanceGroup(InstanceList& list,
                                                 const InstanceId& id,
                                                 QStringView group);
[[nodiscard]] OpResult<QString> setInstanceIcon(MinecraftInstance& instance,
                                                const IconList& icons,
                                                const QString& icon_key);
[[nodiscard]] OpResult<> setInstanceNotes(MinecraftInstance& instance,
                                          const QString& notes);

struct LoaderSummary
{
    QString name;
    QString uid;
    QString version;
};

struct InstanceSummary
{
    QString id;
    QString name;
    QString minecraft_version;
    QList<LoaderSummary> loaders;
    QString group;
    QString icon;
    QString notes;
    QString path;
    bool valid = true;
};

[[nodiscard]] InstanceSummary summarizeInstance(
    const InstanceList& list, const MinecraftInstance& instance);
[[nodiscard]] QList<InstanceSummary> listInstances(const InstanceList& list);

struct ComponentSummary
{
    QString uid;
    QString name;
    QString version;
    bool enabled = true;
    bool important = false;
    bool dependency_only = false;
    bool custom = false;
    bool removable = true;
};

[[nodiscard]] OpResult<QString> validateComponentChange(
    MinecraftInstance& instance, QStringView uid_or_alias,
    const QString& requested_version, bool must_exist,
    QString* out_mc_version = nullptr);
[[nodiscard]] OpResult<QList<ComponentSummary>> listComponents(
    MinecraftInstance& instance);
[[nodiscard]] OpResult<QString> setComponentVersion(
    MinecraftInstance& instance, QStringView uid_or_alias,
    const QString& version, QStringList* warnings = nullptr);
[[nodiscard]] OpResult<QString> addComponent(
    MinecraftInstance& instance, QStringView uid_or_alias,
    const QString& version);
[[nodiscard]] OpResult<QString> addEmptyComponent(
    MinecraftInstance& instance, QStringView uid, QStringView name);
[[nodiscard]] OpResult<QString> removeComponent(
    MinecraftInstance& instance, QStringView uid_or_alias);

enum class SettingType
{
    Path,
    IntMiB,
    String
};

struct InstanceSettingValue
{
    QString cli_key;
    SettingType type = SettingType::String;
    QVariant value;
    QVariant default_value;
    bool overridden = false;
};

[[nodiscard]] QStringList allowedInstanceSettingKeys();
[[nodiscard]] OpResult<QList<InstanceSettingValue>> getAllInstanceSettings(
    MinecraftInstance& instance);
[[nodiscard]] OpResult<InstanceSettingValue> getInstanceSetting(
    MinecraftInstance& instance, QStringView cli_key);
[[nodiscard]] OpResult<InstanceSettingValue> setInstanceSetting(
    MinecraftInstance& instance, QStringView cli_key, const QString& raw_value,
    const QString& base_dir = QString(),
    QStringList* cleared_inactive_keys = nullptr);
[[nodiscard]] OpResult<InstanceSettingValue> resetInstanceSetting(
    MinecraftInstance& instance, QStringView cli_key);
[[nodiscard]] OpResult<QList<InstanceSettingValue>> resetAllInstanceSettings(
    MinecraftInstance& instance);

}  // namespace InstanceOperations
