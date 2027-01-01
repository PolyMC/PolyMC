#pragma once

#include <QString>
#include <QStringList>
#include <QStringView>
#include <utility>

#include "settings/SettingsObject.h"
#include "tasks/Task.h"

class MinecraftInstance;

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

    [[nodiscard]] static QString gameDirName(
        const MinecraftInstance* instance,
        QStringView default_name = u"minecraft");
    static void copyInstanceConfig(const MinecraftInstance* instance,
                                   const QString& staging_path);
    [[nodiscard]] static bool hasPackFile(const QString& game_root,
                                          QStringView relative_path);
    [[nodiscard]] static bool isProtectedWorldPath(const QString& game_root,
                                                   const QString& path);
    static void schedulePackFileRemoval(const QString& base_root,
                                        QStringView relative_path,
                                        QStringList& out,
                                        const QString& game_root = QString());

protected:
    enum class ExistingInstanceAction
    {
        CreateNew,
        UpdateExisting,
        Cancel
    };

    void setOverride(bool override)
    {
        m_override_existing = override;
    }

    [[nodiscard]] ExistingInstanceAction promptExistingInstanceUpdate(
        QWidget* parent, const QString& versionname) const;

    bool removeScheduledFiles(const QStringList& files);

protected: /* data */
    SettingsObjectPtr m_globalSettings;
    QString m_instIcon;
    QString m_instGroup;
    QString m_stagingPath;
    QString m_target_instance_id;

    bool m_override_existing = false;
};
