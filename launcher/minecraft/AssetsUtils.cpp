// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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

#include <QFileInfo>
#include "Logging.h"
#include <QDir>
#include <QDirIterator>
#include <QCryptographicHash>
#include <QJsonParseError>
#include <QRegularExpression>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVariant>
#include <QDebug>
#include <QHostAddress>
#include <QUrl>
#include <QSet>
#include <QFile>
#include <QJsonValue>
#include <QPair>
#include <QByteArray>
#include <QObject>
#include <algorithm>
#include <atomic>
#include <stdint.h>
#include <thread>
#include <utility>
#include <vector>

#if defined(Q_OS_WIN32)
#include <windows.h>
#else
#include <sys/stat.h>
#endif

#include "AssetsUtils.h"
#include "FileSystem.h"
#include "net/Download.h"
#include "net/ChecksumValidator.h"
#include "settings/SettingsObject.h"
#include "BuildConfig.h"

#include "Application.h"

using namespace Qt::StringLiterals;

namespace
{
QSet<QString> collectPathsFromDir(QString dirPath)
{
    QFileInfo dirInfo(dirPath);

    if (!dirInfo.exists())
    {
        return {};
    }

    QSet<QString> out;

    QDirIterator iter(dirPath, QDirIterator::Subdirectories);
    while (iter.hasNext())
    {
        QString value = iter.next();
        QFileInfo info(value);
        if (info.isFile())
        {
            out.insert(value);
            qCDebug(lcMinecraft) << value;
        }
    }
    return out;
}

QUrl assetResourceBaseUrl()
{
    // An assets server the user set comes first
    QUrl resourceOverride(
        APPLICATION->settings()->get(u"ResourceURLOverride"_s).toString());
    if (!resourceOverride.isEmpty())
    {
        // Asset paths are resolved against it
        if (!resourceOverride.path().endsWith(u'/'))
        {
            resourceOverride.setPath(resourceOverride.path() + u'/');
        }
        return resourceOverride;
    }

    QUrl baseUrl(BuildConfig.RESOURCE_BASE);
    const QUrl metaOverride(
        APPLICATION->settings()->get(u"MetaURLOverride"_s).toString());
    if (!metaOverride.isEmpty() &&
        AssetsUtils::isLocalMetadataHost(metaOverride.host()))
    {
        baseUrl = metaOverride;
        baseUrl.setPath(u"/resources/"_s);
        baseUrl.setQuery(QString());
        baseUrl.setFragment(QString());
    }
    return baseUrl;
}
}  // namespace

