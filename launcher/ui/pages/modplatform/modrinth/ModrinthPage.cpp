// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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
 *      Copyright 2021-2022 kb1000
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

#include "ModrinthPage.h"
#include "Logging.h"

#include "ModrinthModel.h"

#include "Application.h"
#include "InstanceImportTask.h"
#include "Json.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "net/Request.h"

#include "ui/pages/modplatform/ModpackBrowserUi.h"
#include "ui/widgets/ProjectItem.h"
#include "ui/widgets/RemoteTextBrowser.h"

#include "Markdown.h"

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

#include <tuple>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
void stopModrinthPageJob(NetJob* job, const QObject* receiver)
{
    if (job && job->isRunning())
    {
        job->disconnect(receiver);
        job->abort();
    }
}

QString donateToStr(const Modrinth::DonationData& donate)
{
    return u"<a href=\"%1\">%2</a>"_s.arg(donate.url.toHtmlEscaped(),
                                          donate.platform.toHtmlEscaped());
}
}  // namespace

ModrinthPage::ModrinthPage(NewInstanceDialog* dialog, Modrinth::Source source,
                           QWidget* parent)
    : QWidget(parent),
      dialog(dialog),
      m_api(std::move(source))
{
    ModpackBrowserUi::Config config;
    config.m_notice_placement = ModpackBrowserUi::NoticePlacement::TopItalic;
    config.m_has_search_button = true;
    config.m_disable_horizontal_scrollbar = true;
    m_ui = new ModpackBrowserUi(this, config);

    connect(m_ui, &ModpackBrowserUi::searchSubmitted, this,
            &ModrinthPage::triggerSearch);
    m_model = new Modrinth::ModpackListModel(this);
    m_ui->m_pack_view->setModel(m_model);

    m_ui->m_sort_by_box->addItem(tr("Sort by Relevance"));
    m_ui->m_sort_by_box->addItem(tr("Sort by Total Downloads"));
    m_ui->m_sort_by_box->addItem(tr("Sort by Follows"));
    m_ui->m_sort_by_box->addItem(tr("Sort by Newest"));
    m_ui->m_sort_by_box->addItem(tr("Sort by Last Updated"));

    connect(m_ui->m_sort_by_box, &QComboBox::currentIndexChanged, this,
            &ModrinthPage::triggerSearch);
    connect(m_ui->m_pack_view->selectionModel(),
            &QItemSelectionModel::currentChanged, this,
            &ModrinthPage::onSelectionChanged);
    connect(m_ui->m_version_selection_box, &QComboBox::currentTextChanged, this,
            &ModrinthPage::onVersionSelectionChanged);
    connect(m_model, &Modrinth::ModpackListModel::logoLoaded, this,
            &ModrinthPage::onLogoLoaded);
    connect(APPLICATION, &Application::applicationThemeChanged, this,
            &ModrinthPage::updateAmbientAccent);
    connect(APPLICATION, &Application::dynamicAccentChanged, this,
            &ModrinthPage::updateAmbientAccent);

    m_ui->m_pack_view->setItemDelegate(new ProjectItemDelegate(this));
    retranslate();
}

ModrinthPage::~ModrinthPage()
{
    stopModrinthPageJob(m_info_job.get(), this);
    stopModrinthPageJob(m_versions_job.get(), this);
}

void ModrinthPage::retranslate()
{
    m_ui->setTexts(
        tr("Search Modrinth modpacks"), tr("Modrinth modpacks"),
        tr("Note: Modrinth modpacks are still in alpha phase. Some things may "
           "be rough on the edges, or not working at all! Use it with "
           "caution."));
}

void ModrinthPage::focusSearch()
{
    m_ui->focusSearch();
}

void ModrinthPage::openedImpl()
{
    BasePage::openedImpl();
    suggestCurrent();
    triggerSearch();
    if (m_ui->m_pack_view->currentIndex().isValid() && !current.name.isEmpty())
    {
        updateUI();
        updateAmbientAccent();
    }
}

void ModrinthPage::closedImpl()
{
    m_ui->m_pack_description->clear();
}

