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

#include "ModFilterWidget.h"
#include "ui_ModFilterWidget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFont>
#include <QIdentityProxyModel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QVBoxLayout>

#include "Application.h"
#include "BaseVersionList.h"
#include "meta/Index.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "tasks/Task.h"
#include "ui/widgets/CheckComboBox.h"

using namespace Qt::StringLiterals;

namespace
{

class VersionBasicModel : public QIdentityProxyModel
{
    Q_OBJECT

public:
    explicit VersionBasicModel(QObject* parent = nullptr)
        : QIdentityProxyModel(parent)
    {
    }

    QVariant data(const QModelIndex& index,
                  int role = Qt::DisplayRole) const override
    {
        if (role == Qt::DisplayRole || role == Qt::UserRole)
        {
            return QIdentityProxyModel::data(index,
                                             BaseVersionList::VersionIdRole);
        }
        return {};
    }
};

class AllVersionProxyModel : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    explicit AllVersionProxyModel(QObject* parent = nullptr)
        : QSortFilterProxyModel(parent)
    {
    }

    int rowCount(const QModelIndex& parent = QModelIndex()) const override
    {
        if (parent.isValid())
        {
            return 0;
        }
        return QSortFilterProxyModel::rowCount(parent) + 1;
    }

    QVariant data(const QModelIndex& index,
                  int role = Qt::DisplayRole) const override
    {
        if (!index.isValid())
        {
            return {};
        }

        if (index.row() == 0)
        {
            if (role == Qt::DisplayRole)
            {
                return tr("All Versions");
            }
            if (role == Qt::UserRole)
            {
                return u"all"_s;
            }
            return {};
        }

        const QModelIndex shifted =
            QSortFilterProxyModel::index(index.row() - 1, index.column());
        return QSortFilterProxyModel::data(shifted, role);
    }

    Qt::ItemFlags flags(const QModelIndex& index) const override
    {
        if (index.row() == 0)
        {
            return Qt::ItemIsSelectable | Qt::ItemIsEnabled;
        }
        return QSortFilterProxyModel::flags(index);
    }
};

}  // namespace

unique_qobject_ptr<ModFilterWidget> ModFilterWidget::create(
    MinecraftInstance* instance, ModAPI::ResourceType type, const ModAPI* api,
    QWidget* parent)
{
    auto* filter_widget = new ModFilterWidget(instance, type, api, parent);

    if (!filter_widget->versionList()->isLoaded())
    {
        if (auto* task = filter_widget->versionList()->getLoadTask())
        {
            // Use the widget as context, the task can outlive it
            connect(task, &Task::succeeded, filter_widget,
                    &ModFilterWidget::onVersionIndexLoaded);
            connect(task, &Task::failed, filter_widget,
                    &ModFilterWidget::onVersionIndexFailed);

            if (!task->isRunning())
            {
                task->start();
            }
        }
        else if (!filter_widget->versionList()->isLoaded())
        {
            filter_widget->onVersionIndexFailed();
        }
    }

    return unique_qobject_ptr<ModFilterWidget>(filter_widget);
}

