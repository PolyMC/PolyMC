// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "ModPage.h"
#include "Logging.h"
#include "Application.h"
#include "ui_ModPage.h"

#include <QKeyEvent>
#include <QDebug>
#include <QEvent>
#include <QListView>
#include <QPushButton>
#include <QStringList>
#include <QVariant>
#include <memory>
#include <utility>

#include "Markdown.h"
#include "ModDownloadTask.h"
#include "meta/Index.h"
#include "tasks/Task.h"

#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "ui/dialogs/ModDownloadDialog.h"
#include "ui/themes/AssetColorSampler.h"
#include "ui/widgets/ProjectItem.h"

using namespace Qt::StringLiterals;

namespace
{
QString authorToStr(const ModPlatform::ModpackAuthor& author)
{
    const QString escaped_name = author.name.toHtmlEscaped();
    if (author.url.isEmpty())
    {
        return escaped_name;
    }
    return u"<a href=\"%1\">%2</a>"_s.arg(author.url.toHtmlEscaped(),
                                          escaped_name);
}

QString donateToStr(const ModPlatform::DonationData& donate)
{
    return u"<a href=\"%1\">%2</a>"_s.arg(donate.url.toHtmlEscaped(),
                                          donate.platform.toHtmlEscaped());
}
}  // namespace

ModPage::ModPage(ModDownloadDialog* dialog, ModAPI::ResourceType type,
                 MinecraftInstance* instance, ModAPI* api)
    : QWidget(dialog),
      m_instance(instance),
      ui(std::make_unique<Ui::ModPage>()),
      dialog(dialog),
      m_fetch_progress(this, false),
      api(api),
      m_resourceType(type),
      m_typeString(type == ModAPI::Mod ? tr("mod") : tr("pack"))
{
    ui->setupUi(this);

    connect(ui->searchButton, &QPushButton::clicked, this,
            &ModPage::triggerSearch);
    connect(ui->modFilterButton, &QPushButton::clicked, this,
            &ModPage::filterMods);
    connect(ui->packView, &QListView::doubleClicked, this,
            &ModPage::onModSelected);
    connect(ui->versionSelectionBox, &QComboBox::currentTextChanged, this,
            &ModPage::onVersionSelectionChanged);
    connect(ui->modSelectionButton, &QPushButton::clicked, this,
            &ModPage::onModSelected);

    m_search_timer.setTimerType(Qt::TimerType::CoarseTimer);
    m_search_timer.setSingleShot(true);

    connect(&m_search_timer, &QTimer::timeout, this, &ModPage::triggerSearch);

    ui->searchEdit->installEventFilter(this);

    ui->versionSelectionBox->view()->setVerticalScrollBarPolicy(
        Qt::ScrollBarAsNeeded);
    ui->versionSelectionBox->view()->parentWidget()->setMaximumHeight(300);

    m_fetch_progress.hideIfInactive(true);
    m_fetch_progress.setFixedHeight(24);
    m_fetch_progress.progressFormat(u""_s);

    ui->contentLayout->insertWidget(0, &m_fetch_progress);
    ui->splitter->setStretchFactor(0, 1);
    ui->splitter->setStretchFactor(1, 1);

    m_version_list = APPLICATION->metadataIndex()->get(u"net.minecraft"_s);
    m_default_filter = ModFilterDialog::defaultFilterForInstance(
        m_instance, m_resourceType, this->api.get());
    m_filter = m_default_filter;
    updateFilterButton();
    updateSearchPlaceholder();

    ui->packView->setItemDelegate(new ProjectItemDelegate(this));
    ui->packView->installEventFilter(this);

    connect(APPLICATION, &Application::applicationThemeChanged, this,
            &ModPage::updateAmbientAccent);
    connect(APPLICATION, &Application::dynamicAccentChanged, this,
            &ModPage::updateAmbientAccent);
}

