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

#include "BaseEntity.h"
#include "BaseVersion.h"
#include "BaseVersionList.h"
#include "tasks/Task.h"
#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QVariant>
#include <memory>

namespace Meta
{
class Version;
class VersionList;
using VersionPtr = std::shared_ptr<Version>;
using VersionListPtr = std::shared_ptr<VersionList>;

class VersionList : public BaseVersionList, public BaseEntity
{
    Q_OBJECT
    Q_PROPERTY(QString uid READ uid CONSTANT)
    Q_PROPERTY(QString name READ name NOTIFY nameChanged)
public:
    explicit VersionList(const QString& uid, QObject* parent = nullptr);

    enum Roles
    {
        UidRole = Qt::UserRole + 100,
        TimeRole,
        RequiresRole,
        VersionPtrRole
    };

    Task* getLoadTask() override;
    bool isLoaded() override;
    const BaseVersionPtr at(int i) const override;
    int count() const override;

    BaseVersionPtr getRecommended() const override;

    QVariant data(const QModelIndex& index, int role) const override;
    RoleList providesRoles() const override;
    QHash<int, QByteArray> roleNames() const override;

    QString localFilename() const override;

    QString uid() const noexcept
    {
        return m_uid;
    }
    QString name() const noexcept
    {
        return m_name;
    }
    QString humanReadable() const noexcept;

    VersionPtr getVersion(const QString& version);
    bool hasVersion(const QString& version) const noexcept;

    QVector<VersionPtr> versions() const noexcept
    {
        return m_versions;
    }

public:  // for usage only by parsers
    void setName(const QString& name);
    void setVersions(const QVector<VersionPtr>& versions);
    void merge(const VersionListPtr& other);
    void mergeFromIndex(const VersionListPtr& other);
    [[nodiscard]] Result<> parse(const QJsonObject& obj) noexcept override;

Q_SIGNALS:
    void nameChanged(const QString& name);

protected Q_SLOTS:
    void updateListData(QList<BaseVersionPtr>) override
    {
    }

private Q_SLOTS:
    void versionRequiresChanged();
    void versionTimeChanged();
    void versionTypeChanged();

private:
    QVector<VersionPtr> m_versions;
    QHash<QString, VersionPtr> m_lookup;
    QHash<const QObject*, int> m_versionRows;
    QString m_uid;
    QString m_name;

    VersionPtr m_recommended;

    void setupAddedVersion(const int row, const VersionPtr& version);
    int rowForSender() const;
};
}  // namespace Meta
