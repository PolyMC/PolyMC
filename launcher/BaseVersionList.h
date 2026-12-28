/* Copyright 2013-2021 MultiMC Contributors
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

#include <QAbstractTableModel>
#include <QList>
#include <QObject>
#include <QString>
#include <QVariant>

#include "BaseVersion.h"
#include "tasks/Task.h"

class BaseVersionList : public QAbstractTableModel
{
    Q_OBJECT
public:
    enum ModelRoles
    {
        VersionPointerRole = Qt::UserRole,
        VersionRole,
        VersionIdRole,
        ParentVersionRole,
        RecommendedRole,
        TypeRole,
        PathRole,
        ArchitectureRole,
        TimeRole,
        SortRole
    };
    using RoleList = QList<int>;

    explicit BaseVersionList(QObject* parent = nullptr);

    virtual Task* getLoadTask() = 0;
    virtual bool isLoaded() = 0;
    virtual const BaseVersionPtr at(int i) const = 0;
    virtual int count() const = 0;

    QVariant data(const QModelIndex& index, int role) const override;
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    int columnCount(const QModelIndex& parent = QModelIndex()) const override;

    virtual RoleList providesRoles() const;
    virtual BaseVersionPtr findVersion(const QString& descriptor);
    virtual BaseVersionPtr getRecommended() const;

protected Q_SLOTS:
    virtual void updateListData(QList<BaseVersionPtr> versions) = 0;
};
