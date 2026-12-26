#include "ComponentUpdateTask.h"
#include "Logging.h"

#include <algorithm>
#include <set>
#include <utility>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QStringList>

#include "PackProfile_p.h"
#include "PackProfile.h"
#include "Component.h"
#include "ProfileUtils.h"
#include "meta/Index.h"
#include "meta/JsonFormat.h"
#include "meta/Version.h"
#include "meta/VersionList.h"
#include "ComponentUpdateTask_p.h"
#include "cassert"
#include "Version.h"
#include "net/Mode.h"
#include "OneSixVersionFormat.h"

#include "Application.h"

using namespace Qt::StringLiterals;

/*
 * This is responsible for loading the components of a component list AND
 * resolving dependency issues between them
 */

/*
 * FIXME: the 'one shot async task' nature of this does not fit the intended
 * usage Really, it should be a reactor/state machine that receives input from
 * the application and dynamically adapts to changing requirements...
 *
 * The reactor should be the only entry into manipulating the PackProfile.
 * See: https://en.wikipedia.org/wiki/Reactor_pattern
 */

/*
 * Or make this operate on a snapshot of the PackProfile state, then merge
 * results in as long as the snapshot and PackProfile didn't change? If the
 * component list changes, start over.
 */

ComponentUpdateTask::ComponentUpdateTask(Mode mode, Net::Mode netmode,
                                         PackProfile* list, QObject* parent)
    : Task(parent)
{
    d.reset(new ComponentUpdateTaskData);
    d->m_list = list;
    d->mode = mode;
    d->netmode = netmode;
}

ComponentUpdateTask::~ComponentUpdateTask()
{
}

void ComponentUpdateTask::executeTask()
{
    qCDebug(lcMinecraft) << "Loading components";
    setStatus(tr("Updating component metadata"));
    setProgressFormat(QString());
    setProgress(0, 0);
    d->resolutionRounds = 0;
    d->indexRefreshed = false;
    d->waitingForIndex = false;
    d->remoteLoadStatusList.clear();
    d->remoteLoadTaskIndices.clear();
    loadComponents();
}

namespace
{
enum class LoadResult
{
    LoadedLocal,
    RequiresRemote,
    Failed
};

LoadResult composeLoadResult(LoadResult a, LoadResult b)
{
    if (a < b)
    {
        return b;
    }
    return a;
}

LoadResult loadComponent(Component* component, Task*& task, Net::Mode netmode)
{
    if (component->m_loaded)
    {
        qCDebug(lcMinecraft) << component->getName() << "is already loaded";
        return LoadResult::LoadedLocal;
    }

    LoadResult result = LoadResult::Failed;
    const QString custom_patch_filename = component->getFilename();
    if (QFile::exists(custom_patch_filename))
    {
        // if local file exists...

        // check for uid problems inside...
        auto file = ProfileUtils::parseJsonFile(
            QFileInfo(custom_patch_filename), false);
        if (file->uid != component->m_uid)
        {
            file->uid = component->m_uid;
            // FIXME: @QUALITY do not ignore return value
            ProfileUtils::saveJsonFile(
                OneSixVersionFormat::versionFileToJson(file),
                custom_patch_filename);
        }

        component->m_file = file;
        component->m_loaded = true;
        result = LoadResult::LoadedLocal;
    }
    else
    {
        // The index lists the hash of each package index, and the package
        // index the hash of each version file. Comparing them with the cached
        // files shows which ones a newer metadata release has replaced.
        auto meta_list = APPLICATION->metadataIndex()->get(component->m_uid);
        meta_list->load(Net::Mode::Offline);
        const bool list_outdated =
            netmode == Net::Mode::Online && !meta_list->isUpToDate();
        if (list_outdated)
        {
            // Refresh it in the background, so later launches compare against
            // its current hashes
            meta_list->load(Net::Mode::Online);
        }
        auto meta_version = APPLICATION->metadataIndex()->get(
            component->m_uid, component->m_version);
        component->m_metaVersion = meta_version;
        // With an outdated package index, the hash listed for the version is
        // old too, so the version file is downloaded again either way
        const bool outdated = list_outdated || (netmode == Net::Mode::Online &&
                                                !meta_version->isUpToDate());
        if (meta_version->isLoaded() && !outdated)
        {
            component->m_loaded = true;
            result = LoadResult::LoadedLocal;
        }
        else
        {
            meta_version->load(netmode);
            task = meta_version->getCurrentTask();
            if (task)
            {
                result = LoadResult::RequiresRemote;
            }
            else if (meta_version->isLoaded())
            {
                result = LoadResult::LoadedLocal;
            }
            else
            {
                result = LoadResult::Failed;
            }
        }
    }
    return result;
}

// FIXME: dead code. determine if this can still be useful?
/*
static LoadResult loadPackProfile(ComponentPtr component, Task::Ptr& loadTask,
Net::Mode netmode)
{
    if(component->m_loaded)
    {
        qDebug() << component->getName() << "is already loaded";
        return LoadResult::LoadedLocal;
    }

    LoadResult result = LoadResult::Failed;
    auto metaList = APPLICATION->metadataIndex()->get(component->m_uid);
    if(metaList->isLoaded())
    {
        component->m_loaded = true;
        result = LoadResult::LoadedLocal;
    }
    else
    {
        metaList->load(netmode);
        loadTask = metaList->getCurrentTask();
        result = LoadResult::RequiresRemote;
    }
    return result;
}
*/

LoadResult loadIndex(Task*& task, Net::Mode netmode, bool refresh)
{
    // An index loaded from the cache, for example when the instance was shown
    // offline, would hold old hashes
    if (APPLICATION->metadataIndex()->isLoaded() &&
        !(refresh && netmode == Net::Mode::Online))
    {
        qCDebug(lcMinecraft) << "Index is already loaded";
        return LoadResult::LoadedLocal;
    }
    APPLICATION->metadataIndex()->load(netmode);
    task = APPLICATION->metadataIndex()->getCurrentTask();
    if (task)
    {
        return LoadResult::RequiresRemote;
    }
    // FIXME: this is assuming the load succeeded... did it really?
    return LoadResult::LoadedLocal;
}
}  // namespace