ModFilterWidget::ModFilterWidget(MinecraftInstance* instance,
                                 ModAPI::ResourceType type, const ModAPI* api,
                                 QWidget* parent)
    : QWidget(parent),
      m_ui(new Ui::ModFilterWidget),
      m_instance(instance),
      m_versions_proxy(new VersionProxyModel(this)),
      m_extended(api != nullptr && api->supportsExtendedFilters())
{
    m_ui->setupUi(this);

    m_ui->categoryGroup->hide();

    m_versions_proxy->setFilter(BaseVersionList::TypeRole,
                                VersionFilter::exact(u"release"_s));

    QAbstractProxyModel* proxy = new VersionBasicModel(this);
    proxy->setSourceModel(m_versions_proxy);

    if (m_extended)
    {
        m_ui->versions->setSourceModel(proxy);
        m_ui->versions->setSeparator(u", "_s);
        m_ui->versions->setDefaultText(tr("All Versions"));
        m_ui->version->hide();
    }
    else
    {
        auto* all_versions = new AllVersionProxyModel(this);
        all_versions->setSourceModel(proxy);
        m_ui->version->setModel(all_versions);
        m_ui->versions->hide();
        m_ui->showAllVersions->hide();
        m_ui->environmentGroup->hide();
        m_ui->openSource->hide();
    }

    connect(m_ui->showAllVersions, &QCheckBox::toggled, this,
            &ModFilterWidget::onShowAllVersionsToggled);
    connect(m_ui->versions, &CheckComboBox::checkedItemsChanged, this,
            &ModFilterWidget::onVersionsCheckedChanged);
    connect(m_ui->version, &QComboBox::currentTextChanged, this,
            &ModFilterWidget::onVersionTextChanged);

    if (type == ModAPI::Mod && api != nullptr)
    {
        if (m_instance != nullptr)
        {
            const auto instance_loaders =
                m_instance->getPackProfile()->getModLoaders();
            for (const auto loader : ModAPI::allModLoaders())
            {
                if (instance_loaders.testFlag(loader) &&
                    api->supportsModLoader(loader))
                {
                    m_filter.loaders |= loader;
                }
            }
        }

        for (const auto loader : ModAPI::allModLoaders())
        {
            if (!api->supportsModLoader(loader))
            {
                continue;
            }

            auto* checkbox =
                new QCheckBox(ModAPI::getModLoaderDisplayName(loader), this);
            checkbox->setChecked(m_filter.loaders.testFlag(loader));

            if (!ModAPI::isPrimaryModLoader(loader) && !checkbox->isChecked())
            {
                m_hidden_loader_checks.append(checkbox);
                checkbox->hide();
            }

            m_loader_checks.insert(checkbox, loader);
            m_ui->loadersLayout->addWidget(checkbox);
            connect(checkbox, &QCheckBox::toggled, this,
                    &ModFilterWidget::onLoaderToggled);
        }

        if (!m_hidden_loader_checks.isEmpty())
        {
            connect(m_ui->showMoreButton, &QPushButton::clicked, this,
                    &ModFilterWidget::onShowMoreLoaders);
        }
        else
        {
            m_ui->showMoreButton->hide();
        }
    }
    else
    {
        m_ui->loaderGroup->hide();
    }

    if (m_extended)
    {
        connect(m_ui->clientSide, &QCheckBox::toggled, this,
                &ModFilterWidget::onSideToggled);
        connect(m_ui->serverSide, &QCheckBox::toggled, this,
                &ModFilterWidget::onSideToggled);
        connect(m_ui->openSource, &QCheckBox::toggled, this,
                &ModFilterWidget::onOpenSourceToggled);
    }

    connect(m_ui->hideInstalled, &QCheckBox::toggled, this,
            &ModFilterWidget::onHideInstalledToggled);

    connect(m_ui->releaseCb, &QCheckBox::toggled, this,
            &ModFilterWidget::onReleaseToggled);
    connect(m_ui->betaCb, &QCheckBox::toggled, this,
            &ModFilterWidget::onReleaseToggled);
    connect(m_ui->alphaCb, &QCheckBox::toggled, this,
            &ModFilterWidget::onReleaseToggled);
    connect(m_ui->unknownCb, &QCheckBox::toggled, this,
            &ModFilterWidget::onReleaseToggled);

    m_version_list = APPLICATION->metadataIndex()->get(u"net.minecraft"_s);
    if (m_version_list->isLoaded())
    {
        m_versions_proxy->setSourceModel(m_version_list.get());
    }

    selectInstanceVersion();
    m_applied_filter = m_filter;

    setHidden(true);
}

ModFilterWidget::~ModFilterWidget()
{
    delete m_ui;
}

const ModFilterWidget::Filter& ModFilterWidget::getFilter()
{
    m_applied_filter = m_filter;
    Q_EMIT filterUnchanged();
    return m_filter;
}

