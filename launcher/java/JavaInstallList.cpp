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

#include <QDir>
#include "Logging.h"
#include <QSet>
#include <QString>
#include <QDebug>
#include <algorithm>
#include <memory>
#include <utility>

#include "java/JavaInstallList.h"
#include "Application.h"
#include "java/JavaChecker.h"
#include "java/JavaCheckerJob.h"
#include "java/JavaUtils.h"
#include "FileSystem.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

JavaInstallList::JavaInstallList(QObject* parent) : BaseVersionList(parent)
{
    prevIgnoreSymlinks =
        APPLICATION->settings()->get(u"IgnoreJavaSymlinks"_s).toBool();
}

Task* JavaInstallList::getLoadTask()
{
    load();
    return getCurrentTask();
}

Task* JavaInstallList::getCurrentTask() const
{
    if (m_status == Status::InProgress)
    {
        return m_loadTask.get();
    }
    return nullptr;
}

void JavaInstallList::load()
{
    if (m_status != Status::InProgress)
    {
        m_status = Status::InProgress;
        m_loadTask.reset(new JavaListLoadTask(this));
        m_loadTask->start();
    }
}

const BaseVersionPtr JavaInstallList::at(int i) const
{
    return m_vlist.at(i);
}

bool JavaInstallList::isLoaded()
{
    // reload the list if the ignore symlinks option has changed
    const auto ignore_symlinks =
        APPLICATION->settings()->get(u"IgnoreJavaSymlinks"_s).toBool();
    const auto changed = ignore_symlinks != prevIgnoreSymlinks;
    prevIgnoreSymlinks = ignore_symlinks;
    return m_status == JavaInstallList::Status::Done && !changed;
}

int JavaInstallList::count() const
{
    return m_vlist.count();
}

QVariant JavaInstallList::data(const QModelIndex& index, int role) const
{
    if (!index.isValid())
    {
        return QVariant();
    }

    if (index.row() < 0 || index.row() >= count())
    {
        return QVariant();
    }

    const auto version =
        std::dynamic_pointer_cast<JavaInstall>(m_vlist[index.row()]);
    switch (role)
    {
        case VersionPointerRole:
            return QVariant::fromValue(m_vlist[index.row()]);
        case VersionIdRole:
            return version->descriptor();
        case VersionRole:
            return version->id.toString();
        case RecommendedRole:
            return version->recommended;
        case PathRole:
            return version->path;
        case ArchitectureRole:
            return version->arch;
        default:
            return QVariant();
    }
}

BaseVersionList::RoleList JavaInstallList::providesRoles() const
{
    return {VersionPointerRole, VersionIdRole, VersionRole,
            RecommendedRole,    PathRole,      ArchitectureRole};
}

void JavaInstallList::updateListData(QList<BaseVersionPtr> versions)
{
    beginResetModel();
    m_vlist = versions;
    sortVersions();
    if (m_vlist.size())
    {
        const auto best = std::dynamic_pointer_cast<JavaInstall>(m_vlist[0]);
        best->recommended = true;
    }
    endResetModel();
    m_status = Status::Done;
    m_loadTask.reset();
}

static bool sortJavas(const BaseVersionPtr& left, const BaseVersionPtr& right)
{
    const auto java_left = std::dynamic_pointer_cast<JavaInstall>(left);
    const auto java_right = std::dynamic_pointer_cast<JavaInstall>(right);
    return java_left->compare(*java_right) < 0;
}

void JavaInstallList::sortVersions()
{
    std::sort(m_vlist.begin(), m_vlist.end(), sortJavas);
}

JavaListLoadTask::JavaListLoadTask(JavaInstallList* list) : Task()
{
    m_list = list;
}

JavaListLoadTask::~JavaListLoadTask()
{
}

void JavaListLoadTask::executeTask()
{
    setStatus(tr("Detecting Java installations"));

    JavaUtils java_utils;
    const QList<QString> candidate_paths = java_utils.FindJavaPaths();

    m_job.reset(new JavaCheckerJob(u"Java detection"_s));
    connect(m_job.get(), &Task::finished, this,
            &JavaListLoadTask::javaCheckerFinished);
    connect(m_job.get(), &Task::progress, this, &Task::setProgress);

    qCDebug(lcJava) << "Probing the following Java paths: ";
    int id = 0;
    QSet<QString> found;
    const auto canonical =
        APPLICATION->settings()->get(u"IgnoreJavaSymlinks"_s).toBool();

    for (const QString& candidate : std::as_const(candidate_paths))
    {
        const auto clean = canonical ? QDir(candidate).canonicalPath()
                                     : QDir::cleanPath(candidate);
        if (FS::resolveExecutable(candidate).isEmpty() || found.contains(clean))
        {
            continue;
        }
        found.insert(clean);

        qCDebug(lcJava) << " " << clean;

        auto candidate_checker = new JavaChecker();
        candidate_checker->m_path = clean;
        candidate_checker->m_id = id;
        m_job->addJavaCheckerAction(JavaCheckerPtr(candidate_checker));

        id++;
    }

    m_job->start();
}

void JavaListLoadTask::javaCheckerFinished()
{
    QList<JavaInstallPtr> candidates;
    const auto results = m_job->getResults();

    qCDebug(lcJava) << "Found the following valid Java installations:";
    for (const JavaCheckResult& result : std::as_const(results))
    {
        if (result.validity == JavaCheckResult::Validity::Valid)
        {
            JavaInstallPtr java_install(new JavaInstall());

            java_install->id = result.javaVersion;
            java_install->arch = result.realPlatform;
            java_install->path = result.path;
            candidates.append(java_install);

            qCDebug(lcJava) << " " << java_install->id.toString()
                            << java_install->arch << java_install->path;
        }
    }

    QList<BaseVersionPtr> versions;
    versions.reserve(candidates.size());
    for (const auto& java : std::as_const(candidates))
    {
        versions.append(java);
    }

    if (m_list)
    {
        m_list->updateListData(versions);
    }
    emitSucceeded();
}

#include "moc_JavaInstallList.cpp"
