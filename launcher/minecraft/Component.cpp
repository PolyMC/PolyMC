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

#include <meta/VersionList.h>
#include <meta/Index.h>
#include "Component.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QDebug>
#include <set>

#include "meta/Version.h"
#include "net/Mode.h"
#include "VersionFile.h"
#include "LaunchProfile.h"
#include "minecraft/PackProfile.h"
#include "FileSystem.h"
#include "OneSixVersionFormat.h"
#include "Application.h"

#include <assert.h>

namespace
{
Meta::Index* currentMetaIndex() noexcept
{
    auto* app = qobject_cast<Application*>(QCoreApplication::instance());
    return app ? app->metadataIndex() : nullptr;
}

VersionFilePtr createErrorVersionFile(const QString& id, const QString& error)
{
    auto error_file = std::make_shared<VersionFile>();
    error_file->uid = error_file->name = id;
    error_file->addProblem(ProblemSeverity::Error, error);
    return error_file;
}

VersionFilePtr parseCustomPatchFile(const QFileInfo& info)
{
    QFile file(info.absoluteFilePath());
    if (!file.open(QFile::ReadOnly))
    {
        return createErrorVersionFile(
            info.completeBaseName(),
            QObject::tr("Unable to open the version file %1: %2.")
                .arg(info.fileName(), file.errorString()));
    }
    QJsonParseError error;
    const QByteArray data = file.readAll();
    const QJsonDocument doc = QJsonDocument::fromJson(data, &error);
    file.close();
    if (error.error != QJsonParseError::NoError)
    {
        int line = 1;
        int column = 0;
        for (int i = 0; i < error.offset; ++i)
        {
            if (data[i] == '\n')
            {
                ++line;
                column = 0;
                continue;
            }
            ++column;
        }
        return createErrorVersionFile(
            info.completeBaseName(),
            QObject::tr("Unable to process the version file %1: %2 at line %3 "
                        "column %4.")
                .arg(info.fileName(), error.errorString())
                .arg(line)
                .arg(column));
    }
    auto res = OneSixVersionFormat::versionFileFromJson(
        doc, info.absoluteFilePath(), false);
    if (!res)
    {
        return createErrorVersionFile(info.completeBaseName(), res.error());
    }
    return std::move(res).value();
}
}  // namespace

Component::Component(PackProfile* parent, const QString& uid)
{
    assert(parent);
    m_parent = parent;

    m_uid = uid;
}

Component::Component(PackProfile* parent, const QString& uid,
                     std::shared_ptr<VersionFile> file)
{
    assert(parent);
    m_parent = parent;

    m_file = file;
    m_uid = uid;
    m_cachedVersion = m_file->version;
    m_cachedName = m_file->name;
    m_loaded = true;
}

void Component::applyTo(LaunchProfile* profile)
{
    // do not apply disabled components
    if (!isEnabled())
    {
        return;
    }
    const auto version_file = getVersionFile();
    if (version_file)
    {
        version_file->applyTo(profile, m_parent->runtimeContext());
    }
    else
    {
        profile->applyProblemSeverity(getProblemSeverity());
    }
}

std::shared_ptr<class VersionFile> Component::getVersionFile() const
{
    if (m_metaVersion)
    {
        if (!m_metaVersion->isLoaded())
        {
            m_metaVersion->load(Net::Mode::Online);
        }
        return m_metaVersion->data();
    }
    else
    {
        return m_file;
    }
}

std::shared_ptr<class Meta::VersionList> Component::getVersionList() const
{
    auto* meta = currentMetaIndex();
    if (!meta)
    {
        return nullptr;
    }
    if (!meta->isLoaded())
    {
        meta->load(Net::Mode::Offline);
    }
    if (meta->hasUid(m_uid))
    {
        return meta->get(m_uid);
    }
    return nullptr;
}

QString Component::getID() const
{
    return m_uid;
}
QString Component::getName() const
{
    if (m_file && !m_file->name.isEmpty())
    {
        return m_file->name;
    }
    if (!m_cachedName.isEmpty())
    {
        return m_cachedName;
    }
    return m_uid;
}
QString Component::getVersion() const
{
    if (m_file && !m_file->version.isEmpty())
    {
        return m_file->version;
    }
    return m_cachedVersion;
}
QString Component::getFilename() const
{
    return m_parent->patchFilePathForUid(m_uid);
}
QDateTime Component::getReleaseDateTime() const
{
    if (m_metaVersion)
    {
        return m_metaVersion->time();
    }
    const auto version_file = getVersionFile();
    if (version_file)
    {
        return version_file->releaseTime;
    }
    return {};
}

bool Component::isEnabled() const
{
    return !canBeDisabled() || !m_disabled;
}

bool Component::canBeDisabled() const
{
    return isRemovable() && !m_dependencyOnly;
}

bool Component::setEnabled(bool state)
{
    const bool intended_disabled = canBeDisabled() && !state;
    if (intended_disabled != m_disabled)
    {
        m_disabled = intended_disabled;
        Q_EMIT dataChanged();
        return true;
    }
    return false;
}

bool Component::isCustom() const
{
    return m_file != nullptr;
}

