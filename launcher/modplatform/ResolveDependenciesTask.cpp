// SPDX-License-Identifier: GPL-3.0-only

#include "ResolveDependenciesTask.h"

#include <QByteArray>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <utility>

#include "Application.h"
#include "Json.h"
#include "Version.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/mod/Mod.h"
#include "modplatform/flame/FlameAPI.h"
#include "modplatform/flame/FlameModIndex.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthPackIndex.h"

namespace
{
// Mods needing mods needing mods... stop somewhere, in case of a loop the
// known projects don't catch
constexpr int max_dependency_depth = 10;
constexpr int max_dependencies = 100;
}  // namespace

ResolveDependenciesTask::ResolveDependenciesTask(QList<Selected> selected,
                                                 BaseInstance* instance,
                                                 QList<Mod*> installed)
    : Task(nullptr),
      m_selected(std::move(selected)),
      m_instance(instance),
      m_installed(std::move(installed))
{
}

ResolveDependenciesTask::~ResolveDependenciesTask()
{
    if (m_current_job)
    {
        disconnect(m_current_job.get(), nullptr, this, nullptr);
        m_current_job->abort();
    }
}

QString ResolveDependenciesTask::unresolvedText() const
{
    QString text;
    for (const auto& dependency : m_unresolved)
    {
        text += tr("%1 (required by %2)")
                    .arg(dependency.name.toHtmlEscaped(),
                         dependency.required_by.toHtmlEscaped()) +
                "<br>" + dependency.reason.toHtmlEscaped() + "<br>";
        if (!dependency.url.isEmpty())
        {
            text += QString("<a href=\"%1\">%1</a><br>")
                        .arg(dependency.url.toHtmlEscaped());
        }
        text += "<br>";
    }
    return text;
}

bool ResolveDependenciesTask::abort()
{
    if (!isRunning())
    {
        return true;
    }

    bool aborted = true;
    if (m_current_job)
    {
        auto job = std::move(m_current_job);
        disconnect(job.get(), nullptr, this, nullptr);
        aborted = job->abort();
    }
    m_pending.clear();
    m_response.clear();

    if (aborted)
    {
        emitAborted();
    }
    else
    {
        emitFailed(tr("Failed to abort task."));
    }
    return aborted;
}

QString ResolveDependenciesTask::projectKey(ModPlatform::Provider provider,
                                            const QString& source,
                                            const QString& project)
{
    return QString("%1 %2 %3")
        .arg(QString::number(static_cast<int>(provider)), source, project);
}

void ResolveDependenciesTask::executeTask()
{
    m_current_job.reset();
    m_pending.clear();
    m_known.clear();
    m_resolved.clear();
    m_unresolved.clear();
    m_response.clear();
    m_processed_count = 0;

    setStatus(tr("Resolving dependencies"));
    setProgress(0, 0);

    auto* instance = dynamic_cast<MinecraftInstance*>(m_instance.data());
    if (!instance)
    {
        emitSucceeded();
        return;
    }
    auto profile = instance->getPackProfile();
    m_minecraft_version = profile->getComponentVersion("net.minecraft");
    m_loaders = profile->getModLoaders();

    for (auto* mod : std::as_const(m_installed))
    {
        auto metadata = mod->metadata();
        if (metadata)
        {
            m_known.insert(projectKey(metadata->provider, metadata->api_url,
                                      metadata->project_id.toString()));
        }
    }
    for (const auto& selected : std::as_const(m_selected))
    {
        m_known.insert(projectKey(selected.pack.provider, selected.pack.apiUrl,
                                  selected.pack.addonId.toString()));
    }

    for (const auto& selected : std::as_const(m_selected))
    {
        // Even if the source was removed in the meantime, its URL is enough
        // to ask it
        Modrinth::Source source;
        source.api_url = selected.pack.apiUrl;
        if (auto configured = Modrinth::findSource(selected.pack.apiUrl))
        {
            source = *configured;
        }
        queueDependencies(selected.version, selected.pack.provider, source,
                          selected.pack.name, 1);
    }

    processNext();
}

