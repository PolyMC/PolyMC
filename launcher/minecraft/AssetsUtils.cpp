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
#include <utility>

#include "AssetsUtils.h"
#include "FileSystem.h"
#include "net/Download.h"
#include "net/ChecksumValidator.h"
#include "settings/SettingsObject.h"
#include "BuildConfig.h"

#include "Application.h"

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
            qDebug() << value;
        }
    }
    return out;
}

QUrl assetResourceBaseUrl()
{
    // An assets server the user set comes first
    QUrl resourceOverride(
        APPLICATION->settings()->get("ResourceURLOverride").toString());
    if (!resourceOverride.isEmpty())
    {
        // Asset paths are resolved against it
        if (!resourceOverride.path().endsWith('/'))
        {
            resourceOverride.setPath(resourceOverride.path() + '/');
        }
        return resourceOverride;
    }

    QUrl baseUrl(BuildConfig.RESOURCE_BASE);
    const QUrl metaOverride(
        APPLICATION->settings()->get("MetaURLOverride").toString());
    if (!metaOverride.isEmpty() &&
        AssetsUtils::isLocalMetadataHost(metaOverride.host()))
    {
        baseUrl = metaOverride;
        baseUrl.setPath("/resources/");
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
    if (assetsId.isEmpty() || assetsId.contains('/') ||
        assetsId.contains('\\') || assetsId.contains(':') ||
        !FS::isSafeRelativePath(assetsId))
    {
        return false;
    }

    auto trimmed = assetsId;
    while (trimmed.endsWith(' '))
    {
        trimmed.chop(1);
    }
    return !trimmed.isEmpty() && trimmed != ".";
}

bool isLocalMetadataHost(const QString& host)
{
    auto normalizedHost = host.trimmed().toLower();
    if (normalizedHost.endsWith('.'))
    {
        normalizedHost.chop(1);
    }

    if (normalizedHost == "localhost" ||
        normalizedHost.endsWith(".localhost") ||
        normalizedHost == "localhost.localdomain" ||
        normalizedHost.endsWith(".local"))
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
        {QHostAddress("10.0.0.0"), 8},    {QHostAddress("169.254.0.0"), 16},
        {QHostAddress("172.16.0.0"), 12}, {QHostAddress("192.168.0.0"), 16},
        {QHostAddress("fc00::"), 7},      {QHostAddress("fe80::"), 10},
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
        qCritical() << "Failed to read assets index file" << path;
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
        qCritical() << "Failed to parse assets index file:"
                    << parseError.errorString() << "at offset "
                    << QString::number(parseError.offset);
        return false;
    }

    // Make sure the root is an object.
    if (!jsonDoc.isObject())
    {
        qCritical() << "Invalid assets index JSON: Root should be an array.";
        return false;
    }

    QJsonObject root = jsonDoc.object();

    QJsonValue isVirtual = root.value("virtual");
    if (!isVirtual.isUndefined())
    {
        index.isVirtual = isVirtual.toBool(false);
    }

    QJsonValue mapToResources = root.value("map_to_resources");
    if (!mapToResources.isUndefined())
    {
        index.mapToResources = mapToResources.toBool(false);
    }

    QJsonObject objects = root.value("objects").toObject();
    static const QRegularExpression hashRegex(
        QRegularExpression::anchoredPattern("[0-9a-fA-F]{40}"));

    for (auto iter = objects.constBegin(); iter != objects.constEnd(); ++iter)
    {
        const QJsonObject nested = iter.value().toObject();
        AssetObject object;
        object.hash = nested.value("hash").toString();
        object.size = nested.value("size").toInteger();

        // The hash and the name are both used to build file paths, so skip
        // anything that could point outside of the assets folders
        if (!hashRegex.match(object.hash).hasMatch() ||
            !FS::isSafeRelativePath(iter.key()))
        {
            qWarning() << "Skipping invalid asset" << iter.key() << "with hash"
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
    QDir assetsDir = QDir("assets/");
    QDir indexDir = QDir(FS::PathCombine(assetsDir.path(), "indexes"));
    QDir objectDir = QDir(FS::PathCombine(assetsDir.path(), "objects"));
    QDir virtualDir = QDir(FS::PathCombine(assetsDir.path(), "virtual"));

    if (!isValidAssetsId(assetsId))
    {
        qCritical() << "Invalid assets index ID" << assetsId
                    << "; can't determine assets path!";
        return virtualDir;
    }

    QString indexPath = FS::PathCombine(indexDir.path(), assetsId + ".json");
    QFile indexFile(indexPath);
    QDir virtualRoot(FS::PathCombine(virtualDir.path(), assetsId));

    if (!indexFile.exists())
    {
        qCritical() << "No assets index file" << indexPath
                    << "; can't determine assets path!";
        return virtualRoot;
    }

    AssetsIndex index;
    if (!AssetsUtils::loadAssetsIndexJson(assetsId, indexPath, index))
    {
        qCritical() << "Failed to load asset index file" << indexPath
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
    QDir assetsDir = QDir("assets/");
    QDir indexDir = QDir(FS::PathCombine(assetsDir.path(), "indexes"));
    QDir objectDir = QDir(FS::PathCombine(assetsDir.path(), "objects"));
    QDir virtualDir = QDir(FS::PathCombine(assetsDir.path(), "virtual"));

    if (!isValidAssetsId(assetsId))
    {
        qCritical() << "Invalid assets index ID" << assetsId
                    << "; can't reconstruct assets!";
        return false;
    }

    QString indexPath = FS::PathCombine(indexDir.path(), assetsId + ".json");
    QFile indexFile(indexPath);
    QDir virtualRoot(FS::PathCombine(virtualDir.path(), assetsId));

    if (!indexFile.exists())
    {
        qCritical() << "No assets index file" << indexPath
                    << "; can't reconstruct assets!";
        return false;
    }

    qDebug() << "reconstructAssets" << assetsDir.path() << indexDir.path()
             << objectDir.path() << virtualDir.path() << virtualRoot.path();

    AssetsIndex index;
    if (!AssetsUtils::loadAssetsIndexJson(assetsId, indexPath, index))
    {
        qCritical() << "Failed to load asset index file" << indexPath
                    << "; can't reconstruct assets!";
        return false;
    }

    QString targetPath;
    bool removeLeftovers = false;
    if (index.isVirtual)
    {
        targetPath = virtualRoot.path();
        removeLeftovers = true;
        qDebug() << "Reconstructing virtual assets folder at" << targetPath;
    }
    else if (index.mapToResources)
    {
        targetPath = resourcesFolder;
        qDebug() << "Reconstructing resources folder at" << targetPath;
    }

    if (!targetPath.isNull())
    {
        auto presentFiles = collectPathsFromDir(targetPath);
        for (auto iter = index.objects.constBegin();
             iter != index.objects.constEnd(); ++iter)
        {
            const QString& map = iter.key();
            const AssetObject& asset_object = iter.value();
            QString target_path = FS::PathCombine(targetPath, map);
            QFile target(target_path);

            QString tlk = asset_object.hash.left(2);

            QString original_path =
                FS::PathCombine(objectDir.path(), tlk, asset_object.hash);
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

                qDebug() << target_dir.path();
                FS::ensureFolderPathExists(target_dir.path());

                bool couldCopy = original.copy(target_path);
                qDebug() << " Copying" << original_path << "to" << target_path
                         << QString::number(couldCopy);
            }
        }

        // TODO: Write last used time to virtualRoot/.lastused
        if (removeLeftovers)
        {
            for (auto& file : std::as_const(presentFiles))
            {
                qDebug() << "Would remove" << file;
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
        objectDL->setProgress(objectDL->getProgress(), size);
        return objectDL;
    }
    return nullptr;
}

QString AssetObject::getLocalPath() const
{
    return "assets/objects/" + getRelPath();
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
    return hash.left(2) + "/" + hash;
}

NetJob::Ptr AssetsIndex::getDownloadJob()
{
    auto job = new NetJob(QObject::tr("Assets for %1").arg(id),
                          APPLICATION->network(), nullptr, 32);
    const QUrl baseUrl = assetResourceBaseUrl();
    for (auto iter = objects.constBegin(); iter != objects.constEnd(); ++iter)
    {
        auto dl = iter.value().getDownloadAction(baseUrl);
        if (dl)
        {
            job->addNetAction(dl);
        }
    }
    if (job->size())
    {
        return job;
    }
    // Nothing to download, nobody takes ownership of the job then
    delete job;
    return nullptr;
}