bool Component::isCustomizable() const
{
    return m_metaVersion && getVersionFile();
}
bool Component::isRemovable() const
{
    return !m_important;
}
bool Component::isRevertible() const
{
    auto* meta = currentMetaIndex();
    return isCustom() && meta && meta->hasUid(m_uid);
}
bool Component::isMoveable() const
{
    // HACK, FIXME: this was too dumb and wouldn't follow dependency constraints
    // anyway. For now hardcoded to 'true'.
    return true;
}
bool Component::isVersionChangeable() const
{
    const auto list = getVersionList();
    if (list)
    {
        if (!list->isLoaded())
        {
            list->load(Net::Mode::Online);
        }
        return list->count() != 0;
    }
    return false;
}

void Component::setImportant(bool state)
{
    if (m_important != state)
    {
        m_important = state;
        Q_EMIT dataChanged();
    }
}

ProblemSeverity Component::getProblemSeverity() const
{
    const auto file = getVersionFile();
    if (file)
    {
        return file->getProblemSeverity();
    }
    return ProblemSeverity::Error;
}

const QList<PatchProblem> Component::getProblems() const
{
    const auto file = getVersionFile();
    if (file)
    {
        return file->getProblems();
    }
    return {{ProblemSeverity::Error, QObject::tr("Patch is not loaded yet.")}};
}

void Component::setVersion(const QString& version)
{
    if (version == m_version)
    {
        return;
    }
    m_version = version;
    if (m_loaded)
    {
        // we are loaded and potentially have state to invalidate
        if (m_file)
        {
            // we have a file... explicit version has been changed and there is
            // nothing else to do.
        }
        else
        {
            // we don't have a file, therefore we are loaded with metadata
            m_cachedVersion = version;
            // see if the meta version is loaded
            auto* meta = currentMetaIndex();
            const auto meta_version = meta ? meta->get(m_uid, version) : nullptr;
            if (meta_version && meta_version->isLoaded())
            {
                // if yes, we can continue with that.
                m_metaVersion = meta_version;
            }
            else
            {
                // if not, we need loading
                m_metaVersion.reset();
                m_loaded = false;
            }
            updateCachedData();
        }
    }
    else
    {
        // not loaded... assume it will be sorted out later by the update task
    }
    Q_EMIT dataChanged();
}

bool Component::customize()
{
    if (isCustom())
    {
        return false;
    }

    const auto version_file = getVersionFile();
    if (!version_file)
    {
        return false;
    }
    const QString filename = getFilename();
    const auto document = OneSixVersionFormat::versionFileToJson(version_file);
    if (const auto res = FS::write(filename, document.toJson()); !res)
    {
        qCWarning(lcMinecraft) << res.error();
        return false;
    }
    m_file = version_file;
    m_metaVersion.reset();
    Q_EMIT dataChanged();
    return true;
}

bool Component::revert()
{
    if (!isCustom())
    {
        // already not custom
        return true;
    }
    const QString filename = getFilename();
    bool result = true;
    // just kill the file and reload
    if (QFile::exists(filename))
    {
        result = QFile::remove(filename);
    }
    if (result)
    {
        // file gone...
        m_file.reset();
        m_cachedVersion = m_version;
        m_cachedName.clear();
        m_cachedRequires.clear();
        m_cachedConflicts.clear();
        m_cachedVolatile = false;

        // check local cache for metadata...
        auto* meta = currentMetaIndex();
        const auto version = meta ? meta->get(m_uid, m_version) : nullptr;
        if (version && version->isLoaded())
        {
            m_metaVersion = version;
            updateCachedData();
        }
        else
        {
            m_metaVersion.reset();
            m_loaded = false;
        }
        Q_EMIT dataChanged();
    }
    return result;
}

bool Component::loadLocalPatch(bool allow_write_uid_fix)
{
    const QString custom_patch_filename = getFilename();
    if (custom_patch_filename.isEmpty() || !QFile::exists(custom_patch_filename))
    {
        return false;
    }
    auto file = parseCustomPatchFile(QFileInfo(custom_patch_filename));
    if (file->uid != m_uid)
    {
        file->uid = m_uid;
        if (allow_write_uid_fix)
        {
            if (const auto res = FS::write(
                    custom_patch_filename,
                    OneSixVersionFormat::versionFileToJson(file).toJson());
                !res)
            {
                qCWarning(lcMinecraft) << res.error();
            }
        }
    }
    m_file = std::move(file);
    m_loaded = true;
    return true;
}

namespace
{
/**
 * deep inspecting compare for requirement sets
 * By default, only uids are compared for set operations.
 * This compares all fields of the Require structs in the sets.
 */
bool deepCompare(const Meta::RequireSet& a, const Meta::RequireSet& b)
{
    return a.deepEquals(b);
}
}  // namespace

void Component::updateCachedData()
{
    const auto file = getVersionFile();
    if (file)
    {
        bool changed = false;
        if (m_cachedName != file->name)
        {
            m_cachedName = file->name;
            changed = true;
        }
        if (m_cachedVersion != file->version)
        {
            m_cachedVersion = file->version;
            changed = true;
        }
        if (m_cachedVolatile != file->m_volatile)
        {
            m_cachedVolatile = file->m_volatile;
            changed = true;
        }
        if (!deepCompare(m_cachedRequires, file->required))
        {
            m_cachedRequires = file->required;
            changed = true;
        }
        if (!deepCompare(m_cachedConflicts, file->conflicts))
        {
            m_cachedConflicts = file->conflicts;
            changed = true;
        }
        if (changed)
        {
            Q_EMIT dataChanged();
        }
    }
    else
    {
        // in case we removed all the metadata
        m_cachedRequires.clear();
        m_cachedConflicts.clear();
        Q_EMIT dataChanged();
    }
}

#include "moc_Component.cpp"