void ComponentUpdateTask::loadComponents()
{
    LoadResult result = LoadResult::LoadedLocal;
    d->remoteLoadSuccessful = true;
    // load the main index (it is needed to determine if components can revert)
    {
        // FIXME: tear out as a method? or lambda?
        Task* index_load_task = nullptr;
        const LoadResult index_result =
            loadIndex(index_load_task, d->netmode, !d->indexRefreshed);
        d->indexRefreshed = true;
        result = composeLoadResult(result, index_result);
        if (index_load_task)
        {
            qCDebug(lcMinecraft)
                << "Remote loading is being run for metadata index";
            RemoteLoadStatus status;
            status.type = RemoteLoadStatus::Type::Index;
            watchRemoteLoad(index_load_task, status);
            if (d->netmode == Net::Mode::Online)
            {
                // The components are checked against the hashes the new
                // index lists, so they are loaded once it is in
                setStatus(tr("Updating metadata index"));
                setProgressFormat(QString());
                setProgress(0, 0);
                d->waitingForIndex = true;
                d->remoteTasksInProgress = d->remoteLoadStatusList.size();
                return;
            }
        }
    }
    // load all the components OR their lists...
    for (const auto& component_ptr : std::as_const(d->m_list->d->components))
    {
        Component* component = component_ptr.get();
        Task* load_task = nullptr;
        LoadResult single_result;
        RemoteLoadStatus::Type load_type;
        // FIXME: to do this right, we need to load the lists and decide on
        // which versions to use during dependency resolution. For now, ignore
        // all that...
#if 0
        switch(d->mode)
        {
            case Mode::Launch:
            {
                single_result = loadComponent(component, load_task, d->netmode);
                load_type = RemoteLoadStatus::Type::Version;
                break;
            }
            case Mode::Resolution:
            {
                single_result = loadPackProfile(component, load_task, d->netmode);
                load_type = RemoteLoadStatus::Type::List;
                break;
            }
        }
#else
        single_result = loadComponent(component, load_task, d->netmode);
        load_type = RemoteLoadStatus::Type::Version;
#endif
        if (single_result == LoadResult::LoadedLocal)
        {
            component->updateCachedData();
        }
        result = composeLoadResult(result, single_result);
        if (load_task)
        {
            qCDebug(lcMinecraft) << "Remote loading is being run for"
                                 << component->getName();
            RemoteLoadStatus status;
            status.type = load_type;
            status.uid = component->getID();
            watchRemoteLoad(load_task, status);
        }
    }
    d->remoteTasksInProgress = d->remoteLoadStatusList.size();
    switch (result)
    {
        case LoadResult::LoadedLocal:
        {
            // Everything got loaded. Advance to dependency resolution.
            resolveDependencies(d->mode == Mode::Launch ||
                                d->netmode == Net::Mode::Offline);
            break;
        }
        case LoadResult::RequiresRemote:
        {
            setStatus(tr("Updating component metadata"));
            updateRemoteProgress();
            // we wait for signals.
            break;
        }
        case LoadResult::Failed:
        {
            clearWatchedRemoteLoads();
            emitFailed(tr("Some component metadata load tasks failed."));
            break;
        }
    }
}

