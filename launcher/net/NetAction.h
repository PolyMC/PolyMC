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
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QSslError>
#include <QString>
#include <QTimer>
#include <QUrl>

#include <memory>

#include "QObjectPtr.h"
#include "Sink.h"
#include "tasks/Task.h"

class NetAction : public Task
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(NetAction)

public:
    using Ptr = unique_qobject_ptr<NetAction>;

    ~NetAction() override;

    QUrl url() const noexcept
    {
        return m_url;
    }
    int httpStatusCode() const noexcept
    {
        return m_http_status;
    }
    QNetworkReply::NetworkError networkError() const noexcept
    {
        return m_network_error;
    }
    QString errorString() const noexcept
    {
        return m_error_string;
    }
    [[nodiscard]] const QByteArray& response() const noexcept;
    [[nodiscard]] QByteArray takeResponse() noexcept;
    bool shouldRetry() const noexcept
    {
        return m_http_status != 404 && m_http_status != 410 &&
               m_http_status != 429;
    }

    void setNetwork(QNetworkAccessManager* network) noexcept
    {
        m_network = network;
    }

    bool canAbort() const override
    {
        return true;
    }
    bool abort() override;

protected:
    explicit NetAction(QObject* parent = nullptr);

    void setUrl(QUrl url);
    void setSink(std::unique_ptr<Net::Sink> sink);
    Net::Sink* sink() const noexcept
    {
        return m_sink.get();
    }
    QNetworkAccessManager* network() const;

    static void applyApiHeaders(QNetworkRequest& request, bool forgecdn);

    virtual QString initialStatus() const;
    virtual void prepareRequest(QNetworkRequest& request);
    virtual QNetworkReply* sendRequest(QNetworkAccessManager& network,
                                       QNetworkRequest& request) = 0;

    virtual bool usesUploadProgress() const
    {
        return false;
    }
    virtual bool formatsByteProgress() const
    {
        return false;
    }
    virtual bool followsRedirects() const
    {
        return false;
    }
    virtual bool allowLocalFallback() const
    {
        return false;
    }
    virtual void onCacheHit();
    [[nodiscard]] virtual Result<> handleResponse(QNetworkReply& reply,
                                                  const QByteArray& body);

    void executeTask() override;

private Q_SLOTS:
    void onTransferProgress(qint64 received, qint64 total);
    void onNetworkError(QNetworkReply::NetworkError error);
    void onSslErrors(const QList<QSslError>& errors);
    void onReadyRead();
    void onFinished();
    void onRetryTimeout();

private:
    void startRequest();
    void resetReply();
    void snapshotReply(QNetworkReply& reply);
    void appendErrorBody(const QByteArray& chunk);
    bool handleRedirect();

    QNetworkAccessManager* m_network = nullptr;
    QPointer<QNetworkReply> m_reply;
    std::unique_ptr<Net::Sink> m_sink;
    QUrl m_url;
    QUrl m_current_url;
    QTimer m_retry_timer;
    State m_transfer_state = State::Inactive;
    int m_redirect_count = 0;
    int m_retry_count = 0;
    int m_http_status = 0;
    QNetworkReply::NetworkError m_network_error = QNetworkReply::NoError;
    QString m_error_string;
    QByteArray m_error_body;
};