ModPage::~ModPage()
{
    if (m_categories_job)
    {
        m_categories_job->disconnect(this);
        if (m_categories_job->isRunning())
        {
            m_categories_job->abort();
        }
    }
}

void ModPage::initializeListModel(ModPlatform::ListModel* model)
{
    listModel = model;
    ui->packView->setModel(listModel);
    connect(ui->sortByBox, &QComboBox::currentIndexChanged, this,
            &ModPage::triggerSearch);
    connect(ui->packView->selectionModel(),
            &QItemSelectionModel::currentChanged, this,
            &ModPage::onSelectionChanged);
    connect(listModel, &ModPlatform::ListModel::logoLoaded, this,
            &ModPage::onLogoLoaded);
}

void ModPage::loadCategories()
{
    if (m_categories_loaded || m_categories_job || !api)
    {
        return;
    }

    m_categories_job = api->getCategories(m_resourceType);
    if (!m_categories_job)
    {
        return;
    }

    connect(m_categories_job.get(), &NetJob::succeeded, this,
            &ModPage::onCategoriesLoaded);
    connect(m_categories_job.get(), &NetJob::failed, this,
            &ModPage::onCategoriesFailed);
    m_categories_job->start();
}

void ModPage::onCategoriesLoaded()
{
    auto job = std::move(m_categories_job);
    if (api && job)
    {
        auto categories_res =
            api->parseCategories(job->response(), m_resourceType);
        if (categories_res)
        {
            m_categories_loaded = true;
            m_categories = std::move(categories_res).value();
        }
        else
        {
            qCWarning(lcModPlatform)
                << "Failed to parse" << debugName()
                << "categories:" << categories_res.error();
            m_categories.clear();
        }
    }
    if (m_active_filter_dialog != nullptr)
    {
        m_active_filter_dialog->setCategories(m_categories);
    }
    updateFilterButton();
}

void ModPage::onCategoriesFailed(QString reason)
{
    qCWarning(lcModPlatform)
        << "Failed to fetch" << debugName() << "categories:" << reason;
    m_categories_job.reset();
    if (m_active_filter_dialog != nullptr)
    {
        m_active_filter_dialog->setCategories({});
    }
}

void ModPage::updateFilterButton()
{
    const int custom_count =
        ModFilterDialog::activeCustomizationCount(m_filter, m_default_filter);
    if (custom_count > 0)
    {
        ui->modFilterButton->setText(tr("Filter options (%1)").arg(custom_count));
    }
    else
    {
        ui->modFilterButton->setText(tr("Filter options"));
    }
    ui->modFilterButton->setToolTip(
        ModFilterDialog::formatSummary(m_filter, m_categories));
}

/******** Qt things ********/

void ModPage::openedImpl()
{
    updateSelectionButton();
    updateFilterButton();
    if (m_version_list && !m_version_list->isLoaded())
    {
        if (auto* task = m_version_list->getLoadTask())
        {
            if (!task->isRunning())
            {
                task->start();
            }
        }
    }
    loadCategories();
    triggerSearch();
    if (ui->packView->currentIndex().isValid() && !current.name.isEmpty())
    {
        updateUi();
    }
}

void ModPage::closedImpl()
{
    ui->packDescription->clear();
}

