// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2021-2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "TechnicPage.h"
#include "Logging.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDebug>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QLineEdit>
#include <QSignalBlocker>
#include <QUrl>

#include "ui/dialogs/NewInstanceDialog.h"
#include "ui/pages/modplatform/ModpackBrowserUi.h"
#include "ui/widgets/RemoteTextBrowser.h"

#include "BuildConfig.h"
#include "TechnicModel.h"
#include "InstanceImportTask.h"
#include "modplatform/technic/SolderPackInstallTask.h"
#include "Json.h"
#include "net/Request.h"

#include "Application.h"
#include "modplatform/technic/SolderPackManifest.h"

using namespace Qt::StringLiterals;

QIcon TechnicPage::icon() const
{
    return APPLICATION->getThemedIcon(u"technic"_s);
}

TechnicPage::TechnicPage(NewInstanceDialog* dialog, QWidget* parent)
    : QWidget(parent), dialog(dialog)
{
    ModpackBrowserUi::Config config;
    config.m_has_search_button = true;
    config.m_has_sort_box = false;
    m_ui = new ModpackBrowserUi(this, config);

    connect(m_ui, &ModpackBrowserUi::searchSubmitted, this,
            &TechnicPage::triggerSearch);
    model = new Technic::ListModel(this);
    m_ui->m_pack_view->setModel(model);

    connect(m_ui->m_pack_view->selectionModel(),
            &QItemSelectionModel::currentChanged, this,
            &TechnicPage::onSelectionChanged);
    connect(m_ui->m_version_selection_box, &QComboBox::currentTextChanged, this,
            &TechnicPage::onVersionSelectionChanged);

    retranslate();
}

TechnicPage::~TechnicPage()
{
    if (jobPtr && jobPtr->isRunning())
    {
        jobPtr->disconnect(this);
        jobPtr->abort();
    }
}

bool TechnicPage::shouldDisplay() const
{
    return true;
}

void TechnicPage::retranslate()
{
    m_ui->setTexts(tr("Search Technic modpacks"), tr("Technic modpacks"));
}

void TechnicPage::focusSearch()
{
    m_ui->focusSearch();
}

void TechnicPage::openedImpl()
{
    suggestCurrent();
    triggerSearch();
    if (m_ui->m_pack_view->currentIndex().isValid() && current.metadataLoaded)
    {
        updateDescription();
    }
}

void TechnicPage::closedImpl()
{
    m_ui->m_pack_description->clear();
}

void TechnicPage::triggerSearch()
{
    model->searchWithTerm(m_ui->m_search_edit->text());
}

void TechnicPage::onSelectionChanged(QModelIndex first, QModelIndex /*second*/)
{
    m_ui->m_version_selection_box->clear();

    if (jobPtr && jobPtr->isRunning())
    {
        jobPtr->disconnect(this);
        jobPtr->abort();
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

    current = model->data(first, Qt::UserRole).value<Technic::Modpack>();
    suggestCurrent();
}

void TechnicPage::suggestCurrent()
{
    if (!isOpened)
    {
        return;
    }
    if (current.broken)
    {
        dialog->setSuggestedPack();
        return;
    }

    const QString path = model->logoPath(current.logoName, current.logoUrl);
    if (!path.isEmpty())
    {
        const QString edited_logo_name =
            u"technic_"_s + current.logoName.section(u"."_s, 0, 0);
        dialog->setSuggestedIconFromFile(path, edited_logo_name);
    }

    if (current.metadataLoaded)
    {
        if (m_ui->m_version_selection_box->count() == 0)
        {
            metadataLoaded();
        }
        else
        {
            selectVersion();
        }
        return;
    }

    dialog->setSuggestedPack();

    auto* net_job =
        new NetJob(u"Technic::PackMeta(%1)"_s.arg(current.name),
                   APPLICATION->network());
    net_job->addNetAction(Net::Request::makeByteArray(
        QUrl(u"%1modpack/%2?build=%3"_s
                 .arg(QString::fromUtf8(BuildConfig.TECHNIC_API_BASE_URL), current.slug,
                      QString::fromUtf8(BuildConfig.TECHNIC_API_BUILD)))));
    QObject::connect(net_job, &NetJob::succeeded, this,
                     &TechnicPage::onPackMetaReceived);

    if (jobPtr && jobPtr->isRunning())
    {
        jobPtr->disconnect(this);
        jobPtr->abort();
    }
    jobPtr.reset(net_job);
    jobPtr->start();
}

void TechnicPage::onPackMetaReceived()
{
    auto job = std::move(jobPtr);
    const QByteArray response = job->takeResponse();
    job.reset();

    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from Technic at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        return;
    }
    const QJsonObject obj = doc.object();
    const auto url_it = obj.constFind("url"_L1);
    if (url_it == obj.constEnd())
    {
        qCWarning(lcModPlatform) << "Json doesn't contain an url key";
        return;
    }
    const QJsonValue url = url_it.value();
    if (url.isString())
    {
        current.url = url.toString();
    }
    else
    {
        const QJsonValue solder_url = obj.value("solder"_L1);
        if (solder_url.isString())
        {
            current.url = solder_url.toString();
            current.isSolder = true;
        }
        else
        {
            qCWarning(lcModPlatform)
                << "Json doesn't contain a valid url or solder key";
            return;
        }
    }

    current.minecraftVersion = Json::ensureString(obj, "minecraft");
    current.websiteUrl = Json::ensureString(obj, "platformUrl");
    current.author = Json::ensureString(obj, "user");
    current.description = Json::ensureString(obj, "description");
    current.currentVersion = Json::ensureString(obj, "version");
    current.metadataLoaded = true;

    metadataLoaded();
}

