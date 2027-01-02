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
#include "LauncherServices.h"
#include "FileSystem.h"
#include "java/JavaChecker.h"
#include "java/JavaUtils.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

JavaInstallList::JavaInstallList(QObject* parent) : BaseVersionList(parent)
{
    prevIgnoreSymlinks =
        LAUNCHER_SERVICES->settings()->get(u"IgnoreJavaSymlinks"_s).toBool();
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
        return m_loadTask;
    }
    return nullptr;
}

void JavaInstallList::load()
{
    if (m_status != Status::InProgress)
    {
        prevIgnoreSymlinks =
            LAUNCHER_SERVICES->settings()->get(u"IgnoreJavaSymlinks"_s).toBool();
        m_status = Status::InProgress;
        if (m_loadTask)
        {
            m_loadTask->deleteLater();
        }
        m_loadTask = new JavaListLoadTask(this);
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
        LAUNCHER_SERVICES->settings()->get(u"IgnoreJavaSymlinks"_s).toBool();
    const auto changed = ignore_symlinks != prevIgnoreSymlinks;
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
        std::static_pointer_cast<JavaInstall>(m_vlist[index.row()]);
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
        const auto best = std::static_pointer_cast<JavaInstall>(m_vlist[0]);
        best->recommended = true;
    }
    endResetModel();
    m_status = Status::Done;
    if (m_loadTask)
    {
        m_loadTask->deleteLater();
        m_loadTask = nullptr;
    }
}

static bool sortJavas(const BaseVersionPtr& left, const BaseVersionPtr& right)
{
    const auto java_left = std::static_pointer_cast<JavaInstall>(left);
    const auto java_right = std::static_pointer_cast<JavaInstall>(right);
    return java_left->compare(*java_right) < 0;
}

void JavaInstallList::sortVersions()
{
    std::sort(m_vlist.begin(), m_vlist.end(), sortJavas);
}

JavaListLoadTask::JavaListLoadTask(JavaInstallList* list)
    : Task(list), m_list(list)
{
}

void JavaListLoadTask::executeTask()
{
    setStatus(tr("Detecting Java installations"));

    const QList<QString> candidate_paths = JavaUtils::findJavaPaths();
    for (JavaChecker* checker : std::as_const(m_checkers))
    {
        checker->disconnect(this);
        checker->deleteLater();
    }
    m_checkers.clear();
    m_results.clear();
    m_finished_count = 0;

    qCDebug(lcJava) << "Probing the following Java paths: ";
    int id = 0;
    QSet<QString> found;
    const auto canonical =
        LAUNCHER_SERVICES->settings()->get(u"IgnoreJavaSymlinks"_s).toBool();

    for (const QString& candidate : std::as_const(candidate_paths))
    {
        const QString resolved = FS::resolveExecutable(candidate);
        if (resolved.isEmpty())
        {
            continue;
        }
        QString clean = canonical ? QFileInfo(resolved).canonicalFilePath()
                                  : QDir::cleanPath(resolved);
        if (clean.isEmpty())
        {
            clean = QDir::cleanPath(resolved);
        }
        if (found.contains(clean))
        {
            continue;
        }
        found.insert(clean);

        qCDebug(lcJava) << " " << clean;

        auto* checker = new JavaChecker(this);
        checker->m_path = clean;
        checker->m_id = id++;
        connect(checker, &JavaChecker::checkFinished, this,
                &JavaListLoadTask::onCheckerFinished);
        m_checkers.append(checker);
    }

    if (m_checkers.isEmpty())
    {
        QMetaObject::invokeMethod(this, &JavaListLoadTask::finishDetection,
                                  Qt::QueuedConnection);
        return;
    }

    m_results.resize(m_checkers.size());
    setProgress(0, m_checkers.size());
    for (JavaChecker* checker : std::as_const(m_checkers))
    {
        checker->performCheck();
    }
}

void JavaListLoadTask::onCheckerFinished(const JavaCheckResult& result)
{
    ++m_finished_count;
    setProgress(m_finished_count, m_checkers.size());

    if (result.id >= 0 && result.id < m_results.size())
    {
        m_results.replace(result.id, result);
    }

    if (m_finished_count == m_checkers.size())
    {
        finishDetection();
    }
}

void JavaListLoadTask::finishDetection()
{
    QList<BaseVersionPtr> versions;

    qCDebug(lcJava) << "Found the following valid Java installations:";
    for (const JavaCheckResult& result : std::as_const(m_results))
    {
        if (result.validity == JavaCheckResult::Validity::Valid)
        {
            JavaInstallPtr java_install(new JavaInstall());
            java_install->id = result.javaVersion;
            java_install->arch = result.realPlatform;
            java_install->path = result.path;
            versions.append(java_install);

            qCDebug(lcJava) << " " << java_install->id.toString()
                            << java_install->arch << java_install->path;
        }
    }

    if (m_list)
    {
        m_list->updateListData(versions);
    }
    emitSucceeded();
}

#include "moc_JavaInstallList.cpp"
