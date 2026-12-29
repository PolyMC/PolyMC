#include "ComponentUpdateTask.h"
#include "Logging.h"
#include "MinMax.h"

#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QStringList>

#include <map>
#include <utility>
#include <vector>

#include "Application.h"
#include "Component.h"
#include "FileSystem.h"
#include "OneSixVersionFormat.h"
#include "PackProfile.h"
#include "ProblemProvider.h"
#include "Result.h"
#include "Version.h"
#include "meta/Index.h"
#include "meta/JsonFormat.h"
#include "meta/Version.h"
#include "meta/VersionList.h"

#include <QJsonDocument>
#include <QJsonParseError>

using namespace Qt::StringLiterals;

namespace
{

constexpr int k_max_resolution_rounds = 100;

enum class LoadResult
{
    LoadedLocal,
    RequiresRemote,
    Failed
};

struct LoadOutcome
{
    LoadResult m_result = LoadResult::Failed;
    Task* m_task = nullptr;
};

struct ComponentSnapshot
{
    QString m_uid;
    QString m_version;
    bool m_dependency_only = false;
    bool m_volatile = false;
    bool m_custom = false;
    Meta::RequireSet m_requires;
};

struct ComposedRequire
{
    QString m_uid;
    QString m_equals_version;
    QString m_suggests;
    size_t m_first_dependee = 0;
};

struct ComponentAddition
{
    QString m_uid;
    QString m_version;
    size_t m_insert_index = 0;
};

struct ComponentVersionChange
{
    QString m_uid;
    QString m_version;
};

struct ResolutionPlan
{
    QStringList m_removals;
    std::vector<ComponentAddition> m_additions;
    std::vector<ComponentVersionChange> m_changes;

