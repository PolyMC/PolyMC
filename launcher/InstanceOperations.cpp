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

#include "InstanceOperations.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QUuid>

#include <algorithm>
#include <iterator>
#include <limits>
#include <utility>

#include "FileSystem.h"
#include "InstanceList.h"
#include "Logging.h"
#include "Version.h"
#include "icons/IconList.h"
#include "meta/Version.h"
#include "meta/VersionList.h"
#include "minecraft/Component.h"
#include "minecraft/PackProfile.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

namespace InstanceOperations
{

namespace
{

constexpr ModLoaderDescriptor k_mod_loaders[] = {
    {"forge"_L1, "net.minecraftforge"_L1, ModPlatform::Forge, true},
    {"neoforge"_L1, "net.neoforged.neoforge"_L1, ModPlatform::NeoForge, true},
    {"fabric"_L1, "net.fabricmc.fabric-loader"_L1, ModPlatform::Fabric, false},
    {"quilt"_L1, "org.quiltmc.quilt-loader"_L1, ModPlatform::Quilt, false},
    {"liteloader"_L1, "com.mumfrey.liteloader"_L1, ModPlatform::LiteLoader,
     true},
};

struct InstanceSettingDescriptor
{
    QLatin1StringView cli_key;
    QLatin1StringView setting_key;
    QLatin1StringView override_key;
    SettingType type;
    int min_value;
    int max_value;
};

constexpr InstanceSettingDescriptor k_instance_settings[] = {
    {"java-path"_L1, "JavaPath"_L1, "OverrideJavaLocation"_L1,
     SettingType::Path, 0, 0},
    {"min-memory"_L1, "MinMemAlloc"_L1, "OverrideMemory"_L1,
     SettingType::IntMiB, 1, std::numeric_limits<int>::max()},
    {"max-memory"_L1, "MaxMemAlloc"_L1, "OverrideMemory"_L1,
     SettingType::IntMiB, 8, std::numeric_limits<int>::max()},
    {"perm-gen"_L1, "PermGen"_L1, "OverrideMemory"_L1, SettingType::IntMiB, 64,
     999999999},
    {"jvm-args"_L1, "JvmArgs"_L1, "OverrideJavaArgs"_L1, SettingType::String, 0,
     0},
    {"pre-launch-command"_L1, "PreLaunchCommand"_L1, "OverrideCommands"_L1,
     SettingType::String, 0, 0},
    {"post-exit-command"_L1, "PostExitCommand"_L1, "OverrideCommands"_L1,
     SettingType::String, 0, 0},
    {"wrapper-command"_L1, "WrapperCommand"_L1, "OverrideCommands"_L1,
     SettingType::String, 0, 0},
};

const InstanceSettingDescriptor* findInstanceSetting(
    QStringView cli_key) noexcept
{
    const QStringView trimmed = cli_key.trimmed();
    for (const auto& desc : k_instance_settings)
    {
        if (trimmed.compare(desc.cli_key, Qt::CaseInsensitive) == 0)
        {
            return &desc;
        }
    }
    return nullptr;
}

OperationError saveSettingsError(const QString& id)
{
    return {ErrorKind::Failed,
            QObject::tr("Failed to save settings for instance '%1'.").arg(id)};
}

OperationError saveProfileError(const QString& id)
{
    return {
        ErrorKind::Failed,
        QObject::tr("Failed to save component profile for instance '%1'.")
            .arg(id)};
}

OperationError unknownSettingError(QStringView cli_key)
{
    return {ErrorKind::InvalidInput,
            QObject::tr("Unknown instance setting '%1'. Allowed keys: %2.")
                .arg(cli_key.toString(),
                     allowedInstanceSettingKeys().join(u", "_s))};
}

bool hasSingleLineControlChars(QStringView value) noexcept
{
    for (const QChar ch : value)
    {
        if (ch.unicode() < 0x20 || ch.unicode() == 0x7f)
        {
            return true;
        }
    }
    return false;
}

bool summaryIdLess(const InstanceSummary& left, const InstanceSummary& right)
{
    const int ci = left.id.compare(right.id, Qt::CaseInsensitive);
    if (ci != 0)
    {
        return ci < 0;
    }
    return left.id < right.id;
}

QString effectiveComponentVersion(const Component& component)
{
    const QString ver = component.getVersion();
    if (component.isCustom() && !ver.isEmpty())
    {
        return ver;
    }
    return !component.m_version.isEmpty() ? component.m_version : ver;
}

bool metaVersionMatchesMinecraft(const Meta::Version& version,
                                 const QString& mc_version)
{
    for (const auto& req : version.required())
    {
        if (req.uid == "net.minecraft"_L1)
        {
            return req.equalsVersion == mc_version;
        }
    }
    return false;
}

bool isOverrideGateActive(const SettingsObject& settings,
                          QLatin1StringView override_key)
{
    if (override_key == "OverrideJavaLocation"_L1 ||
        override_key == "OverrideJavaArgs"_L1)
    {
        return settings.get(QString::fromLatin1(override_key)).toBool() ||
               settings.get(u"OverrideJava"_s).toBool();
    }
    return settings.get(QString::fromLatin1(override_key)).toBool();
}

bool hasAnyOverrideKeyStored(const SettingsObject& settings,
                             QLatin1StringView override_key)
{
    for (const auto& desc : k_instance_settings)
    {
        if (desc.override_key == override_key &&
            settings.hasStoredValue(QString::fromLatin1(desc.setting_key)))
        {
            return true;
        }
    }
    if (override_key == "OverrideJavaLocation"_L1)
    {
        return settings.hasStoredValue(u"IgnoreJavaCompatibility"_s) ||
               settings.hasStoredValue(u"IgnoreJavaSecWarn"_s);
    }
    return false;
}

void migrateLegacyJavaOverride(SettingsObject& settings)
{
    if (!settings.get(u"OverrideJava"_s).toBool())
    {
        return;
    }
    if (hasAnyOverrideKeyStored(settings, "OverrideJavaLocation"_L1))
    {
        settings.set(u"OverrideJavaLocation"_s, true);
    }
    if (hasAnyOverrideKeyStored(settings, "OverrideJavaArgs"_L1))
    {
        settings.set(u"OverrideJavaArgs"_s, true);
    }
    settings.reset(u"OverrideJava"_s);
}

void maybeClearOverrideGate(SettingsObject& settings,
                            QLatin1StringView override_key)
{
    if (!hasAnyOverrideKeyStored(settings, override_key))
    {
        settings.reset(QString::fromLatin1(override_key));
    }
}

void resetOwnCachedJavaMetadata(SettingsObject& settings)
{
    static const QString k_cache_keys[] = {
        u"JavaTimestamp"_s,        u"JavaVersion"_s,
        u"JavaArchitecture"_s,     u"JavaRealArchitecture"_s,
        u"JavaVendor"_s,
    };
    bool any_stored = false;
    for (const QString& key : k_cache_keys)
    {
        if (settings.hasStoredValue(key))
        {
            any_stored = true;
            break;
        }
    }
    if (!any_stored)
    {
        return;
    }

    // Java cache keys use Mode::Passthrough gated by OverrideJavaLocation:
    // reset() forwards to global settings unless the gate is open.
    const bool gate_was_open =
        isOverrideGateActive(settings, "OverrideJavaLocation"_L1);
    const bool had_gate_stored =
        settings.hasStoredValue(u"OverrideJavaLocation"_s);
    if (!gate_was_open)
    {
        settings.set(u"OverrideJavaLocation"_s, true);
    }
    for (const QString& key : k_cache_keys)
    {
        if (settings.hasStoredValue(key))
        {
            settings.reset(key);
        }
    }
    if (!gate_was_open)
    {
        if (had_gate_stored)
        {
            settings.set(u"OverrideJavaLocation"_s, false);
        }
        else
        {
            settings.reset(u"OverrideJavaLocation"_s);
        }
    }
}

QStringList resetInactiveSiblingKeys(SettingsObject& settings,
                                     QLatin1StringView override_key,
                                     QLatin1StringView target_setting_key)
{
    QStringList cleared;
    for (const auto& desc : k_instance_settings)
    {
        if (desc.override_key == override_key)
        {
            const QString key = QString::fromLatin1(desc.setting_key);
            if (desc.setting_key != target_setting_key &&
                settings.hasStoredValue(key))
            {
                cleared.append(QString::fromLatin1(desc.cli_key));
            }
            settings.reset(key);
        }
    }
    if (override_key == "OverrideJavaLocation"_L1)
    {
        for (const QString& key :
             {u"IgnoreJavaCompatibility"_s, u"IgnoreJavaSecWarn"_s})
        {
            if (settings.hasStoredValue(key))
            {
                cleared.append(key);
            }
            settings.reset(key);
        }
    }
    return cleared;
}

Result<int> parsePositiveIntMiB(const InstanceSettingDescriptor& desc,
                                const QString& raw_value)
{
    if (raw_value.isEmpty())
    {
        return Unexpected(
            QObject::tr("Value for '%1' must be an integer in MiB.")
                .arg(QString::fromLatin1(desc.cli_key)));
    }
    for (const QChar ch : raw_value)
    {
        if (ch < u'0' || ch > u'9')
        {
            return Unexpected(
                QObject::tr(
                    "Invalid value '%1' for '%2': expected a positive integer "
                    "in MiB.")
                    .arg(raw_value, QString::fromLatin1(desc.cli_key)));
        }
    }
    bool ok = false;
    const int parsed = raw_value.toInt(&ok, 10);
    if (!ok || parsed < desc.min_value || parsed > desc.max_value)
    {
        return Unexpected(
            QObject::tr("Value '%1' for '%2' is out of range (%3..%4 MiB).")
                .arg(raw_value, QString::fromLatin1(desc.cli_key))
                .arg(desc.min_value)
                .arg(desc.max_value));
    }
    return parsed;
}

InstanceSettingValue readSettingValue(const SettingsObject& settings,
                                      const InstanceSettingDescriptor& desc)
{
    const QString key = QString::fromLatin1(desc.setting_key);
    const bool gate_active = isOverrideGateActive(settings, desc.override_key);
    InstanceSettingValue out;
    out.cli_key = QString::fromLatin1(desc.cli_key);
    out.type = desc.type;
    out.value = settings.get(key);
    out.default_value = settings.defaultValue(key);
    out.overridden = gate_active && settings.hasStoredValue(key);
    return out;
}

OpResult<> ensureInstanceAccessible(const MinecraftInstance& instance,
                                    bool require_writable, QStringView target)
{
    if (!instance.isValid())
    {
        return Unexpected(OperationError{
            ErrorKind::InvalidInstance,
            QObject::tr("Instance '%1' is not valid.").arg(instance.id())});
    }
    if (require_writable && instance.isRunning())
    {
        return Unexpected(OperationError{
            ErrorKind::InvalidInstance,
            QObject::tr("Cannot modify %1 while instance '%2' is running.")
                .arg(target, instance.id())});
    }
    return {};
}

OpResult<SettingsObjectPtr> editableInstanceSettings(
    MinecraftInstance& instance, bool require_writable)
{
    if (auto ok = ensureInstanceAccessible(instance, require_writable,
                                           u"settings");
        !ok)
    {
        return Unexpected(std::move(ok).error());
    }
    return instance.settings();
}

OpResult<PackProfile*> loadedPackProfile(MinecraftInstance& instance,
                                         bool require_writable)
{
    if (auto ok = ensureInstanceAccessible(instance, require_writable,
                                           u"components");
        !ok)
    {
        return Unexpected(std::move(ok).error());
    }
    auto* profile = instance.getPackProfile();
    if (!profile)
    {
        return Unexpected(OperationError{
            ErrorKind::InvalidInstance,
            QObject::tr("Instance '%1' has no component profile.")
                .arg(instance.id())});
    }
    if (require_writable && profile->getCurrentTask() != nullptr)
    {
        return Unexpected(OperationError{
            ErrorKind::Failed,
            QObject::tr("Component update is already in progress for instance "
                        "'%1'.")
                .arg(instance.id())});
    }
    if (!profile->ensureLoaded())
    {
        return Unexpected(OperationError{
            ErrorKind::Failed,
            QObject::tr("Failed to load component profile for instance '%1'.")
                .arg(instance.id())});
    }
    return profile;
}

OpResult<> checkLoaderCompatibilityForProfile(const PackProfile& profile,
                                              const QString& uid,
                                              const QString& target_version)
{
    if (uid == "net.minecraft"_L1 && !target_version.isEmpty())
    {
        const int count = profile.rowCount();
        for (int i = 0; i < count; ++i)
        {
            const Component* comp = profile.getComponent(i);
            if (!comp || !comp->isEnabled())
            {
                continue;
            }
            const auto* loader = findModLoader(comp->getID());
            if (loader &&
                !isLoaderCompatibleWithMinecraft(*loader, target_version))
            {
                return Unexpected(OperationError{
                    ErrorKind::InvalidInput,
                    QObject::tr(
                        "Mod loader '%1' is not supported for Minecraft %2. "
                        "Remove it before changing the Minecraft version.")
                        .arg(QString::fromLatin1(loader->name),
                             target_version)});
            }
        }
        return {};
    }

    const auto* loader = findModLoader(uid);
    if (!loader)
    {
        return {};
    }
    const auto* mc_component = profile.getComponent(u"net.minecraft"_s);
    if (!mc_component)
    {
        return {};
    }
    const QString mc_version = effectiveComponentVersion(*mc_component);
    if (mc_version.isEmpty())
    {
        return {};
    }
    if (!isLoaderCompatibleWithMinecraft(*loader, mc_version))
    {
        return Unexpected(OperationError{
            ErrorKind::InvalidInput,
            QObject::tr("Mod loader '%1' is not supported for Minecraft %2.")
                .arg(QString::fromLatin1(loader->name), mc_version)});
    }
    return {};
}

QStringList collectMinecraftChangeWarnings(const PackProfile& profile,
                                           const QString& old_mc_version,
                                           const QString& new_mc_version)
{
    QStringList warnings;
    const int count = profile.rowCount();
    for (int i = 0; i < count; ++i)
    {
        const Component* comp = profile.getComponent(i);
        if (!comp || !comp->isEnabled())
        {
            continue;
        }
        const auto* loader = findModLoader(comp->getID());
        if (!loader)
        {
            continue;
        }
        bool mismatched_req = false;
        for (const auto& req : comp->m_cachedRequires)
        {
            if (req.uid == "net.minecraft"_L1 && !req.equalsVersion.isEmpty() &&
                req.equalsVersion != new_mc_version)
            {
                mismatched_req = true;
                break;
            }
        }
        if (mismatched_req ||
            (loader->filter_by_minecraft && old_mc_version != new_mc_version))
        {
            const QString loader_ver = effectiveComponentVersion(*comp);
            warnings.append(
                QObject::tr("Warning: installed loader '%1' (%2) may need to "
                            "be updated for Minecraft %3.")
                    .arg(QString::fromLatin1(loader->name), loader_ver,
                         new_mc_version));
        }
    }
    return warnings;
}

}  // namespace

const ModLoaderDescriptor* findModLoader(QStringView name_or_uid) noexcept
{
    const QStringView trimmed = name_or_uid.trimmed();
    if (trimmed.isEmpty())
    {
        return nullptr;
    }
    for (const auto& loader : k_mod_loaders)
    {
        if (trimmed.compare(loader.name, Qt::CaseInsensitive) == 0 ||
            trimmed.compare(loader.uid, Qt::CaseInsensitive) == 0)
        {
            return &loader;
        }
    }
    if (trimmed.compare("net.neoforged"_L1, Qt::CaseInsensitive) == 0)
    {
        return &k_mod_loaders[1];
    }
    return nullptr;
}

bool isLoaderCompatibleWithMinecraft(const ModLoaderDescriptor& loader,
                                     const QString& mc_version)
{
    if (mc_version.trimmed().isEmpty())
    {
        return false;
    }
    const Version version(mc_version);
    switch (loader.type)
    {
        case ModPlatform::NeoForge:
            return version.supportsNeoForge();
        case ModPlatform::Fabric:
        case ModPlatform::Quilt:
            return version.supportsFabricOrQuilt();
        case ModPlatform::LiteLoader:
            return version.supportsLiteLoader();
        case ModPlatform::Forge:
            return true;
        default:
            return false;
    }
}

namespace
{
OperationError invalidComponentUidError(const QString& uid)
{
    return {ErrorKind::InvalidInput,
            QObject::tr("Invalid component UID '%1'.").arg(uid)};
}

OperationError componentExistsError(const QString& uid, const QString& inst_id)
{
    return {ErrorKind::AlreadyExists,
            QObject::tr("Component '%1' is already installed on instance '%2'.")
                .arg(uid, inst_id)};
}

OperationError componentNotFoundError(const QString& uid,
                                      const QString& inst_id)
{
    return {ErrorKind::NotFound,
            QObject::tr("Component '%1' is not installed on instance '%2'.")
                .arg(uid, inst_id)};
}

Result<BaseVersionPtr> selectLoaderVersion(const Meta::VersionList& list,
                                           const ModLoaderDescriptor& loader,
                                           const QString& mc_version,
                                           const QString& requested_version)
{
    const QString loader_name = QString::fromLatin1(loader.name);
    if (!isLoaderCompatibleWithMinecraft(loader, mc_version))
    {
        return Unexpected(
            QObject::tr("Mod loader '%1' is not supported for Minecraft %2.")
                .arg(loader_name, mc_version));
    }

    const QString trimmed = requested_version.trimmed();
    if (!trimmed.isEmpty())
    {
        for (const auto& entry : list.versions())
        {
            if (!entry || entry->version() != trimmed)
            {
                continue;
            }
            if (loader.filter_by_minecraft &&
                !metaVersionMatchesMinecraft(*entry, mc_version))
            {
                return Unexpected(
                    QObject::tr(
                        "%1 version '%2' is not compatible with Minecraft %3.")
                        .arg(loader_name, trimmed, mc_version));
            }
            return std::static_pointer_cast<BaseVersion>(entry);
        }
        return Unexpected(QObject::tr("%1 version '%2' not found.")
                              .arg(loader_name, trimmed));
    }

    Meta::VersionPtr best_recommended;
    Meta::VersionPtr best_release;
    Meta::VersionPtr best_any;
    for (const auto& entry : list.versions())
    {
        if (!entry || (loader.filter_by_minecraft &&
                       !metaVersionMatchesMinecraft(*entry, mc_version)))
        {
            continue;
        }
        if (entry->isRecommended() &&
            (!best_recommended ||
             entry->rawTime() > best_recommended->rawTime()))
        {
            best_recommended = entry;
        }
        if (entry->type().compare("release"_L1, Qt::CaseInsensitive) == 0 &&
            (!best_release || entry->rawTime() > best_release->rawTime()))
        {
            best_release = entry;
        }
        if (!best_any || entry->rawTime() > best_any->rawTime())
        {
            best_any = entry;
        }
    }

    Meta::VersionPtr chosen =
        best_recommended ? best_recommended
                         : (best_release ? best_release : best_any);
    if (!chosen)
    {
        return Unexpected(
            QObject::tr("No %1 versions are available for Minecraft %2.")
                .arg(loader_name, mc_version));
    }
    return std::static_pointer_cast<BaseVersion>(chosen);
}
}  // namespace

Result<BaseVersionPtr> selectComponentVersion(const Meta::VersionList& list,
                                              QStringView uid,
                                              const QString& mc_version,
                                              const QString& requested_version)
{
    const QString clean_uid = uid.trimmed().toString();
    const bool is_mc = (clean_uid == "net.minecraft"_L1);
    if (!is_mc)
    {
        if (const auto* loader = findModLoader(clean_uid);
            loader && !mc_version.isEmpty())
        {
            return selectLoaderVersion(list, *loader, mc_version,
                                       requested_version);
        }
    }

    const QString trimmed = requested_version.trimmed();
    if (trimmed.isEmpty())
    {
        return Unexpected(
            is_mc ? QObject::tr("Minecraft version must not be empty.")
                  : QObject::tr("Version is required for component '%1'.")
                        .arg(clean_uid));
    }
    for (const auto& entry : list.versions())
    {
        if (!entry || entry->version() != trimmed)
        {
            continue;
        }
        if ((clean_uid == "net.fabricmc.intermediary"_L1 ||
             clean_uid == "org.quiltmc.hashed"_L1) &&
            !mc_version.isEmpty() &&
            !metaVersionMatchesMinecraft(*entry, mc_version))
        {
            return Unexpected(
                QObject::tr("%1 version '%2' is not compatible with Minecraft "
                            "%3.")
                    .arg(clean_uid, trimmed, mc_version));
        }
        return std::static_pointer_cast<BaseVersion>(entry);
    }
    return Unexpected(
        is_mc ? QObject::tr("Minecraft version '%1' not found.").arg(trimmed)
              : QObject::tr("Version '%1' not found for component '%2'.")
                    .arg(trimmed, clean_uid));
}

Result<QString> validateInstanceName(QStringView name)
{
    if (hasSingleLineControlChars(name))
    {
        return Unexpected(
            QObject::tr("Instance name must not contain control characters."));
    }
    const QString trimmed = name.trimmed().toString();
    if (trimmed.isEmpty())
    {
        return Unexpected(QObject::tr("Instance name must not be empty."));
    }
    return trimmed;
}

Result<QString> validateGroupName(QStringView group)
{
    if (hasSingleLineControlChars(group))
    {
        return Unexpected(
            QObject::tr("Group name must not contain control characters."));
    }
    return group.toString().simplified();
}

OpResult<> validateIconKey(const IconList& icons, const QString& key)
{
    if (key.trimmed().isEmpty() || hasSingleLineControlChars(key))
    {
        return Unexpected(OperationError{
            ErrorKind::InvalidInput,
            QObject::tr("Icon key must not be empty or contain control "
                        "characters.")});
    }
    if (icons.getIconIndex(key) == -1)
    {
        return Unexpected(OperationError{
            ErrorKind::NotFound,
            QObject::tr("Icon '%1' not found.").arg(key)});
    }
    return {};
}

OpResult<QString> renameInstance(MinecraftInstance& instance,
                                 QStringView new_name)
{
    if (instance.isRunning())
    {
        return Unexpected(OperationError{
            ErrorKind::InvalidInstance,
            QObject::tr("Cannot rename instance '%1' while it is running.")
                .arg(instance.id())});
    }
    auto validated = validateInstanceName(new_name);
    if (!validated)
    {
        return Unexpected(OperationError{ErrorKind::InvalidInput,
                                         std::move(validated).error()});
    }
    const QString final_name = std::move(validated).value();
    if (!instance.setName(final_name))
    {
        return Unexpected(saveSettingsError(instance.id()));
    }
    return final_name;
}

OpResult<QString> setInstanceGroup(InstanceList& list, const InstanceId& id,
                                   QStringView group)
{
    if (!list.getInstanceById(id))
    {
        return Unexpected(OperationError{
            ErrorKind::NotFound,
            QObject::tr("Instance '%1' not found.").arg(id)});
    }
    auto validated = validateGroupName(group);
    if (!validated)
    {
        return Unexpected(OperationError{ErrorKind::InvalidInput,
                                         std::move(validated).error()});
    }
    const QString final_group = std::move(validated).value();
    if (!list.setInstanceGroup(id, final_group))
    {
        return Unexpected(OperationError{
            ErrorKind::Failed,
            QObject::tr("Failed to save instance group list.")});
    }
    return final_group;
}

OpResult<QString> setInstanceIcon(MinecraftInstance& instance,
                                  const IconList& icons,
                                  const QString& icon_key)
{
    if (auto valid = validateIconKey(icons, icon_key); !valid)
    {
        return Unexpected(std::move(valid).error());
    }
    if (!instance.setIconKey(icon_key))
    {
        return Unexpected(saveSettingsError(instance.id()));
    }
    return icon_key;
}

OpResult<> setInstanceNotes(MinecraftInstance& instance, const QString& notes)
{
    if (notes.contains(QChar(u'\0')))
    {
        return Unexpected(OperationError{
            ErrorKind::InvalidInput,
            QObject::tr("Instance notes must not contain NUL bytes.")});
    }
    if (!instance.setNotes(notes))
    {
        return Unexpected(saveSettingsError(instance.id()));
    }
    return {};
}

InstanceSummary summarizeInstance(const InstanceList& list,
                                  const MinecraftInstance& instance)
{
    InstanceSummary summary;
    summary.id = instance.id();
    summary.name = instance.name();
    summary.group = list.getInstanceGroup(instance.id());
    summary.icon = instance.iconKey();
    summary.notes = instance.notes();
    summary.path = instance.instanceRoot();
    summary.valid = instance.isValid();

    auto* profile = instance.getPackProfile();
    if (profile && profile->ensureLoaded())
    {
        const int count = profile->rowCount();
        for (int i = 0; i < count; ++i)
        {
            const Component* comp = profile->getComponent(i);
            if (!comp)
            {
                continue;
            }
            const QString uid = comp->getID();
            const QString ver = effectiveComponentVersion(*comp);
            if (uid == "net.minecraft"_L1)
            {
                summary.minecraft_version = ver;
                continue;
            }
            if (!comp->isEnabled())
            {
                continue;
            }
            if (const auto* loader = findModLoader(uid))
            {
                summary.loaders.append(
                    {QString::fromLatin1(loader->name), uid, ver});
            }
        }
    }
    return summary;
}

QList<InstanceSummary> listInstances(const InstanceList& list)
{
    QList<InstanceSummary> out;
    out.reserve(list.count());
    for (int i = 0; i < list.count(); ++i)
    {
        const auto instance = list.at(i);
        if (instance)
        {
            out.append(summarizeInstance(list, *instance));
        }
    }
    std::sort(out.begin(), out.end(), summaryIdLess);
    return out;
}

OpResult<QList<ComponentSummary>> listComponents(MinecraftInstance& instance)
{
    auto profile_res = loadedPackProfile(instance, false);
    if (!profile_res)
    {
        return Unexpected(std::move(profile_res).error());
    }
    const auto* profile = profile_res.value();
    QList<ComponentSummary> out;
    const int count = profile->rowCount();
    out.reserve(count);
    for (int i = 0; i < count; ++i)
    {
        const Component* comp = profile->getComponent(i);
        if (!comp)
        {
            continue;
        }
        ComponentSummary item;
        item.uid = comp->getID();
        item.name = comp->getName();
        item.version = effectiveComponentVersion(*comp);
        item.enabled = comp->isEnabled();
        item.important = comp->m_important;
        item.dependency_only = comp->m_dependencyOnly;
        item.custom = comp->isCustom();
        item.removable = comp->isRemovable();
        out.append(std::move(item));
    }
    return out;
}

namespace
{
struct ValidatedComponentTarget
{
    PackProfile* profile = nullptr;
    QString uid;
    QString mc_version;
    const Component* existing = nullptr;
};

OpResult<> ensureNoExistingPatchFile(const PackProfile& profile,
                                     const QString& uid)
{
    const QString patch_path = profile.patchFilePathForUid(uid);
    const QFileInfo info(patch_path);
    if (info.exists() || info.isSymLink() || info.isJunction())
    {
        return Unexpected(OperationError{
            ErrorKind::AlreadyExists,
            QObject::tr("A custom patch file already exists for component "
                        "'%1': %2")
                .arg(uid, patch_path)});
    }
    return {};
}

bool isPortableWindowsReservedName(QStringView uid) noexcept
{
    const qsizetype dot = uid.indexOf(u'.');
    const QStringView stem = (dot >= 0) ? uid.first(dot) : uid;
    if (stem.compare("CON"_L1, Qt::CaseInsensitive) == 0 ||
        stem.compare("PRN"_L1, Qt::CaseInsensitive) == 0 ||
        stem.compare("AUX"_L1, Qt::CaseInsensitive) == 0 ||
        stem.compare("NUL"_L1, Qt::CaseInsensitive) == 0)
    {
        return true;
    }
    if (stem.size() == 4)
    {
        const QStringView prefix = stem.first(3);
        const QChar digit = stem.at(3);
        if (digit >= u'1' && digit <= u'9' &&
            (prefix.compare("COM"_L1, Qt::CaseInsensitive) == 0 ||
             prefix.compare("LPT"_L1, Qt::CaseInsensitive) == 0))
        {
            return true;
        }
    }
    return false;
}

bool isSafeComponentUid(QStringView uid) noexcept
{
    if (!FS::isSafeFileName(uid) || hasSingleLineControlChars(uid) ||
        uid.endsWith(u'.') || isPortableWindowsReservedName(uid))
    {
        return false;
    }
    for (const QChar ch : uid)
    {
        switch (ch.unicode())
        {
            case u'<':
            case u'>':
            case u'"':
            case u'|':
            case u'?':
            case u'*':
            case u'#':
                return false;
            default:
                break;
        }
    }
    return true;
}

bool hasCaseInsensitiveComponent(const PackProfile& profile, QStringView uid)
{
    const int count = profile.rowCount();
    for (int i = 0; i < count; ++i)
    {
        if (const Component* comp = profile.getComponent(i);
            comp && comp->getID().compare(uid, Qt::CaseInsensitive) == 0)
        {
            return true;
        }
    }
    return false;
}

bool isReservedComponentAlias(QStringView uid) noexcept
{
    if (uid.compare("minecraft"_L1, Qt::CaseInsensitive) == 0 ||
        uid.compare("mc"_L1, Qt::CaseInsensitive) == 0)
    {
        return true;
    }
    for (const auto& loader : k_mod_loaders)
    {
        if (uid.compare(loader.name, Qt::CaseInsensitive) == 0)
        {
            return true;
        }
    }
    return false;
}

QString resolveComponentUid(QStringView uid_or_alias)
{
    const QString trimmed = uid_or_alias.trimmed().toString();
    if (trimmed.compare("minecraft"_L1, Qt::CaseInsensitive) == 0 ||
        trimmed.compare("mc"_L1, Qt::CaseInsensitive) == 0 ||
        trimmed.compare("net.minecraft"_L1, Qt::CaseInsensitive) == 0)
    {
        return u"net.minecraft"_s;
    }
    if (const auto* loader = findModLoader(trimmed))
    {
        return QString::fromLatin1(loader->uid);
    }
    return trimmed;
}

QString resolveProfileComponentUid(const PackProfile& profile,
                                   QStringView uid_or_alias)
{
    const QString trimmed = uid_or_alias.trimmed().toString();
    if (profile.getComponent(trimmed) != nullptr)
    {
        return trimmed;
    }
    const QString resolved = resolveComponentUid(trimmed);
    if (resolved == "net.neoforged.neoforge"_L1 &&
        profile.getComponent(resolved) == nullptr &&
        profile.getComponent(u"net.neoforged"_s) != nullptr)
    {
        return u"net.neoforged"_s;
    }
    return resolved;
}

OpResult<ValidatedComponentTarget> validateComponentTarget(
    MinecraftInstance& instance, QStringView uid_or_alias,
    const QString& version, bool must_exist, bool version_required)
{
    const QString raw_uid = uid_or_alias.trimmed().toString();
    const QString clean_version = version.trimmed();
    if (!isSafeComponentUid(raw_uid))
    {
        return Unexpected(invalidComponentUidError(raw_uid));
    }
    if ((version_required && clean_version.isEmpty()) ||
        (!clean_version.isEmpty() &&
         (!FS::isSafeFileName(clean_version) ||
          hasSingleLineControlChars(clean_version))))
    {
        return Unexpected(OperationError{
            ErrorKind::InvalidInput,
            QObject::tr("Invalid component version '%1'.").arg(clean_version)});
    }

    auto profile_res = loadedPackProfile(instance, true);
    if (!profile_res)
    {
        return Unexpected(std::move(profile_res).error());
    }
    auto* profile = profile_res.value();

    const QString uid = resolveProfileComponentUid(*profile, raw_uid);
    const Component* existing = profile->getComponent(uid);
    if (must_exist && !existing)
    {
        return Unexpected(componentNotFoundError(uid, instance.id()));
    }
    if (must_exist && uid == "net.neoforged"_L1)
    {
        return Unexpected(OperationError{
            ErrorKind::InvalidInput,
            QObject::tr("Legacy NeoForge component 'net.neoforged' cannot "
                        "change versions; remove it and add neoforge.")});
    }
    if (!must_exist && existing)
    {
        return Unexpected(componentExistsError(uid, instance.id()));
    }
    if (!must_exist)
    {
        if (auto patch_ok = ensureNoExistingPatchFile(*profile, uid); !patch_ok)
        {
            return Unexpected(std::move(patch_ok).error());
        }
    }
    if (must_exist && existing->isCustom() && existing->m_version.isEmpty())
    {
        return Unexpected(OperationError{
            ErrorKind::InvalidInput,
            QObject::tr("Component '%1' exists only as a custom patch and its "
                        "version cannot be changed.")
                .arg(uid)});
    }
    if (auto compat =
            checkLoaderCompatibilityForProfile(*profile, uid, clean_version);
        !compat)
    {
        return Unexpected(std::move(compat).error());
    }

    QString mc_version;
    if (const Component* mc = profile->getComponent(u"net.minecraft"_s))
    {
        mc_version = effectiveComponentVersion(*mc);
    }
    return ValidatedComponentTarget{profile, uid, std::move(mc_version),
                                    existing};
}

OpResult<QString> updateComponentVersion(MinecraftInstance& instance,
                                         QStringView uid_or_alias,
                                         const QString& version,
                                         bool must_exist,
                                         QStringList* warnings)
{
    auto target_res = validateComponentTarget(instance, uid_or_alias, version,
                                              must_exist, true);
    if (!target_res)
    {
        return Unexpected(std::move(target_res).error());
    }
    auto target = std::move(target_res).value();
    auto* profile = target.profile;
    const QString& uid = target.uid;
    const QString clean_version = version.trimmed();
    const Component* existing = target.existing;
    const QString old_mc_version = target.mc_version;

    const QString patch_path = profile->patchFilePathForUid(uid);
    QString patch_backup;
    if (must_exist && existing && existing->isCustom())
    {
        const QFileInfo patch_info(patch_path);
        if (patch_info.exists() || patch_info.isSymLink() ||
            patch_info.isJunction())
        {
            patch_backup = patch_path + u".bak-"_s +
                           QUuid::createUuid().toString(QUuid::Id128);
            if (!QFile::rename(patch_path, patch_backup))
            {
                return Unexpected(OperationError{
                    ErrorKind::Failed,
                    QObject::tr("Failed to update custom patch file '%1'.")
                        .arg(patch_path)});
            }
        }
    }

    const bool important =
        (uid == "net.minecraft"_L1) || (existing && existing->m_important);
    if (!profile->setComponentVersion(uid, clean_version, important))
    {
        if (!patch_backup.isEmpty() && !QFile::rename(patch_backup, patch_path))
        {
            qCWarning(lcLauncher)
                << "Failed to restore custom patch backup" << patch_backup
                << "to" << patch_path;
        }
        profile->discardPendingSaveAndReload();
        return Unexpected(OperationError{
            ErrorKind::Failed,
            must_exist
                ? QObject::tr("Failed to set version of component '%1'.")
                      .arg(uid)
                : QObject::tr("Failed to add component '%1'.").arg(uid)});
    }
    if (Component* updated = profile->getComponent(uid);
        updated && !updated->isCustom())
    {
        updated->m_cachedVersion = clean_version;
    }
    if (uid == "net.minecraft"_L1)
    {
        for (const QString& mapping_uid :
             {u"net.fabricmc.intermediary"_s, u"org.quiltmc.hashed"_s})
        {
            if (Component* mapping = profile->getComponent(mapping_uid);
                mapping && !mapping->isCustom())
            {
                mapping->m_cachedVersion = clean_version;
            }
        }
    }
    if (!profile->saveNow())
    {
        if (!patch_backup.isEmpty() && !QFile::rename(patch_backup, patch_path))
        {
            qCWarning(lcLauncher)
                << "Failed to restore custom patch backup" << patch_backup
                << "to" << patch_path;
        }
        profile->discardPendingSaveAndReload();
        return Unexpected(saveProfileError(instance.id()));
    }
    if (!patch_backup.isEmpty() && !QFile::remove(patch_backup))
    {
        qCWarning(lcLauncher)
            << "Failed to remove custom patch backup" << patch_backup;
    }
    if (warnings && uid == "net.minecraft"_L1)
    {
        *warnings = collectMinecraftChangeWarnings(*profile, old_mc_version,
                                                   clean_version);
    }
    return uid;
}

}  // namespace

OpResult<QString> validateComponentChange(MinecraftInstance& instance,
                                          QStringView uid_or_alias,
                                          const QString& requested_version,
                                          bool must_exist,
                                          QString* out_mc_version)
{
    auto target = validateComponentTarget(instance, uid_or_alias,
                                          requested_version, must_exist,
                                          must_exist);
    if (!target)
    {
        return Unexpected(std::move(target).error());
    }
    if (out_mc_version)
    {
        *out_mc_version = std::move(target.value().mc_version);
    }
    return std::move(target.value().uid);
}

OpResult<QString> setComponentVersion(MinecraftInstance& instance,
                                      QStringView uid_or_alias,
                                      const QString& version,
                                      QStringList* warnings)
{
    return updateComponentVersion(instance, uid_or_alias, version, true,
                                  warnings);
}

OpResult<QString> addComponent(MinecraftInstance& instance,
                               QStringView uid_or_alias, const QString& version)
{
    return updateComponentVersion(instance, uid_or_alias, version, false,
                                  nullptr);
}

OpResult<QString> addEmptyComponent(MinecraftInstance& instance,
                                    QStringView uid, QStringView name)
{
    const QString clean_uid = uid.trimmed().toString();
    const QString clean_name = name.trimmed().toString();
    if (!isSafeComponentUid(clean_uid))
    {
        return Unexpected(invalidComponentUidError(clean_uid));
    }
    if (isReservedComponentAlias(clean_uid))
    {
        return Unexpected(OperationError{
            ErrorKind::InvalidInput,
            QObject::tr("Component UID '%1' is a reserved alias; use a "
                        "reverse-domain UID instead.")
                .arg(clean_uid)});
    }
    if (clean_name.isEmpty() || hasSingleLineControlChars(clean_name))
    {
        return Unexpected(OperationError{
            ErrorKind::InvalidInput,
            QObject::tr("Component name must not be empty or contain control "
                        "characters.")});
    }

    auto profile_res = loadedPackProfile(instance, true);
    if (!profile_res)
    {
        return Unexpected(std::move(profile_res).error());
    }
    auto* profile = profile_res.value();

    if (profile->getComponent(clean_uid) != nullptr ||
        hasCaseInsensitiveComponent(*profile, clean_uid))
    {
        return Unexpected(componentExistsError(clean_uid, instance.id()));
    }
    if ((clean_uid.compare("net.neoforged"_L1, Qt::CaseInsensitive) == 0 &&
         hasCaseInsensitiveComponent(*profile, u"net.neoforged.neoforge")) ||
        (clean_uid.compare("net.neoforged.neoforge"_L1, Qt::CaseInsensitive) ==
             0 &&
         hasCaseInsensitiveComponent(*profile, u"net.neoforged")))
    {
        return Unexpected(componentExistsError(clean_uid, instance.id()));
    }
    if (auto patch_ok = ensureNoExistingPatchFile(*profile, clean_uid);
        !patch_ok)
    {
        return Unexpected(std::move(patch_ok).error());
    }
    if (!profile->installEmpty(clean_uid, clean_name))
    {
        return Unexpected(OperationError{
            ErrorKind::Failed,
            QObject::tr("Failed to install empty component '%1'.")
                .arg(clean_uid)});
    }
    if (!profile->saveNow())
    {
        const QString patch_path = profile->patchFilePathForUid(clean_uid);
        if (!QFile::remove(patch_path))
        {
            qCWarning(lcLauncher)
                << "Failed to remove uncommitted empty patch file"
                << patch_path;
        }
        profile->discardPendingSaveAndReload();
        return Unexpected(saveProfileError(instance.id()));
    }
    return clean_uid;
}

OpResult<QString> removeComponent(MinecraftInstance& instance,
                                  QStringView uid_or_alias)
{
    const QString raw_uid = uid_or_alias.trimmed().toString();
    if (!isSafeComponentUid(raw_uid))
    {
        return Unexpected(invalidComponentUidError(raw_uid));
    }

    auto profile_res = loadedPackProfile(instance, true);
    if (!profile_res)
    {
        return Unexpected(std::move(profile_res).error());
    }
    auto* profile = profile_res.value();

    const QString uid = resolveProfileComponentUid(*profile, raw_uid);
    const Component* existing = profile->getComponent(uid);
    if (!existing)
    {
        return Unexpected(componentNotFoundError(uid, instance.id()));
    }
    if (!existing->isRemovable())
    {
        return Unexpected(OperationError{
            ErrorKind::NotRemovable,
            QObject::tr("Component '%1' cannot be removed because it is "
                        "marked important.")
                .arg(uid)});
    }
    if (!profile->remove(uid))
    {
        profile->discardPendingSaveAndReload();
        return Unexpected(OperationError{
            ErrorKind::Failed,
            QObject::tr("Failed to remove component '%1'.").arg(uid)});
    }
    if (!profile->saveNow())
    {
        profile->discardPendingSaveAndReload();
        return Unexpected(saveProfileError(instance.id()));
    }
    return uid;
}

QStringList allowedInstanceSettingKeys()
{
    QStringList out;
    out.reserve(static_cast<qsizetype>(std::size(k_instance_settings)));
    for (const auto& desc : k_instance_settings)
    {
        out.append(QString::fromLatin1(desc.cli_key));
    }
    return out;
}

OpResult<QList<InstanceSettingValue>> getAllInstanceSettings(
    MinecraftInstance& instance)
{
    auto settings_res = editableInstanceSettings(instance, false);
    if (!settings_res)
    {
        return Unexpected(std::move(settings_res).error());
    }
    const auto settings = std::move(settings_res).value();
    QList<InstanceSettingValue> values;
    values.reserve(static_cast<qsizetype>(std::size(k_instance_settings)));
    for (const auto& desc : k_instance_settings)
    {
        values.append(readSettingValue(*settings, desc));
    }
    return values;
}

OpResult<InstanceSettingValue> getInstanceSetting(MinecraftInstance& instance,
                                                  QStringView cli_key)
{
    const auto* desc = findInstanceSetting(cli_key);
    if (!desc)
    {
        return Unexpected(unknownSettingError(cli_key));
    }
    auto settings_res = editableInstanceSettings(instance, false);
    if (!settings_res)
    {
        return Unexpected(std::move(settings_res).error());
    }
    return readSettingValue(*settings_res.value(), *desc);
}

OpResult<InstanceSettingValue> setInstanceSetting(
    MinecraftInstance& instance, QStringView cli_key, const QString& raw_value,
    const QString& base_dir, QStringList* cleared_inactive_keys)
{
    const auto* desc = findInstanceSetting(cli_key);
    if (!desc)
    {
        return Unexpected(unknownSettingError(cli_key));
    }

    auto settings_res = editableInstanceSettings(instance, true);
    if (!settings_res)
    {
        return Unexpected(std::move(settings_res).error());
    }
    const auto settings = std::move(settings_res).value();
    const QString setting_key = QString::fromLatin1(desc->setting_key);
    const QString override_key = QString::fromLatin1(desc->override_key);
    if (!settings->contains(setting_key))
    {
        return Unexpected(OperationError{
            ErrorKind::InvalidInstance,
            QObject::tr("Setting '%1' is unavailable for instance '%2'.")
                .arg(QString::fromLatin1(desc->cli_key), instance.id())});
    }

    QVariant validated_value;
    switch (desc->type)
    {
        case SettingType::Path:
        {
            const QString trimmed = raw_value.trimmed();
            if (trimmed.isEmpty() || hasSingleLineControlChars(raw_value))
            {
                return Unexpected(OperationError{
                    ErrorKind::InvalidInput,
                    QObject::tr("Java path must be a valid executable path.")});
            }
            QString candidate = trimmed;
            const QString slash_path = QDir::fromNativeSeparators(trimmed);
            if (!base_dir.isEmpty() && slash_path.contains(u'/') &&
                !QFileInfo(trimmed).isAbsolute())
            {
                candidate = QDir(base_dir).absoluteFilePath(trimmed);
            }
            const QString resolved = FS::resolveExecutable(candidate);
            const QFileInfo info(resolved);
            if (resolved.isEmpty() || !info.isFile() || !info.isExecutable())
            {
                return Unexpected(OperationError{
                    ErrorKind::InvalidInput,
                    QObject::tr("Java executable not found or not executable: "
                                "'%1'.")
                        .arg(raw_value)});
            }
            validated_value = resolved;
            break;
        }
        case SettingType::IntMiB:
        {
            auto parsed = parsePositiveIntMiB(*desc, raw_value.trimmed());
            if (!parsed)
            {
                return Unexpected(OperationError{ErrorKind::InvalidInput,
                                                 std::move(parsed).error()});
            }
            const int mib = parsed.value();
            if (desc->setting_key == "MinMemAlloc"_L1 ||
                desc->setting_key == "MaxMemAlloc"_L1)
            {
                const bool setting_min = desc->setting_key == "MinMemAlloc"_L1;
                const int other =
                    settings
                        ->get(setting_min ? u"MaxMemAlloc"_s : u"MinMemAlloc"_s)
                        .toInt();
                if (other > 0 && (setting_min ? (mib > other) : (mib < other)))
                {
                    return Unexpected(OperationError{
                        ErrorKind::InvalidInput,
                        setting_min
                            ? QObject::tr("min-memory (%1 MiB) cannot exceed "
                                          "max-memory (%2 MiB).")
                                  .arg(mib)
                                  .arg(other)
                            : QObject::tr("max-memory (%1 MiB) cannot be less "
                                          "than min-memory (%2 MiB).")
                                  .arg(mib)
                                  .arg(other)});
                }
            }
            validated_value = mib;
            break;
        }
        case SettingType::String:
        {
            if (hasSingleLineControlChars(raw_value))
            {
                return Unexpected(OperationError{
                    ErrorKind::InvalidInput,
                    QObject::tr("Value for '%1' must not contain control "
                                "characters or newlines.")
                        .arg(QString::fromLatin1(desc->cli_key))});
            }
            validated_value = raw_value;
            break;
        }
    }

    QStringList cleared;
    {
        SettingsObject::Lock lock(settings);
        if (desc->override_key == "OverrideJavaLocation"_L1 ||
            desc->override_key == "OverrideJavaArgs"_L1)
        {
            migrateLegacyJavaOverride(*settings);
        }
        if (!isOverrideGateActive(*settings, desc->override_key))
        {
            cleared = resetInactiveSiblingKeys(*settings, desc->override_key,
                                               desc->setting_key);
        }
        settings->set(override_key, true);
        settings->set(setting_key, validated_value);
        if (desc->override_key == "OverrideJavaLocation"_L1)
        {
            resetOwnCachedJavaMetadata(*settings);
        }
        if (!lock.unlock())
        {
            instance.reloadSettings();
            return Unexpected(saveSettingsError(instance.id()));
        }
    }

    if (cleared_inactive_keys)
    {
        *cleared_inactive_keys = std::move(cleared);
    }
    if (desc->override_key == "OverrideJavaLocation"_L1)
    {
        instance.updateRuntimeContext();
    }
    return readSettingValue(*settings, *desc);
}

OpResult<InstanceSettingValue> resetInstanceSetting(MinecraftInstance& instance,
                                                    QStringView cli_key)
{
    const auto* desc = findInstanceSetting(cli_key);
    if (!desc)
    {
        return Unexpected(unknownSettingError(cli_key));
    }

    auto settings_res = editableInstanceSettings(instance, true);
    if (!settings_res)
    {
        return Unexpected(std::move(settings_res).error());
    }
    const auto settings = std::move(settings_res).value();
    const QString setting_key = QString::fromLatin1(desc->setting_key);

    if (isOverrideGateActive(*settings, "OverrideMemory"_L1) &&
        (desc->setting_key == "MaxMemAlloc"_L1 ||
         desc->setting_key == "MinMemAlloc"_L1))
    {
        const bool resetting_max = desc->setting_key == "MaxMemAlloc"_L1;
        const QString other_key =
            resetting_max ? u"MinMemAlloc"_s : u"MaxMemAlloc"_s;
        if (settings->hasStoredValue(other_key))
        {
            const int other_val = settings->get(other_key).toInt();
            const int default_val = settings->defaultValue(setting_key).toInt();
            const bool inverted =
                resetting_max ? (default_val < other_val)
                              : (default_val > other_val);
            if (other_val > 0 && default_val > 0 && inverted)
            {
                return Unexpected(OperationError{
                    ErrorKind::InvalidInput,
                    QObject::tr("Cannot reset %1 to default (%2 MiB) while %3 "
                                "is %4 MiB. Reset %3 first or use --all.")
                        .arg(QString::fromLatin1(desc->cli_key))
                        .arg(default_val)
                        .arg(resetting_max ? u"min-memory"_s : u"max-memory"_s)
                        .arg(other_val)});
            }
        }
    }

    {
        SettingsObject::Lock lock(settings);
        if (desc->override_key == "OverrideJavaLocation"_L1 ||
            desc->override_key == "OverrideJavaArgs"_L1)
        {
            migrateLegacyJavaOverride(*settings);
        }
        if (desc->override_key == "OverrideJavaLocation"_L1)
        {
            resetOwnCachedJavaMetadata(*settings);
            settings->reset(u"IgnoreJavaCompatibility"_s);
            settings->reset(u"IgnoreJavaSecWarn"_s);
        }
        settings->reset(setting_key);
        maybeClearOverrideGate(*settings, desc->override_key);
        if (!lock.unlock())
        {
            instance.reloadSettings();
            return Unexpected(saveSettingsError(instance.id()));
        }
    }

    if (desc->override_key == "OverrideJavaLocation"_L1)
    {
        instance.updateRuntimeContext();
    }
    return readSettingValue(*settings, *desc);
}

OpResult<QList<InstanceSettingValue>> resetAllInstanceSettings(
    MinecraftInstance& instance)
{
    auto settings_res = editableInstanceSettings(instance, true);
    if (!settings_res)
    {
        return Unexpected(std::move(settings_res).error());
    }
    const auto settings = std::move(settings_res).value();

    {
        SettingsObject::Lock lock(settings);
        migrateLegacyJavaOverride(*settings);
        resetOwnCachedJavaMetadata(*settings);
        settings->reset(u"IgnoreJavaCompatibility"_s);
        settings->reset(u"IgnoreJavaSecWarn"_s);
        for (const auto& desc : k_instance_settings)
        {
            settings->reset(QString::fromLatin1(desc.setting_key));
            maybeClearOverrideGate(*settings, desc.override_key);
        }
        if (!lock.unlock())
        {
            instance.reloadSettings();
            return Unexpected(saveSettingsError(instance.id()));
        }
    }

    instance.updateRuntimeContext();
    return getAllInstanceSettings(instance);
}

}  // namespace InstanceOperations
