#include "VanillaInstanceCreationTask.h"

#include <memory>
#include <utility>

#include "FileSystem.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

VanillaCreationTask::VanillaCreationTask(BaseVersionPtr version, QString loader,
                                         BaseVersionPtr loaderversion)
    : InstanceCreationTask(),
      m_version(std::move(version)),
      m_using_loader(true),
      m_loader(std::move(loader)),
      m_loader_version(std::move(loaderversion))
{
}

void VanillaCreationTask::startCreation()
{
    setStatus(tr("Creating instance from version %1").arg(m_version->name()));

    const auto instance_settings = std::make_shared<SettingsObject>(
        FS::pathCombine(m_stagingPath, u"instance.cfg"_s));
    instance_settings->suspendSave();
    bool saved_components = false;
    {
        MinecraftInstance instance(m_globalSettings, instance_settings,
                                   m_stagingPath);
        const auto components = instance.getPackProfile();
        components->buildingFromScratch();
        saved_components = components->setComponentVersion(
            u"net.minecraft"_s, m_version->descriptor(), true);
        if (saved_components && m_using_loader)
        {
            saved_components = components->setComponentVersion(
                m_loader, m_loader_version->descriptor());
        }
        if (saved_components)
        {
            saved_components = components->saveNow();
        }

        instance.setName(name());
        instance.setIconKey(m_instIcon);
    }
    const bool saved_settings = instance_settings->resumeSave();
    if (!saved_components || !saved_settings)
    {
        emitFailed(tr("Failed to save instance configuration."));
        return;
    }

    finishCreation();
}

#include "moc_VanillaInstanceCreationTask.cpp"
