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

#include "PackFetchTask.h"
#include "Logging.h"

#include <QDomDocument>
#include <QUrl>
#include <QDebug>
#include "BuildConfig.h"
#include "net/Download.h"

#include <utility>

using namespace Qt::StringLiterals;

namespace LegacyFTB
{

PackFetchTask::~PackFetchTask()
{
    if (jobPtr && jobPtr->isRunning())
    {
        QObject::disconnect(jobPtr.get(), nullptr, this, nullptr);
        jobPtr->abort();
    }
    for (auto& [sender_obj, entry] : m_private_jobs)
    {
        QObject::disconnect(entry.job.get(), nullptr, this, nullptr);
        if (entry.job->isRunning())
        {
            entry.job->abort();
        }
    }
    m_private_jobs.clear();
}

void PackFetchTask::fetch()
{
    publicPacks.clear();
    thirdPartyPacks.clear();

    jobPtr.reset(new NetJob(u"LegacyFTB::ModpackFetch"_s, m_network));

    const QUrl public_packs_url(BuildConfig.LEGACY_FTB_CDN_BASE_URL +
                                u"static/modpacks.xml"_s);
    qCDebug(lcModPlatform) << "Downloading public version info from"
             << public_packs_url.toString();
    jobPtr->addNetAction(Net::Download::makeByteArray(
        public_packs_url, &publicModpacksXmlFileData));

    const QUrl third_party_url(BuildConfig.LEGACY_FTB_CDN_BASE_URL +
                               u"static/thirdparty.xml"_s);
    qCDebug(lcModPlatform) << "Downloading thirdparty version info from"
             << third_party_url.toString();
    jobPtr->addNetAction(Net::Download::makeByteArray(
        third_party_url, &thirdPartyModpacksXmlFileData));

    QObject::connect(jobPtr.get(), &NetJob::succeeded, this,
                     &PackFetchTask::fileDownloadFinished);
    QObject::connect(jobPtr.get(), &NetJob::failed, this,
                     &PackFetchTask::fileDownloadFailed);
    QObject::connect(jobPtr.get(), &NetJob::aborted, this,
                     &PackFetchTask::fileDownloadAborted);

    jobPtr->start();
}

void PackFetchTask::fetchPrivate(const QStringList& codes)
{
    const QString private_pack_base_url =
        BuildConfig.LEGACY_FTB_CDN_BASE_URL + u"static/%1.xml"_s;

    for (const auto& pack_code : codes)
    {
        auto data = std::make_shared<QByteArray>();
        auto job =
            makeUniqueQObjectPtr<NetJob>(u"Fetching private pack"_s, m_network);
        auto download = Net::Download::makeByteArray(
            QUrl(private_pack_base_url.arg(pack_code)), data);
        job->addNetAction(std::move(download));

        auto* job_ptr = job.get();
        m_private_jobs.emplace(
            job_ptr,
            PrivatePackJob{std::move(job), std::move(data), pack_code});
        QObject::connect(job_ptr, &NetJob::finished, this,
                         &PackFetchTask::onPrivatePackFinished);

        job_ptr->start();
    }
}

void PackFetchTask::onPrivatePackFinished()
{
    auto it = m_private_jobs.find(sender());
    if (it == m_private_jobs.end())
    {
        return;
    }
    auto entry = std::move(it->second);
    m_private_jobs.erase(it);

    if (entry.job->wasSuccessful())
    {
        ModpackList packs;
        parseAndAddPacks(*entry.data, PackType::Private, packs);
        for (auto& current_pack : packs)
        {
            current_pack.packCode = entry.code;
            Q_EMIT privateFileDownloadFinished(current_pack);
        }
    }
    else if (entry.job->getState() == Task::State::Failed)
    {
        Q_EMIT privateFileDownloadFailed(entry.job->failReason(), entry.code);
    }
    else if (entry.job->getState() == Task::State::AbortedByUser)
    {
        Q_EMIT aborted();
    }
}

void PackFetchTask::fileDownloadFinished()
{
    jobPtr.reset();

    QStringList failed_lists;

    if (!parseAndAddPacks(publicModpacksXmlFileData, PackType::Public,
                          publicPacks))
    {
        failed_lists.append(tr("Public Packs"));
    }

    if (!parseAndAddPacks(thirdPartyModpacksXmlFileData, PackType::ThirdParty,
                          thirdPartyPacks))
    {
        failed_lists.append(tr("Third Party Packs"));
    }

    if (!failed_lists.isEmpty())
    {
        Q_EMIT failed(tr("Failed to download some pack lists: %1")
                          .arg(failed_lists.join(u"\n- "_s)));
    }
    else
    {
        Q_EMIT finished(publicPacks, thirdPartyPacks);
    }
}

bool PackFetchTask::parseAndAddPacks(QByteArray& data, PackType type,
                                     ModpackList& list) const
{
    QDomDocument doc;

    QString error_message = u"Unknown error."_s;
    int error_line = -1;
    int error_column = -1;

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const auto result = doc.setContent(data);
    if (!result)
    {
        error_message = result.errorMessage;
        error_line = static_cast<int>(result.errorLine);
        error_column = static_cast<int>(result.errorColumn);
#else
    if (!doc.setContent(data, false, &error_message, &error_line,
                        &error_column))
    {
#endif
        const QString full_error_message =
            u"Failed to fetch modpack data: %1 %2:%3!"_s.arg(error_message)
                .arg(error_line)
                .arg(error_column);
        qCWarning(lcModPlatform) << full_error_message;
        data.clear();
        return false;
    }

    const QDomNodeList nodes = doc.elementsByTagName(u"modpack"_s);
    for (int i = 0; i < nodes.length(); i++)
    {
        const QDomElement element = nodes.at(i).toElement();

        Modpack modpack;
        modpack.name = element.attribute(u"name"_s);
        modpack.currentVersion = element.attribute(u"version"_s);
        modpack.mcVersion = element.attribute(u"mcVersion"_s);
        modpack.description = element.attribute(u"description"_s);
        modpack.mods = element.attribute(u"mods"_s);
        modpack.logo = element.attribute(u"logo"_s);
        modpack.oldVersions = element.attribute(u"oldVersions"_s).split(u";"_s);
        modpack.broken = false;
        modpack.bugged = false;

        // remove empty if the xml is bugged (not while looping over the list,
        // that isn't safe)
        if (modpack.oldVersions.removeAll(QString()) > 0)
        {
            modpack.bugged = true;
            qCWarning(lcModPlatform) << "Removed some empty versions from" << modpack.name;
        }

        if (modpack.oldVersions.size() < 1)
        {
            if (!modpack.currentVersion.isEmpty())
            {
                modpack.oldVersions.append(modpack.currentVersion);
                qCWarning(lcModPlatform) << u"Added current version to oldVersions because "
                              "oldVersions was empty! ("_s +
                                  modpack.name + u")"_s;
            }
            else
            {
                modpack.broken = true;
                qCWarning(lcModPlatform) << "Broken pack:" << modpack.name
                           << " => No valid version!";
            }
        }

        modpack.author = element.attribute(u"author"_s);

        modpack.dir = element.attribute(u"dir"_s);
        modpack.file = element.attribute(u"url"_s);

        modpack.type = type;

        list.append(modpack);
    }

    return true;
}

void PackFetchTask::fileDownloadFailed(QString reason)
{
    qCWarning(lcModPlatform) << "Fetching FTBPacks failed:" << reason;
    Q_EMIT failed(reason);
}

void PackFetchTask::fileDownloadAborted()
{
    Q_EMIT aborted();
}

}  // namespace LegacyFTB

#include "moc_PackFetchTask.cpp"
