#include "ModModel.h"
#include "Logging.h"

#include "BuildConfig.h"
#include "Json.h"
#include "LogoCache.h"
#include "ModPage.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "ui/dialogs/ModDownloadDialog.h"

#include "ui/widgets/ProjectItem.h"

#include <QMessageBox>
#include <QDebug>
#include <QJsonParseError>
#include <QNetworkRequest>
#include <QPointer>
#include <QSize>

#include <utility>

using namespace Qt::StringLiterals;

namespace ModPlatform
{

namespace
{
void stopModModelJob(NetJob* job, QObject* receiver)
{
    if (job && job->isRunning())
    {
        job->disconnect(receiver);
        job->abort();
    }
}
}  // namespace

ListModel::ListModel(ModPage* parent)
    : QAbstractListModel(parent),
      m_parent(parent),
      m_logos(new LogoCache(
          parent->metaEntryBase(), parent->debugName() + u" Icon Download"_s,
          u"screenshot-placeholder"_s, LogoCache::Skip::EmptyUrl, this))
{
    connect(m_logos, &LogoCache::logoLoaded, this, &ListModel::onLogoLoaded);
}

ListModel::~ListModel()
{
    stopModModelJob(jobPtr.get(), this);
    stopModModelJob(m_info_job.get(), this);
    stopModModelJob(m_versions_job.get(), this);
}

QString ListModel::debugName() const
{
    return m_parent->debugName();
}

QIcon ListModel::cachedLogo(const QString& name) const
{
    return m_logos ? m_logos->cachedIcon(name) : QIcon();
}

/******** Make data requests ********/

void ListModel::fetchMore(const QModelIndex& parent)
{
    if (parent.isValid())
    {
        return;
    }
    if (nextSearchOffset == 0)
    {
        qCWarning(lcModPlatform) << "fetchMore with 0 offset is wrong...";
        return;
    }
    if (jobPtr && jobPtr->isRunning())
    {
        return;
    }
    performPaginatedSearch();
}

QVariant ListModel::data(const QModelIndex& index, int role) const
{
    const int row = index.row();
    if (row >= modpacks.size() || row < 0 || !index.isValid())
    {
        return {};
    }

    const auto& pack = modpacks.at(row);
    switch (role)
    {
        case Qt::ToolTipRole:
        {
            if (pack.description.length() > 100)
            {
                // some magic to prevent to long tooltips and replace html
                // linebreaks
                QStringView tooltip = QStringView(pack.description).first(97);
                if (const qsizetype br = tooltip.lastIndexOf("<br>"_L1);
                    br >= 0)
                {
                    tooltip = tooltip.first(br);
                }
                if (const qsizetype space = tooltip.lastIndexOf(u' ');
                    space >= 0)
                {
                    tooltip = tooltip.first(space);
                }
                return QString(tooltip + "..."_L1);
            }
            return pack.description;
        }
        case Qt::DecorationRole:
        {
            return m_logos->icon(pack.logoName, pack.logoUrl);
        }
        case Qt::SizeHintRole:
            return QSize(0, 58);
        case Qt::UserRole:
        {
            QVariant variant;
            variant.setValue(pack);
            return variant;
        }
            // Custom data
        case static_cast<int>(UserDataTypes::TITLE):
            return pack.name;
        case static_cast<int>(UserDataTypes::DESCRIPTION):
            return pack.description;
        case static_cast<int>(UserDataTypes::SELECTED):
            return m_parent->getDialog()->isModSelected(pack.name);
        default:
            break;
    }

    return {};
}

bool ListModel::setData(const QModelIndex& index, const QVariant& value,
                        int role)
{
    if (role != Qt::UserRole)
    {
        return false;
    }

    const int row = index.row();
    if (row >= modpacks.size() || row < 0 || !index.isValid())
    {
        return false;
    }

    modpacks[row] = value.value<ModPlatform::IndexedPack>();
    Q_EMIT dataChanged(index, index, {role});

    return true;
}

void ListModel::requestModVersions(const ModPlatform::IndexedPack& current,
                                   QModelIndex index)
{
    const auto& filter = m_parent->getFilter();

    stopModModelJob(m_versions_job.get(), this);

    m_versions_addon = current.addonId;
    m_versions_index = index;
    m_versions_job = m_parent->apiProvider()->getVersions(
        {m_versions_addon.toString(), filter.versions, filter.loaders,
         m_parent->resourceType()});
    connect(m_versions_job.get(), &NetJob::succeeded, this,
            &ListModel::versionRequestSucceeded);
    connect(m_versions_job.get(), &NetJob::failed, this,
            &ListModel::versionRequestFailed);
    m_versions_job->start();
}

void ListModel::performPaginatedSearch()
{
    const auto& filter = m_parent->getFilter();

    stopModModelJob(jobPtr.get(), this);
    searchState = None;

    ModAPI::SearchArgs args;
    args.offset = nextSearchOffset;
    args.search = currentSearchTerm;
    const auto sorts = getSorts();
    if (!sorts.empty())
    {
        const auto sort_index = static_cast<size_t>(
            qBound(0, currentSort, static_cast<int>(sorts.size()) - 1));
        args.sorting = QString(sorts[sort_index]);
    }
    args.loaders = filter.loaders;
    args.versions = filter.versions;
    args.type = m_parent->resourceType();
    args.side = filter.side;
    args.category_ids = filter.category_ids;
    args.open_source = filter.open_source;

    jobPtr =
        m_parent->apiProvider()->searchMods(std::move(args), debugName());
    connect(jobPtr.get(), &NetJob::succeeded, this,
            &ListModel::searchRequestSucceeded);
    connect(jobPtr.get(), &NetJob::failed, this,
            &ListModel::searchRequestFailed);
    connect(jobPtr.get(), &NetJob::aborted, this,
            &ListModel::searchRequestAborted);
    jobPtr->start();

    if (nextSearchOffset == 0)
    {
        searchExtra();
    }
}

bool ListModel::isPackInstalled(const ModPlatform::IndexedPack& pack) const
{
    const auto* dialog = m_parent->getDialog();
    if (dialog == nullptr || dialog->mods == nullptr)
    {
        return false;
    }

    const QString pack_id = pack.addonId.toString();
    if (pack_id.isEmpty())
    {
        return false;
    }

    for (const auto& resource : dialog->mods->all())
    {
        const auto metadata = resource->metadata();
        if (!metadata)
        {
            continue;
        }
        if (metadata->provider == pack.provider &&
            metadata->project_id.toString() == pack_id &&
            (pack.provider != ModPlatform::Provider::MODRINTH ||
             metadata->api_url == pack.apiUrl))
        {
            return true;
        }
    }
    return false;
}

void ListModel::addExtraPacks(const QList<ModPlatform::IndexedPack>& packs)
{
    const bool hide_installed = m_parent->getFilter().hide_installed;
    QList<ModPlatform::IndexedPack> new_packs;
    for (const auto& pack : packs)
    {
        if (hide_installed && isPackInstalled(pack))
        {
            continue;
        }
        const QString id = pack.addonId.toString();
        if (!m_listedIds.contains(id))
        {
            m_listedIds.insert(id);
            new_packs.append(pack);
        }
    }

    if (new_packs.isEmpty())
    {
        return;
    }

    beginInsertRows(QModelIndex(), 0, new_packs.size() - 1);
    new_packs.reserve(new_packs.size() + modpacks.size());
    new_packs.append(modpacks);
    modpacks = std::move(new_packs);
    endInsertRows();
}

NetJob::Ptr ListModel::createInfoJob(
    const ModPlatform::IndexedPack& current) const
{
    return m_parent->apiProvider()->getProject(current.addonId.toString());
}

void ListModel::requestModInfo(const ModPlatform::IndexedPack& current,
                               QModelIndex index)
{
    stopModModelJob(m_info_job.get(), this);

    m_info_addon = current.addonId;
    m_info_index = index;
    m_info_job = createInfoJob(current);
    connect(m_info_job.get(), &NetJob::succeeded, this,
            &ListModel::infoRequestSucceeded);
    m_info_job->start();
}

void ListModel::cancelCurrentRequests()
{
    stopModModelJob(m_info_job.get(), this);
    stopModModelJob(m_versions_job.get(), this);
}

void ListModel::refresh()
{
    // Only abort a search that is still going, a finished one never reports
    // back. Set the state first, aborting can report back right away.
    if (jobPtr && jobPtr->isRunning())
    {
        searchState = ResetRequested;
        jobPtr->abort();
        return;
    }
    else
    {
        beginResetModel();
        modpacks.clear();
        m_listedIds.clear();
        endResetModel();
        searchState = None;
    }
    nextSearchOffset = 0;
    m_empty_pages = 0;
    performPaginatedSearch();
}

bool ListModel::currentTermMatches(const QString& term,
                                   int sort) const noexcept
{
    return currentSearchTerm == term &&
           currentSearchTerm.isNull() == term.isNull() && currentSort == sort;
}

void ListModel::searchWithTerm(const QString& term, int sort, bool changed)
{
    if (currentTermMatches(term, sort) && !changed)
    {
        return;
    }

    currentSearchTerm = term;
    currentSort = sort;

    refresh();
}

/******** Request callbacks ********/

void ListModel::onLogoLoaded(const QString& logo)
{
    for (int i = 0; i < modpacks.size(); i++)
    {
        if (modpacks[i].logoName == logo)
        {
            Q_EMIT dataChanged(createIndex(i, 0), createIndex(i, 0),
                             {Qt::DecorationRole});
        }
    }
    Q_EMIT logoLoaded(logo);
}

void ListModel::searchRequestSucceeded()
{
    auto job = std::move(jobPtr);
    const QByteArray response = job->takeResponse();
    job.reset();

    QJsonParseError parse_error{};
    QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from " << debugName()
                   << " at " << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        searchState = Finished;
        return;
    }