void TechnicPage::updateDescription()
{
    QString text;
    const QString& name = current.name;

    if (current.websiteUrl.isEmpty())
    {
        text = name.toHtmlEscaped();
    }
    else
    {
        text = u"<a href=\""_s + current.websiteUrl.toHtmlEscaped() + u"\">"_s +
               name.toHtmlEscaped() + u"</a>"_s;
    }

    if (!current.author.isEmpty())
    {
        text += u"<br>"_s + tr("by %1").arg(current.author.toHtmlEscaped());
    }

    text += u"<br><br>"_s;

    m_ui->m_pack_description->setHtml(text + current.description);
}

// expects current.metadataLoaded to be true
void TechnicPage::metadataLoaded()
{
    updateDescription();

    // Strip trailing forward-slashes from Solder URL's
    if (current.isSolder)
    {
        while (current.url.endsWith(u'/'))
        {
            current.url.chop(1);
        }
    }

    // Display versions from Solder
    {
        const QSignalBlocker blocker(m_ui->m_version_selection_box);
        m_ui->m_version_selection_box->clear();
        if (!current.isSolder)
        {
            // If the pack isn't a Solder pack, it only has the single version
            m_ui->m_version_selection_box->addItem(current.currentVersion);
        }
        else if (current.versionsLoaded)
        {
            // reverse foreach, so that the newest versions are first
            for (auto i = current.versions.size(); i--;)
            {
                m_ui->m_version_selection_box->addItem(current.versions.at(i));
            }
            m_ui->m_version_selection_box->setCurrentText(current.recommended);
        }
        else
        {
            // For now, until the versions are pulled from the Solder instance,
            // display the current version so we can display something quicker
            m_ui->m_version_selection_box->addItem(current.currentVersion);

            auto* net_job =
                new NetJob(u"Technic::SolderMeta(%1)"_s.arg(current.name),
                           APPLICATION->network());
            const QString url =
                u"%1/modpack/%2"_s.arg(current.url, current.slug);
            net_job->addNetAction(Net::Request::makeByteArray(QUrl(url)));

            // Use finished, so a failed request also ends up using the fallback
            // version list
            QObject::connect(net_job, &NetJob::finished, this,
                             &TechnicPage::onSolderLoaded);

            if (jobPtr && jobPtr->isRunning())
            {
                jobPtr->disconnect(this);
                jobPtr->abort();
            }
            jobPtr.reset(net_job);
            jobPtr->start();
        }
        selectedVersion = m_ui->m_version_selection_box->currentText();
    }

    selectVersion();
}

void TechnicPage::selectVersion()
{
    if (!isOpened)
    {
        return;
    }
    if (current.broken)
    {
        dialog->setSuggestedPack();
        return;
    }

    if (!current.isSolder)
    {
        auto* task = new InstanceImportTask(QUrl(current.url));
        task->setTechnicSingleZip(current.minecraftVersion);
        dialog->setSuggestedPack(current.name, selectedVersion, task);
    }
    else
    {
        dialog->setSuggestedPack(
            current.name, selectedVersion,
            new Technic::SolderPackInstallTask(
                APPLICATION->network(), QUrl(current.url), current.slug,
                selectedVersion, current.minecraftVersion));
    }
}

void TechnicPage::onSolderLoaded()
{
    auto job = std::move(jobPtr);
    current.versions.clear();
    if (!job || !job->wasSuccessful())
    {
        useFallbackVersions();
        return;
    }

    const QByteArray response = job->takeResponse();
    job.reset();

    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from Solder at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << response;
        useFallbackVersions();
        return;
    }
    const QJsonObject obj = doc.object();

    TechnicSolder::Pack pack;
    const auto pack_res = TechnicSolder::loadPack(pack, obj);
    if (!pack_res)
    {
        qCCritical(lcModPlatform)
            << "Couldn't parse Solder pack metadata:" << pack_res.error();
        useFallbackVersions();
        return;
    }

    current.versionsLoaded = true;
    current.recommended = pack.recommended;
    current.versions.append(pack.builds);

    // Finally, let's reload :)
    m_ui->m_version_selection_box->clear();
    metadataLoaded();
}

void TechnicPage::useFallbackVersions()
{
    current.versionsLoaded = true;

    current.versions.clear();
    current.versions.append(current.currentVersion);
}

void TechnicPage::onVersionSelectionChanged(QString version)
{
    if (version.isEmpty())
    {
        selectedVersion = u""_s;
        return;
    }

    selectedVersion = version;
    selectVersion();
}

#include "moc_TechnicPage.cpp"