    [[nodiscard]] bool hasPendingChanges() const noexcept
    {
        return !m_additions.empty() || !m_changes.empty();
    }
};

enum class PlanError
{
    ConflictingRequirements,
    ConflictingInstalledVersion
};

bool composeRequirement(ComposedRequire& target, const Meta::Require& incoming,
                        size_t dependee)
{
    target.m_first_dependee = PMC_MIN(target.m_first_dependee, dependee);

    if (target.m_equals_version.isEmpty())
    {
        target.m_equals_version = incoming.equalsVersion;
    }
    else if (!incoming.equalsVersion.isEmpty() &&
             target.m_equals_version != incoming.equalsVersion)
    {
        qCCritical(lcMinecraft)
            << "Conflicting requirements:" << incoming.uid
            << "versions:" << incoming.equalsVersion << ";"
            << target.m_equals_version;
        return false;
    }

    if (target.m_suggests.isEmpty())
    {
        target.m_suggests = incoming.suggests;
    }
    else if (!incoming.suggests.isEmpty() &&
             Version(target.m_suggests) < Version(incoming.suggests))
    {
        target.m_suggests = incoming.suggests;
    }

    return true;
}

bool gatherRequirements(const std::vector<ComponentSnapshot>& components,
                        std::map<QString, ComposedRequire>& out)
{
    out.clear();
    bool ok = true;
    for (size_t i = 0; i < components.size(); ++i)
    {
        for (const auto& req : components[i].m_requires)
        {
            auto it = out.find(req.uid);
            if (it == out.end())
            {
                out.emplace(req.uid, ComposedRequire{req.uid, req.equalsVersion,
                                                     req.suggests, i});
            }
            else if (!composeRequirement(it->second, req, i))
            {
                ok = false;
            }
        }
    }
    return ok;
}

QString pickDependencyVersion(const ComposedRequire& req,
                              const std::vector<ComponentSnapshot>& components)
{
    if (!req.m_equals_version.isEmpty())
    {
        return req.m_equals_version;
    }
    if (!req.m_suggests.isEmpty())
    {
        return req.m_suggests;
    }
    if (req.m_uid == "org.lwjgl"_L1)
    {
        return u"2.9.1"_s;
    }
    if (req.m_uid == "org.lwjgl3"_L1)
    {
        return u"3.1.2"_s;
    }
    if (req.m_uid == "net.fabricmc.intermediary"_L1 ||
        req.m_uid == "org.quiltmc.hashed"_L1)
    {
        for (const auto& comp : components)
        {
            if (comp.m_uid == "net.minecraft"_L1)
            {
                return comp.m_version;
            }
        }
    }
    return {};
}

Expected<ResolutionPlan, PlanError> planDependencyResolution(
    std::vector<ComponentSnapshot> snapshot)
{
    ResolutionPlan plan;
    std::map<QString, ComposedRequire> requirements;

    QString mc_version;
    for (const auto& comp : snapshot)
    {
        if (comp.m_uid == "net.minecraft"_L1)
        {
            mc_version = comp.m_version;
            break;
        }
    }

    // Clear stale requirements on outdated dependency-only intermediary
    // mappings before gathering requirements so they do not conflict with the
    // new Minecraft version.
    if (!mc_version.isEmpty())
    {
        for (auto& comp : snapshot)
        {
            if ((comp.m_uid == "net.fabricmc.intermediary"_L1 ||
                 comp.m_uid == "org.quiltmc.hashed"_L1) &&
                comp.m_dependency_only && !comp.m_custom &&
                comp.m_version != mc_version)
            {
                comp.m_requires.clear();
            }
        }
    }

    // Repeatedly prune unreferenced volatile dependency-only components until
    // no further removals occur.
    while (true)
    {
        if (!gatherRequirements(snapshot, requirements))
        {
            return Unexpected(PlanError::ConflictingRequirements);
        }

        std::vector<ComponentSnapshot> remaining;
        remaining.reserve(snapshot.size());
        bool removed_any = false;
        for (auto& comp : snapshot)
        {
            if (comp.m_dependency_only && comp.m_volatile &&
                !requirements.contains(comp.m_uid))
            {
                plan.m_removals.append(comp.m_uid);
                removed_any = true;
            }
            else
            {
                remaining.push_back(std::move(comp));
            }
        }
        snapshot = std::move(remaining);
        if (!removed_any)
        {
            break;
        }
    }

    if (!mc_version.isEmpty())
    {
        for (auto& comp : snapshot)
        {
            if ((comp.m_uid == "net.fabricmc.intermediary"_L1 ||
                 comp.m_uid == "org.quiltmc.hashed"_L1) &&
                comp.m_dependency_only && !comp.m_custom &&
                comp.m_version != mc_version)
            {
                plan.m_changes.push_back({comp.m_uid, mc_version});
                comp.m_version = mc_version;
            }
        }
    }

    QHash<QString, const ComponentSnapshot*> index;
    index.reserve(static_cast<qsizetype>(snapshot.size()));
    for (const auto& comp : snapshot)
    {
        index.insert(comp.m_uid, &comp);
    }

    bool ok = true;
    for (const auto& [uid, req] : requirements)
    {
        const QString label =
            req.m_equals_version.isEmpty()
                ? u"Req: %1"_s.arg(uid)
                : u"Req: %1 == %2"_s.arg(uid, req.m_equals_version);
        const ComponentSnapshot* installed = index.value(uid, nullptr);
        if (!installed)
        {
            qCDebug(lcMinecraft)
                << label << "Is missing and should be added at"
                << req.m_first_dependee;
            plan.m_additions.push_back(
                {uid, pickDependencyVersion(req, snapshot),
                 req.m_first_dependee});
            continue;
        }

        if (req.m_equals_version.isEmpty() ||
            installed->m_version == req.m_equals_version)
        {
            qCDebug(lcMinecraft) << label << "Is met.";
            continue;
        }

        if (!installed->m_custom && installed->m_dependency_only)
        {
            qCDebug(lcMinecraft)
                << label
                << "already has different version that can be changed.";
            plan.m_changes.push_back({uid, req.m_equals_version});
        }
        else
        {
            qCDebug(lcMinecraft)
                << label
                << "already has different version that cannot be changed.";
            ok = false;
        }
    }

    if (!ok)
    {
        return Unexpected(PlanError::ConflictingInstalledVersion);
    }
    return plan;
}

std::vector<ComponentSnapshot> snapshotProfile(const PackProfile& profile)
{
    const int count = profile.rowCount();
    std::vector<ComponentSnapshot> snapshot;
    snapshot.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i)
    {
        const Component* comp = profile.getComponent(i);
        snapshot.push_back({comp->m_uid, comp->getVersion(),
                            comp->m_dependencyOnly, comp->m_cachedVolatile,
                            comp->isCustom(), comp->m_cachedRequires});
    }
    return snapshot;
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

LoadOutcome loadComponent(Component* component, Net::Mode netmode)
{
    if (component->m_loaded)
    {
        qCDebug(lcMinecraft) << component->getName() << "is already loaded";
        return {LoadResult::LoadedLocal, nullptr};
    }

    const QString custom_patch_filename = component->getFilename();
    if (QFile::exists(custom_patch_filename))
    {
        auto file = parseCustomPatchFile(QFileInfo(custom_patch_filename));
        if (file->uid != component->m_uid)
        {
            file->uid = component->m_uid;
            if (const auto res = FS::write(
                    custom_patch_filename,
                    OneSixVersionFormat::versionFileToJson(file).toJson());
                !res)
            {
                qCWarning(lcMinecraft) << res.error();
            }
        }

        component->m_file = std::move(file);
        component->m_loaded = true;
        return {LoadResult::LoadedLocal, nullptr};
    }

    // The index lists the hash of each package index, and the package index the
    // hash of each version file. Comparing them with the cached files shows
    // which ones a newer metadata release has replaced.
    auto meta_list = APPLICATION->metadataIndex()->get(component->m_uid);
    meta_list->load(Net::Mode::Offline);
    const bool list_outdated =
        netmode == Net::Mode::Online && !meta_list->isUpToDate();
    if (list_outdated)
    {
        // Refresh it in the background so later launches compare against its
        // current hashes.
        meta_list->load(Net::Mode::Online);
    }

    auto meta_version = APPLICATION->metadataIndex()->get(component->m_uid,
                                                          component->m_version);
    component->m_metaVersion = meta_version;
    const bool outdated = list_outdated || (netmode == Net::Mode::Online &&
                                            !meta_version->isUpToDate());
    if (meta_version->isLoaded() && !outdated)
    {
        component->m_loaded = true;
        return {LoadResult::LoadedLocal, nullptr};
    }

    meta_version->load(netmode);
    if (Task* task = meta_version->getCurrentTask())
    {
        return {LoadResult::RequiresRemote, task};
    }
    if (meta_version->isLoaded())
    {
        component->m_loaded = true;
        return {LoadResult::LoadedLocal, nullptr};
    }
    return {LoadResult::Failed, nullptr};
}

}  // namespace

