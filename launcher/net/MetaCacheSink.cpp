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

#include "MetaCacheSink.h"
#include "Logging.h"
#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include "Application.h"

using namespace Qt::StringLiterals;

namespace Net
{

/** Maximum time to hold a cache entry
 *  = 1 week in seconds
 */
#define MAX_TIME_TO_EXPIRE 1 * 7 * 24 * 60 * 60

MetaCacheSink::MetaCacheSink(MetaEntryPtr entry, bool eternal)
    : Net::FileSink(entry->getFullPath()),
      m_entry(std::move(entry)),
      m_is_eternal(eternal)
{
    auto md5 = std::make_unique<ChecksumValidator>(QCryptographicHash::Md5);
    m_md5_node = md5.get();
    addValidator(std::move(md5));
}

Task::State MetaCacheSink::initCache(QNetworkRequest& request)
{
    if (!m_entry->isStale())
    {
        return Task::State::Succeeded;
    }

    // check if file exists, if it does, use its information for the request
    QFile current(m_filename);
    if (current.exists() && current.size() != 0)
    {
        if (m_entry->getRemoteChangedTimestamp().size())
        {
            request.setRawHeader(
                u"If-Modified-Since"_s.toLatin1(),
                m_entry->getRemoteChangedTimestamp().toLatin1());
        }
        if (m_entry->getETag().size())
        {
            request.setRawHeader(u"If-None-Match"_s.toLatin1(),
                                 m_entry->getETag().toLatin1());
        }
    }

    return Task::State::Running;
}

Task::State MetaCacheSink::finalizeCache(QNetworkReply& reply)
{
    QFileInfo output_file_info(m_filename);

    if (wroteAnyData)
    {
        m_entry->setMD5Sum(QString::fromLatin1(m_md5_node->hash().toHex()));
    }

    if (reply.hasRawHeader("ETag"))
    {
        m_entry->setETag(QString::fromLatin1(reply.rawHeader("ETag")));
    }

    if (reply.hasRawHeader("Last-Modified"))
    {
        m_entry->setRemoteChangedTimestamp(
            QString::fromLatin1(reply.rawHeader("Last-Modified")));
    }

    m_entry->setLocalChangedTimestamp(
        output_file_info.lastModified().toUTC().toMSecsSinceEpoch());
    m_entry->setLocalValidatedTimestamp(QDateTime::currentSecsSinceEpoch());

    {  // Cache lifetime
        bool has_max_age = false;
        if (m_is_eternal)
        {
            qCDebug(lcNet) << "[MetaCache] Adding eternal cache entry:"
                     << m_entry->getFullPath();
            m_entry->makeEternal(true);
            has_max_age = true;
        }
        if (!has_max_age && reply.hasRawHeader("Cache-Control"))
        {
            const QString cache_control_header =
                QString::fromLatin1(reply.rawHeader("Cache-Control"));
            static const QRegularExpression max_age_expr(
                QStringLiteral("(?:^|[\\s,])max-age=([0-9]+)"),
                QRegularExpression::CaseInsensitiveOption);
            const auto match = max_age_expr.matchView(cache_control_header);
            if (match.hasMatch())
            {
                m_entry->setMaximumAge(match.capturedView(1).toLongLong());
                has_max_age = true;
            }
        }
        if (!has_max_age && reply.hasRawHeader("Expires"))
        {
            auto expires_header = reply.rawHeader("Expires");
            // qDebug() << "[MetaCache] Parsing 'Expires' header with" <<
            // expires_header;

            // HTTP dates are in the RFC 2822 style, the default text format
            // never parses them
            QString expires_string =
                QString::fromLatin1(expires_header.trimmed());
            if (expires_string.endsWith(" GMT"_L1))
            {
                expires_string =
                    QStringView(expires_string).chopped(4) + u" +0000"_s;
            }
            auto expires =
                QDateTime::fromString(expires_string, Qt::RFC2822Date);
            qint64 max_age = expires.isValid()
                                 ? expires.toSecsSinceEpoch() -
                                       QDateTime::currentSecsSinceEpoch()
                                 : 0;
            m_entry->setMaximumAge(max_age);
            has_max_age = true;
        }
        if (!has_max_age)
        {
            m_entry->setMaximumAge(MAX_TIME_TO_EXPIRE);
        }

        if (reply.hasRawHeader("Age"))
        {
            auto age_header = reply.rawHeader("Age");
            // qDebug() << "[MetaCache] Parsing 'Age' header with" <<
            // age_header;

            qint64 current_age = age_header.toLongLong();
            m_entry->setCurrentAge(current_age);
        }
        else
        {
            m_entry->setCurrentAge(0);
        }
    }

    m_entry->setStale(false);
    APPLICATION->metacache()->updateEntry(m_entry);

    return Task::State::Succeeded;
}

bool MetaCacheSink::hasLocalData()
{
    QFileInfo info(m_filename);
    return info.exists() && info.size() != 0;
}
}  // namespace Net
