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

#pragma once
#include <QString>
#include <net/NetAction.h>
#include <QList>
#include <QStringList>
#include <QMap>
#include <memory>
#include <vector>

#include "Rule.h"
#include "GradleSpecifier.h"
#include "MojangDownloadInfo.h"
#include "RuntimeContext.h"

class Library;
class MinecraftInstance;

typedef std::shared_ptr<Library> LibraryPtr;

class Library
{
    friend class OneSixVersionFormat;
    friend class MojangVersionFormat;
    friend class LibraryTest;

public:
    Library()
    {
    }
    Library(const QString& name)
    {
        m_name = name;
    }
    /// limited copy without some data. TODO: why?
    static LibraryPtr limitedCopy(LibraryPtr base)
    {
        auto new_library = std::make_shared<Library>();
        new_library->m_name = base->m_name;
        new_library->m_repositoryURL = base->m_repositoryURL;
        new_library->m_hint = base->m_hint;
        new_library->m_absoluteURL = base->m_absoluteURL;
        new_library->m_extractExcludes = base->m_extractExcludes;
        new_library->m_nativeClassifiers = base->m_nativeClassifiers;
        new_library->m_rules = base->m_rules;
        new_library->m_storagePrefix = base->m_storagePrefix;
        new_library->m_mojangDownloads = base->m_mojangDownloads;
        new_library->m_filename = base->m_filename;
        return new_library;
    }

public: /* methods */
    /// Returns the raw name field
    const GradleSpecifier& rawName() const
    {
        return m_name;
    }

    void setRawName(const GradleSpecifier& spec)
    {
        m_name = spec;
    }

    void setClassifier(const QString& spec)
    {
        m_name.setClassifier(spec);
    }

    /// returns the full group and artifact prefix
    QString artifactPrefix() const
    {
        return m_name.artifactPrefix();
    }

    /// get the artifact ID
    QString artifactId() const
    {
        return m_name.artifactId();
    }

    /// get the artifact version
    QString version() const
    {
        return m_name.version();
    }

    /// Returns true if the library is native
    bool isNative() const
    {
        return m_nativeClassifiers.size() != 0;
    }

    void setStoragePrefix(const QString& prefix = QString());

    /// Set the url base for downloads
    void setRepositoryURL(const QString& url)
    {
        m_repositoryURL = url;
    }

    void getApplicableFiles(const RuntimeContext& context, QStringList& jar,
                            QStringList& native, QStringList& native32,
                            QStringList& native64,
                            const QString& folder) const;

    void setAbsoluteUrl(const QString& url)
    {
        m_absoluteURL = url;
    }

    void setFilename(const QString& filename)
    {
        m_filename = filename;
    }

    /// Get the file name of the library
    QString filename(const RuntimeContext& context) const;

    // DEPRECATED: set a display name, used by jar mods only
    void setDisplayName(const QString& name)
    {
        m_displayname = name;
    }

    /// Get the file name of the library
    QString displayName(const RuntimeContext& context) const;

    void setMojangDownloadInfo(MojangLibraryDownloadInfo::Ptr info)
    {
        m_mojangDownloads = info;
    }

    void setHint(const QString& hint)
    {
        m_hint = hint;
    }

    /// Set the load rules
    void setRules(QList<std::shared_ptr<Rule>> rules)
    {
        m_rules = rules;
    }

    /// Returns true if the library should be loaded (or extracted, in case of
    /// natives)
    bool isActive(const RuntimeContext& context) const;

    /// Returns true if the library is contained in an instance and false if it
    /// is shared
    bool isLocal() const;

    /// Returns true if the library is to always be checked for updates
    bool isAlwaysStale() const;

    // Get a list of downloads for this library
    std::vector<NetAction::Ptr> getDownloads(const RuntimeContext& context,
                                             class HttpMetaCache* cache,
                                             QStringList& failed,
                                             const QString& folder) const;

    QString getCompatibleNative(const RuntimeContext& context) const;

private: /* methods */
    /// the default storage prefix used by PolyMC
    static QString defaultStoragePrefix();

    /// Get the prefix - root of the storage to be used
    QString storagePrefix() const;

    /// Get the relative file path where the library should be saved
    QString storageSuffix(const RuntimeContext& context) const;

    QString hint() const
    {
        return m_hint;
    }

    QString actualPath(bool local, const QString& folder,
                       const QString& relative) const;

    bool addDownload(std::vector<NetAction::Ptr>& downloads,
                     class HttpMetaCache* cache, QStringList& failed,
                     const QString& folder, bool stale, bool local,
                     const QString& storage, const QString& url,
                     const QString& sha1, qint64 size = 0) const;

    QString downloadUrl(const QString& storage) const;

protected: /* data */
    /// the basic gradle dependency specifier.
    GradleSpecifier m_name;

    /// DEPRECATED URL prefix of the maven repo where the file can be downloaded
    QString m_repositoryURL;

    /// DEPRECATED: PolyMC-specific absolute URL. takes precedence over the
    /// implicit maven repo URL, if defined
    QString m_absoluteURL;

    /// PolyMC extension - filename override
    QString m_filename;

    /// DEPRECATED PolyMC extension - display name
    QString m_displayname;

    /**
     * PolyMC-specific type hint - modifies how the library is treated
     */
    QString m_hint;

    /**
     * storage - by default the local libraries folder in polymc, but could be
     * elsewhere PolyMC specific, because of FTB.
     */
    QString m_storagePrefix;

    /// true if the library had an extract/excludes section (even empty)
    bool m_hasExcludes = false;

    /// a list of files that shouldn't be extracted from the library
    QStringList m_extractExcludes;

    /// native suffixes per OS
    QMap<QString, QString> m_nativeClassifiers;

    /// true if the library had a rules section (even empty)
    bool applyRules = false;

    /// rules associated with the library
    QList<std::shared_ptr<Rule>> m_rules;

    /// MOJANG: container with Mojang style download info
    MojangLibraryDownloadInfo::Ptr m_mojangDownloads;
};
