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

#include "Library.h"
#include "Logging.h"

#include <QFileInfo>
#include <QDebug>
#include <QByteArray>
#include <QCryptographicHash>

#include <net/Download.h>
#include <net/HttpMetaCache.h>
#include <net/ChecksumValidator.h>
#include <FileSystem.h>
#include <BuildConfig.h>

using namespace Qt::StringLiterals;

void Library::getApplicableFiles(const RuntimeContext& runtimeContext,
                                 QStringList& jar, QStringList& native,
                                 QStringList& native32, QStringList& native64,
                                 const QString& overridePath) const
{
    bool local = isLocal();
    QString raw_storage = storageSuffix(runtimeContext);
    if (isNative())
    {
        if (raw_storage.contains(u"${arch}"_s))
        {
            auto nat32Storage = raw_storage;
            nat32Storage.replace(u"${arch}"_s, u"32"_s);
            auto nat64Storage = raw_storage;
            nat64Storage.replace(u"${arch}"_s, u"64"_s);
            native32 += actualPath(local, overridePath, nat32Storage);
            native64 += actualPath(local, overridePath, nat64Storage);
        }
        else
        {
            native += actualPath(local, overridePath, raw_storage);
        }
    }
    else
    {
        jar += actualPath(local, overridePath, raw_storage);
    }
}

QString Library::actualPath(bool local, const QString& folder,
                            QString relative) const
{
    QFileInfo out(FS::pathCombine(storagePrefix(), relative));
    if (local && !folder.isEmpty())
    {
        QString fileName = out.fileName();
        return QFileInfo(FS::pathCombine(folder, fileName)).absoluteFilePath();
    }
    return out.absoluteFilePath();
}

namespace
{
bool checkLocalFile(const QString& folder, QStringList& failed, QString storage)
{
    QFileInfo fileinfo(storage);
    QString fileName = fileinfo.fileName();
    auto fullPath = FS::pathCombine(folder, fileName);
    QFileInfo localFileInfo(fullPath);
    if (!localFileInfo.exists())
    {
        failed.append(localFileInfo.filePath());
        return false;
    }
    return true;
}
}  // namespace

bool Library::addDownload(std::vector<NetAction::Ptr>& downloads,
                          class HttpMetaCache* cache, QStringList& failed,
                          const QString& folder, bool stale, bool local,
                          QString storage, QString url, QString sha1,
                          qint64 size) const
{
    if (local)
    {
        return checkLocalFile(folder, failed, storage);
    }
    auto entry = cache->resolveEntry(u"libraries"_s, storage);
    if (stale)
    {
        entry->setStale(true);
    }
    if (!entry->isStale())
    {
        return true;
    }
    Net::Download::Options options;
    if (stale)
    {
        options |= Net::Download::Option::AcceptLocalFiles;
    }

    // Don't add a time limit for the libraries cache entry validity
    options |= Net::Download::Option::MakeEternal;

    auto dl = Net::Download::makeCached(QUrl(url), entry, options);
    if (size > 0)
    {
        dl->setExpectedSize(size);
    }
    if (sha1.size())
    {
        auto rawSha1 = QByteArray::fromHex(sha1.toLatin1());
        dl->addValidator(
            new Net::ChecksumValidator(QCryptographicHash::Sha1, rawSha1));
        qCDebug(lcMinecraft) << "Checksummed Download for:" << rawName().serialize()
                 << "storage:" << storage << "url:" << url;
    }
    else
    {
        qCDebug(lcMinecraft) << "Download for:" << rawName().serialize()
                 << "storage:" << storage << "url:" << url;
    }
    downloads.push_back(std::move(dl));
    return true;
}

QString Library::downloadUrl(const QString& storage) const
{
    if (!m_absoluteURL.isEmpty())
    {
        return m_absoluteURL;
    }

    if (m_repositoryURL.isEmpty())
    {
        return BuildConfig.LIBRARY_BASE + storage;
    }

    if (m_repositoryURL.endsWith(u'/'))
    {
        return m_repositoryURL + storage;
    }
    else
    {
        return m_repositoryURL + QChar(u'/') + storage;
    }
}