ComponentUpdateTask::ComponentUpdateTask(Net::Mode netmode,
                                         PackProfile* profile, QObject* parent)
    : Task(parent), m_profile(profile), m_netmode(netmode)
{
}

ComponentUpdateTask::~ComponentUpdateTask()
{
    clearWatchedLoads();
}

void ComponentUpdateTask::executeTask()
{
    qCDebug(lcMinecraft) << "Loading components";
    setStatus(tr("Updating component metadata"));
    setProgressFormat(QString());
    setProgress(0, 0);
    m_phase = Phase::RefreshIndex;
    m_resolution_rounds = 0;
    clearWatchedLoads();
    advance();
}

void ComponentUpdateTask::advance()
{
    while (isRunning())
    {
        switch (m_phase)
        {
            case Phase::RefreshIndex:
                if (!startIndexRefresh())
                {
                    return;
                }
                m_phase = Phase::LoadComponents;
                break;

            case Phase::LoadComponents:
                if (!startComponentLoads())
                {
                    return;
                }
                m_phase = Phase::Resolve;
                break;

            case Phase::Resolve:
                if (!runResolutionStep())
                {
                    return;
                }
                m_phase = Phase::LoadComponents;
                break;
        }
    }
}

bool ComponentUpdateTask::startIndexRefresh()
{
    auto* index = APPLICATION->metadataIndex();
    if (index->isLoaded() && m_netmode != Net::Mode::Online)
    {
        qCDebug(lcMinecraft) << "Index is already loaded";
        return true;
    }

    index->load(m_netmode);
    if (Task* task = index->getCurrentTask())
    {
        qCDebug(lcMinecraft)
            << "Remote loading is being run for metadata index";
        setStatus(tr("Updating metadata index"));
        setProgressFormat(QString());
        setProgress(0, 0);
        watchRemoteLoad(task, QString());
        return false;
    }
    return true;
}

