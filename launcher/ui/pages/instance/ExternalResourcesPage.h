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
#include <QIcon>
#include <QMainWindow>
#include <QModelIndex>
#include <QPoint>
#include <QSortFilterProxyModel>
#include <QString>

#include <vector>

#include "ModDownloadTask.h"
#include "QObjectPtr.h"
#include "minecraft/MinecraftInstance.h"
#include "modplatform/ModTypes.h"
#include "ui/pages/BasePage.h"

class ResourceFolderModel;

namespace Ui
{
class ExternalResourcesPage;
}

struct ResourcePageSpec
{
    enum class Visibility
    {
        Always,
        CoreMods,
        ResourcePacks,
        TexturePacks,
    };

    const char* m_display_name = nullptr;
    QString m_id;
    QString m_icon_name;
    QString m_help_page;
    QString m_file_filter;
    const char* m_download_text = nullptr;
    const char* m_download_tooltip = nullptr;
    const char* m_update_tooltip = nullptr;
    ModPlatform::ResourceType m_resource_type = ModPlatform::Mod;
    Visibility m_visibility = Visibility::Always;
    bool m_show_view_configs = false;
    bool m_allow_add_while_running = false;
    bool m_supports_updates = true;
    bool m_warn_missing_mod_loader = false;

    static ResourcePageSpec mods();
    static ResourcePageSpec coreMods();
    static ResourcePageSpec resourcePacks();
    static ResourcePageSpec texturePacks();
    static ResourcePageSpec shaderPacks();
    static ResourcePageSpec dataPacks();
};

class ExternalResourcesPage : public QMainWindow, public BasePage
{
    Q_OBJECT

public:
    ExternalResourcesPage(MinecraftInstance* instance,
                          ResourceFolderModel* model, ResourcePageSpec spec,
                          QWidget* parent = nullptr);
    ~ExternalResourcesPage() override;

    QWidget* asWidget() override
    {
        return this;
    }
    QString displayName() const override;
    QIcon icon() const override;
    QString id() const override
    {
        return m_spec.m_id;
    }
    QString helpPage() const override
    {
        return m_spec.m_help_page;
    }

    bool shouldDisplay() const override;

    void openedImpl() override;
    void closedImpl() override;
    void retranslate() override;
    void focusSearch() override;

protected:
    bool eventFilter(QObject* object, QEvent* event) override;
    QMenu* createPopupMenu() override;

private Q_SLOTS:
    bool current(const QModelIndex& current, const QModelIndex& previous);
    void itemActivated(const QModelIndex& index);
    void filterTextChanged(const QString& contents);
    void runningStateChanged(bool running);
    void addItem();
    void removeItem();
    void enableItem();
    void disableItem();
    void downloadResources();
    void updateResources();
    void disableUpdates();
    void onDisableUpdatesChange();
    void updateDisableUpdatesAction();
    void updateUpdateAction();
    void onResourcesUpdateFinished();
    void viewFolder();
    void viewConfigs();
    void ShowContextMenu(const QPoint& pos);

private:
    [[nodiscard]] bool canAdd() const noexcept
    {
        return m_controls_enabled || m_spec.m_allow_add_while_running;
    }
    [[nodiscard]] bool checkAllowUpdate() const;
    void applyActionLabels();
    void runTasks(std::vector<unique_qobject_ptr<ModDownloadTask>> tasks);

    MinecraftInstance* m_instance = nullptr;
    std::unique_ptr<Ui::ExternalResourcesPage> ui;
    ResourceFolderModel* m_model = nullptr;
    QSortFilterProxyModel* m_filter_model = nullptr;
    ResourcePageSpec m_spec;
    QString m_view_filter;
    bool m_controls_enabled = true;
};