void ModFilterWidget::setCategories(
    const QList<ModPlatform::Category>& categories)
{
    for (auto it = m_category_checks.cbegin(); it != m_category_checks.cend();
         ++it)
    {
        delete it.key();
    }
    m_category_checks.clear();
    m_filter.category_ids.clear();

    delete m_ui->categoryGroup->layout();

    if (categories.isEmpty())
    {
        m_ui->categoryGroup->hide();
        return;
    }

    auto* layout = new QVBoxLayout(m_ui->categoryGroup);
    for (const auto& category : categories)
    {
        QString label = category.name;
        label.replace(u'-', u' ');
        label.replace(u"&"_s, u"&&"_s);

        auto* checkbox = new QCheckBox(label, m_ui->categoryGroup);
        QFont font = checkbox->font();
        font.setCapitalization(QFont::Capitalize);
        checkbox->setFont(font);

        layout->addWidget(checkbox);
        m_category_checks.insert(checkbox, category.id);
        connect(checkbox, &QCheckBox::toggled, this,
                &ModFilterWidget::onCategoryToggled);
    }

    m_ui->categoryGroup->show();
}

void ModFilterWidget::selectInstanceVersion()
{
    const QSignalBlocker version_block(m_ui->version);
    const QSignalBlocker versions_block(m_ui->versions);

    if (m_instance == nullptr)
    {
        m_filter.versions.clear();
        m_ui->versions->setCheckedItems({});
        m_ui->version->setCurrentIndex(0);
        return;
    }

    const QString mc_version =
        m_instance->getPackProfile()->getComponentVersion(u"net.minecraft"_s);
    m_filter.versions.clear();
    if (!mc_version.isEmpty())
    {
        m_filter.versions.emplace_back(mc_version);
    }

    if (m_extended)
    {
        if (!mc_version.isEmpty() && m_version_list->isLoaded() &&
            m_ui->versions->findText(mc_version) < 0 &&
            !m_ui->showAllVersions->isChecked())
        {
            const QSignalBlocker show_all_block(m_ui->showAllVersions);
            m_ui->showAllVersions->setChecked(true);
            m_versions_proxy->clearFilters();
        }
        m_ui->versions->setCheckedItems(
            mc_version.isEmpty() ? QStringList{} : QStringList{mc_version});
    }
    else
    {
        int idx = mc_version.isEmpty() ? 0 : m_ui->version->findText(mc_version);
        if (idx < 0 && m_version_list->isLoaded())
        {
            m_versions_proxy->clearFilters();
            idx = m_ui->version->findText(mc_version);
        }
        m_ui->version->setCurrentIndex(idx >= 0 ? idx : 0);
    }
}

void ModFilterWidget::notifyFilterState()
{
    if (changed())
    {
        Q_EMIT filterChanged();
    }
    else
    {
        Q_EMIT filterUnchanged();
    }
}

void ModFilterWidget::onVersionIndexLoaded()
{
    const QSignalBlocker version_block(m_ui->version);
    const QSignalBlocker versions_block(m_ui->versions);
    m_versions_proxy->setSourceModel(m_version_list.get());
    if (m_filter == m_applied_filter)
    {
        selectInstanceVersion();
        m_applied_filter = m_filter;
    }
}

void ModFilterWidget::onVersionIndexFailed()
{
    m_ui->versions->setEnabled(false);
    m_ui->version->setEnabled(false);
    m_ui->showAllVersions->setEnabled(false);
}

void ModFilterWidget::onShowAllVersionsToggled(bool checked)
{
    const QSignalBlocker versions_block(m_ui->versions);
    const QSignalBlocker version_block(m_ui->version);
    if (checked)
    {
        m_versions_proxy->clearFilters();
    }
    else
    {
        m_versions_proxy->setFilter(BaseVersionList::TypeRole,
                                    VersionFilter::exact(u"release"_s));
    }
}