bool ComponentUpdateTask::startComponentLoads()
{
    clearWatchedLoads();

    bool any_failed = false;
    const int count = m_profile->rowCount();
    for (int i = 0; i < count; ++i)
    {
        Component* component = m_profile->getComponent(i);
        const LoadOutcome outcome = loadComponent(component, m_netmode);
        switch (outcome.m_result)
        {
            case LoadResult::LoadedLocal:
                component->updateCachedData();
                break;
            case LoadResult::RequiresRemote:
                qCDebug(lcMinecraft)
                    << "Remote loading is being run for" << component->getName();
                watchRemoteLoad(outcome.m_task, component->getID());
                break;
            case LoadResult::Failed:
                any_failed = true;
                break;
        }
    }

    if (any_failed)
    {
        clearWatchedLoads();
        emitFailed(tr("Some component metadata load tasks failed."));
        return false;
    }

    if (m_pending_loads > 0)
    {
        setStatus(tr("Updating component metadata"));
        updateRemoteProgress();
        return false;
    }

    return true;
}

bool ComponentUpdateTask::runResolutionStep()
{
    qCDebug(lcMinecraft) << "Resolving dependencies";

    const auto plan_result =
        planDependencyResolution(snapshotProfile(*m_profile));
    if (!plan_result)
    {
        if (plan_result.error() == PlanError::ConflictingRequirements)
        {
            emitFailed(
                tr("Conflicting requirements detected during dependency "
                   "checking!"));
        }
        else
        {
            emitFailed(tr("Instance has conflicting dependencies."));
        }
        return false;
    }

    const ResolutionPlan& plan = plan_result.value();
    if (!plan.m_removals.isEmpty())
    {
        qCDebug(lcMinecraft) << "Removing obsolete components...";
        for (const auto& uid : plan.m_removals)
        {
            qCDebug(lcMinecraft) << "Removing" << uid;
            if (!m_profile->remove(uid))
            {
                emitFailed(
                    tr("Couldn't remove obsolete component %1").arg(uid));
                return false;
            }
        }
    }

    if (!plan.hasPendingChanges())
    {
        emitSucceeded();
        return false;
    }

    if (m_netmode == Net::Mode::Offline)
    {
        emitFailed(
            tr("Instance has unresolved dependencies while "
               "loading/checking for launch."));
        return false;
    }

    for (const auto& add : plan.m_additions)
    {
        if (!add.m_version.isEmpty())
        {
            qCDebug(lcMinecraft)
                << "Adding" << add.m_uid << "version" << add.m_version
                << "at position" << add.m_insert_index;
        }
        else
        {
            qCDebug(lcMinecraft)
                << "Adding" << add.m_uid << "at position" << add.m_insert_index;
        }
        ComponentPtr component(new Component(m_profile, add.m_uid));
        component->m_version = add.m_version;
        component->m_dependencyOnly = true;
        m_profile->insertComponent(add.m_insert_index, std::move(component));
    }

    for (const auto& change : plan.m_changes)
    {
        qCDebug(lcMinecraft)
            << "Setting version of " << change.m_uid << "to" << change.m_version;
        if (Component* component = m_profile->getComponent(change.m_uid))
        {
            component->setVersion(change.m_version);
        }
    }

    if (++m_resolution_rounds > k_max_resolution_rounds)
    {
        emitFailed(
            tr("Couldn't resolve the dependencies of the components, they "
               "keep changing."));
        return false;
    }

    return true;
}

void ComponentUpdateTask::watchRemoteLoad(Task* task, const QString& uid)
{
    const size_t index = m_watched.size();
    m_watched.push_back(WatchedLoad{task, uid, {}, false, false});
    m_task_to_watched.insert(task, index);
    ++m_pending_loads;

    connect(task, &Task::succeeded, this,
            &ComponentUpdateTask::onRemoteLoadSucceeded);
    connect(task, &Task::failed, this,
            &ComponentUpdateTask::onRemoteLoadFailed);
    connect(task, &Task::aborted, this,
            &ComponentUpdateTask::onRemoteLoadAborted);
    connect(task, &Task::progress, this,
            &ComponentUpdateTask::onRemoteLoadProgress);
    connect(task, &Task::details, this, &Task::details);
}

