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

#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "ui/dialogs/ModDownloadDialog.h"
#include "ui/widgets/ProjectItem.h"

using namespace Qt::StringLiterals;

namespace
{
QString authorToStr(const ModPlatform::ModpackAuthor& author)
{
    if (author.url.isEmpty())
    {
        return author.name;
    }
    return u"<a href=\"%1\">%2</a>"_s.arg(author.url, author.name);
}

QString donateToStr(const ModPlatform::DonationData& donate)
{
    return u"<a href=\"%1\">%2</a>"_s.arg(donate.url, donate.platform);
}
}  // namespace

ModPage::ModPage(ModDownloadDialog* dialog, ModAPI::ResourceType type,
                 BaseInstance* instance, ModAPI* api)
    : QWidget(dialog),
      m_instance(instance),
      ui(new Ui::ModPage),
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

    ui->gridLayout_3->addWidget(&m_fetch_progress, 1, 0, 1,
                                ui->gridLayout_3->columnCount());

    ui->packView->setItemDelegate(new ProjectItemDelegate(this));
    ui->packView->installEventFilter(this);
}

ModPage::~ModPage()
{
    delete ui;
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
}

void ModPage::addFilterWidget(ModPage* page, BaseInstance* instance)
{
    auto filter_widget =
        ModFilterWidget::create(static_cast<MinecraftInstance*>(instance)
                                    ->getPackProfile()
                                    ->getComponentVersion(u"net.minecraft"_s),
                                page);
    page->setFilterWidget(filter_widget);
}

void ModPage::setFilterWidget(unique_qobject_ptr<ModFilterWidget>& widget)
{
    if (m_filter_widget)
    {
        disconnect(m_filter_widget.get(), nullptr, nullptr, nullptr);
    }

    m_filter_widget.swap(widget);

    ui->gridLayout_3->addWidget(m_filter_widget.get(), 0, 0, 1,
                                ui->gridLayout_3->columnCount());

    m_filter_widget->setInstance(static_cast<MinecraftInstance*>(m_instance));
    m_filter = m_filter_widget->getFilter();

    connect(m_filter_widget.get(), &ModFilterWidget::filterChanged, this,
            &ModPage::markFilterChanged);
    connect(m_filter_widget.get(), &ModFilterWidget::filterUnchanged, this,
            &ModPage::markFilterUnchanged);
}

void ModPage::markFilterChanged()
{
    ui->searchButton->setStyleSheet(u"text-decoration: underline"_s);
}

void ModPage::markFilterUnchanged()
{
    ui->searchButton->setStyleSheet(u"text-decoration: none"_s);
}

/******** Qt things ********/

void ModPage::openedImpl()
{
    updateSelectionButton();
    triggerSearch();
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
    m_filter_widget->setHidden(!m_filter_widget->isHidden());
}

void ModPage::triggerSearch()
{
    const auto changed = m_filter_widget->changed();
    m_filter = m_filter_widget->getFilter();

    if (changed)
    {
        ui->packView->clearSelection();
        ui->packDescription->clear();
        ui->versionSelectionBox->clear();
        updateSelectionButton();
    }

    listModel->searchWithTerm(getSearchTerm(), ui->sortByBox->currentIndex(),
                              changed);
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

void ModPage::onSelectionChanged(QModelIndex index, QModelIndex /*previous*/)
{
    ui->versionSelectionBox->clear();
    listModel->cancelCurrentRequests();

    if (!index.isValid())
    {
        current = {};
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
            (m_resourceType == ModAPI::Mod ||
             m_resourceType == ModAPI::DataPack);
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

void ModPage::retranslate()
{
    ui->retranslateUi(this);
}

void ModPage::updateModVersions(int previous)
{
    auto* instance = static_cast<MinecraftInstance*>(m_instance);
    const auto pack_profile = instance->getPackProfile();

    ui->versionSelectionBox->clear();
    for (int i = 0; i < current.versions.size(); i++)
    {
        auto version = current.versions[i];
        bool valid = false;
        for (const auto& minecraft_version : m_filter->versions)
        {
            // NOTE: Flame doesn't care about loader, so passing it changes
            // nothing.
            if (validateVersion(version, minecraft_version.toString(),
                                pack_profile->getModLoaders()))
            {
                valid = true;
                break;
            }
        }

        // Only add the version if it's valid or using the 'Any' filter, but
        // never if the version is opted out
        if ((valid || m_filter->versions.empty()) && !optedOut(version))
        {
            ui->versionSelectionBox->addItem(version.version, QVariant(i));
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
    const QString& name = current.name;

    if (current.websiteUrl.isEmpty())
    {
        text = name;
    }
    else
    {
        text = u"<a href=\""_s + current.websiteUrl + u"\">"_s + name + u"</a>"_s;
    }

    if (!current.authors.empty())
    {
        QStringList author_strings;
        for (const auto& author : std::as_const(current.authors))
        {
            author_strings.push_back(authorToStr(author));
        }
        text += u"<br>"_s + tr(" by ") + author_strings.join(u", "_s);
    }

    if (current.extraDataLoaded)
    {
        if (!current.extraData.donate.isEmpty())
        {
            text += u"<br><br>"_s + tr("Donate information: ");
            QStringList donates;
            for (const auto& donate : std::as_const(current.extraData.donate))
            {
                donates.append(donateToStr(donate));
            }
            text += donates.join(u", "_s);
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
                    tr("Issues: <a href=%1>%1</a>")
                        .arg(current.extraData.issuesUrl) +
                    u"<br>"_s;
        }
        if (!current.extraData.wikiUrl.isEmpty())
        {
            text +=
                u"- "_s +
                tr("Wiki: <a href=%1>%1</a>").arg(current.extraData.wikiUrl) +
                u"<br>"_s;
        }
        if (!current.extraData.sourceUrl.isEmpty())
        {
            text += u"- "_s +
                    tr("Source code: <a href=%1>%1</a>")
                        .arg(current.extraData.sourceUrl) +
                    u"<br>"_s;
        }
        if (!current.extraData.discordUrl.isEmpty())
        {
            text += u"- "_s +
                    tr("Discord: <a href=%1>%1</a>")
                        .arg(current.extraData.discordUrl) +
                    u"<br>"_s;
        }
    }

    text += u"<hr>"_s;

    if (current.extraData.body.isEmpty())
    {
        text += current.description;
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
