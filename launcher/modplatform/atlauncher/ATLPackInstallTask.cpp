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

#include "ATLPackInstallTask.h"
#include "ATLOptionalModSelection.h"
#include "modplatform/helpers/ModpackResolver.h"
#include "Logging.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QPointer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QSet>
#include <QThread>
#include <QThreadPool>
#include <QUrl>
#include <QUuid>
#include <QtConcurrentRun>

#include <algorithm>
#include <memory>
#include <utility>

#include "MMCZip.h"
#include "minecraft/OneSixVersionFormat.h"
#include "Version.h"
#include "net/ChecksumValidator.h"
#include "net/Request.h"
#include "net/Mode.h"
#include "FileSystem.h"
#include "Json.h"
#include "minecraft/Component.h"
#include "minecraft/GradleSpecifier.h"
#include "minecraft/Library.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/VersionFile.h"
#include "settings/SettingsObject.h"
#include "meta/Index.h"
#include "meta/JsonFormat.h"
#include "meta/Version.h"
#include "meta/VersionList.h"
#include "tasks/Task.h"

#include "BuildConfig.h"
#include "Application.h"
#include "InstanceList.h"

using namespace Qt::StringLiterals;

namespace ATLauncher
{

static Meta::VersionPtr getComponentVersion(const QString& uid,
                                            const QString& version);

namespace
{

QString convertToSystemPath(const QString& path)
{
    QString system_path = path;
    system_path.replace(u"%s%"_s, QDir::separator());
    return system_path;
}

bool isMinecraftRequire(const Meta::Require& requirement)
{
    return requirement.uid == "net.minecraft"_L1;
}

QString loaderUidForType(const QString& type)
{
    if (type == QStringLiteral("forge"))
    {
        return QStringLiteral("net.minecraftforge");
    }
    if (type == QStringLiteral("neoforge"))
    {
        return QStringLiteral("net.neoforged.neoforge");
    }
    if (type == QStringLiteral("fabric"))
    {
        return QStringLiteral("net.fabricmc.fabric-loader");
    }
    if (type == QStringLiteral("quilt"))
    {
        return QStringLiteral("org.quiltmc.quilt-loader");
    }
    return {};
}

const QMap<QString, QString>& liteLoaderMap()
{
    const static QMap<QString, QString> map = {
        {u"61179803bcd5fb7790789b790908663d"_s, u"1.12-SNAPSHOT"_s},
        {u"1420785ecbfed5aff4a586c5c9dd97eb"_s, u"1.12.2-SNAPSHOT"_s},
        {u"073f68e2fcb518b91fd0d99462441714"_s, u"1.6.2_03"_s},
        {u"10a15b52fc59b1bfb9c05b56de1097d6"_s, u"1.6.2_02"_s},
        {u"b52f90f08303edd3d4c374e268a5acf1"_s, u"1.6.2_04"_s},
        {u"ea747e24e03e24b7cad5bc8a246e0319"_s, u"1.6.2_01"_s},
        {u"55785ccc82c07ff0ba038fe24be63ea2"_s, u"1.7.10_01"_s},
        {u"63ada46e033d0cb6782bada09ad5ca4e"_s, u"1.7.10_04"_s},
        {u"7983e4b28217c9ae8569074388409c86"_s, u"1.7.10_03"_s},
        {u"c09882458d74fe0697c7681b8993097e"_s, u"1.7.10_02"_s},
        {u"db7235aefd407ac1fde09a7baba50839"_s, u"1.7.10_00"_s},
        {u"6e9028816027f53957bd8fcdfabae064"_s, u"1.8"_s},
        {u"5e732dc446f9fe2abe5f9decaec40cde"_s, u"1.10-SNAPSHOT"_s},
        {u"3a98b5ed95810bf164e71c1a53be568d"_s, u"1.11.2-SNAPSHOT"_s},
        {u"ba8e6285966d7d988a96496f48cbddaa"_s, u"1.8.9-SNAPSHOT"_s},
        {u"8524af3ac3325a82444cc75ae6e9112f"_s, u"1.11-SNAPSHOT"_s},
        {u"53639d52340479ccf206a04f5e16606f"_s, u"1.5.2_01"_s},
        {u"1fcdcf66ce0a0806b7ad8686afdce3f7"_s, u"1.6.4_00"_s},
        {u"531c116f71ae2b11033f9a11a0f8e668"_s, u"1.6.4_01"_s},
        {u"4009eeb99c9068f608d3483a6439af88"_s, u"1.7.2_03"_s},
        {u"66f343354b8417abce1a10d557d2c6e9"_s, u"1.7.2_04"_s},
        {u"ab554c21f28fbc4ae9b098bcb5f4cceb"_s, u"1.7.2_05"_s},
        {u"e1d76a05a3723920e2f80a5e66c45f16"_s, u"1.7.2_02"_s},
        {u"00318cb0c787934d523f63cdfe8ddde4"_s, u"1.9-SNAPSHOT"_s},
        {u"986fd1ee9525cb0dcab7609401cef754"_s, u"1.9.4-SNAPSHOT"_s},
        {u"571ad5e6edd5ff40259570c9be588bb5"_s, u"1.9.4"_s},
        {u"1cdd72f7232e45551f16cc8ffd27ccf3"_s, u"1.10.2-SNAPSHOT"_s},
        {u"8a7c21f32d77ee08b393dd3921ced8eb"_s, u"1.10.2"_s},
        {u"b9bef8abc8dc309069aeba6fbbe58980"_s, u"1.12.1-SNAPSHOT"_s}};
    return map;
}

[[nodiscard]] Result<QString> resolveDirForModType(ModType type,
                                                   const QString& raw,
                                                   const QString& minecraft)
{
    switch (type)
    {
        // Mod types that can either be ignored at this stage, or ignored
        // completely.
        case ModType::Root:
        case ModType::Extract:
        case ModType::Decomp:
        case ModType::TexturePackExtract:
        case ModType::ResourcePackExtract:
        case ModType::MCPC:
            return QString{};
        case ModType::Forge:
            // Forge detection happens later on, if it cannot be detected it
            // will install a jarmod component.
        case ModType::Jar:
            return u"jarmods"_s;
        case ModType::Mods:
            return u"mods"_s;
        case ModType::Flan:
            return u"Flan"_s;
        case ModType::Dependency:
            return FS::pathCombine(u"mods"_s, minecraft);
        case ModType::Ic2Lib:
            return FS::pathCombine(u"mods"_s, u"ic2"_s);
        case ModType::DenLib:
            return FS::pathCombine(u"mods"_s, u"denlib"_s);
        case ModType::Coremods:
            return u"coremods"_s;
        case ModType::Plugins:
            return u"plugins"_s;
        case ModType::TexturePack:
            return u"texturepacks"_s;
        case ModType::ResourcePack:
            return u"resourcepacks"_s;
        case ModType::ShaderPack:
            return u"shaderpacks"_s;
        case ModType::Millenaire:
            qCWarning(lcModPlatform) << u"Unsupported mod type: "_s + raw;
            return QString{};
        case ModType::Unknown:
            return Unexpected(u"Unknown mod type: %1"_s.arg(raw));
    }

    return QString{};
}

Result<> extractConfigsWorker(QString archive, QString target,
                              std::shared_ptr<TransferProgress> progress)
{
    return MMCZip::extractDirToStaging(std::move(archive), std::move(target),
                                       std::move(progress));
}

[[nodiscard]] Result<> extractModsWorker(
    QString staging, QString gamedir, QString minecraft,
    QMap<QString, VersionMod> extracts, QMap<QString, VersionMod> decomps,
    QMap<QString, QString> copies, std::shared_ptr<TransferProgress> progress)
{
    qCDebug(lcModPlatform) << "PackInstallTask::extractMods: "
                           << QThread::currentThreadId();

    const int64_t total_steps =
        extracts.size() + decomps.size() + copies.size();
    if (progress)
    {
        progress->bar_total.store(total_steps, std::memory_order_relaxed);
    }

    for (auto iter = extracts.cbegin(); iter != extracts.cend(); ++iter)
    {
        const auto& mod_path = iter.key();
        const auto& mod = iter.value();

        QString extract_to_dir;
        if (mod.type == ModType::Extract)
        {
            auto dir_res =
                resolveDirForModType(mod.extractTo, mod.extractTo_raw, minecraft);
            if (!dir_res)
            {
                qCWarning(lcModPlatform) << dir_res.error();
                return dir_res.takeError();
            }
            extract_to_dir = std::move(dir_res).value();
        }
        else if (mod.type == ModType::TexturePackExtract)
        {
            extract_to_dir = FS::pathCombine(u"texturepacks"_s, u"extracted"_s);
        }
        else if (mod.type == ModType::ResourcePackExtract)
        {
            extract_to_dir =
                FS::pathCombine(u"resourcepacks"_s, u"extracted"_s);
        }

        const QDir extract_dir(staging);
        const auto minecraft_dir =
            FS::pathCombine(extract_dir.absolutePath(), gamedir);
        const auto extract_to_path =
            FS::resolvePathInside(minecraft_dir, extract_to_dir, true);
        if (!extract_to_path)
        {
            qCWarning(lcModPlatform)
                << "Not extracting" << mod.file
                << "as it tries to place itself outside of the instance";
            return Unexpected(
                PackInstallTask::tr(
                    "Mod %1 tries to place itself outside of the instance")
                    .arg(mod.file));
        }

        QString folder_to_extract = u""_s;
        if (mod.type == ModType::Extract)
        {
            folder_to_extract = mod.extractFolder;
            if (folder_to_extract.startsWith(u'/'))
            {
                folder_to_extract.remove(0, 1);
            }
        }

        qCDebug(lcModPlatform)
            << u"Extracting "_s + mod.file + u" to "_s + extract_to_dir;
        PTRY(MMCZip::extractDir(mod_path, folder_to_extract, *extract_to_path,
                                progress));
        if (progress)
        {
            progress->bar_current.fetch_add(1, std::memory_order_relaxed);
        }
    }

    for (auto iter = decomps.cbegin(); iter != decomps.cend(); ++iter)
    {
        const auto& mod_path = iter.key();
        const auto& mod = iter.value();
        auto dir_res =
            resolveDirForModType(mod.decompType, mod.decompType_raw, minecraft);
        if (!dir_res)
        {
            qCWarning(lcModPlatform) << dir_res.error();
            return dir_res.takeError();
        }
        const QString extract_to_dir = std::move(dir_res).value();

        const QDir extract_dir(staging);
        const auto minecraft_dir =
            FS::pathCombine(extract_dir.absolutePath(), gamedir);
        const auto extract_base =
            extract_to_dir.isEmpty()
                ? minecraft_dir
                : FS::pathCombine(minecraft_dir, extract_to_dir);
        const auto extract_to_path =
            FS::resolvePathInside(extract_base, mod.decompFile);
        if (!extract_to_path ||
            !FS::isPathInside(minecraft_dir, *extract_to_path))
        {
            qCWarning(lcModPlatform)
                << "Not extracting" << mod.decompFile
                << "as it tries to place itself outside of the instance";
            return Unexpected(
                PackInstallTask::tr(
                    "Mod %1 tries to place itself outside of the instance")
                    .arg(mod.decompFile));
        }

        qCDebug(lcModPlatform)
            << u"Extracting "_s + mod.decompFile + u" to "_s + extract_to_dir;
        if (auto res =
                MMCZip::extractFile(mod_path, mod.decompFile, *extract_to_path);
            !res)
        {
            qCWarning(lcModPlatform)
                << "Failed to extract" << mod.decompFile << ":" << res.error();
            return res.takeError();
        }
        if (progress)
        {
            const qint64 bytes = QFileInfo(*extract_to_path).size();
            progress->addProgress(1, bytes > 0 ? bytes : 0);
            progress->bar_current.fetch_add(1, std::memory_order_relaxed);
        }
    }

    for (auto iter = copies.cbegin(); iter != copies.cend(); ++iter)
    {
        const auto& from = iter.key();
        const auto& to = iter.value();

        // If the file already exists, assume the mod is the correct copy and
        // overwrite the copy from Configs.zip
        FS::copy file_copy_operation(from, to);
        file_copy_operation.overwrite(true);
        if (!file_copy_operation.run())
        {
            qCWarning(lcModPlatform) << "Failed to copy" << from << "to" << to;
            return Unexpected(
                PackInstallTask::tr("Failed to copy %1 to %2").arg(from, to));
        }
        if (progress)
        {
            const QFileInfo destination_info(to);
            const qint64 bytes = destination_info.size();
            progress->addProgress(1, bytes > 0 ? bytes : 0);
            progress->bar_current.fetch_add(1, std::memory_order_relaxed);
        }
    }
    return {};
}

bool longerPathFirst(const QString& first, const QString& second)
{
    return first.size() > second.size();
}

}  // namespace

PackInstallTask::PackInstallTask(UserInteractionSupport* support,
                                 const QString& pack, const QString& version,
                                 InstallMode mode)
    : m_progress_reporter(this, this)
{
    m_support = support;
    m_pack_name = pack;
    static const QRegularExpression non_alnum(u"[^A-Za-z0-9]"_s);
    m_pack_safe_name = pack;
    m_pack_safe_name.remove(non_alnum);
    m_version_name = version;
    m_install_mode = mode;
}

PackInstallTask::~PackInstallTask()
{
    m_progress_reporter.stop();
    if (jobPtr && jobPtr->isRunning())
    {
        jobPtr->disconnect(this);
        jobPtr->abort();
    }
    if (m_share_code_task && m_share_code_task->isRunning())
    {
        m_share_code_task->disconnect(this);
        m_share_code_task->abort();
    }
    disconnectMetaTasks();
    disconnect(&m_extractFutureWatcher, nullptr, this, nullptr);
    disconnect(&m_modExtractFutureWatcher, nullptr, this, nullptr);
    if (m_extractFuture.isRunning())
    {
        m_extractFuture.waitForFinished();
    }
    if (m_modExtractFuture.isRunning())
    {
        m_modExtractFuture.waitForFinished();
    }
}

void PackInstallTask::disconnectMetaTasks()
{
    for (const auto& task : std::as_const(m_meta_tasks))
    {
        if (task)
        {
            disconnect(task.data(), nullptr, this, nullptr);
        }
    }
    m_meta_tasks.clear();
    m_on_meta_loaded = nullptr;
}

bool PackInstallTask::abort()
{
    requestAbort();
    QPointer<PackInstallTask> self(this);
    if (m_share_code_task && m_share_code_task->isRunning())
    {
        return m_share_code_task->abort();
    }
    if (!m_meta_tasks.isEmpty())
    {
        disconnectMetaTasks();
        m_meta_versions_to_load.clear();
        if (self && isRunning())
        {
            emitAborted();
        }
        return true;
    }
    if (abortable && jobPtr)
    {
        return jobPtr->abort();
    }
    return false;
}

Result<> PackInstallTask::applyPreCommitChanges()
{
    if (!m_target_instance)
    {
        return {};
    }
    if (!m_target_instance->isValid())
    {
        return Unexpected(tr("Target instance is no longer valid."));
    }
    if (m_install_mode == InstallMode::Reinstall ||
        m_install_mode == InstallMode::Update)
    {
        PTRY(deleteExistingFiles());
    }
    const QDir old_patches_dir(
        FS::pathCombine(m_target_instance->instanceRoot(), u"patches"_s));
    if (old_patches_dir.exists())
    {
        const auto old_patches = old_patches_dir.entryInfoList(
            {u"org.multimc.atlauncher.*.json"_s}, QDir::Files);
        for (const auto& info : old_patches)
        {
            if (!FS::deletePath(info.absoluteFilePath()))
            {
                return Unexpected(
                    tr("Failed to remove old ATLauncher patch '%1'.")
                        .arg(info.fileName()));
            }
        }
    }
    return {};
}

void PackInstallTask::applyPostCommitChanges(MinecraftInstance* target)
{
    if (!target || !m_pending_metadata_update)
    {
        return;
    }
    if (m_pending_rename)
    {
        target->setName(name());
    }
    target->setManagedPack(u"atlauncher"_s, m_pack_safe_name, m_pack_name,
                           m_version_name, m_version_name);
    target->setManagedPackSource({});
}

void PackInstallTask::executeTask()
{
    qCDebug(lcModPlatform) << "PackInstallTask::executeTask: "
                           << QThread::currentThreadId();
    m_target_instance.reset();
    m_explicit_target = !m_target_instance_id.isEmpty();
    if (m_explicit_target)
    {
        m_target_instance =
            APPLICATION->instances()->getInstanceById(m_target_instance_id);
        if (!m_target_instance || !m_target_instance->isValid())
        {
            emitFailed(tr("Target instance is invalid or no longer exists."));
            return;
        }
        if (m_install_mode == InstallMode::Install)
        {
            m_install_mode = InstallMode::Update;
        }
    }
    else if (auto existing = APPLICATION->instances()->findManagedPackInstance(
                 u"atlauncher"_s, m_pack_safe_name,
                 {m_pack_name, originalName()}))
    {
        const QPointer<PackInstallTask> self(this);
        const auto action = promptExistingInstanceUpdate(
            m_support ? m_support->parentWidget() : nullptr,
            existing->getManagedPackVersionName());
        if (!self || !isRunning())
        {
            return;
        }
        if (isAbortRequested() || action == ExistingInstanceAction::Cancel)
        {
            emitAborted();
            return;
        }
        if (action == ExistingInstanceAction::UpdateExisting)
        {
            if (!existing->isValid())
            {
                emitFailed(tr("Target instance is no longer valid."));
                return;
            }
            m_target_instance = existing;
            setTargetInstanceId(existing->id());
            m_install_mode = InstallMode::Update;
        }
    }

    setStatus(tr("Downloading pack manifest"));
    setProgressFormat(QString());
    setProgress(0, 0);
    auto net_job = makeUniqueQObjectPtr<NetJob>(u"ATLauncher::VersionFetch"_s,
                                                APPLICATION->network());
    const QString encoded_version =
        QString::fromUtf8(QUrl::toPercentEncoding(m_version_name));
    const QString search_url = QString(BuildConfig.ATL_DOWNLOAD_SERVER_URL +
                                       u"packs/%1/versions/%2/Configs.json"_s)
                                   .arg(m_pack_safe_name)
                                   .arg(encoded_version);
    net_job->addNetAction(Net::Request::makeByteArray(QUrl(search_url)));
    jobPtr = std::move(net_job);

    QObject::connect(jobPtr.get(), &NetJob::succeeded, this,
                     &PackInstallTask::onDownloadSucceeded);
    QObject::connect(jobPtr.get(), &NetJob::failed, this,
                     &PackInstallTask::onDownloadFailed);
    QObject::connect(jobPtr.get(), &NetJob::aborted, this,
                     &PackInstallTask::onDownloadAborted);
    QObject::connect(jobPtr.get(), &NetJob::progress, this,
                     &PackInstallTask::setProgress);
    QObject::connect(jobPtr.get(), &NetJob::progressFormat, this,
                     &PackInstallTask::setProgressFormat);
    QObject::connect(jobPtr.get(), &NetJob::details, this, &Task::details);

    abortable = true;
    jobPtr->start();
}

void PackInstallTask::onDownloadSucceeded()
{
    abortable = false;
    qCDebug(lcModPlatform) << "PackInstallTask::onDownloadSucceeded: "
                           << QThread::currentThreadId();
    auto job = std::move(jobPtr);
    if (isAbortRequested())
    {
        job.reset();
        emitAborted();
        return;
    }
    const QByteArray response = job->takeResponse();
    job.reset();

    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform)
            << "Error while parsing JSON response from ATLauncher at "
            << parse_error.offset << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        emitFailed(parse_error.errorString());
        return;
    }
    const auto obj = doc.object();

    ATLauncher::PackVersion version;
    auto version_res = ATLauncher::loadVersion(version, obj);
    if (!version_res)
    {
        emitFailed(tr("Could not understand pack manifest:\n%1")
                       .arg(version_res.error()));
        return;
    }
    m_version = version;

    // Derived from the installation mode
    QString message;

    switch (m_install_mode)
    {
        case InstallMode::Reinstall:
        case InstallMode::Update:
            message = m_version.messages.update;
            break;

        case InstallMode::Install:
            message = m_version.messages.install;
            break;

        default:
            emitFailed(u"Unsupported installation mode"_s);
            return;
    }

    // Display message if one exists
    if (!message.isEmpty())
    {
        if (m_install_policy.isHeadless() || !m_support)
        {
            logWarning(message);
        }
        else
        {
            const QPointer<PackInstallTask> self(this);
            m_support->displayMessage(message);
            if (!self || !isRunning())
            {
                return;
            }
            if (isAbortRequested())
            {
                emitAborted();
                return;
            }
        }
    }

    preloadMetadata();
}