std::vector<NetAction::Ptr> Library::getDownloads(
    const RuntimeContext& runtimeContext, class HttpMetaCache* cache,
    QStringList& failedLocalFiles, const QString& overridePath) const
{
    std::vector<NetAction::Ptr> out;
    bool stale = isAlwaysStale();
    bool local = isLocal();

    QString raw_storage = storageSuffix(runtimeContext);
    if (m_mojangDownloads)
    {
        if (isNative())
        {
            auto nativeClassifier = getCompatibleNative(runtimeContext);
            if (!nativeClassifier.isNull())
            {
                if (nativeClassifier.contains(u"${arch}"_s))
                {
                    auto nat32Classifier = nativeClassifier;
                    nat32Classifier.replace(u"${arch}"_s, u"32"_s);
                    auto nat64Classifier = nativeClassifier;
                    nat64Classifier.replace(u"${arch}"_s, u"64"_s);
                    auto nat32info =
                        m_mojangDownloads->getDownloadInfo(nat32Classifier);
                    if (nat32info)
                    {
                        auto cooked_storage = raw_storage;
                        cooked_storage.replace(u"${arch}"_s, u"32"_s);
                        addDownload(out, cache, failedLocalFiles, overridePath,
                                    stale, local, cooked_storage,
                                    nat32info->url, nat32info->sha1,
                                    nat32info->size);
                    }
                    auto nat64info =
                        m_mojangDownloads->getDownloadInfo(nat64Classifier);
                    if (nat64info)
                    {
                        auto cooked_storage = raw_storage;
                        cooked_storage.replace(u"${arch}"_s, u"64"_s);
                        addDownload(out, cache, failedLocalFiles, overridePath,
                                    stale, local, cooked_storage,
                                    nat64info->url, nat64info->sha1,
                                    nat64info->size);
                    }
                }
                else
                {
                    auto info =
                        m_mojangDownloads->getDownloadInfo(nativeClassifier);
                    if (info)
                    {
                        addDownload(out, cache, failedLocalFiles, overridePath,
                                    stale, local, raw_storage, info->url,
                                    info->sha1, info->size);
                    }
                }
            }
            else
            {
                qCDebug(lcMinecraft) << "Ignoring native library" << m_name.serialize()
                         << "because it has no classifier for current OS";
            }
        }
        else
        {
            if (m_mojangDownloads->artifact)
            {
                auto artifact = m_mojangDownloads->artifact;
                addDownload(out, cache, failedLocalFiles, overridePath, stale,
                            local, raw_storage, artifact->url, artifact->sha1,
                            artifact->size);
            }
            else
            {
                qCDebug(lcMinecraft) << "Ignoring java library" << m_name.serialize()
                         << "because it has no artifact";
            }
        }
    }
    else
    {
        auto raw_dl = downloadUrl(raw_storage);
        if (raw_storage.contains(u"${arch}"_s))
        {
            QString cooked_storage = raw_storage;
            QString cooked_dl = raw_dl;
            addDownload(out, cache, failedLocalFiles, overridePath, stale,
                        local, cooked_storage.replace(u"${arch}"_s, u"32"_s),
                        cooked_dl.replace(u"${arch}"_s, u"32"_s), QString());
            cooked_storage = raw_storage;
            cooked_dl = raw_dl;
            addDownload(out, cache, failedLocalFiles, overridePath, stale,
                        local, cooked_storage.replace(u"${arch}"_s, u"64"_s),
                        cooked_dl.replace(u"${arch}"_s, u"64"_s), QString());
        }
        else
        {
            addDownload(out, cache, failedLocalFiles, overridePath, stale,
                        local, raw_storage, raw_dl, QString());
        }
    }
    return out;
}

bool Library::isActive(const RuntimeContext& runtimeContext) const
{
    bool result = true;
    if (m_rules.empty())
    {
        result = true;
    }
    else
    {
        RuleAction ruleResult = Disallow;
        for (auto rule : m_rules)
        {
            RuleAction temp = rule->apply(this, runtimeContext);
            if (temp != Defer)
            {
                ruleResult = temp;
            }
        }
        result = result && (ruleResult == Allow);
    }
    if (isNative())
    {
        result = result && !getCompatibleNative(runtimeContext).isNull();
    }
    return result;
}

bool Library::isLocal() const
{
    return m_hint == "local"_L1;
}

bool Library::isAlwaysStale() const
{
    return m_hint == "always-stale"_L1;
}

QString Library::getCompatibleNative(const RuntimeContext& runtimeContext) const
{
    // try to match precise classifier "[os]-[arch]"
    auto entry = m_nativeClassifiers.constFind(runtimeContext.getClassifier());
    // try to match imprecise classifier on legacy architectures "[os]"
    if (entry == m_nativeClassifiers.constEnd() &&
        runtimeContext.isLegacyArch())
    {
        entry = m_nativeClassifiers.constFind(runtimeContext.system);
    }

    if (entry == m_nativeClassifiers.constEnd())
    {
        return QString();
    }

    return entry.value();
}

void Library::setStoragePrefix(QString prefix)
{
    m_storagePrefix = prefix;
}

QString Library::defaultStoragePrefix()
{
    return u"libraries/"_s;
}

QString Library::storagePrefix() const
{
    if (m_storagePrefix.isEmpty())
    {
        return defaultStoragePrefix();
    }
    return m_storagePrefix;
}

QString Library::filename(const RuntimeContext& runtimeContext) const
{
    if (!m_filename.isEmpty())
    {
        return m_filename;
    }
    // non-native? use only the gradle specifier
    if (!isNative())
    {
        return m_name.getFileName();
    }

    // otherwise native, override classifiers. Mojang HACK!
    GradleSpecifier nativeSpec = m_name;
    QString nativeClassifier = getCompatibleNative(runtimeContext);
    if (!nativeClassifier.isNull())
    {
        nativeSpec.setClassifier(nativeClassifier);
    }
    else
    {
        nativeSpec.setClassifier(u"INVALID"_s);
    }
    return nativeSpec.getFileName();
}

QString Library::displayName(const RuntimeContext& runtimeContext) const
{
    if (!m_displayname.isEmpty())
    {
        return m_displayname;
    }
    return filename(runtimeContext);
}

QString Library::storageSuffix(const RuntimeContext& runtimeContext) const
{
    // non-native? use only the gradle specifier
    if (!isNative())
    {
        return m_name.toPath(m_filename);
    }

    // otherwise native, override classifiers. Mojang HACK!
    GradleSpecifier nativeSpec = m_name;
    QString nativeClassifier = getCompatibleNative(runtimeContext);
    if (!nativeClassifier.isNull())
    {
        nativeSpec.setClassifier(nativeClassifier);
    }
    else
    {
        nativeSpec.setClassifier(u"INVALID"_s);
    }
    return nativeSpec.toPath(m_filename);
}