void ResolveDependenciesTask::queueDependencies(
    const ModPlatform::IndexedVersion& version, ModPlatform::Provider provider,
    const Modrinth::Source& source, const QString& parent, int depth)
{
    for (const auto& dependency : version.dependencies)
    {
        m_pending.append({dependency, provider, source, parent, depth});
    }
}

void ResolveDependenciesTask::addUnresolved(const Pending& pending,
                                            const QString& reason)
{
    const auto& dependency = pending.dependency;

    auto name = dependency.name;
    if (name.isEmpty())
    {
        name = dependency.addonId.toString();
    }
    if (name.isEmpty())
    {
        name = dependency.external_id;
    }
    if (name.isEmpty())
    {
        name = tr("Unknown dependency");
    }

    m_unresolved.append({name, dependency.url, pending.required_by, reason});
}

std::optional<ResolveDependenciesTask::Target>
ResolveDependenciesTask::findTarget(const Pending& pending)
{
    const auto& dependency = pending.dependency;

    // A Modrinth-compatible source saying the dependency is somewhere else.
    // Following it is fine, unlike looking IDs up on another source.
    if (!dependency.external_source.isEmpty())
    {
        if (dependency.external_id.isEmpty())
        {
            addUnresolved(pending,
                          tr("No %1 project is specified for this dependency.")
                              .arg(dependency.external_source));
            return {};
        }
        if (dependency.external_source == "modrinth")
        {
            return Target{ModPlatform::Provider::MODRINTH, Modrinth::Source{},
                          dependency.external_id, dependency.external_version};
        }
        if (dependency.external_source == "curseforge")
        {
            if (!(APPLICATION->capabilities() & Application::SupportsFlame))
            {
                addUnresolved(
                    pending,
                    tr("Downloading from CurseForge requires an API key."));
                return {};
            }
            return Target{
                ModPlatform::Provider::FLAME, {}, dependency.external_id, {}};
        }

        addUnresolved(pending, tr("Dependencies from %1 are not supported.")
                                   .arg(dependency.external_source));
        return {};
    }

    if (!dependency.addonId.toString().isEmpty() ||
        !dependency.version.isEmpty())
    {
        return Target{pending.provider, pending.source,
                      dependency.addonId.toString(), dependency.version};
    }

    addUnresolved(pending,
                  tr("This dependency is not hosted on %1.")
                      .arg(pending.provider == ModPlatform::Provider::FLAME
                               ? QString("CurseForge")
                               : pending.source.displayName()));
    return {};
}

void ResolveDependenciesTask::processNext()
{
    while (!m_pending.isEmpty())
    {
        auto pending = m_pending.takeFirst();
        if (pending.dependency.type != ModPlatform::DependencyType::Required)
        {
            continue;
        }

        auto target = findTarget(pending);
        if (!target)
        {
            continue;
        }

        // Dependencies naming only a version only tell their project once
        // looked up
        auto key =
            projectKey(target->provider, target->source.api_url,
                       target->project.isEmpty() ? "version:" + target->version
                                                 : target->project);
        if (m_known.contains(key))
        {
            continue;
        }
        m_known.insert(key);

        if (pending.depth > max_dependency_depth ||
            m_resolved.size() >= max_dependencies)
        {
            addUnresolved(pending,
                          tr("Too many nested dependencies to resolve."));
            continue;
        }

        m_active_pending = std::move(pending);
        m_active_target = std::move(*target);
        m_active_pack = {};
        m_active_version = {};

        setStatus(tr("Resolving dependencies"));
        const int total = m_processed_count + m_pending.size() + 1;
        setProgressFormat(QStringLiteral("%1 / %2").arg(
            QString::number(m_processed_count), QString::number(total)));
        setProgress(m_processed_count, total);

        if (m_active_target.provider == ModPlatform::Provider::MODRINTH &&
            !m_active_target.version.isEmpty())
        {
            ModrinthAPI api(m_active_target.source);
            startJob(api.getVersion(m_active_target.version, &m_response),
                     &ResolveDependenciesTask::onVersionFetched);
            return;
        }

        fetchProject();
        return;
    }

    if (m_processed_count > 0)
    {
        setProgress(m_processed_count, m_processed_count);
    }
    emitSucceeded();
}

