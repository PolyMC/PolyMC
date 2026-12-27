#pragma once

#include "Component.h"
#include "LaunchProfile.h"
#include "tasks/Task.h"
#include <memory>
#include <vector>
#include <QMap>
#include <QString>
#include <QTimer>

class MinecraftInstance;
using ComponentContainer = std::vector<ComponentPtr>;
using ComponentIndex = QMap<QString, Component*>;

struct PackProfileData
{
    // the instance this belongs to
    MinecraftInstance* m_instance;

    // the launch profile (volatile, temporary thing created on demand)
    std::shared_ptr<LaunchProfile> m_profile;

    // persistent list of components and related machinery
    ComponentContainer components;
    ComponentIndex componentIndex;
    bool dirty = false;
    QTimer m_saveTimer;
    Task::Ptr m_updateTask;
    bool loaded = false;
    bool interactionDisabled = true;
    bool m_last_update_succeeded = true;
    QString m_last_update_error;
};