    searchRequestFinished(doc);
}

void ListModel::searchRequestFinished(QJsonDocument& doc)
{

    QList<ModPlatform::IndexedPack> new_packs;
    const auto packs = documentToArray(doc);
    const bool hide_installed = m_parent->getFilter().hide_installed;

    for (const auto pack_raw : std::as_const(packs))
    {
        auto pack_obj = pack_raw.toObject();

        ModPlatform::IndexedPack pack;
        const auto pack_res = loadIndexedPack(pack, pack_obj);
        if (!pack_res)
        {
            qCWarning(lcModPlatform) << "Error while loading mod from "
                       << m_parent->debugName() << ": " << pack_res.error();
            continue;
        }

        if (hide_installed && isPackInstalled(pack))
        {
            continue;
        }

        // Projects found besides the search may be in it too
        const QString id = pack.addonId.toString();
        if (!m_listedIds.contains(id))
        {
            m_listedIds.insert(id);
            new_packs.append(pack);
        }
    }

    if (packs.size() < 25)
    {
        searchState = Finished;
    }
    else
    {
        nextSearchOffset += 25;
        searchState = CanPossiblyFetchMore;
    }

    // When you have a Qt build with assertions turned on, proceeding here will
    // abort the application
    if (new_packs.isEmpty())
    {
        if (searchState == CanPossiblyFetchMore && m_empty_pages < 5)
        {
            ++m_empty_pages;
            performPaginatedSearch();
        }
        return;
    }

    m_empty_pages = 0;
    beginInsertRows(QModelIndex(), modpacks.size(),
                    modpacks.size() + new_packs.size() - 1);
    modpacks.append(new_packs);
    endInsertRows();
}