void ComponentUpdateTask::clearWatchedRemoteLoads()
{
    for (auto it = d->remoteLoadTaskIndices.constBegin();
         it != d->remoteLoadTaskIndices.constEnd(); ++it)
    {
        disconnect(it.key(), nullptr, this, nullptr);
    }
    d->remoteLoadTaskIndices.clear();
    d->remoteLoadStatusList.clear();
    d->remoteTasksInProgress = 0;
}

void ComponentUpdateTask::watchRemoteLoad(Task* task,
                                          const RemoteLoadStatus& status)
{
    const size_t index = d->remoteLoadStatusList.size();
    d->remoteLoadStatusList.append(status);
    d->remoteLoadTaskIndices.insert(task, index);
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

void ComponentUpdateTask::onRemoteLoadProgress(qint64 current, qint64 total)
{
    if (!isRunning())
    {
        return;
    }
    if (d->remoteLoadStatusList.size() == 1)
    {
        setProgress(current, total);
    }
}

void ComponentUpdateTask::updateRemoteProgress()
{
    const qint64 total = d->remoteLoadStatusList.size();
    if (total <= 1)
    {
        return;
    }
    const qint64 done = total - static_cast<qint64>(d->remoteTasksInProgress);
    setProgress(done, total);
}

void ComponentUpdateTask::onRemoteLoadSucceeded()
{
    if (!isRunning())
    {
        return;
    }
    const auto it = d->remoteLoadTaskIndices.constFind(sender());
    if (it == d->remoteLoadTaskIndices.cend())
    {
        return;
    }
    remoteLoadSucceeded(it.value());
}

void ComponentUpdateTask::onRemoteLoadFailed(const QString& msg)
{
    if (!isRunning())
    {
        return;
    }
    const auto it = d->remoteLoadTaskIndices.constFind(sender());
    if (it == d->remoteLoadTaskIndices.cend())
    {
        return;
    }
    remoteLoadFailed(it.value(), msg, true);
}

void ComponentUpdateTask::onRemoteLoadAborted()
{
    if (!isRunning())
    {
        return;
    }
    const auto it = d->remoteLoadTaskIndices.constFind(sender());
    if (it == d->remoteLoadTaskIndices.cend())
    {
        return;
    }
    remoteLoadAborted(it.value());
}

namespace
{
struct RequireEx : public Meta::Require
{
    size_t indexOfFirstDependee = 0;
};
struct RequireCompositionResult
{
    bool ok;
    RequireEx outcome;
};
using RequireExSet = std::set<RequireEx>;
}  // namespace

static RequireCompositionResult composeRequirement(const RequireEx& a,
                                                   const RequireEx& b)
{
    assert(a.uid == b.uid);
    RequireEx out;
    out.uid = a.uid;
    out.indexOfFirstDependee =
        std::min(a.indexOfFirstDependee, b.indexOfFirstDependee);
    if (a.equalsVersion.isEmpty())
    {
        out.equalsVersion = b.equalsVersion;
    }
    else if (b.equalsVersion.isEmpty())
    {
        out.equalsVersion = a.equalsVersion;
    }
    else if (a.equalsVersion == b.equalsVersion)
    {
        out.equalsVersion = a.equalsVersion;
    }
    else
    {
        // FIXME: mark error as explicit version conflict
        return {false, out};
    }

    if (a.suggests.isEmpty())
    {
        out.suggests = b.suggests;
    }
    else if (b.suggests.isEmpty())
    {
        out.suggests = a.suggests;
    }
    else
    {
        const Version a_version(a.suggests);
        const Version b_version(b.suggests);
        out.suggests = (a_version < b_version ? b.suggests : a.suggests);
    }
    return {true, out};
}

// gather the requirements from all components, finding any obvious conflicts
static bool gatherRequirementsFromComponents(const ComponentContainer& input,
                                             RequireExSet& output)
{
    bool succeeded = true;
    size_t component_index = 0;
    for (const auto& component : input)
    {
        const auto& component_requires = component->m_cachedRequires;
        for (const auto& component_require : component_requires)
        {
            RequireEx extended_require;
            extended_require.uid = component_require.uid;
            extended_require.suggests = component_require.suggests;
            extended_require.equalsVersion = component_require.equalsVersion;
            extended_require.indexOfFirstDependee = component_index;

            const auto found = output.find(extended_require);
            if (found != output.end())
            {
                // found... process it further
                const auto result =
                    composeRequirement(extended_require, *found);
                if (result.ok)
                {
                    output.erase(found);
                    output.insert(result.outcome);
                }
                else
                {
                    qCCritical(lcMinecraft)
                        << "Conflicting requirements:" << component_require.uid
                        << "versions:" << component_require.equalsVersion << ";"
                        << found->equalsVersion;
                }
                succeeded &= result.ok;
            }
            else
            {
                // not found, accumulate
                output.insert(extended_require);
            }
        }
        component_index++;
    }
    return succeeded;
}

/// Get list of uids that can be trivially removed because nothing is depending
/// on them anymore (and they are installed as deps)
static void getTrivialRemovals(const ComponentContainer& components,
                               const RequireExSet& reqs, QStringList& removals)
{
    for (const auto& component : components)
    {
        if (!component->m_dependencyOnly)
        {
            continue;
        }
        if (!component->m_cachedVolatile)
        {
            continue;
        }
        RequireEx require_needle;
        require_needle.uid = component->m_uid;
        const auto iter = reqs.find(require_needle);
        if (iter == reqs.cend())
        {
            removals.append(component->m_uid);
        }
    }
}

/**
 * handles:
 * - trivial addition (there is an unmet requirement and it can be trivially met
 * by adding something)
 * - trivial version conflict of dependencies == explicit version required and
 * installed is different
 *
 * additions - set of requirements that mean adding a new component
 * changes - set of requirements that mean changing version of an existing
 * component
 */
static bool getTrivialComponentChanges(const ComponentIndex& index,
                                       const RequireExSet& input,
                                       RequireExSet& additions,
                                       RequireExSet& changes)
{
    enum class Decision
    {
        Undetermined,
        Met,
        Missing,
        VersionNotSame,
        LockedVersionNotSame
    };

    bool succeeded = true;
    // list the composed requirements and say if they are met or unmet
    for (const auto& req : input)
    {
        Decision decision = Decision::Undetermined;
        QString requirement_label;
        do
        {
            if (req.equalsVersion.isEmpty())
            {
                requirement_label = u"Req: %1"_s.arg(req.uid);
                if (index.contains(req.uid))
                {
                    decision = Decision::Met;
                }
                else
                {
                    decision = Decision::Missing;
                }
                break;
            }
            else
            {
                requirement_label =
                    u"Req: %1 == %2"_s.arg(req.uid, req.equalsVersion);
                const auto component_it = index.find(req.uid);
                if (component_it == index.cend())
                {
                    decision = Decision::Missing;
                    break;
                }
                Component* const component = *component_it;
                if (component->getVersion() != req.equalsVersion)
                {
                    if (component->isCustom())
                    {
                        decision = Decision::LockedVersionNotSame;
                    }
                    else
                    {
                        if (component->m_dependencyOnly)
                        {
                            decision = Decision::VersionNotSame;
                        }
                        else
                        {
                            decision = Decision::LockedVersionNotSame;
                        }
                    }
                    break;
                }
                decision = Decision::Met;
            }
        } while (false);
        switch (decision)
        {
            case Decision::Undetermined:
                qCCritical(lcMinecraft)
                    << "No decision for" << requirement_label;
                succeeded = false;
                break;
            case Decision::Met:
                qCDebug(lcMinecraft) << requirement_label << "Is met.";
                break;
            case Decision::Missing:
                qCDebug(lcMinecraft)
                    << requirement_label
                    << "Is missing and should be added at"
                    << req.indexOfFirstDependee;
                additions.insert(req);
                break;
            case Decision::VersionNotSame:
                qCDebug(lcMinecraft)
                    << requirement_label
                    << "already has different version that can be changed.";
                changes.insert(req);
                break;
            case Decision::LockedVersionNotSame:
                qCDebug(lcMinecraft)
                    << requirement_label
                    << "already has different version that cannot be changed.";
                succeeded = false;
                break;
        }
    }
    return succeeded;
}

static bool isMinecraftComponent(const ComponentPtr& component)
{
    return component->getID() == "net.minecraft"_L1;
}

// FIXME, TODO: decouple dependency resolution from loading
// FIXME: This works directly with the PackProfile internals. It shouldn't! It
// needs richer data types than PackProfile uses.
// FIXME: throw all this away and use a graph
void ComponentUpdateTask::resolveDependencies(bool check)
{
    qCDebug(lcMinecraft) << "Resolving dependencies";
    /*
     * this is a naive dependency resolving algorithm. all it does is check for
     * following conditions and react in simple ways:
     * 1. There are conflicting dependencies on the same uid with different
     * exact version numbers
     *    -> hard error
     * 2. A dependency has non-matching exact version number
     *    -> hard error
     * 3. A dependency is entirely missing and needs to be injected before the
     * dependee(s)
     *    -> requirements are injected
     *
     * NOTE: this is a placeholder and should eventually be replaced with
     * something 'serious'
     */
    auto& components = d->m_list->d->components;
    auto& component_index = d->m_list->d->componentIndex;

    RequireExSet all_requires;
    QStringList to_remove;
    do
    {
        all_requires.clear();
        to_remove.clear();
        if (!gatherRequirementsFromComponents(components, all_requires))
        {
            emitFailed(
                tr("Conflicting requirements detected during dependency "
                   "checking!"));
            return;
        }
        getTrivialRemovals(components, all_requires, to_remove);
        if (!to_remove.isEmpty())
        {
            qCDebug(lcMinecraft) << "Removing obsolete components...";
            for (const auto& remove : std::as_const(to_remove))
            {
                qCDebug(lcMinecraft) << "Removing" << remove;
                // If this fails, the component would be found again on every
                // iteration of this loop
                if (!d->m_list->remove(remove))
                {
                    emitFailed(tr("Couldn't remove obsolete component %1")
                                   .arg(remove));
                    return;
                }
            }
        }
    } while (!to_remove.isEmpty());
    RequireExSet to_add;
    RequireExSet to_change;
    if (!getTrivialComponentChanges(component_index, all_requires, to_add,
                                    to_change))
    {
        emitFailed(tr("Instance has conflicting dependencies."));
        return;
    }
    if (check)
    {
        if (to_add.size() || to_change.size())
        {
            emitFailed(
                tr("Instance has unresolved dependencies while "
                   "loading/checking for launch."));
        }
        else
        {
            emitSucceeded();
        }
        return;
    }

    bool recursion_needed = false;
    if (to_add.size())
    {
        // add stuff...
        for (const auto& add : to_add)
        {
            ComponentPtr component(new Component(d->m_list, add.uid));
            if (!add.equalsVersion.isEmpty())
            {
                // exact version
                qCDebug(lcMinecraft) << "Adding" << add.uid << "version"
                         << add.equalsVersion << "at position"
                         << add.indexOfFirstDependee;
                component->m_version = add.equalsVersion;
            }
            else
            {
                // version needs to be decided
                qCDebug(lcMinecraft) << "Adding" << add.uid << "at position"
                         << add.indexOfFirstDependee;
                // ############################################################################################################
                // HACK HACK HACK HACK FIXME: this is a placeholder for deciding
                // what version to use. For now, it is hardcoded.
                if (!add.suggests.isEmpty())
                {
                    component->m_version = add.suggests;
                }
                else
                {
                    if (add.uid == "org.lwjgl"_L1)
                    {
                        component->m_version = u"2.9.1"_s;
                    }
                    else if (add.uid == "org.lwjgl3"_L1)
                    {
                        component->m_version = u"3.1.2"_s;
                    }
                    else if (add.uid == "net.fabricmc.intermediary"_L1 ||
                             add.uid == "org.quiltmc.hashed"_L1)
                    {
                        const auto minecraft =
                            std::find_if(components.begin(), components.end(),
                                         isMinecraftComponent);
                        if (minecraft != components.end())
                        {
                            component->m_version = (*minecraft)->getVersion();
                        }
                    }
                }
                // HACK HACK HACK HACK FIXME: this is a placeholder for deciding
                // what version to use. For now, it is hardcoded.
                // ############################################################################################################
            }
            component->m_dependencyOnly = true;
            // FIXME: this should not work directly with the component list
            d->m_list->insertComponent(add.indexOfFirstDependee,
                                       std::move(component));
        }
        recursion_needed = true;
    }
    if (to_change.size())
    {
        // change a version of something that exists
        for (const auto& change : to_change)
        {
            // FIXME: this should not work directly with the component list
            qCDebug(lcMinecraft) << "Setting version of " << change.uid << "to"
                     << change.equalsVersion;
            auto* const component = component_index[change.uid];
            component->setVersion(change.equalsVersion);
        }
        recursion_needed = true;
    }

    if (recursion_needed)
    {
        // Each round should settle at least one dependency, so this only keeps
        // going with broken metadata. When everything is loaded locally this is
        // a direct recursion, so it would run out of stack.
        if (++d->resolutionRounds > 100)
        {
            emitFailed(
                tr("Couldn't resolve the dependencies of the components, they "
                   "keep changing."));
            return;
        }
        loadComponents();
    }
    else
    {
        emitSucceeded();
    }
}

void ComponentUpdateTask::remoteLoadSucceeded(size_t index)
{
    if (!isRunning() ||
        index >= static_cast<size_t>(d->remoteLoadStatusList.size()))
    {
        return;
    }
    auto& task_slot = d->remoteLoadStatusList[index];
    if (task_slot.finished)
    {
        qCWarning(lcMinecraft)
            << "Got multiple results from remote load task" << index;
        return;
    }
    qCDebug(lcMinecraft) << "Remote task" << index << "succeeded";
    task_slot.succeeded = true;
    task_slot.finished = true;
    d->remoteTasksInProgress--;
    updateRemoteProgress();
    // update the cached data of the component from the downloaded version file.
    if (task_slot.type == RemoteLoadStatus::Type::Version)
    {
        auto* component = d->m_list->getComponent(task_slot.uid);
        if (component)
        {
            component->m_loaded = true;
            component->updateCachedData();
        }
    }
    checkIfAllFinished();
}

void ComponentUpdateTask::remoteLoadAborted(size_t index)
{
    remoteLoadFailed(index, tr("Aborted"));
}

void ComponentUpdateTask::remoteLoadFailed(size_t index, const QString& msg,
                                           bool fallback)
{
    if (!isRunning() ||
        index >= static_cast<size_t>(d->remoteLoadStatusList.size()))
    {
        return;
    }
    auto& task_slot = d->remoteLoadStatusList[index];
    if (task_slot.finished)
    {
        qCWarning(lcMinecraft)
            << "Got multiple results from remote load task" << index;
        return;
    }
    if (fallback)
    {
        // The remote update failed, but if we already loaded a copy from the
        // local cache we can keep going with that
        bool has_local_data = false;
        if (task_slot.type == RemoteLoadStatus::Type::Index)
        {
            has_local_data = APPLICATION->metadataIndex()->isLoaded();
        }
        else if (task_slot.type == RemoteLoadStatus::Type::Version)
        {
            const auto* component = d->m_list->getComponent(task_slot.uid);
            has_local_data = component && component->m_metaVersion &&
                             component->m_metaVersion->isLoaded();
        }
        if (has_local_data)
        {
            qCWarning(lcMinecraft)
                << "Remote task" << index
                << "failed, using the locally cached data instead:" << msg;
            remoteLoadSucceeded(index);
            return;
        }
    }
    qCDebug(lcMinecraft) << "Remote task" << index << "failed: " << msg;
    d->remoteLoadSuccessful = false;
    task_slot.succeeded = false;
    task_slot.finished = true;
    task_slot.error = msg;
    d->remoteTasksInProgress--;
    updateRemoteProgress();
    checkIfAllFinished();
}

void ComponentUpdateTask::checkIfAllFinished()
{
    if (d->remoteTasksInProgress)
    {
        // not yet...
        return;
    }
    if (d->remoteLoadSuccessful)
    {
        // nothing bad happened... clear the temp load status and proceed with
        // looking at dependencies
        d->remoteLoadStatusList.clear();
        d->remoteLoadTaskIndices.clear();
        if (d->waitingForIndex)
        {
            d->waitingForIndex = false;
            loadComponents();
            return;
        }
        resolveDependencies(d->mode == Mode::Launch);
    }
    else
    {
        // remote load failed... report error and bail
        QStringList error_list;
        for (const auto& item : std::as_const(d->remoteLoadStatusList))
        {
            if (!item.succeeded)
            {
                error_list.append(item.error);
            }
        }
        const QString all_errors = error_list.join(u"\n"_s);
        emitFailed(tr("Component metadata update task failed while downloading "
                      "from remote server:\n%1")
                       .arg(all_errors));
        d->remoteLoadStatusList.clear();
        d->remoteLoadTaskIndices.clear();
    }
}

#include "moc_ComponentUpdateTask.cpp"
