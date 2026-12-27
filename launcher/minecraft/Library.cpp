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

#include <QFile>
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

void Library::getApplicableFiles(const RuntimeContext& context,
                                 QStringList& jar, QStringList& native,
                                 QStringList& native32, QStringList& native64,
                                 const QString& folder) const
{
    const bool local = isLocal();
    const QString raw_storage = storageSuffix(context);
    if (isNative())
    {
        if (raw_storage.contains("${arch}"_L1))
        {
            QString native32_storage = raw_storage;
            native32_storage.replace("${arch}"_L1, "32"_L1);
            QString native64_storage = raw_storage;
            native64_storage.replace("${arch}"_L1, "64"_L1);
            native32 += actualPath(local, folder, native32_storage);
            native64 += actualPath(local, folder, native64_storage);
        }
        else
        {
            native += actualPath(local, folder, raw_storage);
        }
    }
    else
    {
        jar += actualPath(local, folder, raw_storage);
    }
}

QString Library::actualPath(bool local, const QString& folder,
                            const QString& relative) const
{
    const QFileInfo file_info(FS::pathCombine(storagePrefix(), relative));
    if (local && !folder.isEmpty())
    {
        const QString file_name = file_info.fileName();
        return QFileInfo(FS::pathCombine(folder, file_name)).absoluteFilePath();
    }
    return file_info.absoluteFilePath();
}

namespace
{
bool checkLocalFile(const QString& folder, QStringList& failed,
                    const QString& storage)
{
    const QFileInfo file_info(storage);
    const QString file_name = file_info.fileName();
    const QString full_path = FS::pathCombine(folder, file_name);
    const QFileInfo local_file_info(full_path);
    if (!local_file_info.exists())
    {
        failed.append(local_file_info.filePath());
        return false;
    }
    return true;
}

bool localFileMatchesSha1(const QString& path, const QByteArray& expected)
{
    if (expected.isEmpty() || !QFileInfo(path).isFile())
    {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha1);
    return hash.addData(&file) && hash.result() == expected;
}
}  // namespace

