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
#include "net/Request.h"
#include "net/ChecksumValidator.h"
#include "settings/SettingsObject.h"
#include "BuildConfig.h"

#include "LauncherServices.h"

using namespace Qt::StringLiterals;

namespace
{
QUrl assetResourceBaseUrl()
{
    // An assets server the user set comes first
    QUrl resource_override(
        LAUNCHER_SERVICES->settings()->get(u"ResourceURLOverride"_s).toString());
    if (!resource_override.isEmpty())
    {
        // Asset paths are resolved against it
        if (!resource_override.path().endsWith(u'/'))
        {
            resource_override.setPath(resource_override.path() + u'/');
        }
        return resource_override;
    }

    QUrl base_url(QString::fromUtf8(BuildConfig.RESOURCE_BASE));
    const QUrl meta_override(
        LAUNCHER_SERVICES->settings()->get(u"MetaURLOverride"_s).toString());
    if (!meta_override.isEmpty() &&
        AssetsUtils::isLocalMetadataHost(meta_override.host()))
    {
        base_url = meta_override;
        base_url.setPath(u"/resources/"_s);
        base_url.setQuery(QString());
        base_url.setFragment(QString());
    }
    return base_url;
}
}  // namespace

namespace AssetsUtils
{

bool isValidAssetsId(const QString& id)
{
    return FS::isSafeFileName(id);
}

bool isLocalMetadataHost(const QString& host)
{
    QString normalized_host = host.trimmed().toLower();
    if (normalized_host.endsWith(u'.'))
    {
        normalized_host.chop(1);
    }

    if (normalized_host == "localhost"_L1 ||
        normalized_host.endsWith(".localhost"_L1) ||
        normalized_host == "localhost.localdomain"_L1 ||
        normalized_host.endsWith(".local"_L1))
    {
        return true;
    }

    QHostAddress address;
    if (!address.setAddress(normalized_host))
    {
        return false;
    }

    bool has_ipv4_form = false;
    const quint32 ipv4_form = address.toIPv4Address(&has_ipv4_form);
    if (has_ipv4_form)
    {
        address.setAddress(ipv4_form);
    }

    if (address.isLoopback() || address == QHostAddress::AnyIPv4 ||
        address == QHostAddress::AnyIPv6)
    {
        return true;
    }

    const QPair<QHostAddress, int> local_subnets[] = {
        {QHostAddress(u"10.0.0.0"_s), 8},    {QHostAddress(u"169.254.0.0"_s), 16},
        {QHostAddress(u"172.16.0.0"_s), 12}, {QHostAddress(u"192.168.0.0"_s), 16},
        {QHostAddress(u"fc00::"_s), 7},      {QHostAddress(u"fe80::"_s), 10},
    };

    for (const auto& subnet : local_subnets)
    {
        if (address.isInSubnet(subnet.first, subnet.second))
        {
            return true;
        }
    }

    return false;
}

Result<AssetsIndex> loadAssetsIndexJson(const QString& id, const QString& path)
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

    const auto raw = FS::read(path);
    if (!raw)
    {
        return Unexpected(u"Failed to read assets index file %1: %2"_s.arg(
            path, raw.error()));
    }

    QJsonParseError parse_error;
    const QJsonDocument json_doc =
        QJsonDocument::fromJson(raw.value(), &parse_error);

    if (parse_error.error != QJsonParseError::NoError)
    {
        return Unexpected(
            u"Failed to parse assets index file %1: %2 at offset %3"_s.arg(
                path, parse_error.errorString(),
                QString::number(parse_error.offset)));
    }

    if (!json_doc.isObject())
    {
        return Unexpected(
            u"Invalid assets index JSON in %1: root is not an object."_s.arg(
                path));
    }

    AssetsIndex index;
    index.id = id;
    const QJsonObject root = json_doc.object();

    const QJsonValue is_virtual = root.value("virtual"_L1);
    if (!is_virtual.isUndefined())
    {
        index.isVirtual = is_virtual.toBool(false);
    }

