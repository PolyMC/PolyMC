// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
 *  Copyright (c) 2022 Lenny McLennington <lenny@sneed.church>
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

#include "APIPage.h"
#include "ui_APIPage.h"

#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QUrl>

#include "settings/SettingsObject.h"
#include "Application.h"
#include "minecraft/AssetsUtils.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "ui/pages/modplatform/modrinth/ModrinthSourceIcons.h"
#include "net/PasteUpload.h"
#include "BuildConfig.h"

#include "ui/GuiUtil.h"
#include "ui/dialogs/ModrinthSourceDialog.h"

using namespace Qt::StringLiterals;

QIcon APIPage::icon() const
{
    return APPLICATION->getThemedIcon(u"worlds"_s);
}

namespace
{
// A metadata or assets server URL as entered: with the trailing slash URLs
// are resolved against, and HTTPS unless it's on this computer or network.
// Meta is basically RCE with all the jar files, so remote HTTP isn't allowed.
// Local HTTP is useful for development and offline mirrors.
QUrl serverOverrideUrl(const QString& text)
{
    QUrl url(text);
    if (!url.isEmpty() && !url.path().endsWith(u'/'))
    {
        url.setPath(url.path() + u'/');
    }
    if (!url.isEmpty() && url.scheme() == "http"_L1 &&
        !AssetsUtils::isLocalMetadataHost(url.host()))
    {
        url.setScheme(u"https"_s);
    }
    return url;
}

enum ModrinthSourceColumn
{
    SourceNameColumn = 0,
    SourceApiColumn,
    SourceWebsiteColumn,
    SourceTokenColumn,
};

// Whether a source with the same API URL and website was there before
bool hasSameModrinthSite(const QList<Modrinth::Source>& sources,
                         const Modrinth::Source& source)
{
    for (const auto& other : sources)
    {
        if (other.api_url == source.api_url &&
            other.website_url == source.website_url)
        {
            return true;
        }
    }
    return false;
}
}  // namespace

APIPage::APIPage(QWidget* parent) : QWidget(parent), ui(std::make_unique<Ui::APIPage>())
{
    // This is here so you can reorder the entries in the combobox without
    // messing stuff up
    constexpr int combo_box_entries[] = {
        PasteUpload::PasteType::Mclogs, PasteUpload::PasteType::NullPointer,
        PasteUpload::PasteType::PasteGG, PasteUpload::PasteType::Hastebin};

    static const QRegularExpression valid_url_regex(u"https?://.+"_s);
    static const QRegularExpression valid_msa_client_id(
        QRegularExpression::anchoredPattern(
            u"[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{"
            "12}"_s));
    static const QRegularExpression valid_flame_key(
        QRegularExpression::anchoredPattern(u"\\$2[ayb]\\$.{56}"_s));

    ui->setupUi(this);

    for (const int paste_type : combo_box_entries)
    {
        ui->pasteTypeComboBox->addItem(
            PasteUpload::PasteTypes.at(paste_type).name, paste_type);
    }

    connect(ui->pasteTypeComboBox, &QComboBox::currentIndexChanged, this,
            &APIPage::updateBaseURLPlaceholder);
    // This function needs to be called even when the ComboBox's index is still
    // in its default state.
    updateBaseURLPlaceholder(ui->pasteTypeComboBox->currentIndex());
    ui->baseURLEntry->setValidator(
        new TrimmedRegExValidator(valid_url_regex, ui->baseURLEntry));
    ui->msaClientID->setValidator(
        new TrimmedRegExValidator(valid_msa_client_id, ui->msaClientID));
    ui->flameKey->setValidator(
        new TrimmedRegExValidator(valid_flame_key, ui->flameKey));

    ui->metaURL->setPlaceholderText(QString::fromUtf8(BuildConfig.META_URL));
    ui->resourceURL->setPlaceholderText(QString::fromUtf8(BuildConfig.RESOURCE_BASE));
    ui->userAgentLineEdit->setPlaceholderText(QString::fromUtf8(BuildConfig.USER_AGENT));

    if (BuildConfig.FLAME_API_KEY_API_URL.empty())
    {
        ui->fetchKeyButton->hide();
    }

    loadSettings();

    resetBaseURLNote();
    connect(ui->pasteTypeComboBox, &QComboBox::currentIndexChanged, this,
            &APIPage::updateBaseURLNote);
    connect(ui->baseURLEntry, &QLineEdit::textEdited, this,
            &APIPage::resetBaseURLNote);

    connect(ui->fetchKeyButton, &QPushButton::clicked, this,
            &APIPage::fetchKeyButtonPressed);

    connect(ui->addModrinthSourceButton, &QPushButton::clicked, this,
            &APIPage::addModrinthSource);
    connect(ui->editModrinthSourceButton, &QPushButton::clicked, this,
            &APIPage::editModrinthSource);
    connect(ui->removeModrinthSourceButton, &QPushButton::clicked, this,
            &APIPage::removeModrinthSource);
    connect(ui->modrinthSourcesTree, &QTreeWidget::itemDoubleClicked, this,
            &APIPage::editModrinthSource);
}

