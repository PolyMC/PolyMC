/* Copyright 2015-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QVariant>
#include <memory>

#include "BaseEntity.h"

class Task;

namespace Meta
{
class Version;
class VersionList;
using VersionListPtr = std::shared_ptr<VersionList>;
using VersionPtr = std::shared_ptr<Version>;

class Index : public QAbstractListModel, public BaseEntity
{
    Q_OBJECT
public:
    explicit Index(QObject* parent = nullptr);
    explicit Index(const QVector<VersionListPtr>& lists,
                   QObject* parent = nullptr);

    enum
    {
        UidRole = Qt::UserRole,
        NameRole,
        ListPtrRole
    };

    QVariant data(const QModelIndex& index, int role) const override;
    int rowCount(const QModelIndex& parent) const override;
    int columnCount(const QModelIndex& parent) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role) const override;

    QString localFilename() const override
    {
        return QStringLiteral("index.json");
    }

    // queries
    VersionListPtr get(const QString& uid);
    VersionPtr get(const QString& uid, const QString& version);
    bool hasUid(const QString& uid) const noexcept;

    QVector<VersionListPtr> lists() const noexcept
    {
        return m_lists;
    }

public:  // for usage by parsers only
    void merge(const std::shared_ptr<Index>& other);
    [[nodiscard]] Result<> parse(const QJsonObject& obj) noexcept override;

private Q_SLOTS:
    void versionListNameChanged();

private:
    QVector<VersionListPtr> m_lists;
    QHash<QString, VersionListPtr> m_uids;

    void connectVersionList(const VersionListPtr& list);
};
}  // namespace Meta
