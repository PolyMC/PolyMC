#include "VanillaInstanceCreationTask.h"

#include <memory>
#include <utility>

#include "FileSystem.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "settings/INISettingsObject.h"

using namespace Qt::StringLiterals;

VanillaCreationTask::VanillaCreationTask(BaseVersionPtr version, QString loader,
                                         BaseVersionPtr loader_version)
    : InstanceCreationTask(),
      m_version(std::move(version)),
      m_using_loader(true),
      m_loader(std::move(loader)),
      m_loader_version(std::move(loader_version))
{
}

void VanillaCreationTask::startCreation()
{
    setStatus(tr("Creating instance from version %1").arg(m_version->name()));

    auto instance_settings = std::make_shared<INISettingsObject>(
        FS::pathCombine(m_stagingPath, u"instance.cfg"_s));
    instance_settings->suspendSave();
    {
        MinecraftInstance inst(m_globalSettings, instance_settings,
                               m_stagingPath);
        auto components = inst.getPackProfile();
        components->buildingFromScratch();
        components->setComponentVersion(u"net.minecraft"_s,
                                        m_version->descriptor(), true);
        if (m_using_loader)
        {
            components->setComponentVersion(m_loader,
                                            m_loader_version->descriptor());
        }

        inst.setName(name());
        inst.setIconKey(m_instIcon);
    }
    instance_settings->resumeSave();

    finishCreation(true);
}

#include "moc_VanillaInstanceCreationTask.cpp"
