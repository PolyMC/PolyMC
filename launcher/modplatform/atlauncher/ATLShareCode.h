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
 */

#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QString>
#include <QVector>

#include "Result.h"
#include "net/NetJob.h"
#include "tasks/Task.h"

namespace ATLauncher
{

struct ShareCodeMod
{
    bool selected = false;
    QString name;
};

struct ShareCode
{
    QString pack;
    QString version;
    QVector<ShareCodeMod> mods;
};

[[nodiscard]] Result<ShareCode> loadShareCode(
    const QJsonObject& object, bool* is_not_found = nullptr) noexcept;

[[nodiscard]] Result<ShareCode> parseShareCodeReply(
    const QByteArray& data, bool* is_not_found = nullptr) noexcept;

class ShareCodeFetchTask : public Task
{
    Q_OBJECT

public:
    ShareCodeFetchTask(QNetworkAccessManager* network, QString code,
                       QObject* parent = nullptr);
    ~ShareCodeFetchTask() override;

    bool canAbort() const override
    {
        return true;
    }
    bool abort() override;

    [[nodiscard]] const ShareCode& shareCode() const noexcept
    {
        return m_share_code;
    }
    [[nodiscard]] bool wasNetworkError() const noexcept
    {
        return m_network_error;
    }
    [[nodiscard]] bool wasNotFound() const noexcept
    {
        return m_not_found;
    }

protected:
    void executeTask() override;

private Q_SLOTS:
    void onDownloadSucceeded();
    void onDownloadFailed(QString reason);
    void onDownloadAborted();

private:
    QNetworkAccessManager* m_network = nullptr;
    QString m_code;
    NetJob::Ptr m_job;
    ShareCode m_share_code;
    bool m_network_error = false;
    bool m_not_found = false;
};

}  // namespace ATLauncher

Q_DECLARE_TYPEINFO(ATLauncher::ShareCodeMod, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(ATLauncher::ShareCode, Q_RELOCATABLE_TYPE);
