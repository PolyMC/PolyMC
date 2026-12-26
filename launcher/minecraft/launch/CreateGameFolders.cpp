#include "CreateGameFolders.h"
#include <memory>
#include "minecraft/MinecraftInstance.h"
#include "launch/LaunchTask.h"
#include "FileSystem.h"

using namespace Qt::StringLiterals;

CreateGameFolders::CreateGameFolders(LaunchTask* parent) : LaunchStep(parent)
{
}

void CreateGameFolders::executeTask()
{
    auto instance = m_parent->instance();
    std::shared_ptr<MinecraftInstance> minecraftInstance =
        std::dynamic_pointer_cast<MinecraftInstance>(instance);

    if (!FS::ensureFolderPathExists(minecraftInstance->gameRoot()))
    {
        Q_EMIT logLine(u"Couldn't create the main game folder"_s,
                     MessageLevel::Error);
        emitFailed(tr("Couldn't create the main game folder"));
        return;
    }

    // HACK: this is a workaround for MCL-3732 - 'server-resource-packs' folder
    // is created.
    if (!FS::ensureFolderPathExists(FS::pathCombine(
            minecraftInstance->gameRoot(), u"server-resource-packs"_s)))
    {
        Q_EMIT logLine(u"Couldn't create the 'server-resource-packs' folder"_s,
                     MessageLevel::Error);
    }
    emitSucceeded();
}

#include "moc_CreateGameFolders.cpp"
