// SPDX-License-Identifier: GPL-3.0-only

#include "ResolveDependenciesTask.h"
#include "Logging.h"

#include <QByteArray>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <utility>

#include "Application.h"
#include "Json.h"
#include "Result.h"
#include "Version.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/mod/Mod.h"
#include "modplatform/flame/FlameAPI.h"
#include "modplatform/flame/FlameModIndex.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthPackIndex.h"

using namespace Qt::StringLiterals;

namespace
{
// Mods needing mods needing mods... stop somewhere, in case of a loop the
// known projects don't catch
constexpr int g_max_dependency_depth = 10;
constexpr int g_max_dependencies = 100;

Result<> loadDependencyProject(bool is_flame, const Modrinth::Source& source,
                               const QJsonDocument& doc,
                               ModPlatform::IndexedPack& pack)
{
    if (is_flame)
    {
        auto doc_object_res = Json::requireObject(doc);
        if (!doc_object_res)
        {
            return Unexpected(std::move(doc_object_res).error());
        }
        auto project_object_res =
            Json::requireObject(doc_object_res.value(), "data");
        if (!project_object_res)
        {
            return Unexpected(std::move(project_object_res).error());
        }
        return FlameMod::loadIndexedPack(pack, project_object_res.value());
    }

    auto project_object_res = Json::requireObject(doc);
    if (!project_object_res)
    {
        return Unexpected(std::move(project_object_res).error());
    }
    const ModrinthAPI api(source);
    return Modrinth::loadIndexedPack(pack, project_object_res.value(),
                                     ModAPI::Mod, &api);
}

Result<> loadDependencyVersions(bool is_flame, const QJsonDocument& doc,
                                ModPlatform::IndexedPack& pack,
                                MinecraftInstance* instance)
{
    if (is_flame)
    {
        auto doc_object_res = Json::requireObject(doc);
        if (!doc_object_res)
        {
            return Unexpected(std::move(doc_object_res).error());
        }
        auto versions_res = Json::requireArray(doc_object_res.value(), "data");
        if (!versions_res)
        {
            return Unexpected(std::move(versions_res).error());
        }
        return FlameMod::loadIndexedPackVersions(pack, versions_res.value(),
                                                 instance);
    }

    auto versions_res = Json::requireArray(doc);
    if (!versions_res)
    {
        return Unexpected(std::move(versions_res).error());
    }
    return Modrinth::loadIndexedPackVersions(pack, versions_res.value(),
                                             instance);
}
}  // namespace

