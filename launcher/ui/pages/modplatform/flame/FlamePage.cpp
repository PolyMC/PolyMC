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

#include <QAbstractItemView>
#include <QColor>
#include <QComboBox>
#include <QDebug>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLineEdit>
#include <QStringList>
#include <QVariant>

#include <utility>

#include "Application.h"
#include "FlameModel.h"
#include "InstanceImportTask.h"
#include "ui/InstancePrompts.h"
#include "Json.h"
#include "net/Request.h"
#include "ui/dialogs/NewInstanceDialog.h"
#include "ui/pages/modplatform/ModpackBrowserUi.h"
#include "ui/widgets/RemoteTextBrowser.h"

using namespace Qt::StringLiterals;

QIcon FlamePage::icon() const
{
    return APPLICATION->getThemedIcon(u"flame"_s);
}

namespace
{
QString authorToStr(const Flame::ModpackAuthor& author)
{
    const QString escaped_name = author.name.toHtmlEscaped();
    if (author.url.isEmpty())
    {
        return escaped_name;
    }
    return u"<a href=\"%1\">%2</a>"_s.arg(author.url.toHtmlEscaped(),
                                          escaped_name);
}
}  // namespace

FlamePage::FlamePage(NewInstanceDialog* dialog, QWidget* parent)
    : QWidget(parent), dialog(dialog)
{
    ModpackBrowserUi::Config config;
    config.m_notice_placement = ModpackBrowserUi::NoticePlacement::TopItalic;
    config.m_has_search_button = true;
    config.m_disable_horizontal_scrollbar = true;
    m_ui = new ModpackBrowserUi(this, config);

    connect(m_ui, &ModpackBrowserUi::searchSubmitted, this,
            &FlamePage::triggerSearch);
    listModel = new Flame::ListModel(this);
    m_ui->m_pack_view->setModel(listModel);

    // index is used to set the sorting with the curseforge api
    m_ui->m_sort_by_box->addItem(tr("Sort by Featured"));
    m_ui->m_sort_by_box->addItem(tr("Sort by Popularity"));
    m_ui->m_sort_by_box->addItem(tr("Sort by Last Updated"));
    m_ui->m_sort_by_box->addItem(tr("Sort by Name"));
    m_ui->m_sort_by_box->addItem(tr("Sort by Author"));
    m_ui->m_sort_by_box->addItem(tr("Sort by Total Downloads"));

    connect(m_ui->m_sort_by_box, &QComboBox::currentIndexChanged, this,
            &FlamePage::triggerSearch);
    connect(m_ui->m_pack_view->selectionModel(),
            &QItemSelectionModel::currentChanged, this,
            &FlamePage::onSelectionChanged);
    connect(m_ui->m_version_selection_box, &QComboBox::currentTextChanged, this,
            &FlamePage::onVersionSelectionChanged);
    connect(listModel, &Flame::ListModel::logoLoaded, this,
            &FlamePage::onLogoLoaded);
    connect(APPLICATION, &Application::applicationThemeChanged, this,
            &FlamePage::updateAmbientAccent);
    connect(APPLICATION, &Application::dynamicAccentChanged, this,
            &FlamePage::updateAmbientAccent);

    retranslate();
}

FlamePage::~FlamePage()
{
    if (m_versions_job && m_versions_job->isRunning())
    {
        m_versions_job->disconnect(this);
        m_versions_job->abort();
    }
}

bool FlamePage::shouldDisplay() const
{
    return true;
}

void FlamePage::focusSearch()
{
    m_ui->focusSearch();
}

void FlamePage::retranslate()
{
    m_ui->setTexts(
        tr("Search CurseForge modpacks"), tr("CurseForge modpacks"),
        tr("Note: CurseForge allows creators to block access to third-party "
           "tools like PolyMC. As such, you may need to manually download "
           "some mods to be able to install a modpack."));
}

void FlamePage::openedImpl()
{
    suggestCurrent();
    triggerSearch();
    if (m_ui->m_pack_view->currentIndex().isValid() && !current.name.isEmpty())
    {
        updateUi();
        updateAmbientAccent();
    }
}

void FlamePage::closedImpl()
{
    m_ui->m_pack_description->clear();
}

void FlamePage::triggerSearch()
{
    listModel->searchWithTerm(m_ui->m_search_edit->text(),
                              m_ui->m_sort_by_box->currentIndex());
}

