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

#include <QXmlStreamReader>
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
        QObject::disconnect(entry.m_job.get(), nullptr, this, nullptr);
        if (entry.m_job->isRunning())
        {
            entry.m_job->abort();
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
        auto job = makeUniqueQObjectPtr<NetJob>(
            u"LegacyFTB::PrivatePackFetch"_s, m_network);
        auto* job_ptr = job.get();
        const auto slot_it =
            m_private_jobs
                .emplace(job_ptr,
                         PrivatePackJob{{}, std::move(job), pack_code})
                .first;
        slot_it->second.m_job->addNetAction(Net::Download::makeByteArray(
            QUrl(private_pack_base_url.arg(pack_code)),
            &slot_it->second.m_data));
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

    if (entry.m_job->wasSuccessful())
    {
        auto packs_res = parsePacks(entry.m_data, PackType::Private);
        if (!packs_res)
        {
            Q_EMIT privateFileDownloadFailed(packs_res.error(), entry.m_code);
            return;
        }
        for (auto& current_pack : packs_res.value())
        {
            current_pack.packCode = entry.m_code;
            Q_EMIT privateFileDownloadFinished(current_pack);
        }
    }
    else if (entry.m_job->getState() == Task::State::Failed)
    {
        Q_EMIT privateFileDownloadFailed(entry.m_job->failReason(),
                                         entry.m_code);
    }
    else if (entry.m_job->getState() == Task::State::AbortedByUser)
    {
        Q_EMIT aborted();
    }
}

void PackFetchTask::fileDownloadFinished()
{
    jobPtr.reset();

    QStringList failed_lists;

    if (auto res = parsePacks(publicModpacksXmlFileData, PackType::Public); res)
    {
        publicPacks = std::move(res).value();
    }
    else
    {
        publicModpacksXmlFileData.clear();
        failed_lists.append(tr("Public Packs: %1").arg(res.error()));
    }

    if (auto res =
            parsePacks(thirdPartyModpacksXmlFileData, PackType::ThirdParty);
        res)
    {
        thirdPartyPacks = std::move(res).value();
    }
    else
    {
        thirdPartyModpacksXmlFileData.clear();
        failed_lists.append(tr("Third Party Packs: %1").arg(res.error()));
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

Result<ModpackList> PackFetchTask::parsePacks(const QByteArray& data,
                                              PackType type) const
{
    QXmlStreamReader xml(data);
    ModpackList parsed;

    while (!xml.atEnd())
    {
        if (xml.readNext() != QXmlStreamReader::StartElement ||
            xml.name() != "modpack"_L1)
        {
            continue;
        }

        const QXmlStreamAttributes attrs = xml.attributes();

        Modpack modpack;
        modpack.name = attrs.value("name"_L1).toString();
        modpack.currentVersion = attrs.value("version"_L1).toString();
        modpack.mcVersion = attrs.value("mcVersion"_L1).toString();
        modpack.description = attrs.value("description"_L1).toString();
        modpack.mods = attrs.value("mods"_L1).toString();
        modpack.logo = attrs.value("logo"_L1).toString();
        modpack.broken = false;
        modpack.bugged = false;
        for (const QStringView old_ver :
             attrs.value("oldVersions"_L1).tokenize(u';'))
        {
            if (old_ver.isEmpty())
            {
                modpack.bugged = true;
            }
            else
            {
                modpack.oldVersions.append(old_ver.toString());
            }
        }
        if (modpack.bugged)
        {
            qCWarning(lcModPlatform)
                << "Removed some empty versions from" << modpack.name;
        }

        if (modpack.oldVersions.size() < 1)
        {
            if (!modpack.currentVersion.isEmpty())
            {
                modpack.oldVersions.append(modpack.currentVersion);
                qCWarning(lcModPlatform)
                    << u"Added current version to oldVersions because "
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

        modpack.author = attrs.value("author"_L1).toString();

        modpack.dir = attrs.value("dir"_L1).toString();
        modpack.file = attrs.value("url"_L1).toString();

        modpack.type = type;

        parsed.append(std::move(modpack));
    }

    if (xml.hasError())
    {
        const QString full_error_message =
            u"Failed to fetch modpack data: %1 %2:%3!"_s
                .arg(xml.errorString())
                .arg(xml.lineNumber())
                .arg(xml.columnNumber());
        qCWarning(lcModPlatform) << full_error_message;
        return Unexpected(full_error_message);
    }

    return parsed;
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
