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

#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QUuid>

#include <algorithm>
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

}  // namespace InstanceOperations
