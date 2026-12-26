// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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
 */

#pragma once

#include <QList>
#include <QString>
#include <memory>

#include "ui/pages/BasePageProvider.h"

class MinecraftInstance;

class InstancePageProvider : public BasePageProvider
{
public:
    explicit InstancePageProvider(std::shared_ptr<MinecraftInstance> instance);
    ~InstancePageProvider() override;

    QList<BasePage*> getPages() override;
    QString dialogTitle() override;

private:
    std::shared_ptr<MinecraftInstance> m_inst;
};
