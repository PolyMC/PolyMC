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
 *      Copyright 2020-2021 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include <QObject>
#include <QPointer>
#include <QString>
#include <QVector>
#include <QWidget>

#include "meta/VersionList.h"
#include "modplatform/atlauncher/ATLPackInstallTask.h"
#include "modplatform/atlauncher/ATLPackManifest.h"

class AtlUserInteractionSupportImpl : public QObject,
                                      public ATLauncher::UserInteractionSupport
{
    Q_OBJECT

public:
    AtlUserInteractionSupportImpl(QWidget* widget, QObject* parent = nullptr);

private:
    QString chooseVersion(Meta::VersionListPtr vlist,
                          QString minecraft) override;
    QVector<QString> chooseOptionalMods(
        const QString& pack, const QString& safename,
        const ATLauncher::PackVersion& version,
        QVector<ATLauncher::VersionMod> mods) override;
    void displayMessage(QString message) override;
    [[nodiscard]] QWidget* parentWidget() const override
    {
        return m_parent.data();
    }

private:
    QPointer<QWidget> m_parent;
};
