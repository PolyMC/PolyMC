#include "BaseExternalTool.h"

#include "BaseInstance.h"

BaseExternalTool::BaseExternalTool(SettingsObjectPtr settings,
                                   InstancePtr instance, QObject* parent)
    : QObject(parent), m_instance(instance), globalSettings(settings)
{
}

BaseExternalTool::~BaseExternalTool()
{
}

BaseExternalToolFactory::~BaseExternalToolFactory()
{
}

#include "moc_BaseExternalTool.cpp"
