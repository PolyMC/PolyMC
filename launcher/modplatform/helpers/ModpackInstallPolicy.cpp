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
#include <QDirIterator>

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

EnsureFlameKeyTask::~EnsureFlameKeyTask() = default;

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

QStringList collectBundledMods(const QString& gameroot)
{
    QStringList untrusted;
    const QDir mc_dir(gameroot);
    const QString mods_path = FS::pathCombine(gameroot, u"mods"_s);
    if (!QDir(mods_path).exists())
    {
        return untrusted;
    }

    QDirIterator it(mods_path, QDir::Files | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
    {
        const QString file_path = it.next();
        untrusted.append(mc_dir.relativeFilePath(file_path));
    }
    untrusted.sort();
    return untrusted;
}

}  // namespace ModPlatform

#include "moc_ModpackInstallPolicy.cpp"