void ResolveDependenciesTask::fetchProject()
{
    if (m_active_target.provider == ModPlatform::Provider::FLAME)
    {
        FlameAPI api;
        startJob(api.getProject(m_active_target.project, &m_response),
                 &ResolveDependenciesTask::onProjectFetched);
    }
    else
    {
        ModrinthAPI api(m_active_target.source);
        startJob(api.getProject(m_active_target.project, &m_response),
                 &ResolveDependenciesTask::onProjectFetched);
    }
}

void ResolveDependenciesTask::fetchVersions()
{
    ModAPI::VersionSearchArgs args{m_active_target.project,
                                   {Version(m_minecraft_version)},
                                   m_loaders,
                                   ModAPI::Mod};
    if (m_active_target.provider == ModPlatform::Provider::FLAME)
    {
        FlameAPI api;
        startJob(api.getVersions(std::move(args), &m_response),
                 &ResolveDependenciesTask::onVersionsFetched);
    }
    else
    {
        ModrinthAPI api(m_active_target.source);
        startJob(api.getVersions(std::move(args), &m_response),
                 &ResolveDependenciesTask::onVersionsFetched);
    }
}

QString ResolveDependenciesTask::activePlatform() const
{
    return m_active_target.provider == ModPlatform::Provider::FLAME
               ? QStringLiteral("CurseForge")
               : m_active_target.source.displayName();
}

bool ResolveDependenciesTask::takeSucceededJob(const QString& failureMessage)
{
    auto job = std::move(m_current_job);
    if (!isRunning())
    {
        return false;
    }
    if (job && job->getState() == Task::State::AbortedByUser)
    {
        emitAborted();
        return false;
    }
    if (!job || !job->wasSuccessful())
    {
        finishCurrent(failureMessage);
        return false;
    }
    return true;
}

void ResolveDependenciesTask::onVersionFetched()
{
    const auto platform = activePlatform();
    if (!takeSucceededJob(
            tr("Failed to fetch the required version from %1.").arg(platform)))
    {
        return;
    }

    try
    {
        auto obj = Json::requireObject(QJsonDocument::fromJson(m_response));
        m_active_version = Modrinth::loadIndexedPackVersion(obj);
    }
    catch (const Json::JsonException& e)
    {
        qWarning() << "Couldn't read a dependency from" << platform << ":"
                   << e.cause();
        finishCurrent(tr("%1 returned an invalid response.").arg(platform));
        return;
    }

    if (m_active_version.downloadUrl.isEmpty())
    {
        finishCurrent(tr("The required version has no downloadable file."));
        return;
    }

    const auto project = m_active_version.addonId.toString();
    if (m_active_target.project.isEmpty())
    {
        auto pack_key = projectKey(m_active_target.provider,
                                   m_active_target.source.api_url, project);
        if (m_known.contains(pack_key))
        {
            processNext();
            return;
        }
        m_known.insert(pack_key);
    }
    m_active_target.project = project;

    fetchProject();
}

void ResolveDependenciesTask::onProjectFetched()
{
    const auto platform = activePlatform();
    if (!takeSucceededJob(tr("The project was not found on %1.").arg(platform)))
    {
        return;
    }

    const bool is_flame =
        m_active_target.provider == ModPlatform::Provider::FLAME;
    try
    {
        auto doc = QJsonDocument::fromJson(m_response);
        if (is_flame)
        {
            auto project_obj =
                Json::requireObject(Json::requireObject(doc), "data");
            FlameMod::loadIndexedPack(m_active_pack, project_obj);
        }
        else
        {
            ModrinthAPI api(m_active_target.source);
            auto project_obj = Json::requireObject(doc);
            Modrinth::loadIndexedPack(m_active_pack, project_obj, ModAPI::Mod,
                                      &api);
        }
    }
    catch (const Json::JsonException& e)
    {
        qWarning() << "Couldn't read a dependency from" << platform << ":"
                   << e.cause();
        finishCurrent(tr("%1 returned an invalid response.").arg(platform));
        return;
    }

    if (!is_flame && !m_active_target.version.isEmpty())
    {
        finishCurrent({});
        return;
    }

    fetchVersions();
}

