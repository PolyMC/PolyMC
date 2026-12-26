#pragma once
#include <QAbstractProxyModel>
#include <QHash>
#include <QList>
#include <QRegularExpression>
#include <QString>
#include <QStringView>
#include <QVariant>
#include <utility>
#include "BaseVersionList.h"

class VersionFilterModel;

class VersionFilter
{
public:
    VersionFilter() = default;

    static VersionFilter exact(QString pattern) noexcept
    {
        return VersionFilter(Mode::Exact, std::move(pattern));
    }

    static VersionFilter contains(QString pattern) noexcept
    {
        return VersionFilter(Mode::Contains, std::move(pattern));
    }

    static VersionFilter regexp(const QString& pattern)
    {
        return VersionFilter(QRegularExpression(pattern));
    }

    bool accepts(QStringView value) const
    {
        switch (m_mode)
        {
            case Mode::Exact:
                return value == m_pattern;
            case Mode::Contains:
                return value.contains(m_pattern);
            case Mode::Regexp:
                return m_regexp.matchView(value).hasMatch();
        }
        return false;
    }

private:
    enum class Mode
    {
        Exact,
        Contains,
        Regexp
    };

    VersionFilter(Mode mode, QString pattern) noexcept
        : m_mode(mode), m_pattern(std::move(pattern))
    {
    }

    explicit VersionFilter(QRegularExpression regexp)
        : m_mode(Mode::Regexp), m_regexp(std::move(regexp))
    {
        m_regexp.optimize();
    }

    Mode m_mode = Mode::Exact;
    QString m_pattern;
    QRegularExpression m_regexp;
};

class VersionProxyModel : public QAbstractProxyModel
{
    Q_OBJECT
public:
    enum Column
    {
        Name,
        ParentVersion,
        Branch,
        Type,
        Architecture,
        Path,
        Time
    };
    using FilterMap = QHash<BaseVersionList::ModelRoles, VersionFilter>;

public:
    VersionProxyModel(QObject* parent = nullptr);
    virtual ~VersionProxyModel() {};

    virtual int columnCount(
        const QModelIndex& parent = QModelIndex()) const override;
    virtual int rowCount(
        const QModelIndex& parent = QModelIndex()) const override;
    virtual QModelIndex mapFromSource(
        const QModelIndex& source) const override;
    virtual QModelIndex mapToSource(
        const QModelIndex& proxy) const override;
    virtual QModelIndex index(
        int row, int column,
        const QModelIndex& parent = QModelIndex()) const override;
    virtual QVariant data(const QModelIndex& index,
                          int role = Qt::DisplayRole) const override;
    virtual QVariant headerData(int section, Qt::Orientation orientation,
                                int role = Qt::DisplayRole) const override;
    virtual QModelIndex parent(const QModelIndex& child) const override;
    virtual void setSourceModel(QAbstractItemModel* model) override;

    const FilterMap& filters() const;
    void setFilter(const BaseVersionList::ModelRoles column,
                   VersionFilter filter);
    void clearFilters();
    QModelIndex getRecommended() const;
    QModelIndex getVersion(const QString& version) const;
    void setCurrentVersion(const QString& version);
private Q_SLOTS:

    void sourceDataChanged(const QModelIndex& first, const QModelIndex& last);

    void sourceAboutToBeReset();
    void sourceReset();

    void sourceRowsAboutToBeInserted(const QModelIndex& parent, int first,
                                     int last);
    void sourceRowsInserted(const QModelIndex& parent, int first, int last);

    void sourceRowsAboutToBeRemoved(const QModelIndex& parent, int first,
                                    int last);
    void sourceRowsRemoved(const QModelIndex& parent, int first, int last);

    void sourceLayoutAboutToBeChanged(
        const QList<QPersistentModelIndex>& parents,
        QAbstractItemModel::LayoutChangeHint hint);
    void sourceLayoutChanged(const QList<QPersistentModelIndex>& parents,
                             QAbstractItemModel::LayoutChangeHint hint);

private:
    QList<Column> m_columns;
    FilterMap m_filters;
    BaseVersionList::RoleList roles;
    VersionFilterModel* filterModel;
    QModelIndexList m_layoutChangePersistentIndexes;
    QList<QPersistentModelIndex> m_layoutChangeSourceIndexes;
    bool hasRecommended = false;
    bool hasLatest = false;
    QString m_currentVersion;
};
