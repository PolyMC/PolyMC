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

#pragma once

#include <QList>
#include <QString>

#include <utility>

#include "QObjectPtr.h"
#include "Screenshot.h"
#include "net/NetAction.h"

using ImgurAlbumCreationPtr = unique_qobject_ptr<class ImgurAlbumCreation>;

class ImgurAlbumCreation : public NetAction
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(ImgurAlbumCreation)

public:
    explicit ImgurAlbumCreation(QList<ScreenShot::Ptr> screenshots);
    static ImgurAlbumCreationPtr make(QList<ScreenShot::Ptr> screenshots)
    {
        return ImgurAlbumCreationPtr(
            new ImgurAlbumCreation(std::move(screenshots)));
    }

    QString deleteHash() const
    {
        return m_delete_hash;
    }
    QString id() const
    {
        return m_id;
    }

protected:
    QString initialStatus() const override;
    bool usesUploadProgress() const override
    {
        return true;
    }
    void prepareRequest(QNetworkRequest& request) override;
    QNetworkReply* sendRequest(QNetworkAccessManager& network,
                               QNetworkRequest& request) override;
    Result<> handleResponse(QNetworkReply& reply,
                            const QByteArray& body) override;

private:
    QList<ScreenShot::Ptr> m_screenshots;
    QString m_delete_hash;
    QString m_id;
};