void ResolveDependenciesTask::onVersionsFetched()
{
    const auto platform = activePlatform();
    if (!takeSucceededJob(tr("Failed to fetch the project's versions from %1.")
                              .arg(platform)))
    {
        return;
    }

    const bool is_flame =
        m_active_target.provider == ModPlatform::Provider::FLAME;
    try
    {
        auto doc = QJsonDocument::fromJson(m_response);
        if (is_flame)
        {
            auto versions =
                Json::requireArray(Json::requireObject(doc), "data");
            FlameMod::loadIndexedPackVersions(m_active_pack, versions,
                                              APPLICATION->network(),
                                              m_instance.data());
        }
        else
        {
            auto versions = Json::requireArray(doc);
            Modrinth::loadIndexedPackVersions(m_active_pack, versions,
                                              APPLICATION->network(),
                                              m_instance.data());
        }
    }
    catch (const Json::JsonException& e)
    {
        qWarning() << "Couldn't read a dependency from" << platform << ":"
                   << e.cause();
        finishCurrent(tr("%1 returned an invalid response.").arg(platform));
        return;
    }

    if (is_flame)
    {
        bool blocked = false;
        for (const auto& candidate : std::as_const(m_active_pack.versions))
        {
            if (!candidate.mcVersion.contains(m_minecraft_version))
            {
                continue;
            }
            // Its author doesn't allow other launchers to download it
            if (candidate.downloadUrl.isEmpty())
            {
                blocked = true;
                continue;
            }
            m_active_version = candidate;
            finishCurrent({});
            return;
        }

        if (blocked)
        {
            finishCurrent(
                tr("The author has disabled downloads from "
                   "third-party launchers."));
            return;
        }
    }
    else
    {
        // Newest first
        for (const auto& candidate : std::as_const(m_active_pack.versions))
        {
            if (isCompatible(candidate))
            {
                m_active_version = candidate;
                finishCurrent({});
                return;
            }
        }
    }

    finishCurrent(tr("No version is compatible with Minecraft %1 and this "
                     "instance's mod loader.")
                      .arg(m_minecraft_version));
}

void ResolveDependenciesTask::finishCurrent(const QString& error)
{
    ++m_processed_count;
    if (!error.isEmpty())
    {
        if (m_active_pending.dependency.name.isEmpty() &&
            !m_active_pack.name.isEmpty())
        {
            m_active_pending.dependency.name = m_active_pack.name;
        }
        addUnresolved(m_active_pending, error);
        processNext();
        return;
    }

    qDebug() << "Found dependency" << m_active_pack.name << "of"
             << m_active_pending.required_by;
    m_resolved.append(
        {m_active_pack, m_active_version, m_active_pending.required_by});
    queueDependencies(m_active_version, m_active_target.provider,
                      m_active_target.source, m_active_pack.name,
                      m_active_pending.depth + 1);
    processNext();
}

void ResolveDependenciesTask::startJob(
    NetJob::Ptr job, void (ResolveDependenciesTask::*onFinished)())
{
    m_response.clear();
    m_current_job = std::move(job);
    connect(m_current_job.get(), &Task::finished, this, onFinished);
    connect(m_current_job.get(), &Task::details, this, &Task::details);
    m_current_job->start();
}

bool ResolveDependenciesTask::isCompatible(
    const ModPlatform::IndexedVersion& version) const
{
    if (!version.mcVersion.contains(m_minecraft_version) ||
        version.downloadUrl.isEmpty())
    {
        return false;
    }

    auto loaders = ModrinthAPI::getModLoaderStrings(m_loaders);
    for (const auto& loader : version.loaders)
    {
        if (loaders.contains(loader))
        {
            return true;
        }
    }
    return false;
}

#include "moc_ResolveDependenciesTask.cpp"