void ModrinthPage::onSelectionChanged(QModelIndex index,
                                      QModelIndex /*previous*/)
{
    m_ui->m_version_selection_box->clear();

    stopModrinthPageJob(m_info_job.get(), this);
    stopModrinthPageJob(m_versions_job.get(), this);

    if (!index.isValid())
    {
        current = {};
        m_ui->m_pack_description->clear();
        if (isOpened)
        {
            dialog->setSuggestedPack();
        }
        return;
    }

    current = m_model->data(index, Qt::UserRole).value<Modrinth::Modpack>();
    updateAmbientAccent();

    if (!current.extraInfoLoaded)
    {
        qCDebug(lcModPlatform) << "Loading modrinth modpack information";

        m_info_index = index;
        m_info_job.reset(new NetJob(
            u"Modrinth::PackInformation(%1)"_s.arg(current.name),
            APPLICATION->network()));
        m_info_job->addNetAction(Net::Request::makeByteArray(
            QUrl(u"%1/project/%2"_s.arg(m_api.apiRoot(), current.id))));

        connect(m_info_job.get(), &NetJob::succeeded, this,
                &ModrinthPage::onInfoLoaded);
        m_info_job->start();
    }
    else
    {
        updateUI();
    }

    if (!current.versionsLoaded)
    {
        qCDebug(lcModPlatform) << "Loading modrinth modpack versions";

        m_versions_index = index;
        m_versions_job.reset(
            new NetJob(u"Modrinth::PackVersions(%1)"_s.arg(current.name),
                       APPLICATION->network()));
        m_versions_job->addNetAction(Net::Request::makeByteArray(
            QUrl(u"%1/project/%2/version"_s
                     .arg(m_api.apiRoot(), current.id))));

        connect(m_versions_job.get(), &NetJob::succeeded, this,
                &ModrinthPage::onVersionsLoaded);
        m_versions_job->start();
    }
    else
    {
        for (const auto& version : std::as_const(current.versions))
        {
            if (!version.name.contains(version.version))
            {
                m_ui->m_version_selection_box->addItem(
                    u"%1 - %2"_s.arg(version.name, version.version),
                    QVariant(version.id));
            }
            else
            {
                m_ui->m_version_selection_box->addItem(version.name,
                                                       QVariant(version.id));
            }
        }

        suggestCurrent();
    }
}

void ModrinthPage::onInfoLoaded()
{
    auto job = std::move(m_info_job);
    const QByteArray response = job->takeResponse();
    job.reset();

    QJsonParseError parse_error;
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from Modrinth at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return;
    }

    const auto object_res = Json::requireObject(doc);
    if (!object_res)
    {
        qCDebug(lcModPlatform) << response;
        qCWarning(lcModPlatform)
            << "Error while reading modrinth modpack version: "
            << object_res.error();
    }
    else
    {
        const auto info_res =
            Modrinth::loadIndexedInfo(current, object_res.value(), &m_api);
        if (!info_res)
        {
            qCDebug(lcModPlatform) << response;
            qCWarning(lcModPlatform)
                << "Error while reading modrinth modpack version: "
                << info_res.error();
        }
    }

    updateUI();

    // Only cache it if the row still holds this pack, a new search
    // may have put another one there meanwhile
    if (m_model->data(m_info_index, Qt::UserRole)
            .value<Modrinth::Modpack>()
            .id == current.id)
    {
        QVariant current_updated;
        current_updated.setValue(current);

        if (!m_model->setData(m_info_index, current_updated, Qt::UserRole))
        {
            qCWarning(lcModPlatform) << "Failed to cache extra info for the "
                          "current pack!";
        }
    }

    suggestCurrent();
}

void ModrinthPage::onVersionsLoaded()
{
    auto job = std::move(m_versions_job);
    const QByteArray response = job->takeResponse();
    job.reset();

    QJsonParseError parse_error;
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from Modrinth at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return;
    }

    const auto versions_res = Modrinth::loadIndexedVersions(current, doc);
    if (!versions_res)
    {
        qCDebug(lcModPlatform) << response;
        qCWarning(lcModPlatform)
            << "Error while reading modrinth modpack version: "
            << versions_res.error();
    }

    for (const auto& version : std::as_const(current.versions))
    {
        if (!version.name.contains(version.version))
        {
            m_ui->m_version_selection_box->addItem(
                u"%1 — %2"_s.arg(version.name, version.version),
                QVariant(version.id));
        }
        else
        {
            m_ui->m_version_selection_box->addItem(version.name,
                                                   QVariant(version.id));
        }
    }

    // Only cache it if the row still holds this pack, a new search
    // may have put another one there meanwhile
    if (m_model->data(m_versions_index, Qt::UserRole)
            .value<Modrinth::Modpack>()
            .id == current.id)
    {
        QVariant current_updated;
        current_updated.setValue(current);

        if (!m_model->setData(m_versions_index, current_updated, Qt::UserRole))
        {
            qCWarning(lcModPlatform) << "Failed to cache versions for the current pack!";
        }
    }

    suggestCurrent();
}