APIPage::~APIPage() = default;

void APIPage::resetBaseURLNote()
{
    ui->baseURLNote->hide();
    baseURLPasteType = ui->pasteTypeComboBox->currentIndex();
}

void APIPage::updateBaseURLNote(int index)
{
    if (baseURLPasteType == index)
    {
        ui->baseURLNote->hide();
    }
    else if (!ui->baseURLEntry->text().isEmpty())
    {
        ui->baseURLNote->show();
    }
}

void APIPage::updateBaseURLPlaceholder(int index)
{
    const int paste_type = ui->pasteTypeComboBox->itemData(index).toInt();
    const QString& paste_default_url =
        PasteUpload::PasteTypes.at(paste_type).defaultBase;
    ui->baseURLEntry->setPlaceholderText(paste_default_url);
}

void APIPage::loadSettings()
{
    const auto settings = APPLICATION->settings();

    const int paste_type = settings->get(u"PastebinType"_s).toInt();
    const QString pastebin_url =
        settings->get(u"PastebinCustomAPIBase"_s).toString();

    ui->baseURLEntry->setText(pastebin_url);
    int paste_type_index = ui->pasteTypeComboBox->findData(paste_type);
    if (paste_type_index == -1)
    {
        paste_type_index =
            ui->pasteTypeComboBox->findData(PasteUpload::PasteType::Mclogs);
        ui->baseURLEntry->clear();
    }

    ui->pasteTypeComboBox->setCurrentIndex(paste_type_index);

    const QString msa_client_id =
        settings->get(u"MSAClientIDOverride"_s).toString();
    ui->msaClientID->setText(msa_client_id);
    const QString meta_url = settings->get(u"MetaURLOverride"_s).toString();
    ui->metaURL->setText(meta_url);
    ui->resourceURL->setText(
        settings->get(u"ResourceURLOverride"_s).toString());
    const QString flame_key = settings->get(u"FlameKeyOverride"_s).toString();
    ui->flameKey->setText(flame_key);
    const QString custom_user_agent =
        settings->get(u"UserAgentOverride"_s).toString();
    ui->userAgentLineEdit->setText(custom_user_agent);

    ui->modrinthToken->setText(settings->get(u"ModrinthToken"_s).toString());
    loadModrinthSources();
}

