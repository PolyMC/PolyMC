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
#include "ui_ModrinthPage.h"

#include "ModrinthModel.h"

#include "Application.h"
#include "InstanceImportTask.h"
#include "Json.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "net/Download.h"

#include "ui/themes/AssetColorSampler.h"
#include "ui/widgets/ProjectItem.h"

#include "Markdown.h"

#include <QComboBox>
#include <QDebug>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QKeyEvent>
#include <QPushButton>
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
    return u"<a href=\"%1\">%2</a>"_s.arg(donate.url, donate.platform);
}
}  // namespace

ModrinthPage::ModrinthPage(NewInstanceDialog* dialog, Modrinth::Source source,
                           QWidget* parent)
    : QWidget(parent),
      ui(new Ui::ModrinthPage),
      dialog(dialog),
      m_api(std::move(source))
{
    ui->setupUi(this);

    connect(ui->searchButton, &QPushButton::clicked, this,
            &ModrinthPage::triggerSearch);
    ui->searchEdit->installEventFilter(this);
    m_model = new Modrinth::ModpackListModel(this);
    ui->packView->setModel(m_model);

    ui->versionSelectionBox->view()->setVerticalScrollBarPolicy(
        Qt::ScrollBarAsNeeded);
    ui->versionSelectionBox->view()->parentWidget()->setMaximumHeight(300);

    ui->sortByBox->addItem(tr("Sort by Relevance"));
    ui->sortByBox->addItem(tr("Sort by Total Downloads"));
    ui->sortByBox->addItem(tr("Sort by Follows"));
    ui->sortByBox->addItem(tr("Sort by Newest"));
    ui->sortByBox->addItem(tr("Sort by Last Updated"));

    connect(ui->sortByBox, &QComboBox::currentIndexChanged, this,
            &ModrinthPage::triggerSearch);
    connect(ui->packView->selectionModel(),
            &QItemSelectionModel::currentChanged, this,
            &ModrinthPage::onSelectionChanged);
    connect(ui->versionSelectionBox, &QComboBox::currentTextChanged, this,
            &ModrinthPage::onVersionSelectionChanged);
    connect(m_model, &Modrinth::ModpackListModel::logoLoaded, this,
            &ModrinthPage::onLogoLoaded);
    connect(APPLICATION, &Application::applicationThemeChanged, this,
            &ModrinthPage::updateAmbientAccent);
    connect(APPLICATION, &Application::dynamicAccentChanged, this,
            &ModrinthPage::updateAmbientAccent);

    ui->packView->setItemDelegate(new ProjectItemDelegate(this));
}

ModrinthPage::~ModrinthPage()
{
    stopModrinthPageJob(m_info_job.get(), this);
    stopModrinthPageJob(m_versions_job.get(), this);
    delete ui;
}

void ModrinthPage::retranslate()
{
    ui->retranslateUi(this);
}

void ModrinthPage::focusSearch()
{
    ui->searchEdit->setFocus();
    ui->searchEdit->selectAll();
}

void ModrinthPage::openedImpl()
{
    BasePage::openedImpl();
    suggestCurrent();
    triggerSearch();
    if (ui->packView->currentIndex().isValid() && !current.name.isEmpty())
    {
        updateUI();
        updateAmbientAccent();
    }
}

void ModrinthPage::closedImpl()
{
    ui->packDescription->clear();
}

bool ModrinthPage::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == ui->searchEdit && event->type() == QEvent::KeyPress)
    {
        auto* key_event = static_cast<QKeyEvent*>(event);
        if (key_event->key() == Qt::Key_Return ||
            key_event->key() == Qt::Key_Enter)
        {
            this->triggerSearch();
            key_event->accept();
            return true;
        }
    }
    return QObject::eventFilter(watched, event);
}

void ModrinthPage::onSelectionChanged(QModelIndex index,
                                      QModelIndex /*previous*/)
{
    ui->versionSelectionBox->clear();

    stopModrinthPageJob(m_info_job.get(), this);
    stopModrinthPageJob(m_versions_job.get(), this);

    if (!index.isValid())
    {
        current = {};
        ui->packDescription->clear();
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
        m_info_job->addNetAction(Net::Download::makeByteArray(
            QUrl(u"%1/project/%2"_s.arg(m_api.apiRoot(), current.id)),
            &m_info_response));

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
        m_versions_job->addNetAction(Net::Download::makeByteArray(
            QUrl(u"%1/project/%2/version"_s
                     .arg(m_api.apiRoot(), current.id)),
            &m_versions_response));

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
                ui->versionSelectionBox->addItem(
                    u"%1 - %2"_s.arg(version.name, version.version),
                    QVariant(version.id));
            }
            else
            {
                ui->versionSelectionBox->addItem(version.name,
                                                 QVariant(version.id));
            }
        }

        suggestCurrent();
    }
}

