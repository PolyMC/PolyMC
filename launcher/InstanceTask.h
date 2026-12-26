#pragma once

#include <QString>
#include <utility>

#include "settings/SettingsObject.h"
#include "tasks/Task.h"

/* Helpers */
enum class InstanceNameChange
{
    ShouldChange,
    ShouldKeep
};
[[nodiscard]] InstanceNameChange askForChangingInstanceName(
    QWidget* parent, const QString& previous, const QString& updated);

struct InstanceName
{
public:
    InstanceName() = default;
    InstanceName(QString name, QString version)
        : m_original_name(std::move(name)),
          m_original_version(std::move(version))
    {
    }

    [[nodiscard]] QString modifiedName() const;
    [[nodiscard]] QString originalName() const;
    [[nodiscard]] QString name() const;
    [[nodiscard]] QString version() const;

    void setName(const QString& name)
    {
        m_modified_name = name;
    }
    void setName(const InstanceName& other);

protected:
    QString m_original_name;
    QString m_original_version;

    QString m_modified_name;
};

class InstanceTask : public Task, public InstanceName
{
    Q_OBJECT
public:
    InstanceTask();
    ~InstanceTask() override = default;

    void setParentSettings(SettingsObjectPtr settings)
    {
        m_globalSettings = std::move(settings);
    }

    void setStagingPath(const QString& path)
    {
        m_stagingPath = path;
    }

    void setIcon(const QString& icon)
    {
        m_instIcon = icon;
    }

    void setGroup(const QString& group)
    {
        m_instGroup = group;
    }
    QString group() const
    {
        return m_instGroup;
    }

    bool shouldOverride() const
    {
        return m_override_existing;
    }

    void setTargetInstanceId(const QString& id)
    {
        m_target_instance_id = id;
    }

    [[nodiscard]] QString targetInstanceId() const
    {
        return m_target_instance_id;
    }

protected:
    void setOverride(bool override)
    {
        m_override_existing = override;
    }

protected: /* data */
    SettingsObjectPtr m_globalSettings;
    QString m_instIcon;
    QString m_instGroup;
    QString m_stagingPath;
    QString m_target_instance_id;

    bool m_override_existing = false;
};