void ModrinthPage::updateUI()
{
    QString text = u""_s;

    const QString escaped_name = current.name.toHtmlEscaped();
    if (current.extra.projectUrl.isEmpty())
    {
        text = escaped_name;
    }
    else
    {
        text = u"<a href=\""_s + current.extra.projectUrl.toHtmlEscaped() +
               u"\">"_s + escaped_name + u"</a>"_s;
    }

    // TODO: Implement multiple authors with links
    const QString& author_name = current.m_author.m_name;
    const QString author_url = current.m_author.m_url.toString();
    if (!author_name.isEmpty())
    {
        const QString author_html =
            author_url.isEmpty()
                ? author_name.toHtmlEscaped()
                : u"<a href=\"%1\">%2</a>"_s.arg(author_url.toHtmlEscaped(),
                                                 author_name.toHtmlEscaped());
        text += u"<br>"_s + tr("by %1").arg(author_html);
    }

    if (current.extraInfoLoaded)
    {
        if (!current.extra.donate.isEmpty())
        {
            QStringList donates;
            for (const auto& donate : std::as_const(current.extra.donate))
            {
                donates.append(donateToStr(donate));
            }
            text += u"<br><br>"_s +
                    tr("Donate information: %1").arg(donates.join(u", "_s));
        }

        if (!current.extra.issuesUrl.isEmpty() ||
            !current.extra.sourceUrl.isEmpty() ||
            !current.extra.wikiUrl.isEmpty() ||
            !current.extra.discordUrl.isEmpty())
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
        if (!current.extra.discordUrl.isEmpty())
        {
            text += u"- "_s +
                    tr("Discord: <a href=\"%1\">%1</a>")
                        .arg(current.extra.discordUrl.toHtmlEscaped()) +
                    u"<br>"_s;
        }
    }

    text += u"<hr>"_s;

    if (current.extra.body.isEmpty())
    {
        text += current.description.toHtmlEscaped();
    }
    else
    {
        text += Markdown::toHtml(current.extra.body.toUtf8());
    }

    m_ui->m_pack_description->setHtml(text);
}

void ModrinthPage::suggestCurrent()
{
    if (!isOpened)
    {
        return;
    }

    if (selectedVersion.isEmpty())
    {
        dialog->setSuggestedPack();
        return;
    }

    for (const auto& version : std::as_const(current.versions))
    {
        if (version.id == selectedVersion)
        {
            QWidget* task_parent =
                dialog->parentWidget() ? dialog->parentWidget() : dialog;
            auto* task = new InstanceImportTask(QUrl(version.download_url),
                                                task_parent, true);
            task->setModrinthSource(m_api.source(), current.id, version.id);
            dialog->setSuggestedPack(current.name, version.version, task);
            const QString icon_name = current.iconName;
            const QString path =
                m_model->logoPath(icon_name, current.iconUrl.toString());
            if (!path.isEmpty())
            {
                dialog->setSuggestedIconFromFile(path, icon_name);
            }

            break;
        }
    }
}

void ModrinthPage::triggerSearch()
{
    m_model->searchWithTerm(m_ui->m_search_edit->text(),
                            m_ui->m_sort_by_box->currentIndex());
}

void ModrinthPage::onVersionSelectionChanged(QString text)
{
    if (text.isEmpty())
    {
        selectedVersion = u""_s;
        return;
    }
    selectedVersion = m_ui->m_version_selection_box->currentData().toString();
    suggestCurrent();
}

void ModrinthPage::onLogoLoaded(const QString& logo)
{
    if (!current.iconName.isEmpty() && current.iconName == logo)
    {
        updateAmbientAccent();
    }
}

void ModrinthPage::updateAmbientAccent()
{
    if (!m_model || current.iconName.isEmpty())
    {
        m_ui->m_pack_description->setAmbientAccent(QColor());
        return;
    }

    m_ui->setAmbientAccentFromIcon(
        u"logo:"_s + metaEntryBase() + u':' + current.iconName,
        m_model->cachedLogo(current.iconName));
}

#include "moc_ModrinthPage.cpp"
