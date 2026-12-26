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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Prism Launcher - Minecraft Launcher
 *      Copyright (c) 2023 Trial97 <alexandru.tripon97@gmail.com>
 */

#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <list>

#include "QObjectPtr.h"
#include "Version.h"
#include "VersionProxyModel.h"
#include "meta/VersionList.h"
#include "modplatform/ModAPI.h"
#include "modplatform/ModTypes.h"

class MinecraftInstance;
class QCheckBox;

namespace Ui
{
class ModFilterWidget;
}

class ModFilterWidget : public QWidget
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

        bool hasSameSearchQuery(const Filter& other) const noexcept
        {
            return versions == other.versions && loaders == other.loaders &&
                   side == other.side && category_ids == other.category_ids &&
                   hide_installed == other.hide_installed &&
                   open_source == other.open_source;
        }
    };

    static unique_qobject_ptr<ModFilterWidget> create(
        MinecraftInstance* instance, ModAPI::ResourceType type,
        const ModAPI* api, QWidget* parent = nullptr);
    ~ModFilterWidget() override;

    const Filter& getFilter();
    bool changed() const noexcept
    {
        return m_filter != m_applied_filter;
    }

    void setCategories(const QList<ModPlatform::Category>& categories);

    Meta::VersionListPtr versionList() const
    {
        return m_version_list;
    }

Q_SIGNALS:
    void filterChanged();
    void filterUnchanged();

private Q_SLOTS:
    void onVersionIndexLoaded();
    void onVersionIndexFailed();
    void onShowAllVersionsToggled(bool checked);
    void onVersionsCheckedChanged(const QStringList& items);
    void onVersionTextChanged(const QString& text);
    void onLoaderToggled(bool checked);
    void onShowMoreLoaders();
    void onCategoryToggled(bool checked);
    void onSideToggled(bool checked);
    void onHideInstalledToggled(bool checked);
    void onOpenSourceToggled(bool checked);
    void onReleaseToggled(bool checked);

private:
    ModFilterWidget(MinecraftInstance* instance, ModAPI::ResourceType type,
                    const ModAPI* api, QWidget* parent = nullptr);

    void selectInstanceVersion();
    void notifyFilterState();

    Ui::ModFilterWidget* m_ui = nullptr;
    MinecraftInstance* m_instance = nullptr;
    VersionProxyModel* m_versions_proxy = nullptr;
    Meta::VersionListPtr m_version_list;

    Filter m_filter;
    Filter m_applied_filter;
    bool m_extended = false;

    QHash<QCheckBox*, ModPlatform::ModLoaderType> m_loader_checks;
    QList<QCheckBox*> m_hidden_loader_checks;
    QHash<QCheckBox*, QString> m_category_checks;
};