void ComponentUpdateTask::clearWatchedLoads()
{
    for (const auto& item : m_watched)
    {
        if (item.m_task)
        {
            disconnect(item.m_task, nullptr, this, nullptr);
        }
    }
    m_watched.clear();
    m_task_to_watched.clear();
    m_pending_loads = 0;
}

void ComponentUpdateTask::updateRemoteProgress()
{
    const qint64 total = static_cast<qint64>(m_watched.size());
    if (total <= 1)
    {
        return;
    }
    const qint64 done = total - static_cast<qint64>(m_pending_loads);
    setProgress(done, total);
}

void ComponentUpdateTask::onRemoteLoadProgress(qint64 current, qint64 total)
{
    if (isRunning() && m_watched.size() == 1)
    {
        setProgress(current, total);
    }
}

void ComponentUpdateTask::onRemoteLoadSucceeded()
{
    if (!isRunning())
    {
        return;
    }
    const auto it = m_task_to_watched.constFind(sender());
    if (it != m_task_to_watched.cend())
    {
        finishWatchedLoad(it.value(), true, {}, false);
    }
}

void ComponentUpdateTask::onRemoteLoadFailed(const QString& msg)
{
    if (!isRunning())
    {
        return;
    }
    const auto it = m_task_to_watched.constFind(sender());
    if (it != m_task_to_watched.cend())
    {
        finishWatchedLoad(it.value(), false, msg, true);
    }
}

void ComponentUpdateTask::onRemoteLoadAborted()
{
    if (!isRunning())
    {
        return;
    }
    const auto it = m_task_to_watched.constFind(sender());
    if (it != m_task_to_watched.cend())
    {
        finishWatchedLoad(it.value(), false, tr("Aborted"), false);
    }
}

void ComponentUpdateTask::finishWatchedLoad(size_t index, bool succeeded,
                                            const QString& error, bool fallback)
{
    if (!isRunning() || index >= m_watched.size())
    {
        return;
    }

    WatchedLoad& slot = m_watched[index];
    if (slot.m_finished)
    {
        qCWarning(lcMinecraft)
            << "Got multiple results from remote load task" << index;
        return;
    }

    if (!succeeded && fallback)
    {
        bool has_local_data = false;
        if (slot.m_uid.isEmpty())
        {
            has_local_data = APPLICATION->metadataIndex()->isLoaded();
        }
        else
        {
            const Component* comp = m_profile->getComponent(slot.m_uid);
            has_local_data =
                comp && comp->m_metaVersion && comp->m_metaVersion->isLoaded();
        }
        if (has_local_data)
        {
            qCWarning(lcMinecraft)
                << "Remote task" << index
                << "failed, using the locally cached data instead:" << error;
            succeeded = true;
        }
    }

    slot.m_finished = true;
    slot.m_succeeded = succeeded;
    slot.m_error = succeeded ? QString() : error;
    --m_pending_loads;
    updateRemoteProgress();

    if (succeeded)
    {
        qCDebug(lcMinecraft) << "Remote task" << index << "succeeded";
        if (!slot.m_uid.isEmpty())
        {
            if (Component* comp = m_profile->getComponent(slot.m_uid))
            {
                comp->m_loaded = true;
                comp->updateCachedData();
            }
        }
    }
    else
    {
        qCDebug(lcMinecraft) << "Remote task" << index << "failed:" << error;
    }

    if (m_pending_loads > 0)
    {
        return;
    }

    QStringList errors;
    for (const auto& item : m_watched)
    {
        if (!item.m_succeeded)
        {
            errors.append(item.m_error);
        }
    }
    clearWatchedLoads();

    if (!errors.isEmpty())
    {
        emitFailed(tr("Component metadata update task failed while downloading "
                      "from remote server:\n%1")
                       .arg(errors.join(u"\n"_s)));
        return;
    }

    if (m_phase == Phase::RefreshIndex)
    {
        m_phase = Phase::LoadComponents;
    }
    else if (m_phase == Phase::LoadComponents)
    {
        m_phase = Phase::Resolve;
    }
    advance();
}

#include "moc_ComponentUpdateTask.cpp"