void ListModel::searchRequestFailed(QString /*reason*/)
{
    bool network_error = false;
    bool api_outdated = false;
    if (jobPtr)
    {
        const auto failed_actions = jobPtr->getFailedActions();
        if (!failed_actions.isEmpty())
        {
            auto* failed_action = failed_actions.at(0);
            if (failed_action->httpStatusCode() == 409)
            {
                api_outdated = true;
            }
            else if (failed_action->httpStatusCode() == 0)
            {
                network_error = true;
            }
        }
    }
    jobPtr.reset();

    const bool reset_requested = (searchState == ResetRequested);
    searchState = reset_requested ? None : Finished;

    QPointer<ListModel> guard(this);
    if (network_error)
    {
        // Network error
        QMessageBox::critical(
            m_parent, tr("Error"),
            tr("A network error occurred. Could not load mods."));
    }
    else if (api_outdated)
    {
        // 409 Gone, notify user to update
        QMessageBox::critical(
            m_parent, tr("Error"),
            //: %1 is the platform name, %2 is the launcher name
            tr("%1 API version too old!\nPlease update %2!")
                .arg(m_parent->displayName(), QString::fromUtf8(BuildConfig.LAUNCHER_NAME)));
    }

    if (!guard)
    {
        return;
    }

    if (reset_requested && searchState == None && !jobPtr)
    {
        beginResetModel();
        modpacks.clear();
        m_listedIds.clear();
        endResetModel();

        nextSearchOffset = 0;
        performPaginatedSearch();
    }
}