namespace AssetsUtils
{

bool isValidAssetsId(const QString& assetsId)
{
    return FS::isSafeFileName(assetsId);
}

bool isLocalMetadataHost(const QString& host)
{
    auto normalizedHost = host.trimmed().toLower();
    if (normalizedHost.endsWith(u'.'))
    {
        normalizedHost.chop(1);
    }

    if (normalizedHost == "localhost"_L1 ||
        normalizedHost.endsWith(u".localhost"_s) ||
        normalizedHost == "localhost.localdomain"_L1 ||
        normalizedHost.endsWith(u".local"_s))
    {
        return true;
    }

    QHostAddress address;
    if (!address.setAddress(normalizedHost))
    {
        return false;
    }

    bool hasIPv4Form = false;
    const quint32 ipv4Form = address.toIPv4Address(&hasIPv4Form);
    if (hasIPv4Form)
    {
        address.setAddress(ipv4Form);
    }

    if (address.isLoopback() || address == QHostAddress::AnyIPv4 ||
        address == QHostAddress::AnyIPv6)
    {
        return true;
    }

    const QPair<QHostAddress, int> localSubnets[] = {
        {QHostAddress(u"10.0.0.0"_s), 8},    {QHostAddress(u"169.254.0.0"_s), 16},
        {QHostAddress(u"172.16.0.0"_s), 12}, {QHostAddress(u"192.168.0.0"_s), 16},
        {QHostAddress(u"fc00::"_s), 7},      {QHostAddress(u"fe80::"_s), 10},
    };

    for (const auto& subnet : localSubnets)
    {
        if (address.isInSubnet(subnet.first, subnet.second))
        {
            return true;
        }
    }

    return false;
}

/*
 * Returns true on success, with index populated
 * index is undefined otherwise
 */
bool loadAssetsIndexJson(const QString& assetsId, const QString& path,
                         AssetsIndex& index)
{
    /*
    {
      "objects": {
        "icons/icon_16x16.png": {
          "hash": "bdf48ef6b5d0d23bbb02e17d04865216179f510a",
          "size": 3665
        },
        ...
        }
      }
    }
    */

    QFile file(path);

    // Try to open the file and fail if we can't.
    // TODO: We should probably report this error to the user.
    if (!file.open(QIODevice::ReadOnly))
    {
        qCCritical(lcMinecraft) << "Failed to read assets index file" << path;
        return false;
    }
    index.id = assetsId;

    // Read the file and close it.
    QByteArray jsonData = file.readAll();
    file.close();

    QJsonParseError parseError;
    QJsonDocument jsonDoc = QJsonDocument::fromJson(jsonData, &parseError);

    // Fail if the JSON is invalid.
    if (parseError.error != QJsonParseError::NoError)
    {
        qCCritical(lcMinecraft) << "Failed to parse assets index file:"
                    << parseError.errorString() << "at offset "
                    << QString::number(parseError.offset);
        return false;
    }

    // Make sure the root is an object.
    if (!jsonDoc.isObject())
    {
        qCCritical(lcMinecraft) << "Invalid assets index JSON: Root should be an array.";
        return false;
    }

    QJsonObject root = jsonDoc.object();

    QJsonValue isVirtual = root.value(u"virtual"_s);
    if (!isVirtual.isUndefined())
    {
        index.isVirtual = isVirtual.toBool(false);
    }

    QJsonValue mapToResources = root.value(u"map_to_resources"_s);
    if (!mapToResources.isUndefined())
    {
        index.mapToResources = mapToResources.toBool(false);
    }

    QJsonObject objects = root.value(u"objects"_s).toObject();
    static const QRegularExpression hashRegex(
        QRegularExpression::anchoredPattern(u"[0-9a-fA-F]{40}"_s));

    for (auto iter = objects.constBegin(); iter != objects.constEnd(); ++iter)
    {
        const QJsonObject nested = iter.value().toObject();
        AssetObject object;
        object.hash = nested.value(u"hash"_s).toString();
        object.size = nested.value(u"size"_s).toInteger();

        // The hash and the name are both used to build file paths, so skip
        // anything that could point outside of the assets folders
        if (!hashRegex.match(object.hash).hasMatch() ||
            !FS::isSafeRelativePath(iter.key()))
        {
            qCWarning(lcMinecraft) << "Skipping invalid asset" << iter.key() << "with hash"
                       << object.hash;
            continue;
        }

        index.objects.insert(iter.key(), object);
    }

    return true;
}

// FIXME: ugly code duplication
QDir getAssetsDir(const QString& assetsId, const QString& resourcesFolder)
{
    QDir assetsDir = QDir(u"assets/"_s);
    QDir indexDir = QDir(FS::pathCombine(assetsDir.path(), u"indexes"_s));
    QDir objectDir = QDir(FS::pathCombine(assetsDir.path(), u"objects"_s));
    QDir virtualDir = QDir(FS::pathCombine(assetsDir.path(), u"virtual"_s));

    if (!isValidAssetsId(assetsId))
    {
        qCCritical(lcMinecraft) << "Invalid assets index ID" << assetsId
                    << "; can't determine assets path!";
        return virtualDir;
    }

    QString indexPath = FS::pathCombine(indexDir.path(), assetsId + u".json"_s);
    QFile indexFile(indexPath);
    QDir virtualRoot(FS::pathCombine(virtualDir.path(), assetsId));

    if (!indexFile.exists())
    {
        qCCritical(lcMinecraft) << "No assets index file" << indexPath
                    << "; can't determine assets path!";
        return virtualRoot;
    }

    AssetsIndex index;
    if (!AssetsUtils::loadAssetsIndexJson(assetsId, indexPath, index))
    {
        qCCritical(lcMinecraft) << "Failed to load asset index file" << indexPath
                    << "; can't determine assets path!";
        return virtualRoot;
    }

    QString targetPath;
    if (index.isVirtual)
    {
        return virtualRoot;
    }
    else if (index.mapToResources)
    {
        return QDir(resourcesFolder);
    }
    return virtualRoot;
}

// FIXME: ugly code duplication
bool reconstructAssets(QString assetsId, QString resourcesFolder)
{
    QDir assetsDir = QDir(u"assets/"_s);
    QDir indexDir = QDir(FS::pathCombine(assetsDir.path(), u"indexes"_s));
    QDir objectDir = QDir(FS::pathCombine(assetsDir.path(), u"objects"_s));
    QDir virtualDir = QDir(FS::pathCombine(assetsDir.path(), u"virtual"_s));

    if (!isValidAssetsId(assetsId))
    {
        qCCritical(lcMinecraft) << "Invalid assets index ID" << assetsId
                    << "; can't reconstruct assets!";
        return false;
    }

    QString indexPath = FS::pathCombine(indexDir.path(), assetsId + u".json"_s);
    QFile indexFile(indexPath);
    QDir virtualRoot(FS::pathCombine(virtualDir.path(), assetsId));

    if (!indexFile.exists())
    {
        qCCritical(lcMinecraft) << "No assets index file" << indexPath
                    << "; can't reconstruct assets!";
        return false;
    }

    qCDebug(lcMinecraft) << "reconstructAssets" << assetsDir.path() << indexDir.path()
             << objectDir.path() << virtualDir.path() << virtualRoot.path();

    AssetsIndex index;
    if (!AssetsUtils::loadAssetsIndexJson(assetsId, indexPath, index))
    {
        qCCritical(lcMinecraft) << "Failed to load asset index file" << indexPath
                    << "; can't reconstruct assets!";
        return false;
    }

    QString targetPath;
    bool removeLeftovers = false;
    if (index.isVirtual)
    {
        targetPath = virtualRoot.path();
        removeLeftovers = true;
        qCDebug(lcMinecraft) << "Reconstructing virtual assets folder at" << targetPath;
    }
    else if (index.mapToResources)
    {
        targetPath = resourcesFolder;
        qCDebug(lcMinecraft) << "Reconstructing resources folder at" << targetPath;
    }

    if (!targetPath.isNull())
    {
        auto presentFiles = collectPathsFromDir(targetPath);
        for (auto iter = index.objects.constBegin();
             iter != index.objects.constEnd(); ++iter)
        {
            const QString& map = iter.key();
            const AssetObject& asset_object = iter.value();
            QString target_path = FS::pathCombine(targetPath, map);
            QFile target(target_path);

            QString tlk = asset_object.hash.left(2);

            QString original_path =
                FS::pathCombine(objectDir.path(), tlk, asset_object.hash);
            QFile original(original_path);
            if (!original.exists())
            {
                continue;
            }

            presentFiles.remove(target_path);

            if (!target.exists())
            {
                QFileInfo info(target_path);
                QDir target_dir = info.dir();

                qCDebug(lcMinecraft) << target_dir.path();
                FS::ensureFolderPathExists(target_dir.path());

                bool couldCopy = original.copy(target_path);
                qCDebug(lcMinecraft) << " Copying" << original_path << "to" << target_path
                         << QString::number(couldCopy);
            }
        }

        // TODO: Write last used time to virtualRoot/.lastused
        if (removeLeftovers)
        {
            for (auto& file : std::as_const(presentFiles))
            {
                qCDebug(lcMinecraft) << "Would remove" << file;
            }
        }
    }
    return true;
}

}  // namespace AssetsUtils