bool Library::addDownload(std::vector<NetAction::Ptr>& downloads,
                          class HttpMetaCache* cache, QStringList& failed,
                          const QString& folder, bool stale, bool local,
                          const QString& storage, const QString& url,
                          const QString& sha1, qint64 size) const
{
    if (local)
    {
        return checkLocalFile(folder, failed, storage);
    }
    const auto entry = cache->resolveEntry(u"libraries"_s, storage);
    if (stale)
    {
        entry->setStale(true);
    }
    if (!entry->isStale())
    {
        return true;
    }
    const QByteArray raw_sha1 =
        sha1.isEmpty() ? QByteArray() : QByteArray::fromHex(sha1.toLatin1());
    if (!stale && !raw_sha1.isEmpty() &&
        localFileMatchesSha1(entry->getFullPath(), raw_sha1))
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

    auto download = Net::Download::makeCached(QUrl(url), entry, options);
    if (size > 0)
    {
        download->setExpectedSize(size);
    }
    if (!raw_sha1.isEmpty())
    {
        download->addValidator(
            new Net::ChecksumValidator(QCryptographicHash::Sha1, raw_sha1));
        qCDebug(lcMinecraft) << "Checksummed Download for:" << rawName().serialize()
                 << "storage:" << storage << "url:" << url;
    }
    else
    {
        qCDebug(lcMinecraft) << "Download for:" << rawName().serialize()
                 << "storage:" << storage << "url:" << url;
    }
    downloads.push_back(std::move(download));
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
    const RuntimeContext& context, class HttpMetaCache* cache,
    QStringList& failed, const QString& folder) const
{
    std::vector<NetAction::Ptr> out;
    const bool stale = isAlwaysStale();
    const bool local = isLocal();

    const QString raw_storage = storageSuffix(context);
    if (m_mojangDownloads)
    {
        if (isNative())
        {
            const QString native_classifier = getCompatibleNative(context);
            if (!native_classifier.isNull())
            {
                if (native_classifier.contains("${arch}"_L1))
                {
                    QString native32_classifier = native_classifier;
                    native32_classifier.replace("${arch}"_L1, "32"_L1);
                    QString native64_classifier = native_classifier;
                    native64_classifier.replace("${arch}"_L1, "64"_L1);
                    const auto* native32_info =
                        m_mojangDownloads->getDownloadInfo(native32_classifier);
                    if (native32_info)
                    {
                        QString cooked_storage = raw_storage;
                        cooked_storage.replace("${arch}"_L1, "32"_L1);
                        addDownload(out, cache, failed, folder, stale, local,
                                    cooked_storage, native32_info->url,
                                    native32_info->sha1, native32_info->size);
                    }
                    const auto* native64_info =
                        m_mojangDownloads->getDownloadInfo(native64_classifier);
                    if (native64_info)
                    {
                        QString cooked_storage = raw_storage;
                        cooked_storage.replace("${arch}"_L1, "64"_L1);
                        addDownload(out, cache, failed, folder, stale, local,
                                    cooked_storage, native64_info->url,
                                    native64_info->sha1, native64_info->size);
                    }
                }
                else
                {
                    const auto* info =
                        m_mojangDownloads->getDownloadInfo(native_classifier);
                    if (info)
                    {
                        addDownload(out, cache, failed, folder, stale, local,
                                    raw_storage, info->url, info->sha1,
                                    info->size);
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
                const auto& artifact = m_mojangDownloads->artifact;
                addDownload(out, cache, failed, folder, stale, local,
                            raw_storage, artifact->url, artifact->sha1,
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
        const QString raw_url = downloadUrl(raw_storage);
        if (raw_storage.contains("${arch}"_L1))
        {
            QString cooked_storage = raw_storage;
            QString cooked_url = raw_url;
            addDownload(out, cache, failed, folder, stale, local,
                        cooked_storage.replace("${arch}"_L1, "32"_L1),
                        cooked_url.replace("${arch}"_L1, "32"_L1), QString());
            cooked_storage = raw_storage;
            cooked_url = raw_url;
            addDownload(out, cache, failed, folder, stale, local,
                        cooked_storage.replace("${arch}"_L1, "64"_L1),
                        cooked_url.replace("${arch}"_L1, "64"_L1), QString());
        }
        else
        {
            addDownload(out, cache, failed, folder, stale, local, raw_storage,
                        raw_url, QString());
        }
    }
    return out;
}

bool Library::isActive(const RuntimeContext& context) const
{
    bool result = true;
    if (!m_rules.empty())
    {
        RuleAction rule_result = Disallow;
        for (const auto& rule : m_rules)
        {
            const RuleAction action = rule.apply(this, context);
            if (action != Defer)
            {
                rule_result = action;
            }
        }
        result = (rule_result == Allow);
    }
    if (isNative())
    {
        result = result && !getCompatibleNative(context).isNull();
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

QString Library::getCompatibleNative(const RuntimeContext& context) const
{
    // try to match precise classifier "[os]-[arch]"
    auto entry = m_nativeClassifiers.constFind(context.getClassifier());
    // try to match imprecise classifier on legacy architectures "[os]"
    if (entry == m_nativeClassifiers.constEnd() && context.isLegacyArch())
    {
        entry = m_nativeClassifiers.constFind(context.system);
    }

    if (entry == m_nativeClassifiers.constEnd())
    {
        return QString();
    }

    return entry.value();
}

void Library::setStoragePrefix(const QString& prefix)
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

QString Library::filename(const RuntimeContext& context) const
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
    GradleSpecifier native_spec = m_name;
    const QString native_classifier = getCompatibleNative(context);
    if (!native_classifier.isNull())
    {
        native_spec.setClassifier(native_classifier);
    }
    else
    {
        native_spec.setClassifier(u"INVALID"_s);
    }
    return native_spec.getFileName();
}

QString Library::displayName(const RuntimeContext& context) const
{
    if (!m_displayname.isEmpty())
    {
        return m_displayname;
    }
    return filename(context);
}

QString Library::storageSuffix(const RuntimeContext& context) const
{
    // non-native? use only the gradle specifier
    if (!isNative())
    {
        return m_name.toPath(m_filename);
    }

    // otherwise native, override classifiers. Mojang HACK!
    GradleSpecifier native_spec = m_name;
    const QString native_classifier = getCompatibleNative(context);
    if (!native_classifier.isNull())
    {
        native_spec.setClassifier(native_classifier);
    }
    else
    {
        native_spec.setClassifier(u"INVALID"_s);
    }
    return native_spec.toPath(m_filename);
}