bool ModPage::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == ui->searchEdit && event->type() == QEvent::KeyPress)
    {
        auto* key_event = static_cast<QKeyEvent*>(event);
        if (key_event->key() == Qt::Key_Return ||
            key_event->key() == Qt::Key_Enter)
        {
            triggerSearch();
            key_event->accept();
            return true;
        }
        else
        {
            m_search_timer.start(350);
        }
    }
    else if (watched == ui->packView && event->type() == QEvent::KeyPress)
    {
        auto* key_event = static_cast<QKeyEvent*>(event);
        if (key_event->key() == Qt::Key_Return ||
            key_event->key() == Qt::Key_Enter)
        {
            onModSelected();

            // To have the 'select mod' button outlined instead of the 'review
            // and confirm' one
            ui->modSelectionButton->setFocus(
                Qt::FocusReason::ShortcutFocusReason);
            ui->packView->setFocus(Qt::FocusReason::NoFocusReason);

            key_event->accept();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

/******** Callbacks to events in the UI (set up in the derived classes)
 * ********/

void ModPage::filterMods()
{
    ModFilterDialog filter_dialog(m_filter, m_default_filter, m_resourceType,
                                  api.get(), m_categories,
                                  m_categories_job != nullptr, m_version_list,
                                  this);
    m_active_filter_dialog = &filter_dialog;
    const int result = filter_dialog.exec();
    m_active_filter_dialog = nullptr;
    if (result != QDialog::Accepted)
    {
        return;
    }

    const ModFilterDialog::Filter next_filter = filter_dialog.filter();
    if (next_filter == m_filter)
    {
        return;
    }

    const ModFilterDialog::Filter previous_filter = m_filter;
    m_filter = next_filter;
    updateFilterButton();
    applyFilterChange(previous_filter);
}

void ModPage::applyFilterChange(const ModFilterDialog::Filter& previous)
{
    m_search_timer.stop();

    const bool search_filter_changed = !previous.hasSameSearchQuery(m_filter);
    const bool releases_changed = previous.releases != m_filter.releases;

    if (!search_filter_changed && releases_changed)
    {
        if (current.versionsLoaded)
        {
            updateModVersions();
        }
        return;
    }

    if (search_filter_changed)
    {
        ui->packView->clearSelection();
        ui->packDescription->clear();
        ui->versionSelectionBox->clear();
        updateSelectionButton();
    }

    listModel->searchWithTerm(getSearchTerm(), ui->sortByBox->currentIndex(),
                              search_filter_changed);
    m_fetch_progress.watch(listModel->activeJob());
}

void ModPage::triggerSearch()
{
    m_search_timer.stop();
    listModel->searchWithTerm(getSearchTerm(), ui->sortByBox->currentIndex(),
                              false);
    m_fetch_progress.watch(listModel->activeJob());
}

QString ModPage::getSearchTerm() const
{
    return ui->searchEdit->text();
}
void ModPage::setSearchTerm(const QString& term)
{
    ui->searchEdit->setText(term);
}

void ModPage::focusSearch()
{
    ui->searchEdit->setFocus();
    ui->searchEdit->selectAll();
}

void ModPage::onSelectionChanged(QModelIndex index, QModelIndex /*previous*/)
{
    ui->versionSelectionBox->clear();
    listModel->cancelCurrentRequests();

    if (!index.isValid())
    {
        current = {};
        ui->packDescription->clear();
        updateSelectionButton();
        return;
    }

    current =
        listModel->data(index, Qt::UserRole).value<ModPlatform::IndexedPack>();

    if (!current.versionsLoaded)
    {
        qCDebug(lcModPlatform) << u"Loading %1 mod versions"_s.arg(debugName());

        ui->modSelectionButton->setText(tr("Loading versions..."));
        ui->modSelectionButton->setEnabled(false);

        listModel->requestModVersions(current, index);
    }
    else
    {
        updateModVersions();
    }

    if (!current.extraDataLoaded)
    {
        qCDebug(lcModPlatform) << u"Loading %1 mod info"_s.arg(debugName());

        listModel->requestModInfo(current, index);
    }

    updateUi();
    updateAmbientAccent();
}

void ModPage::onLogoLoaded(const QString& logo)
{
    if (!current.logoName.isEmpty() && current.logoName == logo)
    {
        updateAmbientAccent();
    }
}

void ModPage::updateAmbientAccent()
{
    if (!listModel || current.logoName.isEmpty() ||
        !APPLICATION->isDynamicAccentEnabled())
    {
        ui->packDescription->setAmbientAccent(QColor());
        return;
    }

    const QIcon icon = listModel->cachedLogo(current.logoName);
    if (icon.isNull())
    {
        ui->packDescription->setAmbientAccent(QColor());
        return;
    }

    const QString cache_key =
        u"logo:"_s + metaEntryBase() + u':' + current.logoName;
    const QColor raw_color =
        AssetColorSampler::cachedColorForIcon(cache_key, icon);
    if (!raw_color.isValid())
    {
        ui->packDescription->setAmbientAccent(QColor());
        return;
    }

    const auto tuned =
        AssetColorSampler::tuneForPalette(raw_color, palette());
    ui->packDescription->setAmbientAccent(tuned.m_accent);
}

void ModPage::onVersionSelectionChanged(QString text)
{
    if (text.isEmpty())
    {
        selectedVersion = -1;
        return;
    }
    selectedVersion = ui->versionSelectionBox->currentData().toInt();
    updateSelectionButton();
}

void ModPage::onModSelected()
{
    if (selectedVersion < 0)
    {
        return;
    }

    const auto& version = current.versions[selectedVersion];
    if (dialog->isModSelected(current.name, version.fileName))
    {
        dialog->removeSelectedMod(current.name);
    }
    else
    {
        const bool is_indexed =
            !APPLICATION->settings()->get(u"ModMetadataDisabled"_s).toBool() &&
            dialog->mods != nullptr && dialog->mods->isIndexed();
        dialog->addSelectedMod(
            current.name,
            makeUniqueQObjectPtr<ModDownloadTask>(current, version,
                                                  dialog->mods, is_indexed));
    }

    updateSelectionButton();

    /* Force redraw on the mods list when the selection changes */
    ui->packView->viewport()->update();
}

/******** Make changes to the UI ********/

void ModPage::updateSearchPlaceholder()
{
    switch (m_resourceType)
    {
        case ModAPI::Mod:
            ui->searchEdit->setPlaceholderText(tr("Search for mods..."));
            break;
        case ModAPI::ResourcePack:
            ui->searchEdit->setPlaceholderText(
                tr("Search for resource packs..."));
            break;
        case ModAPI::ShaderPack:
            ui->searchEdit->setPlaceholderText(
                tr("Search for shader packs..."));
            break;
        case ModAPI::DataPack:
            ui->searchEdit->setPlaceholderText(tr("Search for data packs..."));
            break;
    }
}

void ModPage::retranslate()
{
    ui->retranslateUi(this);
    m_typeString = m_resourceType == ModAPI::Mod ? tr("mod") : tr("pack");
    updateSearchPlaceholder();
    updateFilterButton();
    updateSelectionButton();
}

void ModPage::updateModVersions(int previous)
{
    ui->versionSelectionBox->clear();
    for (int i = 0; i < current.versions.size(); i++)
    {
        auto version = current.versions[i];
        if (optedOut(version))
        {
            continue;
        }
        if (m_filter.releases &&
            !m_filter.releases.testFlag(version.version_type))
        {
            continue;
        }

        bool valid = false;
        if (m_filter.versions.empty())
        {
            valid = validateVersion(version, QString(), m_filter.loaders);
        }
        else
        {
            for (const auto& minecraft_version : m_filter.versions)
            {
                if (validateVersion(version, minecraft_version.toString(),
                                    m_filter.loaders))
                {
                    valid = true;
                    break;
                }
            }
        }

        if (valid)
        {
            QString label = version.version;
            const QString release_name =
                ModPlatform::releaseTypeName(version.version_type);
            if (!release_name.isEmpty())
            {
                label += u" [%1]"_s.arg(release_name);
            }
            ui->versionSelectionBox->addItem(label, QVariant(i));
        }
    }
    if (ui->versionSelectionBox->count() == 0 && previous != 0)
    {
        ui->versionSelectionBox->addItem(tr("No valid version found!"),
                                         QVariant(-1));
    }

    updateSelectionButton();
}

void ModPage::updateSelectionButton()
{
    if (!isOpened || selectedVersion < 0)
    {
        ui->modSelectionButton->setEnabled(false);
        if (ui->versionSelectionBox->count() == 1 &&
            ui->versionSelectionBox->currentData().toInt() == -1)
        {
            ui->modSelectionButton->setText(
                tr("Cannot select invalid version :("));
        }
        else
        {
            ui->modSelectionButton->setText(
                tr("Select %1 for download").arg(m_typeString));
        }
        return;
    }

    ui->modSelectionButton->setEnabled(true);
    const auto& version = current.versions[selectedVersion];
    if (!dialog->isModSelected(current.name, version.fileName))
    {
        ui->modSelectionButton->setText(
            tr("Select %1 for download").arg(m_typeString));
    }
    else
    {
        ui->modSelectionButton->setText(
            tr("Deselect %1 for download").arg(m_typeString));
    }
}

void ModPage::updateUi()
{
    QString text;
    const QString name = current.name.toHtmlEscaped();

    if (current.websiteUrl.isEmpty())
    {
        text = name;
    }
    else
    {
        text = u"<a href=\""_s + current.websiteUrl.toHtmlEscaped() +
               u"\">"_s + name + u"</a>"_s;
    }

    if (!current.authors.empty())
    {
        QStringList author_strings;
        for (const auto& author : std::as_const(current.authors))
        {
            author_strings.push_back(authorToStr(author));
        }
        text += u"<br>"_s + tr("by %1").arg(author_strings.join(u", "_s));
    }

    if (current.extraDataLoaded)
    {
        if (!current.extraData.donate.isEmpty())
        {
            QStringList donates;
            for (const auto& donate : std::as_const(current.extraData.donate))
            {
                donates.append(donateToStr(donate));
            }
            text += u"<br><br>"_s +
                    tr("Donate information: %1").arg(donates.join(u", "_s));
        }

        if (!current.extraData.issuesUrl.isEmpty() ||
            !current.extraData.sourceUrl.isEmpty() ||
            !current.extraData.wikiUrl.isEmpty() ||
            !current.extraData.discordUrl.isEmpty())
        {
            text += u"<br><br>"_s + tr("External links:") + u"<br>"_s;
        }

        if (!current.extraData.issuesUrl.isEmpty())
        {
            text += u"- "_s +
                    tr("Issues: <a href=\"%1\">%1</a>")
                        .arg(current.extraData.issuesUrl.toHtmlEscaped()) +
                    u"<br>"_s;
        }
        if (!current.extraData.wikiUrl.isEmpty())
        {
            text += u"- "_s +
                    tr("Wiki: <a href=\"%1\">%1</a>")
                        .arg(current.extraData.wikiUrl.toHtmlEscaped()) +
                    u"<br>"_s;
        }
        if (!current.extraData.sourceUrl.isEmpty())
        {
            text += u"- "_s +
                    tr("Source code: <a href=\"%1\">%1</a>")
                        .arg(current.extraData.sourceUrl.toHtmlEscaped()) +
                    u"<br>"_s;
        }
        if (!current.extraData.discordUrl.isEmpty())
        {
            text += u"- "_s +
                    tr("Discord: <a href=\"%1\">%1</a>")
                        .arg(current.extraData.discordUrl.toHtmlEscaped()) +
                    u"<br>"_s;
        }
    }

    text += u"<hr>"_s;

    if (current.extraData.body.isEmpty())
    {
        text += current.description.toHtmlEscaped();
    }
    else if (current.provider == ModPlatform::Provider::FLAME)
    {
        text += Markdown::lowerHtml(current.extraData.body);
    }
    else
    {
        text += Markdown::toHtml(current.extraData.body.toUtf8());
    }

    ui->packDescription->setHtml(text);
}

#include "moc_ModPage.cpp"