void FlamePage::onSelectionChanged(QModelIndex first, QModelIndex /*second*/)
{
    m_ui->m_version_selection_box->clear();

    if (m_versions_job && m_versions_job->isRunning())
    {
        m_versions_job->disconnect(this);
        m_versions_job->abort();
    }

    if (!first.isValid())
    {
        current = {};
        m_ui->m_pack_description->clear();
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
        m_versions_job->addNetAction(Net::Request::makeByteArray(
            QUrl(u"https://api.curseforge.com/v1/mods/%1/files"_s.arg(
                current.addonId))));

        connect(m_versions_job.get(), &NetJob::succeeded, this,
                &FlamePage::onVersionsLoaded);
        connect(m_versions_job.get(), &NetJob::failed, this,
                &FlamePage::onVersionsFailed);
        m_versions_job->start();
    }
    else
    {
        for (const auto& version : std::as_const(current.versions))
        {
            m_ui->m_version_selection_box->addItem(version.version,
                                                   QVariant(version.fileId));
        }

        suggestCurrent();
    }

    if (current.versionsLoaded && m_ui->m_version_selection_box->count() < 1)
    {
        const QString empty_text =
            current.thirdPartyDisabled
                ? tr("Third-party downloads are disabled for this modpack.")
                : tr("No version is available!");
        m_ui->m_version_selection_box->addItem(empty_text, -1);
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
    if (!listModel || current.logoName.isEmpty())
    {
        m_ui->m_pack_description->setAmbientAccent(QColor());
        return;
    }

    m_ui->setAmbientAccentFromIcon(u"logo:FlamePacks:"_s + current.logoName,
                                   listModel->cachedLogo(current.logoName));
}

void FlamePage::onVersionsLoaded()
{
    auto job = std::move(m_versions_job);
    const QByteArray response = job->takeResponse();
    job.reset();

    QJsonParseError parse_error;
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform)
            << "Error while parsing JSON response from "
               "CurseForge at "
            << parse_error.offset << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return;
    }
    auto versions_array = Json::ensureArray(doc.object(), "data");
    const auto versions_res =
        Flame::loadIndexedPackVersions(current, versions_array);
    if (!versions_res)
    {
        qCDebug(lcModPlatform) << response;
        qCWarning(lcModPlatform)
            << "Error while reading flame modpack version: "
            << versions_res.error();
    }

    for (const auto& version : std::as_const(current.versions))
    {
        m_ui->m_version_selection_box->addItem(version.version,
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
            qCWarning(lcModPlatform)
                << "Failed to cache versions for the current pack!";
        }
    }

    if (current.versionsLoaded && m_ui->m_version_selection_box->count() < 1)
    {
        const QString empty_text =
            current.thirdPartyDisabled
                ? tr("Third-party downloads are disabled for this modpack.")
                : tr("No version is available!");
        m_ui->m_version_selection_box->addItem(empty_text, -1);
    }
    suggestCurrent();
}

void FlamePage::onVersionsFailed(QString reason)
{
    m_versions_job.reset();
    qCWarning(lcModPlatform) << "Failed to fetch CurseForge pack versions:"
                             << reason;
    m_ui->m_version_selection_box->clear();
    m_ui->m_version_selection_box->addItem(tr("Failed to load versions!"), -1);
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
            auto* task = new InstanceImportTask(
                QUrl(version.downloadUrl), makeGuiPromptHandler(task_parent),
                true);
            task->setFlamePack(QString::number(current.addonId),
                               QString::number(version.fileId));
            dialog->setSuggestedPack(current.name, version.version, task);
            if (!current.logoName.isEmpty() && !current.logoUrl.isEmpty())
            {
                const QString edited_logo_name =
                    u"curseforge_"_s + current.logoName.section(u"."_s, 0, 0);
                const QString path =
                    listModel->logoPath(current.logoName, current.logoUrl);
                if (!path.isEmpty())
                {
                    dialog->setSuggestedIconFromFile(path, edited_logo_name);
                }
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
    selectedVersionFileId =
        m_ui->m_version_selection_box->currentData().toInt();
    suggestCurrent();
}

void FlamePage::updateUi()
{
    QString text = u""_s;
    const QString name = current.name.toHtmlEscaped();

    if (current.extra.websiteUrl.isEmpty())
    {
        text = name;
    }
    else
    {
        text = u"<a href=\""_s + current.extra.websiteUrl.toHtmlEscaped() +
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
            text += u"- "_s +
                    tr("Issues: <a href=\"%1\">%1</a>")
                        .arg(current.extra.issuesUrl.toHtmlEscaped()) +
                    u"<br>"_s;
        }
        if (!current.extra.wikiUrl.isEmpty())
        {
            text += u"- "_s +
                    tr("Wiki: <a href=\"%1\">%1</a>")
                        .arg(current.extra.wikiUrl.toHtmlEscaped()) +
                    u"<br>"_s;
        }
        if (!current.extra.sourceUrl.isEmpty())
        {
            text += u"- "_s +
                    tr("Source code: <a href=\"%1\">%1</a>")
                        .arg(current.extra.sourceUrl.toHtmlEscaped()) +
                    u"<br>"_s;
        }
    }

    text += u"<hr>"_s;

    m_ui->m_pack_description->setHtml(text + current.description.toHtmlEscaped());
}

#include "moc_FlamePage.cpp"
