// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "FlamePage.h"
#include "Logging.h"
#include "ui_FlamePage.h"

#include <QKeyEvent>
#include <QComboBox>
#include <QDebug>
#include <QEvent>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QPushButton>
#include <QStringList>
#include <QVariant>

#include <utility>

#include "Application.h"
#include "FlameModel.h"
#include "InstanceImportTask.h"
#include "Json.h"
#include "net/Download.h"
#include "ui/dialogs/NewInstanceDialog.h"
#include "ui/themes/AssetColorSampler.h"

using namespace Qt::StringLiterals;

QIcon FlamePage::icon() const
{
    return APPLICATION->getThemedIcon(u"flame"_s);
}

namespace
{
QString authorToStr(const Flame::ModpackAuthor& author)
{
    if (author.url.isEmpty())
    {
        return author.name;
    }
    return u"<a href=\"%1\">%2</a>"_s.arg(author.url, author.name);
}
}  // namespace

FlamePage::FlamePage(NewInstanceDialog* dialog, QWidget* parent)
    : QWidget(parent), ui(new Ui::FlamePage), dialog(dialog)
{
    ui->setupUi(this);
    connect(ui->searchButton, &QPushButton::clicked, this,
            &FlamePage::triggerSearch);
    ui->searchEdit->installEventFilter(this);
    listModel = new Flame::ListModel(this);
    ui->packView->setModel(listModel);

    ui->versionSelectionBox->view()->setVerticalScrollBarPolicy(
        Qt::ScrollBarAsNeeded);
    ui->versionSelectionBox->view()->parentWidget()->setMaximumHeight(300);

    // index is used to set the sorting with the curseforge api
    ui->sortByBox->addItem(tr("Sort by Featured"));
    ui->sortByBox->addItem(tr("Sort by Popularity"));
    ui->sortByBox->addItem(tr("Sort by Last Updated"));
    ui->sortByBox->addItem(tr("Sort by Name"));
    ui->sortByBox->addItem(tr("Sort by Author"));
    ui->sortByBox->addItem(tr("Sort by Total Downloads"));

    connect(ui->sortByBox, &QComboBox::currentIndexChanged, this,
            &FlamePage::triggerSearch);
    connect(ui->packView->selectionModel(),
            &QItemSelectionModel::currentChanged, this,
            &FlamePage::onSelectionChanged);
    connect(ui->versionSelectionBox, &QComboBox::currentTextChanged, this,
            &FlamePage::onVersionSelectionChanged);
    connect(listModel, &Flame::ListModel::logoLoaded, this,
            &FlamePage::onLogoLoaded);
    connect(APPLICATION, &Application::applicationThemeChanged, this,
            &FlamePage::updateAmbientAccent);
    connect(APPLICATION, &Application::dynamicAccentChanged, this,
            &FlamePage::updateAmbientAccent);
}

FlamePage::~FlamePage()
{
    if (m_versions_job && m_versions_job->isRunning())
    {
        m_versions_job->disconnect(this);
        m_versions_job->abort();
    }
    delete ui;
}

bool FlamePage::eventFilter(QObject* watched, QEvent* event)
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
    }
    return QWidget::eventFilter(watched, event);
}

bool FlamePage::shouldDisplay() const
{
    return true;
}

void FlamePage::focusSearch()
{
    ui->searchEdit->setFocus();
    ui->searchEdit->selectAll();
}

void FlamePage::retranslate()
{
    ui->retranslateUi(this);
}

void FlamePage::openedImpl()
{
    suggestCurrent();
    triggerSearch();
    if (ui->packView->currentIndex().isValid() && !current.name.isEmpty())
    {
        updateUi();
        updateAmbientAccent();
    }
}

void FlamePage::closedImpl()
{
    ui->packDescription->clear();
}

void FlamePage::triggerSearch()
{
    listModel->searchWithTerm(ui->searchEdit->text(),
                              ui->sortByBox->currentIndex());
}

void FlamePage::onSelectionChanged(QModelIndex first, QModelIndex /*second*/)
{
    ui->versionSelectionBox->clear();

    if (m_versions_job && m_versions_job->isRunning())
    {
        m_versions_job->disconnect(this);
        m_versions_job->abort();
    }

    if (!first.isValid())
    {
        current = {};
        ui->packDescription->clear();
        if (isOpened)
        {
            dialog->setSuggestedPack();
        }
        return;
    }

    current = listModel->data(first, Qt::UserRole).value<Flame::IndexedPack>();

    if (!current.versionsLoaded)
    {
        qCDebug(lcModPlatform) << "Loading flame modpack versions";
        m_versions_index = first;
        m_versions_job.reset(
            new NetJob(u"Flame::PackVersions(%1)"_s.arg(current.name),
                       APPLICATION->network()));
        m_versions_job->addNetAction(Net::Download::makeByteArray(
            QUrl(u"https://api.curseforge.com/v1/mods/%1/files"_s
                     .arg(current.addonId)),
            &m_versions_response));

        connect(m_versions_job.get(), &NetJob::succeeded, this,
                &FlamePage::onVersionsLoaded);
        m_versions_job->start();
    }
    else
    {
        for (const auto& version : std::as_const(current.versions))
        {
            ui->versionSelectionBox->addItem(version.version,
                                             QVariant(version.fileId));
        }

        suggestCurrent();
    }

    // TODO: Check whether it's a connection issue or the project disabled
    // 3rd-party distribution.
    if (current.versionsLoaded && ui->versionSelectionBox->count() < 1)
    {
        ui->versionSelectionBox->addItem(tr("No version is available!"), -1);
    }

    updateUi();
    updateAmbientAccent();
}

