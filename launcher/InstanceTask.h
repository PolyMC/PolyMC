#pragma once

#include <QString>
#include <QStringList>
#include <QStringView>
#include <utility>

#include "Result.h"
#include "modplatform/helpers/ModpackInstallPolicy.h"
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

    void setInstallPolicy(ModPlatform::ModpackInstallPolicy policy)
    {
        m_install_policy = std::move(policy);
    }

    [[nodiscard]] const ModPlatform::ModpackInstallPolicy& installPolicy()
        const noexcept
    {
        return m_install_policy;
    }

    [[nodiscard]] const ModPlatform::ModpackActionRequired& actionRequired()
        const noexcept
    {
        return m_action_required;
    }

    [[nodiscard]] const QList<ModPlatform::BlockedModInfo>& blockedMods()
        const noexcept
    {
        return m_blocked_mods;
    }

    [[nodiscard]] const QList<ModPlatform::UntrustedModInfo>& untrustedMods()
        const noexcept
    {
        return m_untrusted_mods;
    }

    [[nodiscard]] bool wasNetworkError() const noexcept
    {
        return m_network_error;
    }

    [[nodiscard]] bool wasNotFoundError() const noexcept
    {
        return m_not_found_error;
    }

    [[nodiscard]] bool wasAuthError() const noexcept
    {
        return m_auth_error;
    }

    void requestAbort() noexcept
    {
        m_abort_requested = true;
    }

    [[nodiscard]] bool isAbortRequested() const noexcept
    {
        return m_abort_requested;
    }

    // Invoked by InstanceList::commitStagedInstance() during the
    // non-cancelable commit phase (after world preservation succeeds and
    // before merging staged files into the destination).
    [[nodiscard]] virtual Result<> applyPreCommitChanges();

    // Invoked by InstanceList::commitStagedInstance() after staged files have
    // been merged and the existing instance reloaded its settings from disk.
    virtual void applyPostCommitChanges(MinecraftInstance* target);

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

    void setActionRequired(ModPlatform::ModpackActionRequired action)
    {
        m_action_required = std::move(action);
    }

    void setNetworkError(bool is_network_error) noexcept
    {
        m_network_error = is_network_error;
    }

    void setNotFoundError(bool is_not_found_error) noexcept
    {
        m_not_found_error = is_not_found_error;
    }

    void setAuthError(bool is_auth_error) noexcept
    {
        m_auth_error = is_auth_error;
    }

    [[nodiscard]] Result<> removeScheduledFilesForCommit(
        const QStringList& files);
    bool removeScheduledFiles(const QStringList& files);

protected: /* data */
    SettingsObjectPtr m_globalSettings;
    QString m_instIcon;
    QString m_instGroup;
    QString m_stagingPath;
    QString m_target_instance_id;

    bool m_override_existing = false;
    bool m_abort_requested = false;
    bool m_network_error = false;
    bool m_not_found_error = false;
    bool m_auth_error = false;
    ModPlatform::ModpackInstallPolicy m_install_policy;
    ModPlatform::ModpackActionRequired m_action_required;
    QList<ModPlatform::BlockedModInfo> m_blocked_mods;
    QList<ModPlatform::UntrustedModInfo> m_untrusted_mods;
};
