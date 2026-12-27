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

#include <QDialog>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <list>

#include "Version.h"
#include "meta/VersionList.h"
#include "modplatform/ModAPI.h"
#include "modplatform/ModTypes.h"

class MinecraftInstance;
class QCheckBox;
class QLabel;
class QLineEdit;
class QListView;
class QToolButton;
class QWidget;

namespace ModFilterDetail
{
class CheckListModel;
}

class ModFilterDialog : public QDialog
{
    Q_OBJECT

public:
    struct Filter
    {
        std::list<Version> versions;
        ModPlatform::ModLoaderTypes loaders = ModPlatform::Unspecified;
        ModPlatform::Side side = ModPlatform::Side::NoSide;
        ModPlatform::ReleaseTypes releases;
        QStringList category_ids;
        bool hide_installed = false;
        bool open_source = false;

        bool operator==(const Filter& other) const = default;

        [[nodiscard]] bool hasSameSearchQuery(const Filter& other) const noexcept
        {
            return versions == other.versions && loaders == other.loaders &&
                   side == other.side && category_ids == other.category_ids &&
                   hide_installed == other.hide_installed &&
                   open_source == other.open_source;
        }
    };

    [[nodiscard]] static Filter defaultFilterForInstance(
        MinecraftInstance* instance, ModAPI::ResourceType type,
        const ModAPI* api);

    [[nodiscard]] static int activeCustomizationCount(const Filter& filter,
                                                      const Filter& defaults);

    [[nodiscard]] static QString formatSummary(
        const Filter& filter, const QList<ModPlatform::Category>& categories);

    ModFilterDialog(const Filter& current, const Filter& defaults,
                    MinecraftInstance* instance, ModAPI::ResourceType type,
                    const ModAPI* api,
                    const QList<ModPlatform::Category>& categories,
                    bool categoriesloading,
                    const Meta::VersionListPtr& versionlist,
                    QWidget* parent = nullptr);
    ~ModFilterDialog() override = default;

    [[nodiscard]] const Filter& filter() const noexcept
    {
        return m_filter;
    }

    void setCategories(const QList<ModPlatform::Category>& categories);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private Q_SLOTS:
    void onVersionIndexLoaded();
    void onVersionIndexFailed();
    void onShowAllVersionsToggled(bool checked);
    void onVersionsFilterEdited(const QString& text);
    void onCategoriesFilterEdited(const QString& text);
    void onVersionsSelectionChanged();
    void onCategoriesSelectionChanged();
    void onClearVersions();
    void onClearCategories();
    void onLoaderToggled(bool checked);
    void onToggleMoreLoaders();
    void onSideToggled(bool checked);
    void onReleaseToggled(bool checked);
    void onHideInstalledToggled(bool checked);
    void onOpenSourceToggled(bool checked);
    void onResetDefaults();

private:
    void populateVersions(bool pinselected);
    void populateCategories(bool pinselected);
    void syncControlsFromFilter(bool pinlists);
    void updateVersionsHeader();
    void updateCategoriesHeader();
    bool handleSearchLineKey(QLineEdit* edit, QListView* view,
                             ModFilterDetail::CheckListModel* model,
                             QEvent* event);

    Filter m_filter;
    Filter m_defaults;
    MinecraftInstance* m_instance = nullptr;
    const ModAPI* m_api = nullptr;
    Meta::VersionListPtr m_version_list;
    QList<ModPlatform::Category> m_categories;
    ModAPI::ResourceType m_type = ModAPI::Mod;
    bool m_extended = false;
    bool m_categories_loading = false;
    bool m_show_more_loaders = false;

    QHash<QCheckBox*, ModPlatform::ModLoaderType> m_loader_checks;
    QWidget* m_extra_loaders_widget = nullptr;
    QToolButton* m_more_loaders_button = nullptr;

    QCheckBox* m_release_cb = nullptr;
    QCheckBox* m_beta_cb = nullptr;
    QCheckBox* m_alpha_cb = nullptr;
    QCheckBox* m_unknown_cb = nullptr;

    QCheckBox* m_client_cb = nullptr;
    QCheckBox* m_server_cb = nullptr;
    QCheckBox* m_hide_installed_cb = nullptr;
    QCheckBox* m_open_source_cb = nullptr;

    QLabel* m_versions_status = nullptr;
    QToolButton* m_versions_clear = nullptr;
    QLineEdit* m_versions_search = nullptr;
    QListView* m_versions_view = nullptr;
    QCheckBox* m_show_all_versions = nullptr;
    ModFilterDetail::CheckListModel* m_versions_model = nullptr;

    QWidget* m_categories_pane = nullptr;
    QLabel* m_categories_status = nullptr;
    QToolButton* m_categories_clear = nullptr;
    QLineEdit* m_categories_search = nullptr;
    QListView* m_categories_view = nullptr;
    QLabel* m_categories_footer = nullptr;
    ModFilterDetail::CheckListModel* m_categories_model = nullptr;
};