void PackInstallTask::preloadMetadata()
{
    m_meta_versions_to_load.clear();
    m_meta_versions_to_load.append({u"net.minecraft"_s, m_version.minecraft});

    const auto& liteloader = liteLoaderMap();
    for (const auto& lib : std::as_const(m_version.libraries))
    {
        const auto it = liteloader.constFind(lib.md5);
        if (it != liteloader.cend())
        {
            m_meta_versions_to_load.append(
                {u"com.mumfrey.liteloader"_s, it.value()});
        }
    }
    for (const auto& mod : std::as_const(m_version.mods))
    {
        if (mod.client && mod.type == ModType::Forge)
        {
            m_meta_versions_to_load.append(
                {u"net.minecraftforge"_s, mod.version});
        }
    }

    QSet<QString> list_uids;
    for (const auto& entry : std::as_const(m_meta_versions_to_load))
    {
        list_uids.insert(entry.first);
    }
    if (m_version.loader.recommended || m_version.loader.latest ||
        m_version.loader.choose)
    {
        const auto uid = loaderUidForType(m_version.loader.type);
        if (!uid.isEmpty())
        {
            list_uids.insert(uid);
        }
    }

    QList<Task*> tasks;
    for (const auto& uid : std::as_const(list_uids))
    {
        const auto vlist = APPLICATION->metadataIndex()->get(uid);
        if (!vlist->isLoaded())
        {
            if (auto* task = vlist->getLoadTask())
            {
                tasks.append(task);
            }
        }
    }

    setStatus(tr("Loading metadata"));
    setProgressFormat(QString());
    Q_EMIT details(QString());
    waitForMetaTasks(tasks, &PackInstallTask::onMetaListsLoaded);
}

