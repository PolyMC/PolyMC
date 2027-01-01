// SPDX-License-Identifier: GPL-3.0-only

#include "ResolveDependenciesTask.h"
#include "Logging.h"

#include <QByteArray>
#include <QCoreApplication>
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
#include "modplatform/ContentUtils.h"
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

[[nodiscard]] Result<> parseVersionsPayload(const QJsonDocument& doc,
                                            bool flame,
                                            ModPlatform::IndexedPack& pack,
                                            MinecraftInstance* instance)
{
    if (flame)
    {
        PTRY_VAR(const auto doc_object, Json::requireObject(doc));
        PTRY_VAR(auto versions, Json::requireArray(doc_object, "data"));
        return FlameMod::loadIndexedPackVersions(pack, versions, instance);
    }

    PTRY_VAR(const auto versions, Json::requireArray(doc));
    return Modrinth::loadIndexedPackVersions(pack, versions, instance);
}

[[nodiscard]] Result<> parsePackPayload(const QJsonDocument& doc, bool flame,
                                        const Modrinth::Source& source,
                                        ModPlatform::IndexedPack& pack)
{
    if (flame)
    {
        PTRY_VAR(const auto doc_object, Json::requireObject(doc));
        PTRY_VAR(auto project_object, Json::requireObject(doc_object, "data"));
        return FlameMod::loadIndexedPack(pack, project_object);
    }

    PTRY_VAR(const auto project_object, Json::requireObject(doc));
    const ModrinthAPI api(source);
    return Modrinth::loadIndexedPack(pack, project_object, ModAPI::Mod, &api);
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

void ResolveDependenciesTask::setTarget(QString mc_version,
                                        ModPlatform::ModLoaderTypes loaders)
{
    m_target_mc_version = std::move(mc_version);
    m_target_loaders = loaders;
    m_has_target_override = true;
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
    m_processed_count = 0;

    setStatus(tr("Resolving dependencies"));
    setProgress(0, 0);

    auto* instance = m_instance.data();
    if (!m_has_target_override && !instance)
    {
        emitSucceeded();
        return;
    }
    if (m_has_target_override)
    {
        m_minecraft_version =
            !m_target_mc_version.isEmpty()
                ? m_target_mc_version
                : (instance ? ModPlatform::instanceMcVersion(instance)
                            : QString());
        m_loaders = m_target_loaders != ModPlatform::Unspecified
                        ? m_target_loaders
                        : (instance ? ModPlatform::instanceModLoaders(instance)
                                    : ModPlatform::ModLoaderTypes());
    }
    else
    {
        m_minecraft_version = ModPlatform::instanceMcVersion(instance);
        m_loaders = ModPlatform::instanceModLoaders(instance);
    }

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

Result<ResolveDependenciesTask::Target> ResolveDependenciesTask::findTarget(
    const Pending& pending) const
{
    const auto& dependency = pending.dependency;

    // A Modrinth-compatible source saying the dependency is somewhere else.
    // Following it is fine, unlike looking IDs up on another source.
    if (!dependency.external_source.isEmpty())
    {
        if (dependency.external_id.isEmpty())
        {
            return Unexpected(
                tr("No %1 project is specified for this dependency.")
                    .arg(dependency.external_source));
        }
        if (dependency.external_source == "modrinth"_L1)
        {
            return Target{ModPlatform::Provider::MODRINTH, Modrinth::Source{},
                          dependency.external_id, dependency.external_version};
        }
        if (dependency.external_source == "curseforge"_L1)
        {
            const auto* app =
                qobject_cast<Application*>(QCoreApplication::instance());
            if (!app || !(app->capabilities() & Application::SupportsFlame))
            {
                return Unexpected(
                    tr("Downloading from CurseForge requires an API key."));
            }
            return Target{
                ModPlatform::Provider::FLAME, {}, dependency.external_id, {}};
        }

        return Unexpected(tr("Dependencies from %1 are not supported.")
                              .arg(dependency.external_source));
    }

    if (!dependency.addonId.toString().isEmpty() ||
        !dependency.version.isEmpty())
    {
        return Target{pending.provider, pending.source,
                      dependency.addonId.toString(), dependency.version};
    }

    return Unexpected(
        tr("This dependency is not hosted on %1.")
            .arg(pending.provider == ModPlatform::Provider::FLAME
                     ? u"CurseForge"_s
                     : pending.source.displayName()));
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

        auto target_res = findTarget(pending);
        if (!target_res)
        {
            addUnresolved(pending, target_res.error());
            continue;
        }
        auto target = std::move(target_res).value();

        // Dependencies naming only a version only tell their project once
        // looked up
        const QString key =
            projectKey(target.provider, target.source.api_url,
                       target.project.isEmpty() ? u"version:"_s + target.version
                                                : target.project);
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
        m_active_target = std::move(target);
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
            startJob(api.getVersion(m_active_target.version),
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
        startJob(api.getProject(m_active_target.project),
                 &ResolveDependenciesTask::onProjectFetched);
    }
    else
    {
        const ModrinthAPI api(m_active_target.source);
        startJob(api.getProject(m_active_target.project),
                 &ResolveDependenciesTask::onProjectFetched);
    }
}

void ResolveDependenciesTask::fetchVersions()
{
    std::list<Version> versions;
    if (!m_minecraft_version.isEmpty())
    {
        versions.emplace_back(m_minecraft_version);
    }
    ModAPI::VersionSearchArgs args{m_active_target.project, std::move(versions),
                                   m_loaders, ModAPI::Mod};
    if (m_active_target.provider == ModPlatform::Provider::FLAME)
    {
        const FlameAPI api;
        startJob(api.getVersions(std::move(args)),
                 &ResolveDependenciesTask::onVersionsFetched);
    }
    else
    {
        const ModrinthAPI api(m_active_target.source);
        startJob(api.getVersions(std::move(args)),
                 &ResolveDependenciesTask::onVersionsFetched);
    }
}

QString ResolveDependenciesTask::activePlatform() const
{
    return m_active_target.provider == ModPlatform::Provider::FLAME
               ? QStringLiteral("CurseForge")
               : m_active_target.source.displayName();
}

NetJob::Ptr ResolveDependenciesTask::takeSucceededJob(const QString& error)
{
    auto job = std::move(m_current_job);
    if (!isRunning())
    {
        return {};
    }
    if (job && job->getState() == Task::State::AbortedByUser)
    {
        emitAborted();
        return {};
    }
    if (!job || !job->wasSuccessful())
    {
        finishCurrent(error);
        return {};
    }
    return job;
}

void ResolveDependenciesTask::onVersionFetched()
{
    const auto platform = activePlatform();
    auto job = takeSucceededJob(
        tr("Failed to fetch the required version from %1.").arg(platform));
    if (!job)
    {
        return;
    }

    auto version_object_res =
        Json::requireObject(QJsonDocument::fromJson(job->response()));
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
    auto job =
        takeSucceededJob(tr("The project was not found on %1.").arg(platform));
    if (!job)
    {
        return;
    }

    const bool is_flame =
        m_active_target.provider == ModPlatform::Provider::FLAME;
    const auto doc = QJsonDocument::fromJson(job->response());
    const Result<> load_res = parsePackPayload(
        doc, is_flame, m_active_target.source, m_active_pack);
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
    auto job = takeSucceededJob(
        tr("Failed to fetch the project's versions from %1.").arg(platform));
    if (!job)
    {
        return;
    }

    const bool is_flame =
        m_active_target.provider == ModPlatform::Provider::FLAME;
    const auto doc = QJsonDocument::fromJson(job->response());
    if (const auto load_res = parseVersionsPayload(doc, is_flame, m_active_pack,
                                                   m_instance.data());
        !load_res)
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
            if ((!m_minecraft_version.isEmpty() &&
                 !candidate.mcVersion.contains(m_minecraft_version)) ||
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

    finishCurrent(
        m_minecraft_version.isEmpty()
            ? tr("No compatible version was found for this instance.")
            : tr("No version is compatible with Minecraft %1 and this "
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
    m_current_job = std::move(job);
    connect(m_current_job.get(), &Task::finished, this, callback);
    connect(m_current_job.get(), &Task::details, this, &Task::details);
    m_current_job->start();
}

bool ResolveDependenciesTask::isCompatible(
    const ModPlatform::IndexedVersion& version) const
{
    if (version.downloadUrl.isEmpty())
    {
        return false;
    }
    return ModPlatform::isVersionCompatible(
        ModPlatform::Provider::MODRINTH, ModPlatform::Mod, version,
        m_minecraft_version, m_loaders);
}

#include "moc_ResolveDependenciesTask.cpp"