void ModrinthPage::onInfoLoaded()
{
    QJsonParseError parse_error;
    const QJsonDocument doc =
        QJsonDocument::fromJson(m_info_response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from Modrinth at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << m_info_response;
        return;
    }

    const auto object_res = Json::requireObject(doc);
    if (!object_res)
    {
        qCDebug(lcModPlatform) << m_info_response;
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
            qCDebug(lcModPlatform) << m_info_response;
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
    QJsonParseError parse_error;
    const QJsonDocument doc =
        QJsonDocument::fromJson(m_versions_response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from Modrinth at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << m_versions_response;
        return;
    }

    const auto versions_res = Modrinth::loadIndexedVersions(current, doc);
    if (!versions_res)
    {
        qCDebug(lcModPlatform) << m_versions_response;
        qCWarning(lcModPlatform)
            << "Error while reading modrinth modpack version: "
            << versions_res.error();
    }

    for (const auto& version : std::as_const(current.versions))
    {
        if (!version.name.contains(version.version))
        {
            ui->versionSelectionBox->addItem(
                u"%1 — %2"_s.arg(version.name, version.version),
                QVariant(version.id));
        }
        else
        {
            ui->versionSelectionBox->addItem(version.name,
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

    if (current.extra.projectUrl.isEmpty())
    {
        text = current.name;
    }
    else
    {
        text = u"<a href=\""_s + current.extra.projectUrl + u"\">"_s + current.name +
               u"</a>"_s;
    }

    // TODO: Implement multiple authors with links
    const QString author_name = std::get<0>(current.author);
    const QString author_url = std::get<1>(current.author).toString();
    if (!author_name.isEmpty())
    {
        if (author_url.isEmpty())
        {
            text += u"<br>"_s + tr(" by ") + author_name.toHtmlEscaped();
        }
        else
        {
            text += u"<br>"_s + tr(" by ") +
                    u"<a href=\"%1\">%2</a>"_s
                        .arg(author_url.toHtmlEscaped(),
                             author_name.toHtmlEscaped());
        }
    }

    if (current.extraInfoLoaded)
    {
        if (!current.extra.donate.isEmpty())
        {
            text += u"<br><br>"_s + tr("Donate information: ");
            QStringList donates;
            for (const auto& donate : std::as_const(current.extra.donate))
            {
                donates.append(donateToStr(donate));
            }
            text += donates.join(u", "_s);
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
        if (!current.extra.discordUrl.isEmpty())
        {
            text +=
                u"- "_s +
                tr("Discord: <a href=%1>%1</a>").arg(current.extra.discordUrl) +
                u"<br>"_s;
        }
    }

    text += u"<hr>"_s;

    if (current.extra.body.isEmpty())
    {
        text += current.description;
    }
    else
    {
        text += Markdown::toHtml(current.extra.body.toUtf8());
    }

    ui->packDescription->setHtml(text);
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
    m_model->searchWithTerm(ui->searchEdit->text(),
                            ui->sortByBox->currentIndex());
}

void ModrinthPage::onVersionSelectionChanged(QString text)
{
    if (text.isEmpty())
    {
        selectedVersion = u""_s;
        return;
    }
    selectedVersion = ui->versionSelectionBox->currentData().toString();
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
    if (!m_model || current.iconName.isEmpty() ||
        !APPLICATION->isDynamicAccentEnabled())
    {
        ui->packDescription->setAmbientAccent(QColor());
        return;
    }

    const QIcon icon = m_model->cachedLogo(current.iconName);
    if (icon.isNull())
    {
        ui->packDescription->setAmbientAccent(QColor());
        return;
    }

    const QString cache_key =
        u"logo:"_s + metaEntryBase() + u':' + current.iconName;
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

#include "moc_ModrinthPage.cpp"