void PackInstallTask::waitForMetaTasks(const QList<Task*>& tasks,
                                       void (PackInstallTask::*callback)())
{
    disconnectMetaTasks();
    m_on_meta_loaded = callback;

    for (Task* task : tasks)
    {
        const QPointer<Task> guarded(task);
        if (!guarded || guarded->isFinished() || m_meta_tasks.contains(guarded))
        {
            continue;
        }
        m_meta_tasks.append(guarded);
        connect(task, &Task::finished, this,
                &PackInstallTask::onMetaTaskFinished);
        connect(task, &Task::details, this, &Task::details);
    }

    m_meta_tasks_total = m_meta_tasks.size();
    if (m_meta_tasks_total > 0)
    {
        setProgress(0, m_meta_tasks_total);
    }

    if (m_meta_tasks.isEmpty())
    {
        const auto next = m_on_meta_loaded;
        m_on_meta_loaded = nullptr;
        (this->*next)();
    }
}

void PackInstallTask::onMetaTaskFinished()
{
    const QObject* finished_task = sender();
    for (int i = 0; i < m_meta_tasks.size(); ++i)
    {
        if (m_meta_tasks.at(i).data() == finished_task)
        {
            disconnect(finished_task, nullptr, this, nullptr);
            m_meta_tasks.removeAt(i);
            break;
        }
    }

    if (m_meta_tasks_total > 0)
    {
        setProgress(m_meta_tasks_total - m_meta_tasks.size(),
                    m_meta_tasks_total);
    }

    if (m_meta_tasks.isEmpty() && m_on_meta_loaded && isRunning())
    {
        const auto next = m_on_meta_loaded;
        m_on_meta_loaded = nullptr;
        (this->*next)();
    }
}

void PackInstallTask::onMetaListsLoaded()
{
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }
    QList<Task*> tasks;
    for (const auto& [uid, version] : std::as_const(m_meta_versions_to_load))
    {
        const auto vlist = APPLICATION->metadataIndex()->get(uid);
        if (!vlist->hasVersion(version))
        {
            continue;
        }
        const auto meta_version = vlist->getVersion(version);
        if (!meta_version->isLoaded())
        {
            meta_version->load(Net::Mode::Online);
            if (auto* task = meta_version->getCurrentTask())
            {
                tasks.append(task);
            }
        }
    }
    m_meta_versions_to_load.clear();

    waitForMetaTasks(tasks, &PackInstallTask::onMetaVersionsLoaded);
}

void PackInstallTask::onMetaVersionsLoaded()
{
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }
    const auto version =
        getComponentVersion(u"net.minecraft"_s, m_version.minecraft);
    if (!version)
    {
        emitFailed(tr("Failed to get local metadata index for '%1' v%2")
                       .arg(u"net.minecraft"_s, m_version.minecraft));
        return;
    }
    minecraftVersion = version;

    if (m_version.noConfigs)
    {
        downloadMods();
    }
    else
    {
        installConfigs();
    }
}

void PackInstallTask::onDownloadFailed(QString reason)
{
    abortable = false;
    qCDebug(lcModPlatform) << "PackInstallTask::onDownloadFailed: "
                           << QThread::currentThreadId();
    bool not_found = false;
    if (jobPtr)
    {
        for (const NetAction* action : jobPtr->getFailedActions())
        {
            if (action &&
                (action->httpStatusCode() == 404 ||
                 action->httpStatusCode() == 410 ||
                 action->networkError() == QNetworkReply::ContentNotFoundError))
            {
                not_found = true;
                break;
            }
        }
    }
    jobPtr.reset();
    if (not_found)
    {
        setNotFoundError(true);
    }
    else
    {
        setNetworkError(true);
    }
    emitFailed(reason);
}

void PackInstallTask::onDownloadAborted()
{
    abortable = false;
    jobPtr.reset();
    emitAborted();
}

QString PackInstallTask::deleteTargetRoot() const
{
    if (m_target_instance)
    {
        return m_target_instance->gameRoot();
    }
    return FS::pathCombine(m_stagingPath,
                           InstanceTask::gameDirName(m_target_instance.get()));
}

