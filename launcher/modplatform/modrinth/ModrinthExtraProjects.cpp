// SPDX-License-Identifier: GPL-3.0-only

#include "ModrinthExtraProjects.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QUrl>

#include <utility>

#include "modplatform/modrinth/ModrinthSource.h"

using namespace Qt::StringLiterals;

namespace
{
void stopExtraProjectsJob(NetJob::Ptr& job, QObject* receiver)
{
    if (job)
    {
        job->disconnect(receiver);
        if (job->isRunning())
        {
            job->abort();
        }
    }
    job.reset();
}

QStringList jsonStrings(const QJsonValue& value)
{
    QStringList strings;
    const auto array = value.toArray();
    for (const auto& item : array)
    {
        strings.append(item.toString());
    }
    return strings;
}
}  // namespace

ModrinthExtraProjects::ModrinthExtraProjects(QObject* parent) : QObject(parent)
{
}

ModrinthExtraProjects::~ModrinthExtraProjects()
{
    stop();
}

void ModrinthExtraProjects::stop()
{
    stopExtraProjectsJob(m_project_job, this);
    stopExtraProjectsJob(m_user_job, this);
    stopExtraProjectsJob(m_projects_job, this);
    m_project_response.clear();
    m_user_response.clear();
    m_projects_response.clear();
}

QString ModrinthExtraProjects::statusLabel(const QJsonObject& project)
{
    auto status = project.value(u"status"_s).toString();
    if (status.isEmpty() || status == "approved"_L1 || status == "archived"_L1)
    {
        return {};
    }
    if (status == "draft"_L1)
    {
        return tr("Draft");
    }
    if (status == "private"_L1)
    {
        return tr("Private");
    }
    if (status == "unlisted"_L1)
    {
        return tr("Unlisted");
    }
    return status;
}

void ModrinthExtraProjects::search(const ModrinthAPI& api, const QString& term,
                                   const Filter& filter)
{
    stop();

    m_api = api;
    m_term = term.trimmed();
    m_filter = filter;

    auto reference = m_api.projectReference(m_term);
    if (!reference.isEmpty())
    {
        m_project_job = m_api.getProject(reference, &m_project_response);
        connect(m_project_job.get(), &NetJob::finished, this,
                &ModrinthExtraProjects::onProjectLoaded);
        m_project_job->start();
    }

    // Without a token there are no projects of the user to find
    if (!Modrinth::tokenFor(QUrl(m_api.apiRoot() + u"/user"_s)).isEmpty())
    {
        m_user_job = m_api.getCurrentUser(&m_user_response);
        connect(m_user_job.get(), &NetJob::finished, this,
                &ModrinthExtraProjects::onUserLoaded);
        m_user_job->start();
    }
}

bool ModrinthExtraProjects::matchesFilter(const QJsonObject& project) const
{
    if (!m_filter.project_type.isEmpty() &&
        project.value(u"project_type"_s).toString() != m_filter.project_type)
    {
        return false;
    }
    if (!m_filter.minecraft_version.isEmpty() &&
        !jsonStrings(project.value(u"game_versions"_s))
             .contains(m_filter.minecraft_version))
    {
        return false;
    }
    if (m_filter.loaders.isEmpty())
    {
        return true;
    }

    const auto loaders = jsonStrings(project.value(u"loaders"_s));
    for (const auto& loader : loaders)
    {
        if (m_filter.loaders.contains(loader))
        {
            return true;
        }
    }
    return false;
}

bool ModrinthExtraProjects::matchesTerm(const QJsonObject& project) const
{
    if (m_term.isEmpty())
    {
        return true;
    }
    for (const auto field : {"title"_L1, "slug"_L1, "description"_L1, "id"_L1})
    {
        if (project.value(field).toString().contains(m_term,
                                                     Qt::CaseInsensitive))
        {
            return true;
        }
    }
    return false;
}

void ModrinthExtraProjects::onProjectLoaded()
{
    auto job = std::move(m_project_job);
    auto response = std::move(m_project_response);
    m_project_response.clear();
    if (!job || !job->wasSuccessful())
    {
        return;
    }

    // Asked for by name, so only its type has to match: its versions are
    // filtered when picking one. Labrinth only knows the type once a version
    // is processed, until then it's "project".
    auto project = QJsonDocument::fromJson(response).object();
    auto type = project.value(u"project_type"_s).toString();
    if (project.isEmpty() ||
        (!m_filter.project_type.isEmpty() && type != m_filter.project_type &&
         type != "project"_L1))
    {
        return;
    }
    Q_EMIT projectsFound({project});
}

void ModrinthExtraProjects::onUserLoaded()
{
    auto job = std::move(m_user_job);
    auto response = std::move(m_user_response);
    m_user_response.clear();
    if (!job || !job->wasSuccessful())
    {
        return;
    }

    auto user = QJsonDocument::fromJson(response).object();
    auto id = user.value(u"id"_s).toString();
    if (id.isEmpty())
    {
        return;
    }

    m_projects_job = m_api.getUserProjects(id, &m_projects_response);
    connect(m_projects_job.get(), &NetJob::finished, this,
            &ModrinthExtraProjects::onUserProjectsLoaded);
    m_projects_job->start();
}

void ModrinthExtraProjects::onUserProjectsLoaded()
{
    auto job = std::move(m_projects_job);
    auto response = std::move(m_projects_response);
    m_projects_response.clear();
    if (!job || !job->wasSuccessful())
    {
        return;
    }

    QList<QJsonObject> found;
    const auto projects = QJsonDocument::fromJson(response).array();
    for (const auto& value : projects)
    {
        auto project = value.toObject();
        // Public ones are in the search already
        if (!statusLabel(project).isEmpty() && matchesFilter(project) &&
            matchesTerm(project))
        {
            found.append(project);
        }
    }

    if (!found.isEmpty())
    {
        Q_EMIT projectsFound(found);
    }
}

#include "moc_ModrinthExtraProjects.cpp"