NetAction::Ptr AssetObject::getDownloadAction() const
{
    return getDownloadAction(assetResourceBaseUrl());
}

NetAction::Ptr AssetObject::getDownloadAction(const QUrl& baseUrl) const
{
    QFileInfo objectFile(getLocalPath());
    if ((!objectFile.isFile()) || (objectFile.size() != size))
    {
        auto objectDL =
            Net::Download::makeFile(getUrl(baseUrl), objectFile.filePath());
        if (hash.size())
        {
            auto rawHash = QByteArray::fromHex(hash.toLatin1());
            objectDL->addValidator(
                new Net::ChecksumValidator(QCryptographicHash::Sha1, rawHash));
        }
        objectDL->setExpectedSize(size);
        return objectDL;
    }
    return nullptr;
}

QString AssetObject::getLocalPath() const
{
    return u"assets/objects/"_s + getRelPath();
}

QUrl AssetObject::getUrl() const
{
    return getUrl(assetResourceBaseUrl());
}

QUrl AssetObject::getUrl(const QUrl& baseUrl) const
{
    return baseUrl.resolved(QUrl(getRelPath()));
}

QString AssetObject::getRelPath() const
{
    return hash.left(2) + u"/"_s + hash;
}

namespace
{
bool assetNeedsDownload(const AssetObject& asset)
{
    const QString local_path = asset.getLocalPath();
#if defined(Q_OS_WIN32)
    const std::wstring native =
        QDir::toNativeSeparators(local_path).toStdWString();
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (GetFileAttributesExW(native.c_str(), GetFileExInfoStandard, &data) == 0)
    {
        return true;
    }
    if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
    {
        const QFileInfo info(local_path);
        return (!info.isFile()) || (info.size() != asset.size);
    }
    if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
    {
        return true;
    }
    const uint64_t file_size =
        (static_cast<uint64_t>(data.nFileSizeHigh) << 32) |
        static_cast<uint64_t>(data.nFileSizeLow);
    return static_cast<qint64>(file_size) != asset.size;
#else
    const QByteArray encoded = QFile::encodeName(local_path);
    struct stat st{};
    if (::stat(encoded.constData(), &st) != 0)
    {
        return true;
    }
    return !S_ISREG(st.st_mode) ||
           static_cast<qint64>(st.st_size) != asset.size;
#endif
}

struct AssetCheckShared
{
    const std::vector<const AssetObject*>* m_items = nullptr;
    std::vector<uint8_t>* m_missing = nullptr;
    std::atomic<size_t> m_next{0};
};

void assetCheckWorker(AssetCheckShared* shared)
{
    while (true)
    {
        const size_t idx =
            shared->m_next.fetch_add(1, std::memory_order_relaxed);
        if (idx >= shared->m_items->size())
        {
            return;
        }
        if (assetNeedsDownload(*(*shared->m_items)[idx]))
        {
            (*shared->m_missing)[idx] = 1;
        }
    }
}
}  // namespace