void ListModel::searchRequestAborted()
{
    jobPtr.reset();

    // refresh() aborts the running search to start a new one
    if (searchState == ResetRequested)
    {
        beginResetModel();
        modpacks.clear();
        m_listedIds.clear();
        endResetModel();

        searchState = None;
        nextSearchOffset = 0;
        performPaginatedSearch();
    }
    else
    {
        searchState = Finished;
    }
}

void ListModel::infoRequestSucceeded()
{
    auto job = std::move(m_info_job);
    const QByteArray response = job->takeResponse();
    job.reset();

    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response for mod info at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return;
    }

    auto& pack = m_parent->getCurrent();
    if (pack.addonId != m_info_addon)
    {
        return;
    }

    qCDebug(lcModPlatform) << "Loading mod info";

    auto object_res = Json::requireObject(doc);
    if (!object_res)
    {
        qCDebug(lcModPlatform) << doc;
        qCWarning(lcModPlatform) << "Error while reading " << debugName()
                   << " mod info: " << object_res.error();
    }
    else
    {
        const auto info_res = loadExtraPackInfo(pack, object_res.value());
        if (!info_res)
        {
            qCDebug(lcModPlatform) << doc;
            qCWarning(lcModPlatform) << "Error while reading " << debugName()
                       << " mod info: " << info_res.error();
        }
    }

    // Check if the index is still valid for this mod or not
    if (pack.addonId == data(m_info_index, Qt::UserRole)
                            .value<ModPlatform::IndexedPack>()
                            .addonId)
    {
        // Cache info :^)
        QVariant new_pack;
        new_pack.setValue(pack);
        if (!setData(m_info_index, new_pack, Qt::UserRole))
        {
            qCWarning(lcModPlatform) << "Failed to cache mod info!";
        }
    }

    m_parent->updateUi();
}

void ListModel::versionRequestSucceeded()
{
    auto job = std::move(m_versions_job);
    const QByteArray response = job->takeResponse();
    job.reset();

    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response for "
                      "getting versions at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        if (m_versions_addon == m_parent->getCurrent().addonId)
        {
            m_parent->updateModVersions();
        }
        return;
    }

    auto& current = m_parent->getCurrent();
    if (m_versions_addon != current.addonId)
    {
        return;
    }

    auto versions_array =
        doc.isObject() ? Json::ensureArray(doc.object(), "data") : doc.array();

    const auto versions_res = loadIndexedPackVersions(current, versions_array);
    if (!versions_res)
    {
        qCDebug(lcModPlatform) << doc;
        qCWarning(lcModPlatform) << "Error while reading " << debugName()
                   << " mod version: " << versions_res.error();
    }

    // Cache info :^)
    // Only if the row still holds this mod, a new search may have put another
    // mod there meanwhile
    if (data(m_versions_index, Qt::UserRole)
            .value<ModPlatform::IndexedPack>()
            .addonId == current.addonId)
    {
        QVariant new_pack;
        new_pack.setValue(current);
        if (!setData(m_versions_index, new_pack, Qt::UserRole))
        {
            qCWarning(lcModPlatform) << "Failed to cache mod versions!";
        }
    }

    m_parent->updateModVersions();
}

void ListModel::versionRequestFailed(QString reason)
{
    qCWarning(lcModPlatform) << "Error while fetching" << debugName()
               << "mod versions:" << reason;
    m_versions_job.reset();
    if (m_versions_addon != m_parent->getCurrent().addonId)
    {
        return;
    }
    m_parent->updateModVersions();
}

}  // namespace ModPlatform

/******** Helpers ********/

std::list<Version> ModPlatform::ListModel::getMineVersions() const
{
    return m_parent->getFilter().versions;
}

#include "moc_ModModel.cpp"
