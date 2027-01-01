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

#include "ATLShareCode.h"

#include "BuildConfig.h"
#include "Json.h"
#include "Logging.h"
#include "net/Request.h"

#include <QJsonDocument>
#include <QUrl>

#include <utility>

using namespace Qt::StringLiterals;

namespace ATLauncher
{

namespace
{

[[nodiscard]] Result<ShareCodeMod> parseShareCodeMod(const QJsonObject& object)
{
    ShareCodeMod mod;
    PTRY_ASSIGN(mod.selected, Json::requireBoolean(object, "selected"));
    PTRY_ASSIGN(mod.name, Json::requireString(object, "name"));
    return mod;
}

[[nodiscard]] Result<ShareCode> parseShareCodeData(const QJsonObject& object)
{
    ShareCode code;
    PTRY_ASSIGN(code.pack, Json::requireString(object, "pack"));
    PTRY_ASSIGN(code.version, Json::requireString(object, "version"));
    PTRY_VAR(const auto mods, Json::requireObject(object, "mods"));
    PTRY_VAR(const auto optional, Json::requireArray(mods, "optional"));
    for (const auto mod_raw : optional)
    {
        PTRY_VAR(const auto mod_object, Json::requireObject(mod_raw));
        PTRY_VAR(auto mod, parseShareCodeMod(mod_object));
        code.mods.append(std::move(mod));
    }
    return code;
}

}  // namespace

Result<ShareCode> loadShareCode(const QJsonObject& object,
                                bool* is_not_found) noexcept
{
    if (is_not_found != nullptr)
    {
        *is_not_found = false;
    }
    PTRY_VAR(const auto is_error, Json::requireBoolean(object, "error"));
    PTRY_VAR(const auto code, Json::requireInteger(object, "code"));

    QString message;
    if (object.contains("message"_L1) && !object.value("message"_L1).isNull())
    {
        PTRY_ASSIGN(message, Json::requireString(object, "message"));
    }

    if (is_error)
    {
        if (is_not_found != nullptr && (code == 404 || code == 410))
        {
            *is_not_found = true;
        }
        return Unexpected(
            message.isEmpty()
                ? u"ATLauncher API returned an error (code %1)."_s.arg(code)
                : std::move(message));
    }

    PTRY_VAR(const auto data_object, Json::requireObject(object, "data"));
    return parseShareCodeData(data_object);
}

Result<ShareCode> parseShareCodeReply(const QByteArray& data,
                                      bool* is_not_found) noexcept
{
    if (is_not_found != nullptr)
    {
        *is_not_found = false;
    }
    auto doc_res = Json::requireDocument(data, u"ATLauncher share code"_s);
    if (!doc_res)
    {
        return Unexpected(std::move(doc_res).error());
    }

    auto root_res =
        Json::requireObject(doc_res.value(), u"ATLauncher share code"_s);
    if (!root_res)
    {
        return Unexpected(std::move(root_res).error());
    }

    return loadShareCode(root_res.value(), is_not_found);
}

ShareCodeFetchTask::ShareCodeFetchTask(QNetworkAccessManager* network,
                                       QString code, QObject* parent)
    : Task(parent), m_network(network), m_code(std::move(code))
{
}

ShareCodeFetchTask::~ShareCodeFetchTask()
{
    if (m_job && m_job->isRunning())
    {
        m_job->disconnect(this);
        m_job->abort();
    }
}

bool ShareCodeFetchTask::abort()
{
    if (m_job && m_job->isRunning())
    {
        return m_job->abort();
    }
    return false;
}

void ShareCodeFetchTask::executeTask()
{
    m_network_error = false;
    m_not_found = false;
    m_share_code = {};

    const QString trimmed = m_code.trimmed();
    if (trimmed.isEmpty())
    {
        emitFailed(tr("Share code must not be empty."));
        return;
    }

    setStatus(tr("Fetching ATLauncher share code"));
    m_job.reset(new NetJob(u"ATLauncher::ShareCode"_s, m_network));
    const QString url =
        BuildConfig.ATL_API_BASE_URL + u"share-codes/"_s +
        QString::fromUtf8(QUrl::toPercentEncoding(trimmed));
    m_job->addNetAction(Net::Request::makeByteArray(QUrl(url)));

    connect(m_job.get(), &NetJob::succeeded, this,
            &ShareCodeFetchTask::onDownloadSucceeded);
    connect(m_job.get(), &NetJob::failed, this,
            &ShareCodeFetchTask::onDownloadFailed);
    connect(m_job.get(), &NetJob::aborted, this,
            &ShareCodeFetchTask::onDownloadAborted);

    m_job->start();
}

void ShareCodeFetchTask::onDownloadSucceeded()
{
    auto job = std::move(m_job);
    const QByteArray response = job ? job->takeResponse() : QByteArray();
    job.reset();

    bool api_not_found = false;
    auto parsed = parseShareCodeReply(response, &api_not_found);
    if (!parsed)
    {
        m_not_found = api_not_found;
        qCWarning(lcModPlatform)
            << "Failed to load ATLauncher share code:" << parsed.error();
        emitFailed(parsed.error());
        return;
    }

    m_share_code = std::move(parsed).value();
    emitSucceeded();
}

void ShareCodeFetchTask::onDownloadFailed(QString reason)
{
    bool not_found = false;
    if (m_job)
    {
        for (const NetAction* action : m_job->getFailedActions())
        {
            if (action &&
                (action->httpStatusCode() == 404 ||
                 action->httpStatusCode() == 410 ||
                 action->networkError() == QNetworkReply::ContentNotFoundError))
            {
                not_found = true;
                break;
            }
        }
    }
    m_job.reset();
    if (not_found)
    {
        m_not_found = true;
        emitFailed(
            tr("ATLauncher share code '%1' not found.").arg(m_code.trimmed()));
        return;
    }
    m_network_error = true;
    emitFailed(reason);
}

void ShareCodeFetchTask::onDownloadAborted()
{
    m_job.reset();
    emitAborted();
}

}  // namespace ATLauncher

#include "moc_ATLShareCode.cpp"
