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

#include <quazip/quazip.h>

#include "MMCZip.h"
#include "minecraft/OneSixVersionFormat.h"
#include "Version.h"
#include "net/ChecksumValidator.h"
#include "net/Download.h"
#include "net/Mode.h"
#include "FileSystem.h"
#include "Json.h"
#include "minecraft/Component.h"
#include "minecraft/GradleSpecifier.h"
#include "minecraft/Library.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/VersionFile.h"
#include "settings/INISettingsObject.h"
#include "meta/Index.h"
#include "meta/JsonFormat.h"
#include "meta/Version.h"
#include "meta/VersionList.h"
#include "tasks/Task.h"

#include "BuildConfig.h"
#include "Application.h"

using namespace Qt::StringLiterals;

namespace ATLauncher
{

static Meta::VersionPtr getComponentVersion(const QString& uid,
                                            const QString& version);

namespace
{

QString convertToSystemPath(const QString& path)
{
    auto t = path;
    t.replace(u"%s%"_s, QDir::separator());
    return t;
}

bool isMinecraftRequire(const Meta::Require& req)
{
    return req.uid == "net.minecraft"_L1;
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

QString resolveDirForModType(ModType type, const QString& raw,
                             const QString& minecraftVersion,
                             bool* isUnknown = nullptr)
{
    if (isUnknown)
    {
        *isUnknown = false;
    }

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
            return {};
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
            return FS::pathCombine(u"mods"_s, minecraftVersion);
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
            return {};
        case ModType::Unknown:
            if (isUnknown)
            {
                *isUnknown = true;
            }
            return {};
    }

    return {};
}

std::optional<QStringList> extractConfigsWorker(
    QString archive, QString target, std::shared_ptr<TransferProgress> progress)
{
    return MMCZip::extractDir(std::move(archive), std::move(target),
                              std::move(progress));
}

bool extractModsWorker(QString stagingPath, QString minecraftVersion,
                       QMap<QString, VersionMod> toExtract,
                       QMap<QString, VersionMod> toDecomp,
                       QMap<QString, QString> toCopy,
                       std::shared_ptr<TransferProgress> progress)
{
    qCDebug(lcModPlatform) << "PackInstallTask::extractMods: " << QThread::currentThreadId();

    const int64_t total_steps =
        toExtract.size() + toDecomp.size() + toCopy.size();
    if (progress)
    {
        progress->bar_total.store(total_steps, std::memory_order_relaxed);
    }

    for (auto iter = toExtract.begin(); iter != toExtract.end(); iter++)
    {
        auto& modPath = iter.key();
        auto& mod = iter.value();

        QString extractToDir;
        if (mod.type == ModType::Extract)
        {
            bool isUnknown = false;
            extractToDir = resolveDirForModType(
                mod.extractTo, mod.extractTo_raw, minecraftVersion, &isUnknown);
            if (isUnknown)
            {
                qCWarning(lcModPlatform) << "Unknown mod type:" << mod.extractTo_raw;
                return false;
            }
        }
        else if (mod.type == ModType::TexturePackExtract)
        {
            extractToDir = FS::pathCombine(u"texturepacks"_s, u"extracted"_s);
        }
        else if (mod.type == ModType::ResourcePackExtract)
        {
            extractToDir = FS::pathCombine(u"resourcepacks"_s, u"extracted"_s);
        }

        QDir extractDir(stagingPath);
        auto minecraftDir =
            FS::pathCombine(extractDir.absolutePath(), u"minecraft"_s);
        auto extractToPath =
            FS::resolvePathInside(minecraftDir, extractToDir, true);
        if (!extractToPath)
        {
            qCWarning(lcModPlatform) << "Not extracting" << mod.file
                       << "as it tries to place itself outside of the instance";
            return false;
        }

        QString folderToExtract = u""_s;
        if (mod.type == ModType::Extract)
        {
            folderToExtract = mod.extractFolder;
            if (folderToExtract.startsWith(u'/'))
            {
                folderToExtract.remove(0, 1);
            }
        }

        qCDebug(lcModPlatform) << u"Extracting "_s + mod.file + u" to "_s + extractToDir;
        if (!MMCZip::extractDir(modPath, folderToExtract, *extractToPath,
                                progress))
        {
            // assume error
            return false;
        }
        if (progress)
        {
            progress->bar_current.fetch_add(1, std::memory_order_relaxed);
        }
    }

    for (auto iter = toDecomp.begin(); iter != toDecomp.end(); iter++)
    {
        auto& modPath = iter.key();
        auto& mod = iter.value();
        bool isUnknown = false;
        auto extractToDir = resolveDirForModType(
            mod.decompType, mod.decompType_raw, minecraftVersion, &isUnknown);
        if (isUnknown)
        {
            qCWarning(lcModPlatform) << "Unknown mod type:" << mod.decompType_raw;
            return false;
        }

        QDir extractDir(stagingPath);
        auto minecraftDir =
            FS::pathCombine(extractDir.absolutePath(), u"minecraft"_s);
        auto extractBase = extractToDir.isEmpty()
                               ? minecraftDir
                               : FS::pathCombine(minecraftDir, extractToDir);
        auto extractToPath = FS::resolvePathInside(extractBase, mod.decompFile);
        if (!extractToPath || !FS::isPathInside(minecraftDir, *extractToPath))
        {
            qCWarning(lcModPlatform) << "Not extracting" << mod.decompFile
                       << "as it tries to place itself outside of the instance";
            return false;
        }

        qCDebug(lcModPlatform) << u"Extracting "_s + mod.decompFile + u" to "_s + extractToDir;
        if (!MMCZip::extractFile(modPath, mod.decompFile, *extractToPath))
        {
            qCWarning(lcModPlatform) << "Failed to extract" << mod.decompFile;
            return false;
        }
        if (progress)
        {
            const qint64 bytes = QFileInfo(*extractToPath).size();
            progress->addProgress(1, bytes > 0 ? bytes : 0);
            progress->bar_current.fetch_add(1, std::memory_order_relaxed);
        }
    }

    for (auto iter = toCopy.begin(); iter != toCopy.end(); iter++)
    {
        auto& from = iter.key();
        auto& to = iter.value();

        // If the file already exists, assume the mod is the correct copy and
        // overwrite the copy from Configs.zip
        FS::copy fileCopyOperation(from, to);
        fileCopyOperation.overwrite(true);
        if (!fileCopyOperation.run())
        {
            qCWarning(lcModPlatform) << "Failed to copy" << from << "to" << to;
            return false;
        }
        if (progress)
        {
            const QFileInfo dst_info(to);
            const qint64 bytes = dst_info.size();
            progress->addProgress(1, bytes > 0 ? bytes : 0);
            progress->bar_current.fetch_add(1, std::memory_order_relaxed);
        }
    }
    return true;
}

bool longerPathFirst(const QString& first, const QString& second)
{
    return first.size() > second.size();
}

}  // namespace

PackInstallTask::PackInstallTask(UserInteractionSupport* support,
                                 QString packName, QString version,
                                 InstallMode installMode)
    : m_progress_reporter(this, this)
{
    m_support = support;
    m_pack_name = packName;
    static const QRegularExpression nonAlnum(u"[^A-Za-z0-9]"_s);
    m_pack_safe_name = packName;
    m_pack_safe_name.remove(nonAlnum);
    m_version_name = version;
    m_install_mode = installMode;
}

PackInstallTask::~PackInstallTask()
{
    m_progress_reporter.stop();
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
    if (!m_meta_tasks.isEmpty())
    {
        disconnectMetaTasks();
        m_meta_versions_to_load.clear();
        emitAborted();
        return true;
    }
    if (abortable && jobPtr)
    {
        return jobPtr->abort();
    }
    return false;
}

void PackInstallTask::executeTask()
{
    qCDebug(lcModPlatform) << "PackInstallTask::executeTask: " << QThread::currentThreadId();
    setStatus(tr("Downloading pack manifest"));
    setProgressFormat(QString());
    setProgress(0, 0);
    auto netJob = makeUniqueQObjectPtr<NetJob>(u"ATLauncher::VersionFetch"_s,
                                               APPLICATION->network());
    auto searchUrl = QString(BuildConfig.ATL_DOWNLOAD_SERVER_URL +
                             u"packs/%1/versions/%2/Configs.json"_s)
                         .arg(m_pack_safe_name)
                         .arg(m_version_name);
    netJob->addNetAction(
        Net::Download::makeByteArray(QUrl(searchUrl), &response));
    jobPtr = std::move(netJob);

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
    jobPtr.reset();

    QJsonParseError parse_error{};
    QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from ATLauncher at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        emitFailed(parse_error.errorString());
        return;
    }
    auto obj = doc.object();

