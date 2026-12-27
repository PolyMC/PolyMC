#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QVariant>

#include <list>

#include "Result.h"
#include "modplatform/ModIndex.h"
#include "net/NetJob.h"

class LogoCache;
class ModPage;
class Version;

namespace ModPlatform
{

class ListModel : public QAbstractListModel
{
    Q_OBJECT

public:
    ListModel(ModPage* parent);
    ~ListModel() override;

    inline int rowCount(const QModelIndex& parent) const override
    {
        return parent.isValid() ? 0 : modpacks.size();
    };
    inline int columnCount(const QModelIndex& parent) const override
    {
        return parent.isValid() ? 0 : 1;
    };
    inline Qt::ItemFlags flags(const QModelIndex& index) const override
    {
        return QAbstractListModel::flags(index);
    };

    QString debugName() const;
    [[nodiscard]] QIcon cachedLogo(const QString& name) const;

    /* Retrieve information from the model at a given index with the given role
     */
    QVariant data(const QModelIndex& index, int role) const override;
    bool setData(const QModelIndex& index, const QVariant& value,
                 int role) override;

    inline NetJob* activeJob() const noexcept
    {
        return jobPtr.get();
    }

    /* Ask the API for more information */
    void fetchMore(const QModelIndex& parent) override;
    void refresh();
    bool currentTermMatches(const QString& term, int sort) const noexcept;
    void searchWithTerm(const QString& term, int sort, bool changed);
    void requestModInfo(const ModPlatform::IndexedPack& current,
                        QModelIndex index);
    void requestModVersions(const ModPlatform::IndexedPack& current,
                            QModelIndex index);
    void cancelCurrentRequests();

    [[nodiscard]] virtual Result<> loadIndexedPack(
        ModPlatform::IndexedPack& pack, QJsonObject& obj) noexcept = 0;
    [[nodiscard]] virtual Result<> loadExtraPackInfo(
        ModPlatform::IndexedPack& /*pack*/, QJsonObject& /*obj*/) noexcept
    {
        return {};
    }
    [[nodiscard]] virtual Result<> loadIndexedPackVersions(
        ModPlatform::IndexedPack& pack, QJsonArray& arr) noexcept = 0;

    inline bool canFetchMore(const QModelIndex& /*parent*/) const override
    {
        return searchState == CanPossiblyFetchMore;
    };

Q_SIGNALS:
    void logoLoaded(const QString& logo);

public Q_SLOTS:
    void searchRequestSucceeded();
    void searchRequestFailed(QString reason);
    void searchRequestAborted();

    void infoRequestSucceeded();

    void versionRequestSucceeded();
    void versionRequestFailed(QString reason);

protected Q_SLOTS:
    void performPaginatedSearch();

protected:
    virtual NetJob::Ptr createInfoJob(const ModPlatform::IndexedPack& current,
                                      QByteArray* response) const;
    // Called when a new search starts, to look for packs the search can't
    // find, added with addExtraPacks()
    virtual void searchExtra()
    {
    }
    // Adds packs at the top, unless the list has them already
    void addExtraPacks(const QList<ModPlatform::IndexedPack>& packs);

    virtual QJsonArray documentToArray(QJsonDocument& doc) const = 0;
    virtual const char** getSorts() const = 0;

    inline std::list<Version> getMineVersions() const;

private:
    bool isPackInstalled(const ModPlatform::IndexedPack& pack) const;
    void onLogoLoaded(const QString& logo);
    void searchRequestFinished(QJsonDocument& doc);

protected:
    ModPage* m_parent;

    QList<ModPlatform::IndexedPack> modpacks;
    QSet<QString> m_listedIds;

    LogoCache* m_logos;

    QString currentSearchTerm;
    int currentSort = 0;
    int nextSearchOffset = 0;
    int m_empty_pages = 0;
    enum SearchState
    {
        None,
        CanPossiblyFetchMore,
        ResetRequested,
        Finished
    } searchState = None;

    NetJob::Ptr jobPtr;
    QByteArray m_search_response;

    NetJob::Ptr m_info_job;
    QByteArray m_info_response;
    QVariant m_info_addon;
    QPersistentModelIndex m_info_index;

    NetJob::Ptr m_versions_job;
    QByteArray m_versions_response;
    QVariant m_versions_addon;
    QPersistentModelIndex m_versions_index;
};
}  // namespace ModPlatform
