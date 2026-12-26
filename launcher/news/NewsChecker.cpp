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

#include "NewsChecker.h"
#include "Logging.h"

#include <QByteArray>
#include <QDomDocument>
#include <QDomNodeList>

#include <QDebug>

#include "net/Download.h"

using namespace Qt::StringLiterals;

NewsChecker::NewsChecker(QNetworkAccessManager* network, const QString& url)
{
    m_network = network;
    m_feedUrl = url;
}

NewsChecker::~NewsChecker()
{
    if (m_newsNetJob)
    {
        m_newsNetJob->disconnect(this);
        if (m_newsNetJob->isRunning())
        {
            m_newsNetJob->abort();
        }
    }
}

void NewsChecker::reloadNews()
{
    // Start a netjob to download the RSS feed and call rssDownloadFinished()
    // when it's done.
    if (isLoadingNews())
    {
        qCDebug(lcLauncher)
            << "Ignored request to reload news. Currently reloading already.";
        return;
    }

    qCDebug(lcLauncher) << "Reloading news.";

    newsData.clear();
    NetJob* job = new NetJob(u"News RSS Feed"_s, m_network);
    job->addNetAction(
        Net::Download::makeByteArray(QUrl(m_feedUrl), &newsData));
    QObject::connect(job, &NetJob::succeeded, this,
                     &NewsChecker::rssDownloadFinished);
    QObject::connect(job, &NetJob::failed, this,
                     &NewsChecker::rssDownloadFailed);
    m_newsNetJob.reset(job);
    job->start();
}

void NewsChecker::rssDownloadFinished()
{
    // Parse the XML file and process the RSS feed entries.
    qCDebug(lcLauncher) << "Finished loading RSS feed.";

    m_newsNetJob.reset();
    QDomDocument doc;
    {
        // Stuff to store error info in.
        QString error_message = u"Unknown error."_s;
        int error_line = -1;
        int error_column = -1;

        // Parse the XML.
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        const auto result = doc.setContent(newsData);
        if (!result)
        {
            error_message = result.errorMessage;
            error_line = static_cast<int>(result.errorLine);
            error_column = static_cast<int>(result.errorColumn);
#else
        if (!doc.setContent(newsData, false, &error_message, &error_line,
                            &error_column))
        {
#endif
            const QString full_error_message =
                u"Error parsing RSS feed XML. %1 at %2:%3."_s
                    .arg(error_message)
                    .arg(error_line)
                    .arg(error_column);
            fail(full_error_message);
            newsData.clear();
            return;
        }
        newsData.clear();
    }

    // If the parsing succeeded, read it.
    const QDomNodeList items = doc.elementsByTagName(u"entry"_s);
    m_newsEntries.clear();
    for (int i = 0; i < items.length(); i++)
    {
        const QDomElement element = items.at(i).toElement();
        NewsEntry entry;
        QString error_message = u"An unknown error occurred."_s;
        if (NewsEntry::fromXmlElement(element, &entry, &error_message))
        {
            qCDebug(lcLauncher) << "Loaded news entry" << entry.title;
            m_newsEntries.append(std::move(entry));
        }
        else
        {
            qCWarning(lcLauncher) << "Failed to load news entry at index" << i << ":"
                       << error_message;
        }
    }

    succeed();
}

void NewsChecker::rssDownloadFailed(QString reason)
{
    // Set an error message and fail.
    fail(tr("Failed to load news RSS feed:\n%1").arg(reason));
}

QList<NewsEntry> NewsChecker::getNewsEntries() const
{
    return m_newsEntries;
}

bool NewsChecker::isLoadingNews() const
{
    return m_newsNetJob.get() != nullptr;
}

QString NewsChecker::getLastLoadErrorMsg() const
{
    return m_lastLoadError;
}

void NewsChecker::succeed()
{
    m_lastLoadError = u""_s;
    qCDebug(lcLauncher) << "News loading succeeded.";
    m_newsNetJob.reset();
    Q_EMIT newsLoaded();
}

void NewsChecker::fail(const QString& error)
{
    m_lastLoadError = error;
    qCDebug(lcLauncher) << "Failed to load news:" << error;
    m_newsNetJob.reset();
    Q_EMIT newsLoadingFailed(error);
}

#include "moc_NewsChecker.cpp"
