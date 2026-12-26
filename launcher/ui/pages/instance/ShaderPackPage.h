// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include <QIcon>
#include <QModelIndex>
#include <QString>

#include <memory>

#include "Application.h"
#include "DownloadableResourcesPage.h"

#include "minecraft/MinecraftInstance.h"
#include "minecraft/mod/ShaderPackFolderModel.h"
#include "ui_ExternalResourcesPage.h"

class ShaderPackPage : public DownloadableResourcesPage
{
    Q_OBJECT
public:
    explicit ShaderPackPage(MinecraftInstance* instance,
                            ShaderPackFolderModel* model,
                            QWidget* parent = nullptr);
    virtual ~ShaderPackPage()
    {
    }

    QString displayName() const override
    {
        return tr("Shader packs");
    }

    QIcon icon() const override
    {
        return APPLICATION->getThemedIcon(QStringLiteral("shaderpacks"));
    }

    QString id() const override
    {
        return QStringLiteral("shaderpacks");
    }

    QString helpPage() const override
    {
        return QStringLiteral("Shader-packs");
    }

    virtual bool shouldDisplay() const override
    {
        return true;
    }
public Q_SLOTS:
    bool onSelectionChanged(const QModelIndex& current,
                            const QModelIndex& /*previous*/) override
    {
        const auto source_current = m_filterModel->mapToSource(current);
        const int row = source_current.row();
        ui->frame->updateWithResource(m_model->at(row));
        return true;
    }

private Q_SLOTS:
    void installShaderPacks();
};
