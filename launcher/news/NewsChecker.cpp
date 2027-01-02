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
#include "LauncherServices.h"
#include "Logging.h"

#include <QDebug>
#include <QFile>
#include <QXmlStreamReader>

#include "net/Request.h"

using namespace Qt::StringLiterals;

NewsChecker::NewsChecker(QNetworkAccessManager* network, const QString& url,
                         QObject* parent)
    : QObject(parent)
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

    if (m_feedUrl.isEmpty())
    {
        return;
    }

    qCDebug(lcLauncher) << "Reloading news.";

    m_entry =
        LAUNCHER_SERVICES->metacache()->resolveEntry(u"feed"_s, u"feed.xml"_s);
    if (!m_entry->isStale())
    {
        rssDownloadFinished();
        return;
    }

    auto* job = new NetJob(u"News RSS Feed"_s, m_network);
    job->setParent(this);
    job->addNetAction(Net::Request::makeCached(
        QUrl(m_feedUrl), m_entry, Net::Request::Option::AcceptLocalFiles));
    QObject::connect(job, &NetJob::succeeded, this,
                     &NewsChecker::rssDownloadFinished);
    QObject::connect(job, &NetJob::failed, this,
                     &NewsChecker::rssDownloadFailed);
    m_newsNetJob = job;
    job->start();
}

void NewsChecker::rssDownloadFinished()
{
    // Parse the XML file and process the RSS feed entries.
    qCDebug(lcLauncher) << "Finished loading RSS feed.";

    if (m_newsNetJob)
    {
        m_newsNetJob->disconnect(this);
        m_newsNetJob->deleteLater();
        m_newsNetJob = nullptr;
    }

    if (!m_entry)
    {
        fail(u"Failed to load news RSS feed."_s);
        return;
    }

    QFile feed_file(m_entry->getFullPath());
    if (!feed_file.open(QIODevice::ReadOnly))
    {
        fail(u"Failed to open cached news RSS feed:\n%1"_s.arg(
            feed_file.errorString()));
        return;
    }

    QXmlStreamReader xml(&feed_file);
    QList<NewsEntry> entries;
    while (!xml.atEnd())
    {
        if (xml.readNext() == QXmlStreamReader::StartElement &&
            xml.name() == "entry"_L1)
        {
            NewsEntry entry;
            if (NewsEntry::fromXmlStream(xml, entry))
            {
                qCDebug(lcLauncher) << "Loaded news entry" << entry.title;
                entries.append(std::move(entry));
            }
        }
    }

    if (xml.hasError())
    {
        const QString full_error_message =
            u"Error parsing RSS feed XML. %1 at %2:%3."_s.arg(xml.errorString())
                .arg(xml.lineNumber())
                .arg(xml.columnNumber());
        fail(full_error_message);
        return;
    }

    m_newsEntries = std::move(entries);
    succeed();
}

void NewsChecker::rssDownloadFailed(QString reason)
{
    // Set an error message and fail.
    fail(u"Failed to load news RSS feed:\n%1"_s.arg(reason));
}

QList<NewsEntry> NewsChecker::getNewsEntries() const
{
    return m_newsEntries;
}

bool NewsChecker::isLoadingNews() const
{
    return m_newsNetJob != nullptr;
}

void NewsChecker::succeed()
{
    qCDebug(lcLauncher) << "News loading succeeded.";
    if (m_newsNetJob)
    {
        m_newsNetJob->disconnect(this);
        m_newsNetJob->deleteLater();
        m_newsNetJob = nullptr;
    }
    Q_EMIT newsLoaded();
}

void NewsChecker::fail(const QString& error)
{
    qCDebug(lcLauncher) << "Failed to load news:" << error;
    if (m_newsNetJob)
    {
        m_newsNetJob->disconnect(this);
        m_newsNetJob->deleteLater();
        m_newsNetJob = nullptr;
    }
    Q_EMIT newsLoadingFailed(error);
}

#include "moc_NewsChecker.cpp"