    const QJsonValue map_to_resources = root.value("map_to_resources"_L1);
    if (!map_to_resources.isUndefined())
    {
        index.mapToResources = map_to_resources.toBool(false);
    }

    const QJsonObject objects = root.value("objects"_L1).toObject();
    static const QRegularExpression hash_regex(
        QRegularExpression::anchoredPattern(u"[0-9a-fA-F]{40}"_s));

    for (auto iter = objects.constBegin(); iter != objects.constEnd(); ++iter)
    {
        const QJsonObject nested = iter.value().toObject();
        AssetObject object;
        object.hash = nested.value("hash"_L1).toString();
        object.size = nested.value("size"_L1).toInteger();

        // The hash and the name are both used to build file paths, so skip
        // anything that could point outside of the assets folders
        if (!hash_regex.matchView(object.hash).hasMatch() ||
            !FS::isSafeRelativePath(iter.key()))
        {
            qCWarning(lcMinecraft)
                << "Skipping invalid asset" << iter.key() << "with hash"
                << object.hash;
            continue;
        }

        index.objects.insert(iter.key(), object);
    }

    return index;
}

// FIXME: ugly code duplication
QDir getAssetsDir(const QString& id, const QString& resources)
{
    const QDir assets_dir(u"assets/"_s);
    const QDir index_dir(FS::pathCombine(assets_dir.path(), u"indexes"_s));
    QDir virtual_dir(FS::pathCombine(assets_dir.path(), u"virtual"_s));

    if (!isValidAssetsId(id))
    {
        qCCritical(lcMinecraft) << "Invalid assets index ID" << id
                    << "; can't determine assets path!";
        return virtual_dir;
    }

    const QString index_path =
        FS::pathCombine(index_dir.path(), id + u".json"_s);
    const QFile index_file(index_path);
    QDir virtual_root(FS::pathCombine(virtual_dir.path(), id));

    if (!index_file.exists())
    {
        qCCritical(lcMinecraft) << "No assets index file" << index_path
                    << "; can't determine assets path!";
        return virtual_root;
    }

    const auto index_res = AssetsUtils::loadAssetsIndexJson(id, index_path);
    if (!index_res)
    {
        qCCritical(lcMinecraft)
            << index_res.error() << "; can't determine assets path!";
        return virtual_root;
    }

    const AssetsIndex& index = index_res.value();
    if (index.isVirtual)
    {
        return virtual_root;
    }
    else if (index.mapToResources)
    {
        return QDir(resources);
    }
    return virtual_root;
}

// FIXME: ugly code duplication
Result<> reconstructAssets(const QString& id, const QString& resources)
{
    const QDir assets_dir(u"assets/"_s);
    const QDir index_dir(FS::pathCombine(assets_dir.path(), u"indexes"_s));
    const QDir object_dir(FS::pathCombine(assets_dir.path(), u"objects"_s));
    const QDir virtual_dir(FS::pathCombine(assets_dir.path(), u"virtual"_s));

    if (!isValidAssetsId(id))
    {
        return Unexpected(
            u"Invalid assets index ID %1; can't reconstruct assets."_s.arg(id));
    }

    const QString index_path =
        FS::pathCombine(index_dir.path(), id + u".json"_s);
    const QFile index_file(index_path);
    const QDir virtual_root(FS::pathCombine(virtual_dir.path(), id));

    if (!index_file.exists())
    {
        return Unexpected(
            u"No assets index file %1; can't reconstruct assets."_s.arg(
                index_path));
    }

    qCDebug(lcMinecraft) << "reconstructAssets" << assets_dir.path() << index_dir.path()
             << object_dir.path() << virtual_dir.path() << virtual_root.path();

    PTRY_VAR(const AssetsIndex index,
             AssetsUtils::loadAssetsIndexJson(id, index_path));

    QString target_root;
    if (index.isVirtual)
    {
        target_root = virtual_root.path();
        qCDebug(lcMinecraft)
            << "Reconstructing virtual assets folder at" << target_root;
    }
    else if (index.mapToResources)
    {
        target_root = resources;
        qCDebug(lcMinecraft)
            << "Reconstructing resources folder at" << target_root;
    }

    if (!target_root.isNull())
    {
        for (auto iter = index.objects.constBegin();
             iter != index.objects.constEnd(); ++iter)
        {
            const QString& map = iter.key();
            const AssetObject& asset_object = iter.value();
            const QString target_path = FS::pathCombine(target_root, map);
            const QFile target(target_path);

            const QString hash_prefix = asset_object.hash.left(2);

            const QString original_path = FS::pathCombine(
                object_dir.path(), hash_prefix, asset_object.hash);
            QFile original(original_path);
            if (!original.exists())
            {
                continue;
            }

            if (!target.exists())
            {
                const QFileInfo info(target_path);
                const QDir target_dir = info.dir();

                qCDebug(lcMinecraft) << target_dir.path();
                FS::ensureFolderPathExists(target_dir.path());

                const bool could_copy = original.copy(target_path);
                if (!could_copy)
                {
                    qCWarning(lcMinecraft)
                        << "Failed to copy asset" << original_path << "to"
                        << target_path << ":" << original.errorString();
                    return Unexpected(u"Failed to copy asset %1 to %2: %3"_s
                                          .arg(original_path, target_path,
                                               original.errorString()));
                }
            }
        }
    }
    return {};
}

}  // namespace AssetsUtils

