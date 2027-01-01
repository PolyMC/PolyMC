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

#include <QObject>

#include <algorithm>
#include <utility>

#include "InstanceList.h"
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

}  // namespace InstanceOperations