QString PackInstallTask::getPathForBase(const QString& base) const
{
    auto minecraft_path = deleteTargetRoot();

    if (base == "root"_L1)
    {
        return minecraft_path;
    }
    else if (base == "config"_L1)
    {
        return FS::pathCombine(minecraft_path, u"config"_s);
    }
    else
    {
        qCWarning(lcModPlatform) << "Unrecognised base path" << base;
        return minecraft_path;
    }
}

bool PackInstallTask::shouldKeep(const VersionKeeps& keeps,
                                 const QString& candidate) const
{
    if (InstanceTask::isProtectedWorldPath(deleteTargetRoot(), candidate))
    {
        return true;
    }

    for (const auto& item : keeps.files)
    {
        const auto base_path = getPathForBase(item.base);
        const auto target_path = convertToSystemPath(item.target);
        const auto path = FS::pathCombine(base_path, target_path);

#ifdef Q_OS_WIN
        constexpr Qt::CaseSensitivity case_sensitivity = Qt::CaseInsensitive;
#else
        constexpr Qt::CaseSensitivity case_sensitivity = Qt::CaseSensitive;
#endif
        if (candidate.compare(path, case_sensitivity) == 0)
        {
            return true;
        }
    }

    for (const auto& item : keeps.folders)
    {
        const auto base_path = getPathForBase(item.base);
        const auto target_path = convertToSystemPath(item.target);
        const auto path = FS::pathCombine(base_path, target_path);

        if (FS::isPathInside(path, candidate, true))
        {
            return true;
        }
    }

    return false;
}

// The targets come from the pack, so never delete anything outside of the
// instance's minecraft folder
bool PackInstallTask::isInsideInstance(const QString& path) const
{
    return FS::isPathInside(deleteTargetRoot(), path);
}

Result<> PackInstallTask::deleteExistingFiles()
{
    setStatus(tr("Deleting existing files"));

    // Setup defaults, as per https://wiki.atlauncher.com/pack-admin/xml/delete
    VersionDeletes deletes;
    deletes.folders.append(VersionDelete{u"root"_s, u"mods%s%"_s});
    deletes.folders.append(VersionDelete{u"root"_s, u"config%s%"_s});
    deletes.folders.append(VersionDelete{u"root"_s, u"bin%s%"_s});

    // Setup defaults, as per https://wiki.atlauncher.com/pack-admin/xml/keep
    VersionKeeps keeps;
    keeps.files.append(VersionKeep{u"root"_s, u"mods%s%PortalGunSounds.pak"_s});
    keeps.folders.append(VersionKeep{u"root"_s, u"mods%s%rei_minimap%s%"_s});
    keeps.folders.append(VersionKeep{u"root"_s, u"mods%s%VoxelMods%s%"_s});
    keeps.files.append(VersionKeep{u"root"_s, u"config%s%NEI.cfg"_s});
    keeps.files.append(VersionKeep{u"root"_s, u"options.txt"_s});
    keeps.files.append(VersionKeep{u"root"_s, u"servers.dat"_s});

    // Merge with version deletes and keeps
    for (const auto& item : std::as_const(m_version.deletes.files))
    {
        deletes.files.append(item);
    }
    for (const auto& item : std::as_const(m_version.deletes.folders))
    {
        deletes.folders.append(item);
    }
    for (const auto& item : std::as_const(m_version.keeps.files))
    {
        keeps.files.append(item);
    }
    for (const auto& item : std::as_const(m_version.keeps.folders))
    {
        keeps.folders.append(item);
    }

    // Keep track of files to delete and subdirectories that may become empty
    QSet<QString> files_to_delete;
    QSet<QString> dirs_to_prune;

    for (const auto& item : std::as_const(deletes.files))
    {
        const auto base_path = getPathForBase(item.base);
        const auto target_path = convertToSystemPath(item.target);
        const auto full_path = FS::pathCombine(base_path, target_path);

        if (!isInsideInstance(full_path))
        {
            qCWarning(lcModPlatform) << "Not deleting" << full_path
                                     << "as it is outside of the instance";
            continue;
        }

        if (shouldKeep(keeps, full_path))
        {
            continue;
        }

        const QFileInfo info(full_path);
        if (info.isDir() && !info.isSymLink() && !info.isJunction())
        {
            continue;
        }

        files_to_delete.insert(full_path);
    }

    for (const auto& item : std::as_const(deletes.folders))
    {
        const auto base_path = getPathForBase(item.base);
        const auto target_path = convertToSystemPath(item.target);
        const auto full_path = FS::pathCombine(base_path, target_path);

        if (!isInsideInstance(full_path))
        {
            qCWarning(lcModPlatform) << "Not deleting" << full_path
                                     << "as it is outside of the instance";
            continue;
        }

        const QFileInfo root_info(full_path);
        if (root_info.isSymLink() || root_info.isJunction())
        {
            qCWarning(lcModPlatform)
                << "Refusing to traverse symlinked/junctioned folder:"
                << full_path;
            continue;
        }
        if (!root_info.exists() || !root_info.isDir())
        {
            continue;
        }

        QStringList pending_dirs = {full_path};
        while (!pending_dirs.isEmpty())
        {
            const QString dir_path = pending_dirs.takeLast();
            const QDir dir(dir_path);
            const QFileInfoList entries = dir.entryInfoList(
                QDir::AllEntries | QDir::Hidden | QDir::System |
                QDir::NoDotAndDotDot);
            for (const QFileInfo& entry : entries)
            {
                const QString child_path =
                    FS::pathCombine(dir_path, entry.fileName());
                const bool is_link = entry.isSymLink() || entry.isJunction();
                if (!is_link && entry.isDir())
                {
                    pending_dirs.append(child_path);
                    if (isInsideInstance(child_path) &&
                        !shouldKeep(keeps, child_path))
                    {
                        dirs_to_prune.insert(child_path);
                    }
                    continue;
                }

                // Never follow symlinks or NTFS junctions; only delete files
                // (or links themselves when inside the instance and not kept).
                const bool safe_path = is_link ? isInsideInstance(dir_path)
                                               : isInsideInstance(child_path);
                if (!safe_path || shouldKeep(keeps, child_path))
                {
                    continue;
                }
                files_to_delete.insert(child_path);
            }
        }
    }

    // Delete the files
    for (const auto& item : files_to_delete)
    {
        if (!FS::deletePath(item))
        {
            return Unexpected(
                tr("Failed to remove old conflicting files."));
        }
    }

    // Prune now-empty subdirectories bottom-up
    QStringList sorted_dirs(dirs_to_prune.begin(), dirs_to_prune.end());
    std::sort(sorted_dirs.begin(), sorted_dirs.end(), longerPathFirst);
    for (const auto& dir_path : sorted_dirs)
    {
        QDir().rmdir(dir_path);
    }

    // When updating an existing instance in place, avoid letting staged
    // pack files (e.g. from Configs.zip) overwrite existing kept files.
    if (m_target_instance)
    {
        const QString staged_game = FS::pathCombine(
            m_stagingPath, InstanceTask::gameDirName(m_target_instance.get()));
        const QFileInfo staged_info(staged_game);
        if (staged_info.exists() && staged_info.isDir() &&
            !staged_info.isSymLink() && !staged_info.isJunction())
        {
            const QDir staged_dir(staged_game);
            QStringList staged_to_drop;
            QStringList pending = {staged_game};
            while (!pending.isEmpty())
            {
                const QString dir_path = pending.takeLast();
                const QFileInfoList entries = QDir(dir_path).entryInfoList(
                    QDir::AllEntries | QDir::Hidden | QDir::System |
                    QDir::NoDotAndDotDot);
                for (const QFileInfo& entry : entries)
                {
                    const QString staged_path =
                        FS::pathCombine(dir_path, entry.fileName());
                    const bool is_link =
                        entry.isSymLink() || entry.isJunction();
                    if (!is_link && entry.isDir())
                    {
                        pending.append(staged_path);
                        continue;
                    }
                    const QString rel =
                        staged_dir.relativeFilePath(staged_path);
                    const QString existing_file =
                        FS::pathCombine(deleteTargetRoot(), rel);
                    if (QFileInfo::exists(existing_file) &&
                        shouldKeep(keeps, existing_file))
                    {
                        staged_to_drop.append(staged_path);
                    }
                }
            }
            for (const QString& staged_file : std::as_const(staged_to_drop))
            {
                if (!FS::deletePath(staged_file))
                {
                    return Unexpected(
                        tr("Failed to preserve kept file '%1'.")
                            .arg(QFileInfo(staged_file).fileName()));
                }
            }
        }
    }
    return {};
}