NetJob::Ptr AssetsIndex::getDownloadJob()
{
    std::vector<const AssetObject*> items;
    items.reserve(static_cast<size_t>(objects.size()));
    for (auto iter = objects.constBegin(); iter != objects.constEnd(); ++iter)
    {
        items.push_back(&iter.value());
    }
    if (items.empty())
    {
        return nullptr;
    }

    std::vector<uint8_t> missing(items.size(), 0);
    constexpr unsigned int k_max_asset_workers = 8;
    const unsigned int hw = std::thread::hardware_concurrency();
    unsigned int workers = 1;
    if (items.size() >= 64 && hw > 1)
    {
        const unsigned int capped =
            items.size() > k_max_asset_workers
                ? k_max_asset_workers
                : static_cast<unsigned int>(items.size());
        workers = std::min(capped, std::min(hw, k_max_asset_workers));
    }

    AssetCheckShared shared;
    shared.m_items = &items;
    shared.m_missing = &missing;
    if (workers <= 1)
    {
        assetCheckWorker(&shared);
    }
    else
    {
        std::vector<std::thread> threads;
        threads.reserve(workers - 1);
        for (unsigned int i = 1; i < workers; ++i)
        {
            threads.emplace_back(&assetCheckWorker, &shared);
        }
        assetCheckWorker(&shared);
        for (std::thread& thread : threads)
        {
            thread.join();
        }
    }

    NetJob* job = nullptr;
    const QUrl base_url = assetResourceBaseUrl();
    for (size_t i = 0; i < items.size(); ++i)
    {
        if (missing[i] == 0)
        {
            continue;
        }
        auto dl = items[i]->getDownloadAction(base_url);
        if (dl)
        {
            if (job == nullptr)
            {
                job = new NetJob(QObject::tr("Assets for %1").arg(id),
                                 APPLICATION->network(), nullptr, 32);
            }
            job->addNetAction(std::move(dl));
        }
    }
    if (job != nullptr && job->size() > 0)
    {
        return NetJob::Ptr(job);
    }
    delete job;
    return nullptr;
}