void APIPage::applySettings()
{
    const auto settings = APPLICATION->settings();

    settings->set(u"PastebinType"_s,
                  ui->pasteTypeComboBox->currentData().toInt());
    settings->set(u"PastebinCustomAPIBase"_s, ui->baseURLEntry->text());

    const QString msa_client_id = ui->msaClientID->text();
    settings->set(u"MSAClientIDOverride"_s, msa_client_id);
    const QString old_meta_url = settings->get(u"MetaURLOverride"_s).toString();
    const QString new_meta_url = serverOverrideUrl(ui->metaURL->text()).toString();
    settings->set(u"MetaURLOverride"_s, new_meta_url);
    if (old_meta_url != new_meta_url)
    {
        APPLICATION->invalidateMetaCache();
    }
    settings->set(u"ResourceURLOverride"_s,
                  serverOverrideUrl(ui->resourceURL->text()).toString());
    const QString flame_key = ui->flameKey->text();
    settings->set(u"FlameKeyOverride"_s, flame_key);
    settings->set(u"UserAgentOverride"_s, ui->userAgentLineEdit->text());

    settings->set(u"ModrinthToken"_s, ui->modrinthToken->text().trimmed());
    applyModrinthSources();

    APPLICATION->updateCapabilities();
}

void APIPage::loadModrinthSources()
{
    m_modrinth_sources = Modrinth::customSources();
    refreshModrinthSources();
}

void APIPage::refreshModrinthSources()
{
    ui->modrinthSourcesTree->clear();
    for (const auto& source : std::as_const(m_modrinth_sources))
    {
        auto* item = new QTreeWidgetItem(
            ui->modrinthSourcesTree,
            {source.displayName(), source.api_url, source.website_url,
             source.token.isEmpty() ? QString() : tr("Set")});
        item->setIcon(SourceNameColumn, Modrinth::sourceIcon(source));
    }
    for (int i = 0; i < ui->modrinthSourcesTree->columnCount(); i++)
    {
        ui->modrinthSourcesTree->resizeColumnToContents(i);
    }
}

QStringList APIPage::otherModrinthApiUrls(int row) const
{
    QStringList api_urls;
    for (int i = 0; i < m_modrinth_sources.size(); i++)
    {
        if (i != row)
        {
            api_urls.append(m_modrinth_sources.at(i).api_url);
        }
    }
    return api_urls;
}

void APIPage::applyModrinthSources()
{
    const auto old_sources = Modrinth::customSources();
    Modrinth::setCustomSources(m_modrinth_sources);

    // New sites, or sites with another website, may have another icon
    for (const auto& source : std::as_const(m_modrinth_sources))
    {
        if (!hasSameModrinthSite(old_sources, source))
        {
            Modrinth::fetchSourceIcon(source, true);
        }
    }
}

void APIPage::addModrinthSource()
{
    ModrinthSourceDialog dialog(this, {}, otherModrinthApiUrls(-1));
    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }

    m_modrinth_sources.append(dialog.source());
    refreshModrinthSources();
    ui->modrinthSourcesTree->setCurrentItem(
        ui->modrinthSourcesTree->topLevelItem(m_modrinth_sources.size() - 1));
}

void APIPage::editModrinthSource()
{
    const auto row = ui->modrinthSourcesTree->indexOfTopLevelItem(
        ui->modrinthSourcesTree->currentItem());
    if (row < 0)
    {
        return;
    }

    ModrinthSourceDialog dialog(this, m_modrinth_sources.at(row),
                                otherModrinthApiUrls(row));
    if (dialog.exec() != QDialog::Accepted)
    {
        return;
    }

    m_modrinth_sources[row] = dialog.source();
    refreshModrinthSources();
    ui->modrinthSourcesTree->setCurrentItem(
        ui->modrinthSourcesTree->topLevelItem(row));
}

void APIPage::removeModrinthSource()
{
    const auto row = ui->modrinthSourcesTree->indexOfTopLevelItem(
        ui->modrinthSourcesTree->currentItem());
    if (row < 0)
    {
        return;
    }

    m_modrinth_sources.removeAt(row);
    refreshModrinthSources();
}

void APIPage::fetchKeyButtonPressed()
{
    const QString api_key = GuiUtil::fetchFlameKey(parentWidget());

    if (!api_key.isEmpty())
    {
        ui->flameKey->setText(api_key);
    }
}

bool APIPage::apply()
{
    applySettings();
    return true;
}

void APIPage::retranslate()
{
    ui->retranslateUi(this);
}

#include "moc_APIPage.cpp"