void ModFilterWidget::onVersionsCheckedChanged(const QStringList& items)
{
    QStringList sorted = items;
    sorted.sort();

    std::list<Version> current_list;
    for (const auto& version : std::as_const(sorted))
    {
        current_list.emplace_back(version);
    }

    if (m_filter.versions == current_list)
    {
        return;
    }

    m_filter.versions = std::move(current_list);
    notifyFilterState();
}

void ModFilterWidget::onVersionTextChanged(const QString& text)
{
    std::list<Version> current_list;
    if (m_ui->version->currentData(Qt::UserRole) != "all"_L1 &&
        !text.isEmpty())
    {
        current_list.emplace_back(text);
    }

    if (m_filter.versions == current_list)
    {
        return;
    }

    m_filter.versions = std::move(current_list);
    notifyFilterState();
}

void ModFilterWidget::onLoaderToggled(bool checked)
{
    auto* checkbox = qobject_cast<QCheckBox*>(sender());
    if (checkbox == nullptr)
    {
        return;
    }
    const auto it = m_loader_checks.constFind(checkbox);
    if (it == m_loader_checks.cend())
    {
        return;
    }

    if (checked)
    {
        m_filter.loaders |= it.value();
    }
    else
    {
        m_filter.loaders &= ~it.value();
    }
    notifyFilterState();
}

void ModFilterWidget::onShowMoreLoaders()
{
    m_ui->showMoreButton->hide();
    for (auto* checkbox : std::as_const(m_hidden_loader_checks))
    {
        checkbox->show();
    }
}

void ModFilterWidget::onCategoryToggled(bool checked)
{
    auto* checkbox = qobject_cast<QCheckBox*>(sender());
    if (checkbox == nullptr)
    {
        return;
    }
    const auto it = m_category_checks.constFind(checkbox);
    if (it == m_category_checks.cend())
    {
        return;
    }

    const QString& id = it.value();
    if (checked)
    {
        if (!m_filter.category_ids.contains(id))
        {
            m_filter.category_ids.append(id);
        }
    }
    else
    {
        m_filter.category_ids.removeOne(id);
    }
    notifyFilterState();
}

void ModFilterWidget::onSideToggled(bool /*checked*/)
{
    const bool client = m_ui->clientSide->isChecked();
    const bool server = m_ui->serverSide->isChecked();

    ModPlatform::Side side = ModPlatform::Side::NoSide;
    if (client && server)
    {
        side = ModPlatform::Side::UniversalSide;
    }
    else if (client)
    {
        side = ModPlatform::Side::ClientSide;
    }
    else if (server)
    {
        side = ModPlatform::Side::ServerSide;
    }

    if (m_filter.side == side)
    {
        return;
    }

    m_filter.side = side;
    notifyFilterState();
}

void ModFilterWidget::onHideInstalledToggled(bool checked)
{
    if (m_filter.hide_installed == checked)
    {
        return;
    }

    m_filter.hide_installed = checked;
    notifyFilterState();
}

void ModFilterWidget::onOpenSourceToggled(bool checked)
{
    if (m_filter.open_source == checked)
    {
        return;
    }

    m_filter.open_source = checked;
    notifyFilterState();
}

void ModFilterWidget::onReleaseToggled(bool /*checked*/)
{
    ModPlatform::ReleaseTypes releases;
    if (m_ui->releaseCb->isChecked())
    {
        releases |= ModPlatform::ReleaseType::Release;
    }
    if (m_ui->betaCb->isChecked())
    {
        releases |= ModPlatform::ReleaseType::Beta;
    }
    if (m_ui->alphaCb->isChecked())
    {
        releases |= ModPlatform::ReleaseType::Alpha;
    }
    if (m_ui->unknownCb->isChecked())
    {
        releases |= ModPlatform::ReleaseType::Unknown;
    }

    if (m_filter.releases == releases)
    {
        return;
    }

    m_filter.releases = releases;
    notifyFilterState();
}

#include "ModFilterWidget.moc"

#include "moc_ModFilterWidget.cpp"
