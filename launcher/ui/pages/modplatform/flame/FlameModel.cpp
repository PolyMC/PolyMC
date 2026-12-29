#include "FlameModel.h"
#include "Logging.h"
#include <Json.h>
#include "Application.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QUrl>

#include "net/Download.h"
#include "ui/pages/modplatform/LogoCache.h"

using namespace Qt::StringLiterals;

namespace Flame
{

ListModel::ListModel(QObject* parent)
    : QAbstractListModel(parent),
      m_logos(new LogoCache(u"FlamePacks"_s, u"Flame Icon Download"_s,
                            u"screenshot-placeholder"_s,
                            LogoCache::Skip::EmptyUrl, this))
{
    connect(m_logos, &LogoCache::logoLoaded, this, &ListModel::onLogoLoaded);
}

ListModel::~ListModel()
{
    if (jobPtr && jobPtr->isRunning())
    {
        jobPtr->disconnect(this);
        jobPtr->abort();
    }
}

int ListModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : modpacks.size();
}

int ListModel::columnCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : 1;
}

QVariant ListModel::data(const QModelIndex& index, int role) const
{
    const int row = index.row();
    if (row >= modpacks.size() || row < 0 || !index.isValid())
    {
        return {};
    }

    const IndexedPack& pack = modpacks.at(row);
    if (role == Qt::DisplayRole)
    {
        return pack.name;
    }
    else if (role == Qt::ToolTipRole)
    {
        if (pack.description.length() > 100)
        {
            // some magic to prevent to long tooltips and replace html
            // linebreaks
            QStringView tooltip = QStringView(pack.description).first(97);
            if (const qsizetype br = tooltip.lastIndexOf("<br>"_L1); br >= 0)
            {
                tooltip = tooltip.first(br);
            }
            if (const qsizetype space = tooltip.lastIndexOf(u' '); space >= 0)
            {
                tooltip = tooltip.first(space);
            }
            return QString(tooltip + "..."_L1);
        }
        return pack.description;
    }
    else if (role == Qt::DecorationRole)
    {
        return m_logos->icon(pack.logoName, pack.logoUrl);
    }
    else if (role == Qt::UserRole)
    {
        QVariant variant;
        variant.setValue(pack);
        return variant;
    }

    return QVariant();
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

    modpacks[row] = value.value<Flame::IndexedPack>();
    Q_EMIT dataChanged(index, index, {role});

    return true;
}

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

QString ListModel::logoPath(const QString& logo, const QString& url)
{
    return m_logos->path(logo, url);
}

QIcon ListModel::cachedLogo(const QString& logo) const
{
    return m_logos ? m_logos->cachedIcon(logo) : QIcon();
}

Qt::ItemFlags ListModel::flags(const QModelIndex& index) const
{
    return QAbstractListModel::flags(index);
}

bool ListModel::canFetchMore(const QModelIndex& /*parent*/) const
{
    return searchState == CanPossiblyFetchMore;
}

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

void ListModel::performPaginatedSearch()
{
    if (jobPtr && jobPtr->isRunning())
    {
        jobPtr->disconnect(this);
        jobPtr->abort();
    }
    searchState = None;

    NetJob* net_job = new NetJob(u"Flame::Search"_s, APPLICATION->network());
    const QString search_url =
        u"https://api.curseforge.com/v1/mods/search?"
        "gameId=432&"
        "classId=4471&"
        "index=%1&"
        "pageSize=25&"
        "searchFilter=%2&"
        "sortField=%3&"
        "sortOrder=desc"_s
            // Encode the search, and fill everything in at once: with chained
            // arg() calls, something like %3 in the search would get replaced
            // by the next one
            .arg(QString::number(nextSearchOffset),
                 QString::fromUtf8(QUrl::toPercentEncoding(currentSearchTerm)),
                 QString::number(currentSort + 1));

    net_job->addNetAction(Net::Download::makeByteArray(QUrl(search_url)));
    jobPtr.reset(net_job);
    jobPtr->start();
    QObject::connect(net_job, &NetJob::succeeded, this,
                     &ListModel::searchRequestFinished);
    QObject::connect(net_job, &NetJob::failed, this,
                     &ListModel::searchRequestFailed);
    QObject::connect(net_job, &NetJob::aborted, this,
                     &ListModel::onSearchAborted);
}

void ListModel::onSearchAborted()
{
    searchRequestFailed({});
}

void ListModel::searchWithTerm(const QString& term, int sort)
{
    if (currentSearchTerm == term &&
        currentSearchTerm.isNull() == term.isNull() && currentSort == sort)
    {
        return;
    }
    currentSearchTerm = term;
    currentSort = sort;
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
        endResetModel();
        searchState = None;
    }
    nextSearchOffset = 0;
    performPaginatedSearch();
}

void ListModel::searchRequestFinished()
{
    auto job = std::move(jobPtr);
    const QByteArray response = job->takeResponse();
    job.reset();

    QJsonParseError parse_error;
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform)
            << "Error while parsing JSON response from CurseForge at "
            << parse_error.offset << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return;
    }

    QList<Flame::IndexedPack> new_packs;
    const auto packs = Json::ensureArray(doc.object(), "data");
    for (const auto pack_raw : packs)
    {
        auto pack_object = pack_raw.toObject();

        Flame::IndexedPack pack;
        const auto pack_res = Flame::loadIndexedPack(pack, pack_object);
        if (!pack_res)
        {
            qCWarning(lcModPlatform)
                << "Error while loading pack from CurseForge: "
                << pack_res.error();
            continue;
        }
        new_packs.append(pack);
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
        return;
    }

    beginInsertRows(QModelIndex(), modpacks.size(),
                    modpacks.size() + new_packs.size() - 1);
    modpacks.append(new_packs);
    endInsertRows();
}

void ListModel::searchRequestFailed(QString /*reason*/)
{
    jobPtr.reset();

    if (searchState == ResetRequested)
    {
        beginResetModel();
        modpacks.clear();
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

}  // namespace Flame

#include "moc_FlameModel.cpp"