NetAction::Ptr AssetObject::getDownloadAction(const QUrl& base) const
{
    const QFileInfo object_file(getLocalPath());
    if ((!object_file.isFile()) || (object_file.size() != size))
    {
        auto object_download =
            Net::Request::makeFile(getUrl(base), object_file.filePath());
        if (hash.size())
        {
            const QByteArray raw_hash = QByteArray::fromHex(hash.toLatin1());
            object_download->addValidator(
                new Net::ChecksumValidator(QCryptographicHash::Sha1, raw_hash));
        }
        object_download->setExpectedSize(size);
        return object_download;
    }
    return nullptr;
}

QString AssetObject::getLocalPath() const
{
    return u"assets/objects/"_s + getRelPath();
}

QUrl AssetObject::getUrl(const QUrl& base) const
{
    return base.resolved(QUrl(getRelPath()));
}

QString AssetObject::getRelPath() const
{
    return QStringView(hash).first(qMin<qsizetype>(2, hash.size())) + u'/' +
           hash;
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
    const std::vector<const AssetObject*>& m_items;
    std::vector<uint8_t>& m_missing;
    std::atomic<size_t> m_next{0};
};

void assetCheckWorker(AssetCheckShared* shared)
{
    const auto& items = shared->m_items;
    auto& missing = shared->m_missing;
    while (true)
    {
        const size_t index =
            shared->m_next.fetch_add(1, std::memory_order_relaxed);
        if (index >= items.size())
        {
            return;
        }
        if (assetNeedsDownload(*items[index]))
        {
            missing[index] = 1;
        }
    }
}
}  // namespace

NetJob::Ptr AssetsIndex::getDownloadJob() const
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
    const unsigned int hardware_threads = std::thread::hardware_concurrency();
    unsigned int workers = 1;
    if (items.size() >= 64 && hardware_threads > 1)
    {
        const unsigned int capped =
            items.size() > k_max_asset_workers
                ? k_max_asset_workers
                : static_cast<unsigned int>(items.size());
        const unsigned int worker_limit =
            qMin(hardware_threads, k_max_asset_workers);
        workers = qMin(capped, worker_limit);
    }

    AssetCheckShared shared{items, missing};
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

    NetJob::Ptr job;
    const QUrl base_url = assetResourceBaseUrl();
    for (size_t i = 0; i < items.size(); ++i)
    {
        if (missing[i] == 0)
        {
            continue;
        }
        auto download = items[i]->getDownloadAction(base_url);
        if (download)
        {
            if (!job)
            {
                job.reset(new NetJob(u"Assets::Download(%1)"_s.arg(id),
                                     LAUNCHER_SERVICES->network(), nullptr, 32));
            }
            job->addNetAction(std::move(download));
        }
    }
    if (job && job->size() > 0)
    {
        return job;
    }
    return nullptr;
}
