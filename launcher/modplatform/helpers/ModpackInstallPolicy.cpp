// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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
 */

#include "ModpackInstallPolicy.h"

#include "Application.h"
#include "BuildConfig.h"
#include "FileSystem.h"
#include "net/FetchFlameAPIKey.h"
#include "settings/SettingsObject.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <array>
#include <utility>

using namespace Qt::StringLiterals;

namespace ModPlatform
{

FlameKeyStatus checkHeadlessFlameKey(const QString& existing_key,
                                     const QString& fetch_url,
                                     bool fetch_consent) noexcept
{
    if (!existing_key.isEmpty())
    {
        return FlameKeyStatus::Available;
    }
    if (fetch_url.isEmpty())
    {
        return FlameKeyStatus::Unavailable;
    }
    return fetch_consent ? FlameKeyStatus::ShouldFetch
                         : FlameKeyStatus::ConsentRequired;
}

QString curseForgeKeyNotice()
{
    return QCoreApplication::translate(
        "ModpackInstallPolicy",
        "Using this key technically breaks Curseforge's Terms of "
        "Service, but this distribution of PolyMC "
        "does not come with a Curseforge API key by default, so "
        "without this key or another valid API key, "
        "which you can always change in the settings, you won't be "
        "able to download Curseforge modpacks.");
}

ModpackActionRequired makeCurseForgeKeyRequiredAction()
{
    ModpackActionRequired action;
    action.kind = ActionRequiredKind::CurseForgeKeyRequired;
    action.message =
        QCoreApplication::translate(
            "ModpackInstallPolicy",
            "No CurseForge API key is configured. PolyMC can try to fetch the "
            "Official Curseforge Launcher's API Key. ") +
        curseForgeKeyNotice();
    return action;
}

EnsureFlameKeyTask::EnsureFlameKeyTask(Application* app, bool fetch_consent,
                                       QObject* parent)
    : EnsureFlameKeyTask(app, fetch_consent,
                         QUrl(BuildConfig.FLAME_API_KEY_API_URL), parent)
{
}

EnsureFlameKeyTask::EnsureFlameKeyTask(Application* app, bool fetch_consent,
                                       QUrl fetch_url, QObject* parent)
    : Task(parent),
      m_app(app),
      m_fetch_consent(fetch_consent),
      m_fetch_url(std::move(fetch_url))
{
}

EnsureFlameKeyTask::~EnsureFlameKeyTask()
{
    if (m_fetch_task)
    {
        m_fetch_task->disconnect(this);
        if (m_fetch_task->isRunning())
        {
            m_fetch_task->abort();
        }
    }
}

bool EnsureFlameKeyTask::abort()
{
    if (m_fetch_task && m_fetch_task->isRunning())
    {
        return m_fetch_task->abort();
    }
    return Task::abort();
}

void EnsureFlameKeyTask::executeTask()
{
    setAbortable(true);

    const QString existing_key = m_app ? m_app->getFlameAPIKey() : QString();
    switch (checkHeadlessFlameKey(existing_key, m_fetch_url.toString(),
                                  m_fetch_consent))
    {
        case FlameKeyStatus::Available:
            emitSucceeded();
            return;
        case FlameKeyStatus::ConsentRequired:
            m_action_required = makeCurseForgeKeyRequiredAction();
            emitFailed(m_action_required.message);
            return;
        case FlameKeyStatus::Unavailable:
            m_auth_error = true;
            emitFailed(tr("No CurseForge API key is configured."));
            return;
        case FlameKeyStatus::ShouldFetch:
            break;
    }

    if (!m_app)
    {
        m_auth_error = true;
        emitFailed(tr("Launcher application is unavailable to fetch "
                      "CurseForge API key."));
        return;
    }

    setStatus(tr("Fetching CurseForge API key"));
    m_fetch_task.reset(new FetchFlameAPIKey(m_fetch_url));
    m_fetch_task->setNetwork(m_app->network());
    connect(m_fetch_task.get(), &Task::finished, this,
            &EnsureFlameKeyTask::onFetchFinished);
    m_fetch_task->start();
}

void EnsureFlameKeyTask::onFetchFinished()
{
    auto* task = m_fetch_task.release();
    if (task)
    {
        task->disconnect(this);
        task->deleteLater();
    }
    if (!isRunning())
    {
        return;
    }
    if (task && task->getState() == Task::State::AbortedByUser)
    {
        emitAborted();
        return;
    }

    if (!task || !task->wasSuccessful())
    {
        const int status = task ? task->httpStatusCode() : 0;
        const QString reason = (task && !task->failReason().isEmpty())
                                   ? task->failReason()
                                   : tr("Unknown error.");
        if (status == 401 || status == 403)
        {
            m_auth_error = true;
        }
        else
        {
            m_network_error = true;
        }
        emitFailed(tr("Failed to fetch CurseForge API key: %1").arg(reason));
        return;
    }

    if (task->m_result.isEmpty())
    {
        m_auth_error = true;
        emitFailed(tr("No CurseForge API key is available."));
        return;
    }

    if (m_app && m_app->settings())
    {
        m_app->settings()->set(u"FlameKeyOverride"_s, task->m_result);
        m_app->settings()->set(u"FlameKeyShouldBeFetchedOnStartup"_s, false);
        m_app->updateCapabilities();
    }
    emitSucceeded();
}

namespace
{

void collectFilesInModSubdir(const QDir& base_dir, const QString& subdir_path,
                             QStringList& out)
{
    const QFileInfo root_info(subdir_path);
    if (root_info.isSymLink() || root_info.isJunction())
    {
        out.append(base_dir.relativeFilePath(subdir_path));
        return;
    }
    if (!root_info.exists())
    {
        return;
    }
    if (!root_info.isDir())
    {
        out.append(base_dir.relativeFilePath(subdir_path));
        return;
    }

    QStringList pending = {subdir_path};
    while (!pending.isEmpty())
    {
        const QString dir_path = pending.takeLast();
        const QDir dir(dir_path);
        const QFileInfoList entries = dir.entryInfoList(
            QDir::AllEntries | QDir::Hidden | QDir::System |
            QDir::NoDotAndDotDot);
        for (const QFileInfo& entry : entries)
        {
            const QString child_path =
                FS::pathCombine(dir_path, entry.fileName());
            const bool is_link = entry.isSymLink() || entry.isJunction();
            if (!is_link && entry.isDir())
            {
                pending.append(child_path);
                continue;
            }
            out.append(base_dir.relativeFilePath(child_path));
        }
    }
}

void scanStagingGameDir(const QString& staging_path, const QString& dir_name,
                        bool prefix_with_dir, QStringList& seen_dirs,
                        QStringList& out)
{
    if (dir_name.isEmpty())
    {
        return;
    }
    const QString candidate = FS::pathCombine(staging_path, dir_name);
    const QFileInfo candidate_info(candidate);
    if (candidate_info.isSymLink() || candidate_info.isJunction())
    {
        out.append(dir_name);
        return;
    }
    if (!candidate_info.exists())
    {
        return;
    }
    const QString key = candidate_info.canonicalFilePath().isEmpty()
                            ? QDir::cleanPath(candidate_info.absoluteFilePath())
                            : candidate_info.canonicalFilePath();
    if (seen_dirs.contains(key))
    {
        return;
    }
    seen_dirs.append(key);

    const QStringList mods = collectBundledMods(candidate);
    for (const QString& rel : mods)
    {
        out.append(prefix_with_dir ? (dir_name + u'/' + rel) : rel);
    }
}

}  // namespace

QStringList collectBundledMods(const QString& gameroot)
{
    QStringList untrusted;
    const QDir mc_dir(gameroot);
    constexpr std::array<QLatin1StringView, 3> k_mod_dirs = {
        "mods"_L1,
        "jarmods"_L1,
        "coremods"_L1,
    };
    for (const QLatin1StringView dir_name : k_mod_dirs)
    {
        collectFilesInModSubdir(
            mc_dir, FS::pathCombine(gameroot, QString(dir_name)), untrusted);
    }
    untrusted.sort();
    untrusted.removeDuplicates();
    return untrusted;
}

QStringList collectBundledModsInStaging(const QString& staging_path,
                                        const QString& primary_game_dir)
{
    QStringList untrusted;
    QStringList seen_dirs;

    scanStagingGameDir(staging_path, primary_game_dir, false, seen_dirs,
                       untrusted);
    if (primary_game_dir != ".minecraft"_L1)
    {
        scanStagingGameDir(staging_path, u".minecraft"_s, true, seen_dirs,
                           untrusted);
    }
    if (primary_game_dir != "minecraft"_L1)
    {
        scanStagingGameDir(staging_path, u"minecraft"_s, true, seen_dirs,
                           untrusted);
    }

    // Instance-root jarmods/, patches/, and libraries/ can also inject code
    // onto the JVM classpath or modify components when merged into an instance.
    const QDir staging_dir(staging_path);
    constexpr std::array<QLatin1StringView, 3> k_instance_root_code_dirs = {
        "jarmods"_L1,
        "patches"_L1,
        "libraries"_L1,
    };
    for (const QLatin1StringView dir_name : k_instance_root_code_dirs)
    {
        collectFilesInModSubdir(
            staging_dir, FS::pathCombine(staging_path, QString(dir_name)),
            untrusted);
    }

    untrusted.sort();
    untrusted.removeDuplicates();
    return untrusted;
}

}  // namespace ModPlatform

#include "moc_ModpackInstallPolicy.cpp"