Result<QString> PackInstallTask::getVersionForLoader(const QString& uid)
{
    if (m_version.loader.recommended || m_version.loader.latest ||
        m_version.loader.choose)
    {
        const auto vlist = APPLICATION->metadataIndex()->get(uid);

        if (m_version.loader.recommended || m_version.loader.latest)
        {
            for (int i = 0; i < vlist->versions().size(); i++)
            {
                const auto version = vlist->versions().at(i);
                const auto requirements = version->required();

                // filter by minecraft version, if the loader depends on a
                // certain version. Fabric and Quilt loaders depend on
                // intermediary rather than a specific Minecraft version.
                if (m_version.loader.type != "fabric"_L1 &&
                    m_version.loader.type != "quilt"_L1)
                {
                    const auto iter =
                        std::find_if(requirements.begin(), requirements.end(),
                                     isMinecraftRequire);
                    if (iter == requirements.end())
                    {
                        continue;
                    }
                    if (iter->equalsVersion != m_version.minecraft)
                    {
                        continue;
                    }
                }

                if (m_version.loader.recommended)
                {
                    // first recommended build we find, we use.
                    if (!version->isRecommended())
                    {
                        continue;
                    }
                }

                return version->descriptor();
            }

            return Unexpected(tr("Failed to find version for %1 loader")
                                  .arg(m_version.loader.type));
        }
        else if (m_version.loader.choose)
        {
            if (m_install_policy.isHeadless() || !m_support)
            {
                QStringList available;
                QString recommended;
                const auto versions = vlist->versions();
                for (const auto& entry : versions)
                {
                    if (m_version.loader.type != "fabric"_L1 &&
                        m_version.loader.type != "quilt"_L1)
                    {
                        const auto& requirements = entry->required();
                        const auto iter = std::find_if(
                            requirements.begin(), requirements.end(),
                            isMinecraftRequire);
                        if (iter == requirements.end() ||
                            iter->equalsVersion != m_version.minecraft)
                        {
                            continue;
                        }
                    }
                    available.append(entry->descriptor());
                    if (recommended.isEmpty() && entry->isRecommended())
                    {
                        recommended = entry->descriptor();
                    }
                }

                const QString requested =
                    m_headless_options.loader_version.trimmed();
                if (!requested.isEmpty())
                {
                    if (requested.compare("recommended"_L1,
                                          Qt::CaseInsensitive) == 0)
                    {
                        if (!recommended.isEmpty())
                        {
                            return recommended;
                        }
                        if (!available.isEmpty())
                        {
                            return available.first();
                        }
                        return Unexpected(
                            tr("No loader versions are available for %1 "
                               "(Minecraft %2).")
                                .arg(m_version.loader.type,
                                     m_version.minecraft));
                    }
                    if (available.contains(requested))
                    {
                        return requested;
                    }
                    return Unexpected(
                        tr("Loader version '%1' is not available for %2 "
                           "(Minecraft %3).")
                            .arg(requested, m_version.loader.type,
                                 m_version.minecraft));
                }

                ModPlatform::ModpackActionRequired action;
                action.kind =
                    ModPlatform::ActionRequiredKind::LoaderVersionRequired;
                action.message =
                    tr("Pack requires choosing a %1 loader version for "
                       "Minecraft %2. Pass --loader-version "
                       "<version|recommended>.")
                        .arg(m_version.loader.type, m_version.minecraft);
                action.available_loader_versions = std::move(available);
                setActionRequired(std::move(action));
                return Unexpected(m_action_required.message);
            }

            // Fabric and Quilt loaders do not depend on a given Minecraft
            // version.
            QString version;
            if (m_version.loader.type == "fabric"_L1 ||
                m_version.loader.type == "quilt"_L1)
            {
                version = m_support->chooseVersion(vlist, {});
            }
            else
            {
                version = m_support->chooseVersion(vlist, m_version.minecraft);
            }

            if (version.isEmpty())
            {
                return Unexpected(tr("No version was chosen for the %1 loader")
                                      .arg(m_version.loader.type));
            }
            return version;
        }
    }

    if (m_version.loader.version.isEmpty())
    {
        return Unexpected(tr("No loader version set for modpack!"));
    }

    return m_version.loader.version;
}

QString PackInstallTask::detectLibrary(const VersionLibrary& library) const
{
    // Try to detect what the library is
    if (!library.server.isEmpty() && library.server.count(u'/') >= 3)
    {
        const QStringView server_view(library.server);
        auto last_slash = server_view.lastIndexOf(u'/');
        if (last_slash > 0)
        {
            const QStringView location_and_version =
                server_view.first(last_slash);
            last_slash = location_and_version.lastIndexOf(u'/');
            if (last_slash > 0)
            {
                const QStringView location =
                    location_and_version.first(last_slash);
                const QStringView version =
                    location_and_version.sliced(last_slash + 1);
                last_slash = location.lastIndexOf(u'/');
                if (last_slash > 0)
                {
                    QString group = location.first(last_slash).toString();
                    group.replace(u'/', u'.');
                    const QStringView artefact =
                        location.sliced(last_slash + 1);
                    return group + u':' + artefact + u':' + version;
                }
            }
        }
    }

    const qsizetype last_dash = library.file.lastIndexOf(u'-');
    if (last_dash >= 0)
    {
        const QStringView file_view(library.file);
        const QStringView name = file_view.first(last_dash);
        QString version = file_view.sliced(last_dash + 1).toString();
        version.remove(".jar"_L1);

        if (name == "guava"_L1)
        {
            return u"com.google.guava:guava:"_s + version;
        }
        if (name == "commons-lang3"_L1)
        {
            return u"org.apache.commons:commons-lang3:"_s + version;
        }
    }

    return u"org.multimc.atlauncher:"_s + library.md5 + u":1"_s;
}

Result<> PackInstallTask::createLibrariesComponent(const QString& root,
                                                   PackProfile* profile)
{
    if (m_version.libraries.isEmpty())
    {
        return {};
    }

    QList<GradleSpecifier> exempt;
    for (const auto& component_uid : componentsToInstall.keys())
    {
        const auto component_version = componentsToInstall.value(component_uid);
        const auto data = component_version->data();

        if (data)
        {
            for (const auto& library : std::as_const(data->libraries))
            {
                const GradleSpecifier lib(library->rawName());
                exempt.append(lib);
            }
        }
    }

    const auto data = minecraftVersion->data();
    if (data)
    {
        for (const auto& library : std::as_const(data->libraries))
        {
            const GradleSpecifier lib(library->rawName());
            exempt.append(lib);
        }
    }

    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString target_id = u"org.multimc.atlauncher."_s + id;

    const auto patch_dir = FS::pathCombine(root, u"patches"_s);
    if (!FS::ensureFolderPathExists(patch_dir))
    {
        return Unexpected(
            tr("Failed to create patches directory: %1").arg(patch_dir));
    }
    const auto patch_file_name =
        FS::pathCombine(patch_dir, target_id + u".json"_s);

    auto version_file = std::make_shared<VersionFile>();
    version_file->name =
        m_pack_name + u" "_s + m_version_name + u" (libraries)"_s;

    const auto& liteloader = liteLoaderMap();
    for (const auto& lib : std::as_const(m_version.libraries))
    {
        // If the library is LiteLoader, we need to ignore it and handle it
        // separately.
        const auto it = liteloader.constFind(lib.md5);
        if (it != liteloader.cend())
        {
            const auto liteloader_version =
                getComponentVersion(u"com.mumfrey.liteloader"_s, it.value());
            if (liteloader_version)
            {
                componentsToInstall.insert(u"com.mumfrey.liteloader"_s,
                                           liteloader_version);
                continue;
            }
        }

        const auto lib_name = detectLibrary(lib);
        const GradleSpecifier lib_specifier(lib_name);

        bool lib_exempt = false;
        for (const auto& existing_lib : exempt)
        {
            if (lib_specifier.matchName(existing_lib))
            {
                // If the pack specifies a newer version of the lib, use that!
                if (Version(lib_specifier.version()) <=
                    Version(existing_lib.version()))
                {
                    lib_exempt = true;
                    break;
                }
            }
        }
        if (lib_exempt)
        {
            continue;
        }

        auto library = std::make_shared<Library>();
        library->setRawName(lib_name);

        switch (lib.download)
        {
            case DownloadType::Server:
                library->setAbsoluteUrl(BuildConfig.ATL_DOWNLOAD_SERVER_URL +
                                        lib.url);
                break;
            case DownloadType::Direct:
                library->setAbsoluteUrl(lib.url);
                break;
            case DownloadType::Browser:
            case DownloadType::Unknown:
                return Unexpected(
                    tr("Unknown or unsupported download type: %1")
                        .arg(lib.download_raw));
        }

        version_file->libraries.append(library);
    }

    if (version_file->libraries.isEmpty())
    {
        return {};
    }

    if (const auto res = FS::write(
            patch_file_name,
            OneSixVersionFormat::versionFileToJson(version_file).toJson());
        !res)
    {
        qCCritical(lcModPlatform)
            << "Error writing patch file" << patch_file_name << ":"
            << res.error();
        return Unexpected(
            tr("Failed to write libraries patch file: %1").arg(res.error()));
    }

    profile->appendComponent(
        ComponentPtr(new Component(profile, target_id, version_file)));
    return {};
}

