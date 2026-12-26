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
    const auto instance = m_parent->instance();
    const std::shared_ptr<MinecraftInstance> minecraft_instance =
        std::dynamic_pointer_cast<MinecraftInstance>(instance);

    if (!FS::ensureFolderPathExists(minecraft_instance->gameRoot()))
    {
        Q_EMIT logLine(u"Couldn't create the main game folder"_s,
                     MessageLevel::Error);
        emitFailed(tr("Couldn't create the main game folder"));
        return;
    }

    // HACK: this is a workaround for MCL-3732 - 'server-resource-packs' folder
    // is created.
    if (!FS::ensureFolderPathExists(FS::pathCombine(
            minecraft_instance->gameRoot(), u"server-resource-packs"_s)))
    {
        Q_EMIT logLine(u"Couldn't create the 'server-resource-packs' folder"_s,
                     MessageLevel::Error);
    }
    emitSucceeded();
}

#include "moc_CreateGameFolders.cpp"
