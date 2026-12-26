#pragma once
#include <QList>
#include <QObject>
#include <QString>
#include <memory>
#include "BaseInstance.h"
#include "minecraft/MinecraftInstance.h"
#include <FileSystem.h>
#include "ui/pages/BasePage.h"
#include "ui/pages/BasePageProvider.h"
#include "ui/pages/instance/LogPage.h"
#include "ui/pages/instance/VersionPage.h"
#include "ui/pages/instance/ModFolderPage.h"
#include "ui/pages/instance/ResourcePackPage.h"
#include "ui/pages/instance/TexturePackPage.h"
#include "ui/pages/instance/ShaderPackPage.h"
#include "ui/pages/instance/NotesPage.h"
#include "ui/pages/instance/ScreenshotsPage.h"
#include "ui/pages/instance/InstanceSettingsPage.h"
#include "ui/pages/instance/OtherLogsPage.h"
#include "ui/pages/instance/WorldListPage.h"
#include "ui/pages/instance/ServersPage.h"
#include "ui/pages/instance/StoragePage.h"

class InstancePageProvider : public QObject, public BasePageProvider
{
    Q_OBJECT
public:
    explicit InstancePageProvider(InstancePtr parent)
    {
        inst = parent;
    }

    virtual ~InstancePageProvider() {}
    virtual QList<BasePage*> getPages() override
    {
        QList<BasePage*> values;
        values.append(new LogPage(inst));
        const std::shared_ptr<MinecraftInstance> onesix =
            std::dynamic_pointer_cast<MinecraftInstance>(inst);
        if (!onesix)
        {
            return values;
        }
        values.append(new VersionPage(onesix.get()));
        auto mods_page =
            new ModFolderPage(onesix.get(), onesix->loaderModList());
        mods_page->setFilter(QStringLiteral("%1 (*.zip *.jar *.litemod)"));
        values.append(mods_page);
        values.append(
            new CoreModFolderPage(onesix.get(), onesix->coreModList()));
        auto resource_pack_page =
            new ResourcePackPage(onesix.get(), onesix->resourcePackList());
        resource_pack_page->setFilter(QStringLiteral("%1 (*.zip)"));
        values.append(resource_pack_page);
        auto texture_pack_page =
            new TexturePackPage(onesix.get(), onesix->texturePackList());
        texture_pack_page->setFilter(QStringLiteral("%1 (*.zip)"));
        values.append(texture_pack_page);
        auto shader_pack_page =
            new ShaderPackPage(onesix.get(), onesix->shaderPackList());
        shader_pack_page->setFilter(QStringLiteral("%1 (*.zip)"));
        values.append(shader_pack_page);
        values.append(new NotesPage(onesix.get()));
        values.append(new WorldListPage(onesix.get(), onesix->worldList()));
        values.append(new ServersPage(onesix));
        values.append(new ScreenshotsPage(
            FS::pathCombine(onesix->gameRoot(), QStringLiteral("screenshots"))));
        values.append(new InstanceSettingsPage(onesix.get()));
        values.append(new StoragePage(onesix.get()));
        values.append(new OtherLogsPage(inst->getLogFileRoot(),
                                        onesix->getLogFileMatcher()));
        return values;
    }

    virtual QString dialogTitle() override
    {
        return tr("Edit Instance (%1)").arg(inst->name());
    }

protected:
    InstancePtr inst;
};