Result<> PackInstallTask::createPackComponent(const QString& root,
                                              PackProfile* profile)
{
    if (m_version.mainClass.mainClass.isEmpty() &&
        m_version.extraArguments.arguments.isEmpty())
    {
        return {};
    }

    auto main_class = m_version.mainClass.mainClass;
    auto extra_arguments = m_version.extraArguments.arguments;

    const bool has_main_class_depends = !m_version.mainClass.depends.isEmpty();
    const bool has_extra_arguments_depends =
        !m_version.extraArguments.depends.isEmpty();
    if (has_main_class_depends || has_extra_arguments_depends)
    {
        QSet<QString> mods;
        for (const auto& item : std::as_const(m_version.mods))
        {
            mods.insert(item.name);
        }

        if (has_main_class_depends &&
            !mods.contains(m_version.mainClass.depends))
        {
            main_class = u""_s;
        }

        if (has_extra_arguments_depends &&
            !mods.contains(m_version.extraArguments.depends))
        {
            extra_arguments = u""_s;
        }
    }

    if (main_class.isEmpty() && extra_arguments.isEmpty())
    {
        return {};
    }

    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString target_id = u"org.multimc.atlauncher."_s + id;

    const auto patch_dir = FS::pathCombine(root, u"patches"_s);
    if (!FS::ensureFolderPathExists(patch_dir))
    {
        return Unexpected(
            tr("Failed to create patches directory: %1").arg(patch_dir));
    }
    const auto patch_file_name =
        FS::pathCombine(patch_dir, target_id + u".json"_s);

    QStringList main_classes;
    QStringList tweakers;
    for (const auto& component_uid : componentsToInstall.keys())
    {
        const auto component_version = componentsToInstall.value(component_uid);
        const auto data = component_version->data();

        if (data)
        {
            if (data->mainClass != u""_s)
            {
                main_classes.append(data->mainClass);
            }
            tweakers.append(data->addTweakers);
        }
    }

    auto version_file = std::make_shared<VersionFile>();
    version_file->name = m_pack_name + u" "_s + m_version_name;
    if (!main_class.isEmpty() && !main_classes.contains(main_class))
    {
        version_file->mainClass = main_class;
    }

    // Parse out tweakers
    QStringView previous;
    for (const auto arg : QStringView(extra_arguments).tokenize(u' '))
    {
        constexpr auto k_tweak_prefix = "--tweakClass="_L1;
        const bool has_prefix = arg.startsWith(k_tweak_prefix);
        if (has_prefix || previous == "--tweakClass"_L1)
        {
            const QString tweak_class =
                has_prefix ? arg.sliced(k_tweak_prefix.size()).toString()
                           : arg.toString();
            if (tweakers.contains(tweak_class))
            {
                continue;
            }

            version_file->addTweakers.append(tweak_class);
        }
        previous = arg;
    }

    if (version_file->mainClass == QString() &&
        version_file->addTweakers.isEmpty())
    {
        return {};
    }

    if (const auto res = FS::write(
            patch_file_name,
            OneSixVersionFormat::versionFileToJson(version_file).toJson());
        !res)
    {
        qCCritical(lcModPlatform)
            << "Error writing patch file" << patch_file_name << ":"
            << res.error();
        return Unexpected(
            tr("Failed to write pack patch file: %1").arg(res.error()));
    }

    profile->appendComponent(
        ComponentPtr(new Component(profile, target_id, version_file)));
    return {};
}

void PackInstallTask::installConfigs()
{
    qCDebug(lcModPlatform) << "PackInstallTask::installConfigs: "
                           << QThread::currentThreadId();
    setStatus(tr("Downloading configs"));
    jobPtr.reset(
        new NetJob(u"ATLauncher::ConfigDownload"_s, APPLICATION->network()));
    jobPtr->setStatusSubject(tr("Downloading configs"));

    const QString encoded_version =
        QString::fromUtf8(QUrl::toPercentEncoding(m_version_name));
    const QString url = QString(BuildConfig.ATL_DOWNLOAD_SERVER_URL +
                                u"packs/%1/versions/%2/Configs.zip"_s)
                            .arg(m_pack_safe_name)
                            .arg(encoded_version);
    const auto path = FS::urlToSafeCachePath(QUrl(url), u"Configs.zip"_s);
    const auto entry =
        APPLICATION->metacache()->resolveEntry(u"ATLauncherPacks"_s, path);
    entry->setStale(true);

    auto download = Net::Request::makeCached(QUrl(url), entry);
    if (m_version.configs.filesize > 0)
    {
        download->setExpectedSize(m_version.configs.filesize);
    }
    if (!m_version.configs.sha1.isEmpty())
    {
        const auto raw_sha1 =
            QByteArray::fromHex(m_version.configs.sha1.toLatin1());
        download->addValidator(
            new Net::ChecksumValidator(QCryptographicHash::Sha1, raw_sha1));
    }
    jobPtr->addNetAction(std::move(download));
    archivePath = entry->getFullPath();

    connect(jobPtr.get(), &NetJob::succeeded, this,
            &PackInstallTask::onConfigsDownloaded);
    connect(jobPtr.get(), &NetJob::failed, this, &PackInstallTask::onJobFailed);
    connect(jobPtr.get(), &NetJob::status, this, &PackInstallTask::setStatus);
    connect(jobPtr.get(), &NetJob::progress, this,
            &PackInstallTask::onJobProgress);
    connect(jobPtr.get(), &NetJob::progressFormat, this,
            &PackInstallTask::setProgressFormat);
    connect(jobPtr.get(), &NetJob::details, this, &Task::details);
    connect(jobPtr.get(), &NetJob::aborted, this,
            &PackInstallTask::onJobAborted);

    abortable = true;
    jobPtr->start();
}

void PackInstallTask::onConfigsDownloaded()
{
    abortable = false;
    jobPtr.reset();
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }
    extractConfigs();
}

void PackInstallTask::onJobFailed(QString reason)
{
    abortable = false;
    jobPtr.reset();
    setNetworkError(true);
    emitFailed(reason);
}

void PackInstallTask::onJobProgress(qint64 current, qint64 total)
{
    abortable = true;
    setProgress(current, total);
}

void PackInstallTask::onJobAborted()
{
    abortable = false;
    jobPtr.reset();
    emitAborted();
}

void PackInstallTask::onConfigsExtracted()
{
    m_progress_reporter.stop();
    const Result<> extracted = m_extractFuture.result();
    m_extractFuture = {};
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }
    // Don't go on with a pack that's missing its configs
    if (!extracted)
    {
        emitFailed(tr("Failed to extract the pack configs: %1")
                       .arg(extracted.error()));
        return;
    }
    downloadMods();
}

void PackInstallTask::onExtractCanceled()
{
    m_progress_reporter.stop();
    emitAborted();
}

void PackInstallTask::extractConfigs()
{
    qCDebug(lcModPlatform) << "PackInstallTask::extractConfigs: "
                           << QThread::currentThreadId();
    setStatus(tr("Extracting configs"));
    setProgressFormat(QString());
    setProgress(0, 0);
    Q_EMIT details(QString());

    const QDir extract_dir(m_stagingPath);

    if (!MMCZip::canOpenArchive(archivePath))
    {
        emitFailed(tr("Failed to open pack configs %1!").arg(archivePath));
        return;
    }

    auto progress = std::make_shared<TransferProgress>();
    m_progress_reporter.start(progress, tr("Extracting configs"));

    m_extractFuture = QtConcurrent::run(
        QThreadPool::globalInstance(), &extractConfigsWorker, archivePath,
        FS::pathCombine(extract_dir.absolutePath(),
                        InstanceTask::gameDirName(m_target_instance.get())),
        std::move(progress));
    connect(&m_extractFutureWatcher, &QFutureWatcherBase::finished, this,
            &PackInstallTask::onConfigsExtracted);
    connect(&m_extractFutureWatcher, &QFutureWatcherBase::canceled, this,
            &PackInstallTask::onExtractCanceled);
    m_extractFutureWatcher.setFuture(m_extractFuture);
}