    ATLauncher::PackVersion version;
    try
    {
        ATLauncher::loadVersion(version, obj);
    }
    catch (const JSONValidationError& e)
    {
        emitFailed(tr("Could not understand pack manifest:\n") + e.cause());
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
            emitFailed(tr("Unsupported installation mode"));
            return;
    }

    // Display message if one exists
    if (!message.isEmpty())
    {
        QPointer<PackInstallTask> self(this);
        m_support->displayMessage(message);
        if (!self || !isRunning())
        {
            return;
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
        auto it = liteloader.constFind(lib.md5);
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
            m_meta_versions_to_load.append({u"net.minecraftforge"_s, mod.version});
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
        auto uid = loaderUidForType(m_version.loader.type);
        if (!uid.isEmpty())
        {
            list_uids.insert(uid);
        }
    }

    QList<Task*> tasks;
    for (const auto& uid : std::as_const(list_uids))
    {
        auto vlist = APPLICATION->metadataIndex()->get(uid);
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
                                       void (PackInstallTask::*onComplete)())
{
    disconnectMetaTasks();
    m_on_meta_loaded = onComplete;

    for (Task* task : tasks)
    {
        QPointer<Task> guarded(task);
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
        auto next = m_on_meta_loaded;
        m_on_meta_loaded = nullptr;
        (this->*next)();
    }
}

void PackInstallTask::onMetaTaskFinished()
{
    auto* finished_task = sender();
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
        auto next = m_on_meta_loaded;
        m_on_meta_loaded = nullptr;
        (this->*next)();
    }
}

void PackInstallTask::onMetaListsLoaded()
{
    QList<Task*> tasks;
    for (const auto& [uid, version] : std::as_const(m_meta_versions_to_load))
    {
        auto vlist = APPLICATION->metadataIndex()->get(uid);
        if (!vlist->hasVersion(version))
        {
            continue;
        }
        auto ver = vlist->getVersion(version);
        if (!ver->isLoaded())
        {
            ver->load(Net::Mode::Online);
            if (auto* task = ver->getCurrentTask())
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
    auto ver = getComponentVersion(u"net.minecraft"_s, m_version.minecraft);
    if (!ver)
    {
        emitFailed(tr("Failed to get local metadata index for '%1' v%2")
                       .arg("net.minecraft", m_version.minecraft));
        return;
    }
    minecraftVersion = ver;

    if (m_install_mode == InstallMode::Reinstall ||
        m_install_mode == InstallMode::Update)
    {
        deleteExistingFiles();
    }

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
    jobPtr.reset();
    emitFailed(reason);
}

void PackInstallTask::onDownloadAborted()
{
    abortable = false;
    jobPtr.reset();
    emitAborted();
}

QString PackInstallTask::getPathForBase(const QString& base) const
{
    auto minecraftPath = FS::pathCombine(m_stagingPath, u"minecraft"_s);

    if (base == "root"_L1)
    {
        return minecraftPath;
    }
    else if (base == "config"_L1)
    {
        return FS::pathCombine(minecraftPath, u"config"_s);
    }
    else
    {
        qCWarning(lcModPlatform) << "Unrecognised base path" << base;
        return minecraftPath;
    }
}

bool PackInstallTask::shouldKeep(const VersionKeeps& keeps,
                                 const QString& candidate) const
{
    for (const auto& item : keeps.files)
    {
        auto basePath = getPathForBase(item.base);
        auto targetPath = convertToSystemPath(item.target);
        auto path = FS::pathCombine(basePath, targetPath);

#ifdef Q_OS_WIN
        constexpr Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
        constexpr Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
        if (candidate.compare(path, cs) == 0)
        {
            return true;
        }
    }

    for (const auto& item : keeps.folders)
    {
        auto basePath = getPathForBase(item.base);
        auto targetPath = convertToSystemPath(item.target);
        auto path = FS::pathCombine(basePath, targetPath);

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
    return FS::isPathInside(FS::pathCombine(m_stagingPath, u"minecraft"_s), path);
}

void PackInstallTask::deleteExistingFiles()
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
    QSet<QString> filesToDelete;
    QSet<QString> dirsToPrune;

    for (const auto& item : std::as_const(deletes.files))
    {
        auto basePath = getPathForBase(item.base);
        auto targetPath = convertToSystemPath(item.target);
        auto fullPath = FS::pathCombine(basePath, targetPath);

        if (!isInsideInstance(fullPath))
        {
            qCWarning(lcModPlatform) << "Not deleting" << fullPath
                       << "as it is outside of the instance";
            continue;
        }

        if (shouldKeep(keeps, fullPath))
        {
            continue;
        }

        const QFileInfo info(fullPath);
        if (info.isDir() && !info.isSymLink() && !info.isJunction())
        {
            continue;
        }

        filesToDelete.insert(fullPath);
    }

    for (const auto& item : std::as_const(deletes.folders))
    {
        auto basePath = getPathForBase(item.base);
        auto targetPath = convertToSystemPath(item.target);
        auto fullPath = FS::pathCombine(basePath, targetPath);

        if (!isInsideInstance(fullPath))
        {
            qCWarning(lcModPlatform) << "Not deleting" << fullPath
                       << "as it is outside of the instance";
            continue;
        }

        QDirIterator fileIt(fullPath,
                            QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                            QDirIterator::Subdirectories);
        while (fileIt.hasNext())
        {
            auto path = fileIt.next();

            if (!isInsideInstance(path) || shouldKeep(keeps, path))
            {
                continue;
            }

            filesToDelete.insert(path);
        }

        QDirIterator dirIt(
            fullPath,
            QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks,
            QDirIterator::Subdirectories);
        while (dirIt.hasNext())
        {
            auto dirPath = dirIt.next();
            if (dirIt.fileInfo().isJunction())
            {
                continue;
            }
            if (isInsideInstance(dirPath) && !shouldKeep(keeps, dirPath))
            {
                dirsToPrune.insert(dirPath);
            }
        }
    }

    // Delete the files
    for (const auto& item : filesToDelete)
    {
        FS::deletePath(item);
    }

    // Prune now-empty subdirectories bottom-up
    QStringList sortedDirs(dirsToPrune.begin(), dirsToPrune.end());
    std::sort(sortedDirs.begin(), sortedDirs.end(), longerPathFirst);
    for (const auto& dirPath : sortedDirs)
    {
        QDir().rmdir(dirPath);
    }
}

QString PackInstallTask::getDirForModType(ModType type, QString raw)
{
    bool isUnknown = false;
    auto dir = resolveDirForModType(type, raw, m_version.minecraft, &isUnknown);
    if (isUnknown)
    {
        emitFailed(tr("Unknown mod type: %1").arg(raw));
    }
    return dir;
}

QString PackInstallTask::getVersionForLoader(QString uid)
{
    if (m_version.loader.recommended || m_version.loader.latest ||
        m_version.loader.choose)
    {
        auto vlist = APPLICATION->metadataIndex()->get(uid);

        if (m_version.loader.recommended || m_version.loader.latest)
        {
            for (int i = 0; i < vlist->versions().size(); i++)
            {
                auto version = vlist->versions().at(i);
                auto reqs = version->required();

                // filter by minecraft version, if the loader depends on a
                // certain version. not all mod loaders depend on a given
                // Minecraft version, so we won't do this filtering for those
                // loaders.
                if (m_version.loader.type != "fabric"_L1)
                {
                    auto iter = std::find_if(reqs.begin(), reqs.end(),
                                             isMinecraftRequire);
                    if (iter == reqs.end())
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

            emitFailed(tr("Failed to find version for %1 loader")
                           .arg(m_version.loader.type));
            return {};
        }
        else if (m_version.loader.choose)
        {
            // Fabric Loader doesn't depend on a given Minecraft version.
            QString version;
            if (m_version.loader.type == "fabric"_L1)
            {
                version = m_support->chooseVersion(vlist, {});
            }
            else
            {
                version = m_support->chooseVersion(vlist, m_version.minecraft);
            }

            // Nothing chosen, the callers expect us to have reported the
            // failure then
            if (version.isEmpty())
            {
                emitFailed(tr("No version was chosen for the %1 loader")
                               .arg(m_version.loader.type));
                return {};
            }
            return version;
        }
    }

    if (m_version.loader.version.isEmpty())
    {
        emitFailed(tr("No loader version set for modpack!"));
        return {};
    }

    return m_version.loader.version;
}

QString PackInstallTask::detectLibrary(const VersionLibrary& library)
{
    // Try to detect what the library is
    if (!library.server.isEmpty() && library.server.split(u"/"_s).length() >= 3)
    {
        auto lastSlash = library.server.lastIndexOf(u"/"_s);
        auto locationAndVersion = library.server.mid(0, lastSlash);
        auto fileName = library.server.mid(lastSlash + 1);

        lastSlash = locationAndVersion.lastIndexOf(u"/"_s);
        auto location = locationAndVersion.mid(0, lastSlash);
        auto version = locationAndVersion.mid(lastSlash + 1);

        lastSlash = location.lastIndexOf(u"/"_s);
        auto group = location.mid(0, lastSlash).replace(u"/"_s, u"."_s);
        auto artefact = location.mid(lastSlash + 1);

        return group + u":"_s + artefact + u":"_s + version;
    }

    if (library.file.contains(u"-"_s))
    {
        auto lastSlash = library.file.lastIndexOf(u"-"_s);
        auto name = library.file.mid(0, lastSlash);
        auto version = library.file.mid(lastSlash + 1).remove(u".jar"_s);

        if (name == u"guava"_s)
        {
            return u"com.google.guava:guava:"_s + version;
        }
        else if (name == u"commons-lang3"_s)
        {
            return u"org.apache.commons:commons-lang3:"_s + version;
        }
    }

    return u"org.multimc.atlauncher:"_s + library.md5 + u":1"_s;
}

bool PackInstallTask::createLibrariesComponent(QString instanceRoot,
                                               PackProfile* profile)
{
    if (m_version.libraries.isEmpty())
    {
        return true;
    }

    QList<GradleSpecifier> exempt;
    for (const auto& componentUid : componentsToInstall.keys())
    {
        auto componentVersion = componentsToInstall.value(componentUid);
        auto data = componentVersion->data();

        if (data)
        {
            for (const auto& library : std::as_const(data->libraries))
            {
                GradleSpecifier lib(library->rawName());
                exempt.append(lib);
            }
        }
    }

    auto data = minecraftVersion->data();
    if (data)
    {
        for (const auto& library : std::as_const(data->libraries))
        {
            GradleSpecifier lib(library->rawName());
            exempt.append(lib);
        }
    }

    auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString target_id = u"org.multimc.atlauncher."_s + id;

    auto patchDir = FS::pathCombine(instanceRoot, u"patches"_s);
    if (!FS::ensureFolderPathExists(patchDir))
    {
        return false;
    }
    auto patchFileName = FS::pathCombine(patchDir, target_id + u".json"_s);

    auto f = std::make_shared<VersionFile>();
    f->name = m_pack_name + u" "_s + m_version_name + u" (libraries)"_s;

    const auto& liteloader = liteLoaderMap();
    for (const auto& lib : std::as_const(m_version.libraries))
    {
        // If the library is LiteLoader, we need to ignore it and handle it
        // separately.
        auto it = liteloader.constFind(lib.md5);
        if (it != liteloader.cend())
        {
            auto ver =
                getComponentVersion(u"com.mumfrey.liteloader"_s, it.value());
            if (ver)
            {
                componentsToInstall.insert(u"com.mumfrey.liteloader"_s, ver);
                continue;
            }
        }

        auto libName = detectLibrary(lib);
        GradleSpecifier libSpecifier(libName);

        bool libExempt = false;
        for (const auto& existingLib : exempt)
        {
            if (libSpecifier.matchName(existingLib))
            {
                // If the pack specifies a newer version of the lib, use that!
                if (Version(libSpecifier.version()) <=
                    Version(existingLib.version()))
                {
                    libExempt = true;
                    break;
                }
            }
        }
        if (libExempt)
        {
            continue;
        }

        auto library = std::make_shared<Library>();
        library->setRawName(libName);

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
                emitFailed(tr("Unknown or unsupported download type: %1")
                               .arg(lib.download_raw));
                return false;
        }

        f->libraries.append(library);
    }

    if (f->libraries.isEmpty())
    {
        return true;
    }

    if (!FS::writeFile(patchFileName,
                       OneSixVersionFormat::versionFileToJson(f).toJson()))
    {
        qCCritical(lcModPlatform) << "Error writing patch file" << patchFileName;
        return false;
    }

    profile->appendComponent(ComponentPtr(new Component(profile, target_id, f)));
    return true;
}

bool PackInstallTask::createPackComponent(QString instanceRoot,
                                          PackProfile* profile)
{
    if (m_version.mainClass.mainClass.isEmpty() &&
        m_version.extraArguments.arguments.isEmpty())
    {
        return true;
    }

    auto mainClass = m_version.mainClass.mainClass;
    auto extraArguments = m_version.extraArguments.arguments;

    auto hasMainClassDepends = !m_version.mainClass.depends.isEmpty();
    auto hasExtraArgumentsDepends = !m_version.extraArguments.depends.isEmpty();
    if (hasMainClassDepends || hasExtraArgumentsDepends)
    {
        QSet<QString> mods;
        for (const auto& item : std::as_const(m_version.mods))
        {
            mods.insert(item.name);
        }

        if (hasMainClassDepends && !mods.contains(m_version.mainClass.depends))
        {
            mainClass = u""_s;
        }

        if (hasExtraArgumentsDepends &&
            !mods.contains(m_version.extraArguments.depends))
        {
            extraArguments = u""_s;
        }
    }

    if (mainClass.isEmpty() && extraArguments.isEmpty())
    {
        return true;
    }

    auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString target_id = u"org.multimc.atlauncher."_s + id;

    auto patchDir = FS::pathCombine(instanceRoot, u"patches"_s);
    if (!FS::ensureFolderPathExists(patchDir))
    {
        return false;
    }
    auto patchFileName = FS::pathCombine(patchDir, target_id + u".json"_s);

    QStringList mainClasses;
    QStringList tweakers;
    for (const auto& componentUid : componentsToInstall.keys())
    {
        auto componentVersion = componentsToInstall.value(componentUid);
        auto data = componentVersion->data();

        if (data)
        {
            if (data->mainClass != u""_s)
            {
                mainClasses.append(data->mainClass);
            }
            tweakers.append(data->addTweakers);
        }
    }

    auto f = std::make_shared<VersionFile>();
    f->name = m_pack_name + u" "_s + m_version_name;
    if (!mainClass.isEmpty() && !mainClasses.contains(mainClass))
    {
        f->mainClass = mainClass;
    }

    // Parse out tweakers
    auto args = extraArguments.split(u" "_s);
    QString previous;
    for (auto arg : std::as_const(args))
    {
        if (arg.startsWith(u"--tweakClass="_s) || previous == "--tweakClass"_L1)
        {
            auto tweakClass = arg.remove(u"--tweakClass="_s);
            if (tweakers.contains(tweakClass))
            {
                continue;
            }

            f->addTweakers.append(tweakClass);
        }
        previous = arg;
    }

    if (f->mainClass == QString() && f->addTweakers.isEmpty())
    {
        return true;
    }

    if (!FS::writeFile(patchFileName,
                       OneSixVersionFormat::versionFileToJson(f).toJson()))
    {
        qCCritical(lcModPlatform) << "Error writing patch file" << patchFileName;
        return false;
    }

    profile->appendComponent(ComponentPtr(new Component(profile, target_id, f)));
    return true;
}

void PackInstallTask::installConfigs()
{
    qCDebug(lcModPlatform) << "PackInstallTask::installConfigs: "
             << QThread::currentThreadId();
    setStatus(tr("Downloading configs"));
    jobPtr.reset(new NetJob(tr("Config download"), APPLICATION->network()));
    jobPtr->setStatusSubject(tr("Downloading configs"));

    auto path =
        u"Configs/%1/%2.zip"_s.arg(m_pack_safe_name).arg(m_version_name);
    auto url = QString(BuildConfig.ATL_DOWNLOAD_SERVER_URL +
                       u"packs/%1/versions/%2/Configs.zip"_s)
                   .arg(m_pack_safe_name)
                   .arg(m_version_name);
    auto entry =
        APPLICATION->metacache()->resolveEntry(u"ATLauncherPacks"_s, path);
    entry->setStale(true);

    auto dl = Net::Download::makeCached(QUrl(url), entry);
    if (m_version.configs.filesize > 0)
    {
        dl->setExpectedSize(m_version.configs.filesize);
    }
    if (!m_version.configs.sha1.isEmpty())
    {
        auto rawSha1 = QByteArray::fromHex(m_version.configs.sha1.toLatin1());
        dl->addValidator(
            new Net::ChecksumValidator(QCryptographicHash::Sha1, rawSha1));
    }
    jobPtr->addNetAction(std::move(dl));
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

    jobPtr->start();
}

void PackInstallTask::onConfigsDownloaded()
{
    abortable = false;
    jobPtr.reset();
    extractConfigs();
}

void PackInstallTask::onJobFailed(QString reason)
{
    abortable = false;
    jobPtr.reset();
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
    // Don't go on with a pack that's missing its configs
    if (!m_extractFuture.result())
    {
        emitFailed(tr("Failed to extract the pack configs!"));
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

    QDir extractDir(m_stagingPath);

    QuaZip packZip(archivePath);
    if (!packZip.open(QuaZip::mdUnzip))
    {
        emitFailed(tr("Failed to open pack configs %1!").arg(archivePath));
        return;
    }

    auto progress = std::make_shared<TransferProgress>();
    m_progress_reporter.start(progress, tr("Extracting configs"));

    m_extractFuture = QtConcurrent::run(
        QThreadPool::globalInstance(), &extractConfigsWorker, archivePath,
        FS::pathCombine(extractDir.absolutePath(), u"minecraft"_s),
        std::move(progress));
    connect(&m_extractFutureWatcher, &QFutureWatcherBase::finished, this,
            &PackInstallTask::onConfigsExtracted);
    connect(&m_extractFutureWatcher, &QFutureWatcherBase::canceled, this,
            &PackInstallTask::onExtractCanceled);
    m_extractFutureWatcher.setFuture(m_extractFuture);
}

void PackInstallTask::downloadMods()
{
    qCDebug(lcModPlatform) << "PackInstallTask::installMods: " << QThread::currentThreadId();

    QVector<ATLauncher::VersionMod> optionalMods;
    for (const auto& mod : std::as_const(m_version.mods))
    {
        if (mod.optional)
        {
            optionalMods.push_back(mod);
        }
    }

    // Select optional mods, if pack contains any
    QVector<QString> selectedMods;
    if (!optionalMods.isEmpty())
    {
        setStatus(tr("Selecting optional mods"));
        selectedMods = m_support->chooseOptionalMods(m_version, optionalMods);
    }

    setStatus(tr("Downloading mods"));

    jarmods.clear();
    jobPtr.reset(new NetJob(tr("Mod download"), APPLICATION->network()));
    jobPtr->setStatusSubject(tr("Downloading"), tr("mod"), tr("mods"));
    for (const auto& mod : std::as_const(m_version.mods))
    {
        // skip non-client mods
        if (!mod.client)
        {
            continue;
        }

        // skip optional mods that were not selected
        if (mod.optional && !selectedMods.contains(mod.name))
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

        QFileInfo fileName(mod.file);
        QString cacheName = fileName.completeBaseName() + u"-"_s + mod.md5 + u"."_s +
                            fileName.suffix();
        if (!FS::isSafeFileName(cacheName))
        {
            cacheName = FS::removeInvalidFilenameChars(cacheName);
        }

        if (mod.type == ModType::Extract ||
            mod.type == ModType::TexturePackExtract ||
            mod.type == ModType::ResourcePackExtract)
        {
            // Check the target type here, extractMods() runs on another thread
            // where failing the task isn't safe
            if (mod.type == ModType::Extract)
            {
                getDirForModType(mod.extractTo, mod.extractTo_raw);
                if (!isRunning())
                {
                    return;
                }
            }

            auto entry = APPLICATION->metacache()->resolveEntry(
                u"ATLauncherPacks"_s, cacheName);
            if (mod.md5.isEmpty())
            {
                entry->setStale(true);
            }
            modsToExtract.insert(entry->getFullPath(), mod);

            auto dl = Net::Download::makeCached(QUrl(url), entry);
            if (mod.filesize > 0)
            {
                dl->setExpectedSize(mod.filesize);
            }
            if (!mod.md5.isEmpty())
            {
                auto rawMd5 = QByteArray::fromHex(mod.md5.toLatin1());
                dl->addValidator(new Net::ChecksumValidator(
                    QCryptographicHash::Md5, rawMd5));
            }
            jobPtr->addNetAction(std::move(dl));
        }
        else if (mod.type == ModType::Decomp)
        {
            // Check the target type here, extractMods() runs on another thread
            // where failing the task isn't safe
            getDirForModType(mod.decompType, mod.decompType_raw);
            if (!isRunning())
            {
                return;
            }

            auto entry = APPLICATION->metacache()->resolveEntry(
                u"ATLauncherPacks"_s, cacheName);
            if (mod.md5.isEmpty())
            {
                entry->setStale(true);
            }
            modsToDecomp.insert(entry->getFullPath(), mod);

            auto dl = Net::Download::makeCached(QUrl(url), entry);
            if (mod.filesize > 0)
            {
                dl->setExpectedSize(mod.filesize);
            }
            if (!mod.md5.isEmpty())
            {
                auto rawMd5 = QByteArray::fromHex(mod.md5.toLatin1());
                dl->addValidator(new Net::ChecksumValidator(
                    QCryptographicHash::Md5, rawMd5));
            }
            jobPtr->addNetAction(std::move(dl));
        }
        else
        {
            auto relpath = getDirForModType(mod.type, mod.type_raw);
            // An unknown type makes getDirForModType() fail the task, don't
            // keep going then
            if (!isRunning())
            {
                return;
            }
            if (relpath.isEmpty())
            {
                continue;
            }

            auto minecraftDir = FS::pathCombine(m_stagingPath, u"minecraft"_s);
            auto targetDir = FS::pathCombine(minecraftDir, relpath);
            auto resolvedPath = FS::resolvePathInside(targetDir, mod.file);
            if (!resolvedPath || !FS::isPathInside(minecraftDir, *resolvedPath))
            {
                emitFailed(
                    tr("Mod %1 tries to place itself outside of the instance")
                        .arg(mod.file));
                return;
            }
            const QString path = *resolvedPath;

            if (mod.type == ModType::Forge)
            {
                auto ver =
                    getComponentVersion(u"net.minecraftforge"_s, mod.version);
                if (ver)
                {
                    componentsToInstall.insert(u"net.minecraftforge"_s, ver);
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
            auto entry = APPLICATION->metacache()->resolveEntry(
                u"ATLauncherPacks"_s, cacheName);
            if (mod.md5.isEmpty())
            {
                entry->setStale(true);
            }

            auto dl = Net::Download::makeCached(QUrl(url), entry);
            if (mod.filesize > 0)
            {
                dl->setExpectedSize(mod.filesize);
            }
            if (!mod.md5.isEmpty())
            {
                auto rawMd5 = QByteArray::fromHex(mod.md5.toLatin1());
                dl->addValidator(new Net::ChecksumValidator(
                    QCryptographicHash::Md5, rawMd5));
            }
            jobPtr->addNetAction(std::move(dl));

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

    jobPtr->start();
}

void PackInstallTask::onModsDownloaded()
{
    abortable = false;

    qCDebug(lcModPlatform) << "PackInstallTask::onModsDownloaded: "
             << QThread::currentThreadId();
    jobPtr.reset();

    if (!modsToExtract.empty() || !modsToDecomp.empty() || !modsToCopy.empty())
    {
        setStatus(tr("Extracting mods"));
        setProgressFormat(QString());
        setProgress(0, 0);
        Q_EMIT details(QString());
        auto progress = std::make_shared<TransferProgress>();
        m_progress_reporter.start(progress, tr("Extracting mods"));
        m_modExtractFuture =
            QtConcurrent::run(QThreadPool::globalInstance(), extractModsWorker,
                              m_stagingPath, m_version.minecraft, modsToExtract,
                              modsToDecomp, modsToCopy, std::move(progress));
        connect(&m_modExtractFutureWatcher, &QFutureWatcher<bool>::finished,
                this, &PackInstallTask::onModsExtracted);
        connect(&m_modExtractFutureWatcher, &QFutureWatcher<bool>::canceled,
                this, &PackInstallTask::onExtractCanceled);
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
    if (m_modExtractFuture.result())
    {
        install();
    }
    else
    {
        emitFailed(tr("Failed to extract mods"));
    }
}

void PackInstallTask::install()
{
    qCDebug(lcModPlatform) << "PackInstallTask::install: " << QThread::currentThreadId();
    setStatus(tr("Installing modpack"));
    setProgressFormat(QString());
    Q_EMIT details(QString());

    auto instanceConfigPath = FS::pathCombine(m_stagingPath, u"instance.cfg"_s);
    auto instanceSettings =
        std::make_shared<INISettingsObject>(instanceConfigPath);
    instanceSettings->suspendSave();

    MinecraftInstance instance(m_globalSettings, instanceSettings,
                               m_stagingPath);
    auto components = instance.getPackProfile();
    components->buildingFromScratch();

    // Use a component to add libraries BEFORE Minecraft
    if (!createLibrariesComponent(instance.instanceRoot(), components))
    {
        if (isRunning())
        {
            emitFailed(tr("Failed to create libraries component"));
        }
        return;
    }

    // Minecraft
    components->setComponentVersion(u"net.minecraft"_s, m_version.minecraft, true);

    // Loader
    if (!m_version.loader.type.isEmpty())
    {
        auto loader_uid = loaderUidForType(m_version.loader.type);
        if (loader_uid.isEmpty())
        {
            emitFailed(tr("Unknown loader type: ") + m_version.loader.type);
            return;
        }

        QPointer<PackInstallTask> self(this);
        auto version = getVersionForLoader(loader_uid);
        if (!self || version.isEmpty())
        {
            return;
        }

        components->setComponentVersion(loader_uid, version);
    }

    for (const auto& componentUid : componentsToInstall.keys())
    {
        auto version = componentsToInstall.value(componentUid);
        components->setComponentVersion(componentUid, version->version());
    }

    components->installJarMods(jarmods);

    // Use a component to fill in the rest of the data
    // todo: use more detection
    if (!createPackComponent(instance.instanceRoot(), components))
    {
        emitFailed(tr("Failed to create pack component"));
        return;
    }

    components->saveNow();

    instance.setName(name());
    instance.setIconKey(m_instIcon);
    instance.setManagedPack(u"atlauncher"_s, m_pack_safe_name, m_pack_name,
                            m_version_name, m_version_name);
    instanceSettings->resumeSave();

    jarmods.clear();
    emitSucceeded();
}

static Meta::VersionPtr getComponentVersion(const QString& uid,
                                            const QString& version)
{
    auto vlist = APPLICATION->metadataIndex()->get(uid);
    if (!vlist->hasVersion(version))
    {
        return {};
    }
    return vlist->getVersion(version);
}

}  // namespace ATLauncher

#include "moc_ATLPackInstallTask.cpp"
