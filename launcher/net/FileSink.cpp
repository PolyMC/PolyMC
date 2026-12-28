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

#include "FileSink.h"
#include "Logging.h"

#include "Application.h"
#include "FileSystem.h"

#include <QDateTime>
#include <QDebug>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QVariant>
#include <utility>

using namespace Qt::StringLiterals;

namespace Net
{
namespace
{
// Maximum time to hold a cache entry = 1 week in seconds
constexpr qint64 k_max_cache_expiry_secs = 7 * 24 * 60 * 60;
}  // namespace

FileSink::FileSink(MetaEntryPtr entry, bool eternal)
    : m_filename(entry->getFullPath()),
      m_entry(std::move(entry)),
      m_is_eternal(eternal)
{
    auto md5 = std::make_unique<ChecksumValidator>(QCryptographicHash::Md5);
    m_md5_node = md5.get();
    addValidator(std::move(md5));
}

FileSink::~FileSink()
{
    discardOutput();
}

void FileSink::discardOutput()
{
    if (m_output_file)
    {
        m_output_file->close();
        QFile::remove(m_output_file->fileName());
        m_output_file.reset();
    }
}

Task::State FileSink::init(QNetworkRequest& request)
{
    if (m_entry)
    {
        const auto result = initCache(request);
        if (result != Task::State::Running)
        {
            return result;
        }
    }

    // create a new save file and open it for writing
    setLastError(QString());
    if (!FS::ensureFilePathExists(m_filename))
    {
        const QString err =
            QStringLiteral("Could not create folder for ") + m_filename;
        qCCritical(lcNet) << err;
        setLastError(err);
        return Task::State::Failed;
    }

    wroteAnyData = false;
    discardOutput();
    const QString suffix =
        QString::number(QRandomGenerator::global()->generate(), 16);
    m_output_file = std::make_unique<QFile>(
        QString(m_filename + u'.' + suffix + QStringLiteral(".part")));
    if (!m_output_file->open(QIODevice::WriteOnly | QIODevice::NewOnly))
    {
        const QString err = QStringLiteral("Could not open ") + m_filename +
                            QStringLiteral(" for writing: ") +
                            m_output_file->errorString();
        qCCritical(lcNet) << err;
        setLastError(err);
        m_output_file.reset();
        return Task::State::Failed;
    }

    if (initAllValidators(request))
    {
        return Task::State::Running;
    }
    discardOutput();
    return Task::State::Failed;
}

Task::State FileSink::write(QByteArray& data)
{
    if (!writeAllValidators(data) || m_output_file->write(data) != data.size())
    {
        const QString err = QStringLiteral("Failed writing into ") +
                            m_filename + QStringLiteral(": ") +
                            m_output_file->errorString();
        qCCritical(lcNet) << err;
        setLastError(err);
        discardOutput();
        wroteAnyData = false;
        return Task::State::Failed;
    }

    wroteAnyData = true;
    return Task::State::Running;
}

Task::State FileSink::abort()
{
    // A failed write() already cancelled and got rid of the output file
    discardOutput();
    failAllValidators();
    return Task::State::Failed;
}

Task::State FileSink::finalize(QNetworkReply& reply)
{
    // A failed write() already cancelled and got rid of the output file
    if (!m_output_file)
    {
        return Task::State::Failed;
    }

    bool got_file = false;
    const QVariant status_code_value =
        reply.attribute(QNetworkRequest::HttpStatusCodeAttribute);
    bool valid_status = false;
    const int status_code = status_code_value.toInt(&valid_status);
    if (valid_status)
    {
        // this leaves out 304 Not Modified
        got_file = status_code == 200 || status_code == 203;
    }

    // if we wrote any data to the save file, we try to commit the data to the
    // real file. if it actually got a proper file, we write it even if it was
    // empty
    if (got_file || wroteAnyData)
    {
        // ask validators for data consistency
        // we only do this for actual downloads, not 'your data is still the
        // same' cache hits
        if (!finalizeAllValidators(reply))
        {
            return Task::State::Failed;
        }

        // nothing went wrong...
        m_output_file->close();
        const bool written = m_output_file->error() == QFileDevice::NoError;
        const bool existed = QFile::exists(m_filename);
        const auto permissions =
            existed ? QFile::permissions(m_filename) : QFile::Permissions();
        if (!written || !FS::replaceFile(m_output_file->fileName(), m_filename))
        {
            const QString err =
                QStringLiteral("Failed to commit changes to ") + m_filename;
            qCCritical(lcNet) << err;
            setLastError(err);
            discardOutput();
            return Task::State::Failed;
        }
        m_output_file.reset();
        if (existed)
        {
            QFile::setPermissions(m_filename, permissions);
        }
    }

    // then get rid of the save file
    discardOutput();

    if (m_entry)
    {
        return finalizeCache(reply);
    }
    return Task::State::Succeeded;
}

Task::State FileSink::initCache(QNetworkRequest& request)
{
    if (!m_entry->isStale())
    {
        return Task::State::Succeeded;
    }

    // check if file exists, if it does, use its information for the request
    QFile current(m_filename);
    if (current.exists() && current.size() != 0)
    {
        if (!m_entry->getRemoteChangedTimestamp().isEmpty())
        {
            request.setRawHeader("If-Modified-Since",
                                 m_entry->getRemoteChangedTimestamp());
        }
        if (!m_entry->getETag().isEmpty())
        {
            request.setRawHeader("If-None-Match", m_entry->getETag());
        }
    }

    return Task::State::Running;
}

Task::State FileSink::finalizeCache(QNetworkReply& reply)
{
    const QFileInfo output_file_info(m_filename);

    if (wroteAnyData)
    {
        m_entry->setMD5Sum(m_md5_node->hash().toHex());
    }

    if (reply.hasRawHeader("ETag"))
    {
        m_entry->setETag(reply.rawHeader("ETag"));
    }

    if (reply.hasRawHeader("Last-Modified"))
    {
        m_entry->setRemoteChangedTimestamp(reply.rawHeader("Last-Modified"));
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
            const auto expires_header = reply.rawHeader("Expires");
            // HTTP dates are in the RFC 2822 style, the default text format
            // never parses them
            QString expires_string =
                QString::fromLatin1(expires_header.trimmed());
            if (expires_string.endsWith(" GMT"_L1))
            {
                expires_string =
                    QStringView(expires_string).chopped(4) + u" +0000"_s;
            }
            const auto expires =
                QDateTime::fromString(expires_string, Qt::RFC2822Date);
            const qint64 max_age = expires.isValid()
                                       ? expires.toSecsSinceEpoch() -
                                             QDateTime::currentSecsSinceEpoch()
                                       : 0;
            m_entry->setMaximumAge(max_age);
            has_max_age = true;
        }
        if (!has_max_age)
        {
            m_entry->setMaximumAge(k_max_cache_expiry_secs);
        }

        if (reply.hasRawHeader("Age"))
        {
            m_entry->setCurrentAge(reply.rawHeader("Age").toLongLong());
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

bool FileSink::hasLocalData()
{
    const QFileInfo info(m_filename);
    return info.exists() && info.size() != 0;
}
}  // namespace Net