void PackInstallTask::downloadMods()
{
    qCDebug(lcModPlatform) << "PackInstallTask::installMods: "
                           << QThread::currentThreadId();

    const QVector<ATLauncher::VersionMod> optional_mods =
        ATLauncher::collectOptionalMods(m_version);

    if (m_headless_options.optional_mode == OptionalModMode::ShareCode)
    {
        setStatus(tr("Fetching ATLauncher share code"));
        m_share_code_task.reset(new ShareCodeFetchTask(
            APPLICATION->network(), m_headless_options.share_code));
        connect(m_share_code_task.get(), &Task::succeeded, this,
                &PackInstallTask::onShareCodeSucceeded);
        connect(m_share_code_task.get(), &Task::failed, this,
                &PackInstallTask::onShareCodeFailed);
        connect(m_share_code_task.get(), &Task::aborted, this,
                &PackInstallTask::onShareCodeAborted);
        m_share_code_task->start();
        return;
    }

    QVector<QString> selected_mods;
    if (!optional_mods.isEmpty())
    {
        setStatus(tr("Selecting optional mods"));
        if (!m_install_policy.isHeadless() && m_support &&
            m_headless_options.optional_mode == OptionalModMode::Interactive)
        {
            const QPointer<PackInstallTask> self(this);
            selected_mods = m_support->chooseOptionalMods(
                m_pack_name, m_pack_safe_name, m_version, optional_mods);
            if (!self || !isRunning())
            {
                return;
            }
            if (isAbortRequested())
            {
                emitAborted();
                return;
            }
        }
        else
        {
            OptionalModSelection selection(optional_mods);
            switch (m_headless_options.optional_mode)
            {
                case OptionalModMode::Interactive:
                case OptionalModMode::Defaults:
                    break;
                case OptionalModMode::Recommended:
                    selection.selectRecommended();
                    break;
                case OptionalModMode::None:
                    selection.clearAll();
                    break;
                case OptionalModMode::Explicit:
                {
                    auto apply_res = selection.applyExplicitMods(
                        m_headless_options.optional_mods);
                    if (!apply_res)
                    {
                        emitFailed(apply_res.error());
                        return;
                    }
                    break;
                }
                case OptionalModMode::ShareCode:
                    break;
            }

            const QStringList warnings =
                selection.warningsForSelected(m_version);
            for (const QString& warning : warnings)
            {
                logWarning(warning);
            }
            selected_mods = selection.selectedMods();
        }
    }
    else if (m_headless_options.optional_mode == OptionalModMode::Explicit &&
             !m_headless_options.optional_mods.isEmpty())
    {
        emitFailed(
            tr("This modpack version has no optional mods (unknown: %1).")
                .arg(m_headless_options.optional_mods.join(u", "_s)));
        return;
    }

    m_selected_optional_mods = selected_mods;
    startModDownloads(selected_mods);
}

void PackInstallTask::onShareCodeSucceeded()
{
    if (!m_share_code_task)
    {
        return;
    }
    const ShareCode share_code = m_share_code_task->shareCode();
    m_share_code_task.reset();
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }

    if (!shareCodeMatchesPack(share_code, m_pack_name, m_pack_safe_name))
    {
        emitFailed(tr("Share code is for pack '%1', not '%2'.")
                       .arg(share_code.pack, m_pack_name));
        return;
    }
    if (!share_code.version.isEmpty() && share_code.version != m_version_name)
    {
        logWarning(
            tr("Share code was created for version '%1' (installing '%2').")
                .arg(share_code.version, m_version_name));
    }

    const QVector<ATLauncher::VersionMod> optional_mods =
        ATLauncher::collectOptionalMods(m_version);
    OptionalModSelection selection(optional_mods);
    selection.applyShareCode(share_code);

    const QStringList warnings = selection.warningsForSelected(m_version);
    for (const QString& warning : warnings)
    {
        logWarning(warning);
    }

    m_selected_optional_mods = selection.selectedMods();
    startModDownloads(m_selected_optional_mods);
}

void PackInstallTask::onShareCodeFailed(QString reason)
{
    if (m_share_code_task)
    {
        if (m_share_code_task->wasNotFound())
        {
            setNotFoundError(true);
        }
        else if (m_share_code_task->wasNetworkError())
        {
            setNetworkError(true);
        }
    }
    m_share_code_task.reset();
    emitFailed(reason);
}

void PackInstallTask::onShareCodeAborted()
{
    m_share_code_task.reset();
    emitAborted();
}

void PackInstallTask::startModDownloads(const QVector<QString>& selected_mods)
{
    setStatus(tr("Downloading mods"));

    if (m_install_policy.isHeadless())
    {
        QList<ModPlatform::BlockedModInfo> blocked;
        for (const auto& mod : std::as_const(m_version.mods))
        {
            if (!mod.client ||
                (mod.optional && !selected_mods.contains(mod.name)))
            {
                continue;
            }
            if (mod.download == DownloadType::Browser)
            {
                const auto target_res = resolveDirForModType(
                    mod.type, mod.type_raw, m_version.minecraft);
                const QString target =
                    target_res ? target_res.value() : QString();
                blocked.append({mod.name, mod.url, target});
            }
        }
        m_blocked_mods = blocked;
        if (!blocked.isEmpty() && !m_install_policy.allow_blocked_mods)
        {
            ModPlatform::ModpackActionRequired action;
            action.kind = ModPlatform::ActionRequiredKind::BlockedMods;
            action.message = tr(
                "Modpack contains mods that require manual browser download.");
            action.blocked_mods = std::move(blocked);
            setActionRequired(std::move(action));
            emitFailed(m_action_required.message);
            return;
        }
    }

    jarmods.clear();
    jobPtr.reset(
        new NetJob(u"ATLauncher::ModDownload"_s, APPLICATION->network()));
    jobPtr->setStatusSubject(tr("Downloading"), tr("mod"), tr("mods"));
    for (const auto& mod : std::as_const(m_version.mods))
    {
        // skip non-client mods
        if (!mod.client)
        {
            continue;
        }

        // skip optional mods that were not selected
        if (mod.optional && !selected_mods.contains(mod.name))
        {
            continue;
        }

        QString url;
        switch (mod.download)
        {
            case DownloadType::Server:
                url = BuildConfig.ATL_DOWNLOAD_SERVER_URL + mod.url;
                break;
            case DownloadType::Browser:
                if (m_install_policy.isHeadless() &&
                    m_install_policy.allow_blocked_mods)
                {
                    continue;
                }
                emitFailed(
                    tr("Unsupported download type: %1").arg(mod.download_raw));
                return;
            case DownloadType::Direct:
                url = mod.url;
                break;
            case DownloadType::Unknown:
                emitFailed(
                    tr("Unknown download type: %1").arg(mod.download_raw));
                return;
        }

        const QUrl mod_download_url(url, QUrl::TolerantMode);
        if (const auto url_res =
                ModPlatform::validateRemoteModpackUrl(mod_download_url, true);
            !url_res)
        {
            jobPtr.reset();
            emitFailed(url_res.error());
            return;
        }

        const QFileInfo file_info(mod.file);
        QString cache_name = file_info.completeBaseName() + u"-"_s + mod.md5 +
                             u"."_s + file_info.suffix();
        if (!FS::isSafeFileName(cache_name))
        {
            cache_name = FS::removeInvalidFilenameChars(cache_name);
        }

        if (mod.type == ModType::Extract ||
            mod.type == ModType::TexturePackExtract ||
            mod.type == ModType::ResourcePackExtract)
        {
            if (mod.type == ModType::Extract)
            {
                if (const auto dir_res = resolveDirForModType(
                        mod.extractTo, mod.extractTo_raw, m_version.minecraft);
                    !dir_res)
                {
                    emitFailed(dir_res.error());
                    return;
                }
            }

            const auto entry = APPLICATION->metacache()->resolveEntry(
                u"ATLauncherPacks"_s, cache_name);
            if (mod.md5.isEmpty())
            {
                entry->setStale(true);
            }
            modsToExtract.insert(entry->getFullPath(), mod);

            auto download = Net::Request::makeCached(QUrl(url), entry);
            if (mod.filesize > 0)
            {
                download->setExpectedSize(mod.filesize);
            }
            if (!mod.md5.isEmpty())
            {
                const auto raw_md5 = QByteArray::fromHex(mod.md5.toLatin1());
                download->addValidator(new Net::ChecksumValidator(
                    QCryptographicHash::Md5, raw_md5));
            }
            jobPtr->addNetAction(std::move(download));
        }
        else if (mod.type == ModType::Decomp)
        {
            if (const auto dir_res = resolveDirForModType(
                    mod.decompType, mod.decompType_raw, m_version.minecraft);
                !dir_res)
            {
                emitFailed(dir_res.error());
                return;
            }

            const auto entry = APPLICATION->metacache()->resolveEntry(
                u"ATLauncherPacks"_s, cache_name);
            if (mod.md5.isEmpty())
            {
                entry->setStale(true);
            }
            modsToDecomp.insert(entry->getFullPath(), mod);

            auto download = Net::Request::makeCached(QUrl(url), entry);
            if (mod.filesize > 0)
            {
                download->setExpectedSize(mod.filesize);
            }
            if (!mod.md5.isEmpty())
            {
                const auto raw_md5 = QByteArray::fromHex(mod.md5.toLatin1());
                download->addValidator(new Net::ChecksumValidator(
                    QCryptographicHash::Md5, raw_md5));
            }
            jobPtr->addNetAction(std::move(download));
        }
        else
        {
            auto dir_res = resolveDirForModType(mod.type, mod.type_raw,
                                                m_version.minecraft);
            if (!dir_res)
            {
                emitFailed(dir_res.error());
                return;
            }
            const QString relative_path = std::move(dir_res).value();
            if (relative_path.isEmpty())
            {
                continue;
            }

            const auto minecraft_dir = FS::pathCombine(
                m_stagingPath,
                InstanceTask::gameDirName(m_target_instance.get()));
            const auto target_dir =
                FS::pathCombine(minecraft_dir, relative_path);
            const auto resolved_path =
                FS::resolvePathInside(target_dir, mod.file);
            if (!resolved_path ||
                !FS::isPathInside(minecraft_dir, *resolved_path))
            {
                emitFailed(
                    tr("Mod %1 tries to place itself outside of the instance")
                        .arg(mod.file));
                return;
            }
            const QString path = *resolved_path;

            if (mod.type == ModType::Forge)
            {
                const auto forge_version =
                    getComponentVersion(u"net.minecraftforge"_s, mod.version);
                if (forge_version)
                {
                    componentsToInstall.insert(u"net.minecraftforge"_s,
                                               forge_version);
                    continue;
                }

                qCDebug(lcModPlatform) << u"Jarmod: "_s + path;
                jarmods.push_back(path);
            }

            if (mod.type == ModType::Jar)
            {
                qCDebug(lcModPlatform) << u"Jarmod: "_s + path;
                jarmods.push_back(path);
            }

            // Download after Forge handling, to avoid downloading Forge twice.
            const auto entry = APPLICATION->metacache()->resolveEntry(
                u"ATLauncherPacks"_s, cache_name);
            if (mod.md5.isEmpty())
            {
                entry->setStale(true);
            }

            auto download = Net::Request::makeCached(QUrl(url), entry);
            if (mod.filesize > 0)
            {
                download->setExpectedSize(mod.filesize);
            }
            if (!mod.md5.isEmpty())
            {
                const auto raw_md5 = QByteArray::fromHex(mod.md5.toLatin1());
                download->addValidator(new Net::ChecksumValidator(
                    QCryptographicHash::Md5, raw_md5));
            }
            jobPtr->addNetAction(std::move(download));

            qCDebug(lcModPlatform) << "Will download" << url << "to" << path;
            modsToCopy[entry->getFullPath()] = path;
        }
    }

    connect(jobPtr.get(), &NetJob::succeeded, this,
            &PackInstallTask::onModsDownloaded);
    connect(jobPtr.get(), &NetJob::failed, this, &PackInstallTask::onJobFailed);
    connect(jobPtr.get(), &NetJob::status, this, &PackInstallTask::setStatus);
    connect(jobPtr.get(), &NetJob::progress, this,
            &PackInstallTask::onJobProgress);
    connect(jobPtr.get(), &NetJob::progressFormat, this,
            &PackInstallTask::setProgressFormat);
    connect(jobPtr.get(), &NetJob::details, this, &Task::details);
    connect(jobPtr.get(), &NetJob::aborted, this,
            &PackInstallTask::onJobAborted);

    abortable = true;
    jobPtr->start();
}