void FlamePage::onLogoLoaded(const QString& logo)
{
    if (!current.logoName.isEmpty() && current.logoName == logo)
    {
        updateAmbientAccent();
    }
}

void FlamePage::updateAmbientAccent()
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

    const QString cache_key = u"logo:FlamePacks:"_s + current.logoName;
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

void FlamePage::onVersionsLoaded()
{
    QJsonParseError parse_error;
    const QJsonDocument doc =
        QJsonDocument::fromJson(m_versions_response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from "
                      "CurseForge at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << m_versions_response;
        return;
    }
    auto versions_array = Json::ensureArray(doc.object(), "data");
    const auto versions_res =
        Flame::loadIndexedPackVersions(current, versions_array);
    if (!versions_res)
    {
        qCDebug(lcModPlatform) << m_versions_response;
        qCWarning(lcModPlatform)
            << "Error while reading flame modpack version: "
            << versions_res.error();
    }

    for (const auto& version : std::as_const(current.versions))
    {
        ui->versionSelectionBox->addItem(version.version,
                                         QVariant(version.fileId));
    }

    // Only cache it if the row still holds this pack, a new search
    // may have put another one there meanwhile
    if (listModel->data(m_versions_index, Qt::UserRole)
            .value<Flame::IndexedPack>()
            .addonId == current.addonId)
    {
        QVariant current_updated;
        current_updated.setValue(current);

        if (!listModel->setData(m_versions_index, current_updated,
                                Qt::UserRole))
        {
            qCWarning(lcModPlatform) << "Failed to cache versions for the current pack!";
        }
    }

    // TODO: Check whether it's a connection issue or the project
    // disabled 3rd-party distribution.
    if (current.versionsLoaded && ui->versionSelectionBox->count() < 1)
    {
        ui->versionSelectionBox->addItem(tr("No version is available!"), -1);
    }
    suggestCurrent();
}

void FlamePage::suggestCurrent()
{
    if (!isOpened)
    {
        return;
    }

    if (selectedVersionFileId <= 0)
    {
        dialog->setSuggestedPack();
        return;
    }

    for (const auto& version : std::as_const(current.versions))
    {
        if (version.fileId == selectedVersionFileId &&
            !version.downloadUrl.isEmpty())
        {
            QWidget* task_parent =
                dialog->parentWidget() ? dialog->parentWidget() : dialog;
            auto* task = new InstanceImportTask(QUrl(version.downloadUrl),
                                                task_parent, true);
            task->setFlamePack(QString::number(current.addonId),
                               QString::number(version.fileId));
            dialog->setSuggestedPack(current.name, version.version, task);
            const QString edited_logo_name =
                u"curseforge_"_s + current.logoName.section(u"."_s, 0, 0);
            const QString path =
                listModel->logoPath(current.logoName, current.logoUrl);
            if (!path.isEmpty())
            {
                dialog->setSuggestedIconFromFile(path, edited_logo_name);
            }
            return;
        }
    }

    dialog->setSuggestedPack();
}

void FlamePage::onVersionSelectionChanged(QString version)
{
    if (version.isEmpty())
    {
        selectedVersionFileId = -1;
        return;
    }
    selectedVersionFileId = ui->versionSelectionBox->currentData().toInt();
    suggestCurrent();
}

void FlamePage::updateUi()
{
    QString text = u""_s;
    const QString& name = current.name;

    if (current.extra.websiteUrl.isEmpty())
    {
        text = name;
    }
    else
    {
        text = u"<a href=\""_s + current.extra.websiteUrl + u"\">"_s + name + u"</a>"_s;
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

    if (current.extraInfoLoaded)
    {
        if (!current.extra.issuesUrl.isEmpty() ||
            !current.extra.sourceUrl.isEmpty() ||
            !current.extra.wikiUrl.isEmpty())
        {
            text += u"<br><br>"_s + tr("External links:") + u"<br>"_s;
        }

        if (!current.extra.issuesUrl.isEmpty())
        {
            text +=
                u"- "_s +
                tr("Issues: <a href=%1>%1</a>").arg(current.extra.issuesUrl) +
                u"<br>"_s;
        }
        if (!current.extra.wikiUrl.isEmpty())
        {
            text += u"- "_s +
                    tr("Wiki: <a href=%1>%1</a>").arg(current.extra.wikiUrl) +
                    u"<br>"_s;
        }
        if (!current.extra.sourceUrl.isEmpty())
        {
            text += u"- "_s +
                    tr("Source code: <a href=%1>%1</a>")
                        .arg(current.extra.sourceUrl) +
                    u"<br>"_s;
        }
    }

    text += u"<hr>"_s;

    ui->packDescription->setHtml(text + current.description);
}

#include "moc_FlamePage.cpp"
