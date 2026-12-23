/* Copyright 2013-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include <QString>
#include <QMap>
#include <QUrl>
#include <QDir>
#include "net/NetAction.h"
#include "net/NetJob.h"

struct AssetObject
{
    QString getRelPath() const;
    QUrl getUrl() const;
    QUrl getUrl(const QUrl& baseUrl) const;
    QString getLocalPath() const;
    NetAction::Ptr getDownloadAction() const;
    NetAction::Ptr getDownloadAction(const QUrl& baseUrl) const;

    QString hash;
    qint64 size = 0;
};

struct AssetsIndex
{
    NetJob::Ptr getDownloadJob();

    QString id;
    QMap<QString, AssetObject> objects;
    bool isVirtual = false;
    bool mapToResources = false;
};

/// FIXME: this is absolutely horrendous. REDO!!!!
namespace AssetsUtils
{
/// Returns whether an assets index ID is safe to use as a single path
/// component.
bool isValidAssetsId(const QString& assetsId);

/// Returns whether a host name or address belongs to the local machine or a
/// local network.
bool isLocalMetadataHost(const QString& host);

bool loadAssetsIndexJson(const QString& id, const QString& file,
                         AssetsIndex& index);

QDir getAssetsDir(const QString& assetsId, const QString& resourcesFolder);

/// Reconstruct a virtual assets folder for the given assets ID and return the
/// folder
bool reconstructAssets(QString assetsId, QString resourcesFolder);
}  // namespace AssetsUtils