void PackInstallTask::onModsDownloaded()
{
    abortable = false;

    qCDebug(lcModPlatform) << "PackInstallTask::onModsDownloaded: "
                           << QThread::currentThreadId();
    jobPtr.reset();
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }

    if (!modsToExtract.empty() || !modsToDecomp.empty() || !modsToCopy.empty())
    {
        setStatus(tr("Extracting mods"));
        setProgressFormat(QString());
        setProgress(0, 0);
        Q_EMIT details(QString());
        auto progress = std::make_shared<TransferProgress>();
        m_progress_reporter.start(progress, tr("Extracting mods"));
        m_modExtractFuture = QtConcurrent::run(
            QThreadPool::globalInstance(), extractModsWorker, m_stagingPath,
            InstanceTask::gameDirName(m_target_instance.get()),
            m_version.minecraft, modsToExtract, modsToDecomp, modsToCopy,
            std::move(progress));
        connect(&m_modExtractFutureWatcher, &QFutureWatcherBase::finished, this,
                &PackInstallTask::onModsExtracted);
        connect(&m_modExtractFutureWatcher, &QFutureWatcherBase::canceled, this,
                &PackInstallTask::onExtractCanceled);
        m_modExtractFutureWatcher.setFuture(m_modExtractFuture);
    }
    else
    {
        install();
    }
}

void PackInstallTask::onModsExtracted()
{
    m_progress_reporter.stop();
    qCDebug(lcModPlatform) << "PackInstallTask::onModsExtracted: "
                           << QThread::currentThreadId();
    const Result<> res = m_modExtractFuture.result();
    m_modExtractFuture = {};
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }
    if (res)
    {
        install();
    }
    else
    {
        emitFailed(tr("Failed to extract mods: %1").arg(res.error()));
    }
}

void PackInstallTask::install()
{
    if (isAbortRequested())
    {
        emitAborted();
        return;
    }
    qCDebug(lcModPlatform) << "PackInstallTask::install: "
                           << QThread::currentThreadId();
    setStatus(tr("Installing modpack"));
    setProgressFormat(QString());
    Q_EMIT details(QString());

    const auto instance_config_path =
        FS::pathCombine(m_stagingPath, u"instance.cfg"_s);
    InstanceTask::copyInstanceConfig(m_target_instance.get(), m_stagingPath);
    auto instance_settings =
        std::make_shared<SettingsObject>(instance_config_path);
    instance_settings->suspendSave();

    MinecraftInstance instance(m_globalSettings, instance_settings,
                               m_stagingPath);
    auto components = instance.getPackProfile();
    components->buildingFromScratch();

    // Use a component to add libraries BEFORE Minecraft
    if (const auto res =
            createLibrariesComponent(instance.instanceRoot(), components);
        !res)
    {
        emitFailed(res.error());
        return;
    }

    // Minecraft
    components->setComponentVersion(u"net.minecraft"_s, m_version.minecraft,
                                    true);

    // Loader
    if (!m_version.loader.type.isEmpty())
    {
        const auto loader_uid = loaderUidForType(m_version.loader.type);
        if (loader_uid.isEmpty())
        {
            emitFailed(tr("Unknown loader type: %1").arg(m_version.loader.type));
            return;
        }

        const QPointer<PackInstallTask> self(this);
        auto version_res = getVersionForLoader(loader_uid);
        if (!self || !isRunning())
        {
            return;
        }
        if (isAbortRequested())
        {
            emitAborted();
            return;
        }
        if (!version_res)
        {
            emitFailed(version_res.error());
            return;
        }

        components->setComponentVersion(loader_uid,
                                        std::move(version_res).value());
    }

    for (const auto& component_uid : componentsToInstall.keys())
    {
        const auto version = componentsToInstall.value(component_uid);
        components->setComponentVersion(component_uid, version->version());
    }

    components->installJarMods(jarmods);

    // Use a component to fill in the rest of the data
    // todo: use more detection
    if (const auto res =
            createPackComponent(instance.instanceRoot(), components);
        !res)
    {
        emitFailed(res.error());
        return;
    }

    components->saveNow();

    if (!m_target_instance)
    {
        instance.setName(name());
        instance.setIconKey(m_instIcon);
        instance.setManagedPack(u"atlauncher"_s, m_pack_safe_name, m_pack_name,
                                m_version_name, m_version_name);
        instance_settings->resumeSave();
    }
    else
    {
        if (!m_target_instance->isValid() ||
            !QFileInfo::exists(FS::pathCombine(
                m_target_instance->instanceRoot(), u"instance.cfg"_s)))
        {
            emitFailed(tr("Target instance is invalid or no longer exists."));
            return;
        }
        m_pending_rename = false;
        if (!m_install_policy.isHeadless() && !m_explicit_target)
        {
            const QString old_version =
                m_target_instance->getManagedPackVersionName();
            if (!old_version.isEmpty() &&
                m_target_instance->name().contains(old_version))
            {
                QPointer<PackInstallTask> self(this);
                const auto change = askForChangingInstanceName(
                    m_support ? m_support->parentWidget() : nullptr,
                    m_target_instance->name(), name());
                if (!self || !isRunning())
                {
                    return;
                }
                if (isAbortRequested())
                {
                    emitAborted();
                    return;
                }
                if (change == InstanceNameChange::ShouldChange)
                {
                    m_pending_rename = true;
                }
            }
        }
        m_pending_metadata_update = true;
        QFile::remove(instance_config_path);
        setOverride(true);
    }

    jarmods.clear();
    emitSucceeded();
}

static Meta::VersionPtr getComponentVersion(const QString& uid,
                                            const QString& version)
{
    const auto vlist = APPLICATION->metadataIndex()->get(uid);
    if (!vlist->hasVersion(version))
    {
        return {};
    }
    return vlist->getVersion(version);
}

}  // namespace ATLauncher

#include "moc_ATLPackInstallTask.cpp"
