#pragma once

#include <QHash>
#include <QList>
#include <QRegularExpression>
#include <QSortFilterProxyModel>
#include <QString>
#include <QStringView>
#include <QVariant>

#include <utility>

#include "BaseVersionList.h"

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

class VersionProxyModel : public QSortFilterProxyModel
{
    Q_OBJECT
public:
    enum Column
    {
        Name,
        Type,
        Architecture,
        Path,
        Time
    };
    using FilterMap = QHash<BaseVersionList::ModelRoles, VersionFilter>;

    explicit VersionProxyModel(QObject* parent = nullptr);
    ~VersionProxyModel() override = default;

    QVariant data(const QModelIndex& index,
                  int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role = Qt::DisplayRole) const override;
    void setSourceModel(QAbstractItemModel* model) override;

    const FilterMap& filters() const
    {
        return m_filters;
    }
    void setFilter(BaseVersionList::ModelRoles column, VersionFilter filter);
    void clearFilters();
    QModelIndex getRecommended() const;
    QModelIndex getVersion(const QString& version) const;
    void setCurrentVersion(const QString& version);

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override;

private:
    QList<Column> m_columns;
    FilterMap m_filters;
    BaseVersionList::RoleList m_roles;
    bool m_has_recommended = false;
    QString m_current_version;
};
