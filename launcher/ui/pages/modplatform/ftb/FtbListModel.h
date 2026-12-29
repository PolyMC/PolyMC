/*
 * Copyright 2020-2021 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QVariant>

#include <cstdint>
#include <deque>
#include <unordered_map>

#include "modplatform/ftb/FTBPackManifest.h"
#include "net/NetJob.h"
#include <QIcon>

namespace Ftb
{

struct Logo
{
    QString fullpath;
    NetJob::Ptr downloadJob;
    QIcon result;
};

using LogoMap = std::unordered_map<int64_t, Logo>;

class ListModel : public QAbstractListModel
{
    Q_OBJECT

public:
    ListModel(QObject* parent);
    virtual ~ListModel();

    int rowCount(const QModelIndex& parent) const override;
    int columnCount(const QModelIndex& parent) const override;
    QVariant data(const QModelIndex& index, int role) const override;

    void request();

    QString logoPath(int64_t id, const QString& url);

private Q_SLOTS:
    void requestFinished();
    void requestFailed(QString reason);
    void logoLoaded(int64_t id, bool stale);

private:
    struct PendingLogo
    {
        int64_t packId = 0;
        bool stale = false;
    };

    void onPackRequestFinished();
    void onPackDownloadDestroyed(QObject* object);
    void packRequestFinished(QByteArray data);
    void requestLogo(int64_t id, const QString& url);
    void onLogoJobFinished();
    void onLogoJobDestroyed(QObject* object);
    void onLogoProcessed();
    void onLogoTaskDestroyed(QObject* object);
    void onPacksJobFinished();

private:
    QList<FTB::Modpack> modpacks;
    LogoMap m_logoMap;
    std::deque<QByteArray> m_pack_buffers;
    QHash<QObject*, QByteArray*> m_pack_responses;
    QHash<QObject*, PendingLogo> m_pendingLogos;
    QHash<QObject*, int64_t> m_pendingLogoTasks;

    QByteArray response;
    NetJob::Ptr m_job_ptr;
};

}  // namespace Ftb
