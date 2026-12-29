#pragma once

#include <QDir>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <memory>
#include <unordered_map>
#include <vector>

#include "ModDownloadTask.h"
#include "QObjectPtr.h"
#include "ReviewMessageBox.h"

#include "minecraft/mod/ResourceFolderModel.h"

#include "modplatform/CheckUpdateTask.h"
#include "modplatform/ModIndex.h"
#include "modplatform/ModTypes.h"

class MinecraftInstance;
class Resource;
class ConcurrentTask;
class QTreeWidgetItem;

class ModUpdateDialog final : public ReviewMessageBox
{
    Q_OBJECT
public:
    enum class CheckStatus
    {
        UpdatesAvailable,
        UpToDate,
        NothingChecked,
        Cancelled,
        Aborted
    };

    explicit ModUpdateDialog(QWidget* parent, ModPlatform::ResourceType type,
                             MinecraftInstance* instance,
                             ResourceFolderModel* model,
                             QList<Resource*>& candidates, bool update = true);
    ~ModUpdateDialog() override = default;

    void checkCandidates();

    QTreeWidgetItem* appendMod(const CheckUpdateTask::UpdatableMod& info);

    std::vector<unique_qobject_ptr<ModDownloadTask>> getTasks();
    QDir indexDir() const
    {
        return m_mod_model->indexDir();
    }

    [[nodiscard]] CheckStatus status() const noexcept
    {
        return m_status;
    }
    [[nodiscard]] qsizetype checkedCount() const noexcept
    {
        return m_checked_count;
    }

    bool ensureMetadata();

private Q_SLOTS:
    void onMetadataEnsured(Resource* resource);
    void onMetadataFailed(Resource* resource);
    void onFirstMetadataFailed(Resource* resource);

private:
    void onCheckFailed(Resource* resource, QString reason, QUrl recovery);
    void onCheckTaskFailed(QString reason);
    // Adds the new dependencies of the updates, returns false to abort
    bool resolveUpdateDependencies();

    QWidget* m_parent;

    ResourceFolderModel* m_mod_model;

    QList<Resource*>& m_candidates;
    QList<Resource*> m_modrinth_to_update;
    QList<Resource*> m_flame_to_update;
    QHash<QString, ModPlatform::Provider> m_fallback_provider;

    struct FailedMetadata
    {
        Resource* m_resource = nullptr;
        QString m_reason;
    };

    struct FailedCheckUpdate
    {
        Resource* m_resource = nullptr;
        QString m_reason;
        QUrl m_recovery_url;
    };

    QPointer<ConcurrentTask> m_second_try_metadata;
    QList<FailedMetadata> m_failed_metadata;
    QList<FailedCheckUpdate> m_failed_check_update;

    std::unordered_map<QTreeWidgetItem*, unique_qobject_ptr<ModDownloadTask>>
        m_tasks;
    ModPlatform::ResourceType m_type;
    QString m_typeString;
    QString m_type_plural;
    MinecraftInstance* m_instance;

    CheckStatus m_status = CheckStatus::NothingChecked;
    qsizetype m_checked_count = 0;

    bool m_update_mods = true;
};
