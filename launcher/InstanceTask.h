#pragma once

#include <QString>
#include <QStringList>
#include <QStringView>
#include <memory>
#include <utility>

#include "InstancePromptHandler.h"
#include "settings/SettingsObject.h"
#include "tasks/Task.h"

class MinecraftInstance;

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

    void setPromptHandler(std::shared_ptr<InstancePromptHandler> handler)
    {
        m_prompt_handler = std::move(handler);
    }

    [[nodiscard]] std::shared_ptr<InstancePromptHandler> promptHandler() const
    {
        return m_prompt_handler;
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
    [[nodiscard]] static QStringList collectBundledMods(
        const QString& gameroot);

protected:
    void setOverride(bool override)
    {
        m_override_existing = override;
    }

    [[nodiscard]] ExistingInstanceAction promptExistingInstanceUpdate(
        const QString& versionname) const;
    [[nodiscard]] InstanceNameChange promptChangeInstanceName(
        const QString& previous, const QString& updated) const;

    bool removeScheduledFiles(const QStringList& files);

protected: /* data */
    SettingsObjectPtr m_globalSettings;
    QString m_instIcon;
    QString m_instGroup;
    QString m_stagingPath;
    QString m_target_instance_id;
    std::shared_ptr<InstancePromptHandler> m_prompt_handler;

    bool m_override_existing = false;
};
