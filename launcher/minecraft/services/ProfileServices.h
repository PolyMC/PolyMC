// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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

#include <QByteArray>
#include <QString>
#include <QStringView>

#include "QObjectPtr.h"
#include "Result.h"
#include "net/NetAction.h"

class ProfileServiceAction final : public NetAction
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(ProfileServiceAction)

public:
    enum class SkinModel
    {
        Steve,
        Alex,
    };

    enum class SkinLoadError
    {
        InvalidInput,
        NotFound,
        ReadError,
    };

    struct SkinLoadFailure
    {
        SkinLoadError kind = SkinLoadError::InvalidInput;
        QString message;
    };

    static Result<SkinModel> parseSkinModel(QStringView value);
    static QString skinModelName(SkinModel model);
    static Result<QByteArray, SkinLoadFailure> loadSkinFile(
        const QString& path_or_url, const QString& base_dir = {});

    static unique_qobject_ptr<ProfileServiceAction> uploadSkin(
        QString token, QByteArray skin, SkinModel model = SkinModel::Steve,
        QObject* parent = nullptr);
    static unique_qobject_ptr<ProfileServiceAction> deleteSkin(
        QString token, QObject* parent = nullptr);
    static unique_qobject_ptr<ProfileServiceAction> changeCape(
        QString token, QString cape, QObject* parent = nullptr);

    ~ProfileServiceAction() override = default;

protected:
    QString initialStatus() const override;
    bool usesUploadProgress() const override
    {
        return true;
    }
    void prepareRequest(QNetworkRequest& request) override;
    QNetworkReply* sendRequest(QNetworkAccessManager& network,
                               QNetworkRequest& request) override;

private:
    enum class Operation
    {
        UploadSkin,
        DeleteSkin,
        ChangeCape,
    };

    ProfileServiceAction(Operation operation, QString token, QObject* parent);

    Operation m_operation;
    QString m_token;
    QByteArray m_skin;
    SkinModel m_model = SkinModel::Steve;
    QString m_cape_id;
};