ResolveDependenciesTask::ResolveDependenciesTask(QList<Selected> selected,
                                                 MinecraftInstance* instance,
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
                u"<br>"_s + dependency.reason.toHtmlEscaped() + u"<br>"_s;
        if (!dependency.url.isEmpty())
        {
            text += u"<a href=\"%1\">%1</a><br>"_s
                        .arg(dependency.url.toHtmlEscaped());
        }
        text += u"<br>"_s;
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
    return u"%1 %2 %3"_s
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

    auto* instance = qobject_cast<MinecraftInstance*>(m_instance.data());
    if (!instance)
    {
        emitSucceeded();
        return;
    }
    const auto profile = instance->getPackProfile();
    m_minecraft_version = profile->getComponentVersion(u"net.minecraft"_s);
    m_loaders = profile->getModLoaders();

    for (auto* mod : std::as_const(m_installed))
    {
        const auto metadata = mod->metadata();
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
        if (const auto configured = Modrinth::findSource(selected.pack.apiUrl))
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
        if (dependency.external_source == "modrinth"_L1)
        {
            return Target{ModPlatform::Provider::MODRINTH, Modrinth::Source{},
                          dependency.external_id, dependency.external_version};
        }
        if (dependency.external_source == "curseforge"_L1)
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
                               ? u"CurseForge"_s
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
        const QString key =
            projectKey(target->provider, target->source.api_url,
                       target->project.isEmpty() ? u"version:"_s + target->version
                                                 : target->project);
        if (m_known.contains(key))
        {
            continue;
        }
        m_known.insert(key);

        if (pending.depth > g_max_dependency_depth ||
            m_resolved.size() >= g_max_dependencies)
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
            const ModrinthAPI api(m_active_target.source);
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
        const FlameAPI api;
        startJob(api.getProject(m_active_target.project, &m_response),
                 &ResolveDependenciesTask::onProjectFetched);
    }
    else
    {
        const ModrinthAPI api(m_active_target.source);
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
        const FlameAPI api;
        startJob(api.getVersions(std::move(args), &m_response),
                 &ResolveDependenciesTask::onVersionsFetched);
    }
    else
    {
        const ModrinthAPI api(m_active_target.source);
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

bool ResolveDependenciesTask::takeSucceededJob(const QString& error)
{
    const auto job = std::move(m_current_job);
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
        finishCurrent(error);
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

    auto version_object_res =
        Json::requireObject(QJsonDocument::fromJson(m_response));
    if (!version_object_res)
    {
        qCWarning(lcModPlatform) << "Couldn't read a dependency from"
                                 << platform << ":"
                                 << version_object_res.error();
        finishCurrent(tr("%1 returned an invalid response.").arg(platform));
        return;
    }

    auto version_res =
        Modrinth::loadIndexedPackVersion(version_object_res.value());
    if (!version_res)
    {
        qCWarning(lcModPlatform) << "Couldn't read a dependency from"
                                 << platform << ":" << version_res.error();
        finishCurrent(tr("%1 returned an invalid response.").arg(platform));
        return;
    }
    m_active_version = std::move(version_res).value();

    if (m_active_version.downloadUrl.isEmpty())
    {
        finishCurrent(tr("The required version has no downloadable file."));
        return;
    }

    const auto project = m_active_version.addonId.toString();
    if (m_active_target.project.isEmpty())
    {
        const auto pack_key = projectKey(
            m_active_target.provider, m_active_target.source.api_url, project);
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
    const auto doc = QJsonDocument::fromJson(m_response);
    const auto load_res = loadDependencyProject(
        is_flame, m_active_target.source, doc, m_active_pack);
    if (!load_res)
    {
        qCWarning(lcModPlatform) << "Couldn't read a dependency from"
                                 << platform << ":" << load_res.error();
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
    const auto doc = QJsonDocument::fromJson(m_response);
    const auto load_res =
        loadDependencyVersions(is_flame, doc, m_active_pack, m_instance.data());
    if (!load_res)
    {
        qCWarning(lcModPlatform) << "Couldn't read a dependency from"
                                 << platform << ":" << load_res.error();
        finishCurrent(tr("%1 returned an invalid response.").arg(platform));
        return;
    }

    if (is_flame)
    {
        bool blocked = false;
        for (const auto& candidate : std::as_const(m_active_pack.versions))
        {
            // The request can only filter by one loader, so check them here too
            if (!candidate.mcVersion.contains(m_minecraft_version) ||
                !FlameAPI::supportsLoaders(candidate, m_loaders))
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

    qCDebug(lcModPlatform) << "Found dependency" << m_active_pack.name << "of"
             << m_active_pending.required_by;
    m_resolved.append(
        {m_active_pack, m_active_version, m_active_pending.required_by});
    queueDependencies(m_active_version, m_active_target.provider,
                      m_active_target.source, m_active_pack.name,
                      m_active_pending.depth + 1);
    processNext();
}

void ResolveDependenciesTask::startJob(
    NetJob::Ptr job, void (ResolveDependenciesTask::*callback)())
{
    m_response.clear();
    m_current_job = std::move(job);
    connect(m_current_job.get(), &Task::finished, this, callback);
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

    const auto loaders = ModrinthAPI::getModLoaderStrings(m_loaders);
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
