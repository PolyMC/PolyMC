// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <memory>
#include <QByteArray>
#include <QDialog>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <QVector>

#include <cstdint>

#include "meta/Version.h"
#include "minecraft/MinecraftInstance.h"
#include "modplatform/atlauncher/ATLPackIndex.h"
#include "modplatform/flame/FlamePackIndex.h"
#include "modplatform/ftb/FTBPackManifest.h"
#include "net/NetJob.h"
#include "tasks/Task.h"

namespace Ui
{
class UpdateModpackDialog;
}

class InstanceTask;

class UpdateModpackDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit UpdateModpackDialog(InstancePtr instance,
                                 QWidget* parent = nullptr);
    ~UpdateModpackDialog() override;

private Q_SLOTS:
    void onMatchChanged(int index);
    void onVersionChanged(int index);
    void onRefreshClicked();
    void onUpdateClicked();

    void onVersionsJobFinished();
    void onChangelogJobFinished();
    void onFlameSearchFinished();
    void onGtnhVersionsLoaded();
    void onGtnhVersionLoaded();

private:
    enum class Platform
    {
        Unknown,
        Modrinth,
        Flame,
        FTB,
        ATLauncher,
        GTNH,
    };

    struct VersionEntry
    {
        QString label;
        QString version_id;
        QString version_name;
        QString download_url;
        QString changelog;
        QString source;
        int64_t numeric_id = 0;
        bool is_current = false;
    };

    [[nodiscard]] Platform platform() const;
    [[nodiscard]] QString effectivePackId() const;
    [[nodiscard]] QString effectivePackName() const;
    [[nodiscard]] QString providerDisplayName() const;
    [[nodiscard]] QString packWebsiteUrl() const;

    void stopNetworkJobs();
    void updateHeader();
    void updateControlsState();
    void beginFetch(const QString& status_text, const QString& combo_text);
    void startFetch();
    void startFlameAutoMatch();

    void parseModrinthVersions(const QByteArray& response);
    void parseFlameVersions(const QByteArray& response);
    void parseFtbVersions(const QByteArray& response);
    void parseAtlVersions(const QByteArray& response);
    void showGtnhVersion(int index);

    void populateVersions();
    void setFailState(const QString& message);
    void showChangelog(const QString& content, bool markdown);
    void fetchChangelog(int64_t id, const QUrl& url);
    bool runUpdateTask(InstanceTask* task);

    std::unique_ptr<Ui::UpdateModpackDialog> ui;
    InstancePtr m_inst;

    bool m_loaded = false;
    bool m_fetching = false;
    int m_current_index = -1;
    QString m_resolved_pack_id;
    QString m_resolved_pack_name;
    QString m_resolved_website_url;

    QVector<VersionEntry> m_versions;
    QHash<int64_t, QString> m_changelog_cache;
    QList<Flame::IndexedPack> m_flame_matches;
    FTB::Modpack m_ftb_pack;
    ATLauncher::IndexedPack m_atl_pack;
    QVector<Meta::VersionPtr> m_gtnh_versions;
    QPointer<Task> m_meta_task;

    NetJob::Ptr m_versions_job;

    NetJob::Ptr m_changelog_job;
    int64_t m_changelog_id = 0;

    NetJob::Ptr m_flame_search_job;
};
