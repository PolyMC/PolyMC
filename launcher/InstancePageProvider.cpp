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

#include "InstancePageProvider.h"

#include <QCoreApplication>

#include <utility>

#include "BaseInstance.h"
#include "FileSystem.h"
#include "minecraft/MinecraftInstance.h"
#include "ui/pages/instance/InstanceSettingsPage.h"
#include "ui/pages/instance/LogPage.h"
#include "ui/pages/instance/ModFolderPage.h"
#include "ui/pages/instance/NotesPage.h"
#include "ui/pages/instance/OtherLogsPage.h"
#include "ui/pages/instance/ResourcePackPage.h"
#include "ui/pages/instance/ScreenshotsPage.h"
#include "ui/pages/instance/ServersPage.h"
#include "ui/pages/instance/ShaderPackPage.h"
#include "ui/pages/instance/StoragePage.h"
#include "ui/pages/instance/TexturePackPage.h"
#include "ui/pages/instance/VersionPage.h"
#include "ui/pages/instance/WorldListPage.h"

using namespace Qt::StringLiterals;

InstancePageProvider::InstancePageProvider(
    std::shared_ptr<BaseInstance> instance)
    : m_inst(std::move(instance))
{
}

InstancePageProvider::~InstancePageProvider() = default;

QList<BasePage*> InstancePageProvider::getPages()
{
    QList<BasePage*> values;
    values.append(new LogPage(m_inst));

    const std::shared_ptr<MinecraftInstance> onesix =
        std::dynamic_pointer_cast<MinecraftInstance>(m_inst);
    if (!onesix)
    {
        return values;
    }

    values.append(new VersionPage(onesix.get()));

    auto* mods_page = new ModFolderPage(onesix.get(), onesix->loaderModList());
    mods_page->setFilter(u"%1 (*.zip *.jar *.litemod)"_s);
    values.append(mods_page);

    values.append(new CoreModFolderPage(onesix.get(), onesix->coreModList()));

    auto* resource_pack_page =
        new ResourcePackPage(onesix.get(), onesix->resourcePackList());
    resource_pack_page->setFilter(u"%1 (*.zip)"_s);
    values.append(resource_pack_page);

    auto* texture_pack_page =
        new TexturePackPage(onesix.get(), onesix->texturePackList());
    texture_pack_page->setFilter(u"%1 (*.zip)"_s);
    values.append(texture_pack_page);

    auto* shader_pack_page =
        new ShaderPackPage(onesix.get(), onesix->shaderPackList());
    shader_pack_page->setFilter(u"%1 (*.zip)"_s);
    values.append(shader_pack_page);

    values.append(new NotesPage(onesix.get()));
    values.append(new WorldListPage(onesix.get(), onesix->worldList()));
    values.append(new ServersPage(onesix));
    values.append(
        new ScreenshotsPage(FS::pathCombine(onesix->gameRoot(), u"screenshots"_s)));
    values.append(new InstanceSettingsPage(onesix.get()));
    values.append(new StoragePage(onesix.get()));
    values.append(
        new OtherLogsPage(m_inst->getLogFileRoot(), onesix->getLogFileMatcher()));
    return values;
}

QString InstancePageProvider::dialogTitle()
{
    return QCoreApplication::translate("InstancePageProvider",
                                       "Edit Instance (%1)")
        .arg(m_inst->name());
}
