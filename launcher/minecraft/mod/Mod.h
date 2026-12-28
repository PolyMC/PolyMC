// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#pragma once

#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <memory>
#include <utility>

#include "QObjectPtr.h"
#include "Resource.h"
#include "ModDetails.h"
#include "MetadataHandler.h"

class Mod : public Resource
{
    Q_OBJECT
public:
    using Ptr = unique_qobject_ptr<Mod>;
    using WeakPtr = QPointer<Mod>;

    Mod() = default;
    Mod(const QFileInfo& file) : Resource(file)
    {
    }
    Mod(const QString& path) : Mod(QFileInfo(path))
    {
    }

    const ModDetails& details() const;
    QString name() const override;
    QString version() const override;
    QString homeurl() const override;
    QString description() const override;
    QStringList authors() const override;
    bool hidesFolderInfo() const noexcept override
    {
        return true;
    }

    [[nodiscard]] std::pair<int, bool> compare(const Resource& other,
                                               SortType type) const override;
    [[nodiscard]] bool applyFilter(QRegularExpression filter) const override;

    void finishResolvingWithDetails(ModDetails&& details);

protected:
    ModDetails m_local_details;
};
