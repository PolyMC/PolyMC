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
 */

#include "UpdateModpackDialog.h"
#include "Logging.h"
#include "ui_UpdateModpackDialog.h"

#include "Application.h"
#include "BuildConfig.h"
#include "InstanceImportTask.h"
#include "ui/InstancePrompts.h"
#include "InstanceList.h"
#include "InstanceTask.h"
#include "Json.h"
#include "Markdown.h"
#include "QObjectPtr.h"
#include "meta/Index.h"
#include "meta/VersionList.h"
#include "minecraft/VersionFile.h"
#include "modplatform/ModIndex.h"
#include "modplatform/atlauncher/ATLPackInstallTask.h"
#include "modplatform/flame/FlameAPI.h"
#include "modplatform/flame/FlameModIndex.h"
#include "modplatform/ftb/FTBPackInstallTask.h"
#include "modplatform/gtnh/GtnhPack.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthPackIndex.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "net/Request.h"
#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/ProgressDialog.h"
#include "ui/pages/modplatform/atlauncher/AtlUserInteractionSupportImpl.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDebug>
#include <QDialogButtonBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QUrl>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{

void abortUpdateDialogJob(NetJob::Ptr& job, const QObject* receiver)
{
    if (!job)
    {
        return;
    }
    auto running = std::move(job);
    if (running->isRunning())
    {
        running->disconnect(receiver);
        running->abort();
    }
}

bool matchesInstalledVersion(const InstancePtr& inst, QStringView version_id,
                             QStringView version_name)
{
    const QString installed_id = inst->getManagedPackVersionID();
    if (!installed_id.isEmpty())
    {
        return version_id == installed_id || version_name == installed_id;
    }
    const QString installed_name = inst->getManagedPackVersionName();
    return !installed_name.isEmpty() && version_name == installed_name;
}

}  // namespace

UpdateModpackDialog::UpdateModpackDialog(InstancePtr instance, QWidget* parent)
    : QDialog(parent),
      ui(std::make_unique<Ui::UpdateModpackDialog>()),
      m_inst(std::move(instance))
{
    Q_ASSERT(m_inst);

    ui->setupUi(this);
    setWindowTitle(tr("Update Modpack — %1").arg(m_inst->name()));

    ui->matchRowWidget->setVisible(false);
    ui->matchComboBox->setSizeAdjustPolicy(
        QComboBox::AdjustToMinimumContentsLengthWithIcon);
    ui->matchComboBox->setMinimumContentsLength(16);

    ui->versionsComboBox->setSizeAdjustPolicy(
        QComboBox::AdjustToMinimumContentsLengthWithIcon);
    ui->versionsComboBox->setMinimumContentsLength(16);
    ui->versionsComboBox->view()->setVerticalScrollBarPolicy(
        Qt::ScrollBarAsNeeded);
    ui->versionsComboBox->view()->setVerticalScrollMode(
        QAbstractItemView::ScrollPerPixel);

    auto* ok_button = ui->buttonBox->button(QDialogButtonBox::Ok);
    ok_button->setText(tr("Update"));
    ok_button->setEnabled(false);

    connect(ui->matchComboBox, &QComboBox::currentIndexChanged, this,
            &UpdateModpackDialog::onMatchChanged);
    connect(ui->versionsComboBox, &QComboBox::currentIndexChanged, this,
            &UpdateModpackDialog::onVersionChanged);
    connect(ui->refreshButton, &QPushButton::clicked, this,
            &UpdateModpackDialog::onRefreshClicked);
    connect(ok_button, &QPushButton::clicked, this,
            &UpdateModpackDialog::onUpdateClicked);
    connect(ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

    updateHeader();
    startFetch();
}

UpdateModpackDialog::~UpdateModpackDialog()
{
    stopNetworkJobs();
}

void UpdateModpackDialog::stopNetworkJobs()
{
    abortUpdateDialogJob(m_versions_job, this);
    abortUpdateDialogJob(m_changelog_job, this);
    abortUpdateDialogJob(m_flame_search_job, this);
    if (m_meta_task)
    {
        disconnect(m_meta_task.data(), nullptr, this, nullptr);
        m_meta_task.clear();
    }
    m_fetching = false;
}

UpdateModpackDialog::Platform UpdateModpackDialog::platform() const
{
    const QString type = m_inst->getManagedPackType();
    if (type == "modrinth"_L1)
    {
        return Platform::Modrinth;
    }
    if (type == "flame"_L1 &&
        (APPLICATION->capabilities() & Application::SupportsFlame) != 0U)
    {
        return Platform::Flame;
    }
    if (type == "ftb"_L1)
    {
        return Platform::FTB;
    }
    if (type == "atlauncher"_L1)
    {
        return Platform::ATLauncher;
    }
    if (type == "gtnh"_L1)
    {
        return Platform::GTNH;
    }
    return Platform::Unknown;
}

QString UpdateModpackDialog::effectivePackId() const
{
    return m_resolved_pack_id.isEmpty() ? m_inst->getManagedPackID()
                                        : m_resolved_pack_id;
}

QString UpdateModpackDialog::effectivePackName() const
{
    if (!m_resolved_pack_name.isEmpty())
    {
        return m_resolved_pack_name;
    }
    return m_inst->getManagedPackName().isEmpty()
               ? m_inst->name()
               : m_inst->getManagedPackName();
}

QString UpdateModpackDialog::providerDisplayName() const
{
    switch (platform())
    {
        case Platform::Modrinth:
            if (const QString source_url = m_inst->getManagedPackSource();
                !source_url.isEmpty())
            {
                const auto source = Modrinth::findSource(source_url);
                return source ? source->displayName() : source_url;
            }
            return u"Modrinth"_s;
        case Platform::Flame:
            return u"CurseForge"_s;
        case Platform::FTB:
            return u"FTB"_s;
        case Platform::ATLauncher:
            return u"ATLauncher"_s;
        case Platform::GTNH:
            return u"GT New Horizons"_s;
        case Platform::Unknown:
            break;
    }
    return tr("Modpack");
}

QString UpdateModpackDialog::packWebsiteUrl() const
{
    if (!m_resolved_website_url.isEmpty())
    {
        return m_resolved_website_url;
    }
    const QString id = effectivePackId();
    if (id.isEmpty())
    {
        return {};
    }
    switch (platform())
    {
        case Platform::Modrinth:
        {
            const auto source =
                Modrinth::findSource(m_inst->getManagedPackSource());
            const ModrinthAPI api(source ? *source : Modrinth::Source{});
            return api.websiteRoot() + u"/modpack/"_s + id;
        }
        case Platform::Flame:
            return u"https://www.curseforge.com/projects/"_s + id;
        case Platform::FTB:
            return u"https://www.feed-the-beast.com/modpacks/"_s + id;
        case Platform::GTNH:
            return u"https://www.gtnewhorizons.com"_s;
        case Platform::ATLauncher:
        case Platform::Unknown:
            break;
    }
    return {};
}

void UpdateModpackDialog::updateHeader()
{
    const QString pack_name = effectivePackName().toHtmlEscaped();
    const QString provider = providerDisplayName().toHtmlEscaped();
    const QString web_url = packWebsiteUrl();

    QString title_html;
    if (web_url.isEmpty())
    {
        title_html = u"<b>%1</b> (%2)"_s.arg(pack_name, provider);
    }
    else
    {
        title_html = u"<b><a href=\"%1\">%2</a></b> (%3)"_s.arg(
            web_url.toHtmlEscaped(), pack_name, provider);
    }

    const QString installed = m_inst->getManagedPackVersionName();
    if (installed.isEmpty())
    {
        ui->packHeaderLabel->setText(title_html);
    }
    else
    {
        ui->packHeaderLabel->setText(
            tr("%1 — Installed: %2")
                .arg(title_html, installed.toHtmlEscaped()));
    }
}

void UpdateModpackDialog::updateControlsState()
{
    auto* ok_button = ui->buttonBox->button(QDialogButtonBox::Ok);
    const int selected = ui->versionsComboBox->currentIndex();
    const bool has_target =
        selected >= 0 && selected < m_versions.size() &&
        (platform() != Platform::GTNH ||
         !m_versions.at(selected).download_url.isEmpty());
    const bool ready =
        m_loaded && !m_fetching && has_target && !m_inst->isRunning();

    if (!ready)
    {
        ok_button->setText(tr("Update"));
        ok_button->setEnabled(false);
    }
    else if (selected == m_current_index)
    {
        ok_button->setText(tr("Reinstall"));
        ok_button->setEnabled(true);
    }
    else if (m_current_index > 0 && selected < m_current_index)
    {
        ok_button->setText(tr("Update"));
        ok_button->setEnabled(true);
    }
    else
    {
        ok_button->setText(tr("Change Version"));
        ok_button->setEnabled(true);
    }

    ui->versionsComboBox->setEnabled(!m_fetching && !m_versions.isEmpty());
    ui->refreshButton->setEnabled(!m_fetching);
}

void UpdateModpackDialog::beginFetch(const QString& status_text,
                                     const QString& combo_text)
{
    m_fetching = true;
    ui->statusLabel->setText(status_text);
    {
        const QSignalBlocker blocker(ui->versionsComboBox);
        ui->versionsComboBox->clear();
        ui->versionsComboBox->addItem(combo_text);
    }
    ui->changelogTextBrowser->setText(status_text);
    updateControlsState();
}

void UpdateModpackDialog::startFetch()
{
    stopNetworkJobs();
    m_loaded = false;
    m_versions.clear();
    m_current_index = -1;

    const QString pack_id = effectivePackId();
    const QString status = tr("Checking %1 for available versions...")
                               .arg(providerDisplayName());

    switch (platform())
    {
        case Platform::Modrinth:
        {
            if (pack_id.isEmpty())
            {
                setFailState(
                    tr("This Modrinth modpack has no project ID recorded."));
                return;
            }
            const auto source =
                Modrinth::findSource(m_inst->getManagedPackSource());
            if (!source)
            {
                setFailState(
                    tr("The Modrinth source '%1' is no longer configured.")
                        .arg(m_inst->getManagedPackSource()));
                return;
            }
            beginFetch(status, tr("Fetching versions..."));
            const ModrinthAPI api(*source);
            ModAPI::VersionSearchArgs args;
            args.addonId = pack_id;
            m_versions_job = api.getVersions(std::move(args));
            break;
        }

        case Platform::Flame:
        {
            if (pack_id.isEmpty())
            {
                startFlameAutoMatch();
                return;
            }
            beginFetch(status, tr("Fetching versions..."));
            const FlameAPI api;
            ModAPI::VersionSearchArgs args;
            args.addonId = pack_id;
            m_versions_job = api.getVersions(std::move(args));
            break;
        }

        case Platform::FTB:
        {
            if (pack_id.isEmpty())
            {
                setFailState(tr("This FTB modpack has no pack ID recorded."));
                return;
            }
            beginFetch(status, tr("Fetching versions..."));
            m_versions_job.reset(new NetJob(
                u"UpdateModpack::FTB(%1)"_s.arg(pack_id),
                APPLICATION->network()));
            m_versions_job->addNetAction(Net::Request::makeByteArray(
                QUrl(QString(QString::fromUtf8(BuildConfig.FTB_API_BASE_URL) + u"/modpack/%1"_s)
                         .arg(pack_id))));
            break;
        }

        case Platform::ATLauncher:
        {
            beginFetch(status, tr("Fetching versions..."));
            m_versions_job.reset(new NetJob(u"UpdateModpack::ATLauncher"_s,
                                            APPLICATION->network()));
            m_versions_job->addNetAction(Net::Request::makeByteArray(
                QUrl(QString::fromUtf8(BuildConfig.ATL_DOWNLOAD_SERVER_URL) +
                     u"launcher/json/packsnew.json"_s)));
            break;
        }

        case Platform::GTNH:
        {
            if (pack_id.isEmpty())
            {
                setFailState(tr("This GTNH modpack has no metadata ID."));
                return;
            }
            m_gtnh_versions.clear();
            beginFetch(status, tr("Fetching versions..."));
            auto list = APPLICATION->metadataIndex()->get(pack_id);
            list->load(Net::Mode::Online);
            if (auto* task = list->getCurrentTask())
            {
                m_meta_task = task;
                connect(m_meta_task.data(), &Task::finished, this,
                        &UpdateModpackDialog::onGtnhVersionsLoaded,
                        Qt::QueuedConnection);
                return;
            }
            onGtnhVersionsLoaded();
            return;
        }

        case Platform::Unknown:
            setFailState(
                tr("Online updates are not supported for this modpack."));
            return;
    }

    connect(m_versions_job.get(), &NetJob::finished, this,
            &UpdateModpackDialog::onVersionsJobFinished);
    m_versions_job->start();
}

void UpdateModpackDialog::startFlameAutoMatch()
{
    const QString query = effectivePackName();
    if (query.trimmed().isEmpty())
    {
        setFailState(
            tr("Could not identify this CurseForge modpack automatically."));
        return;
    }

    m_flame_matches.clear();
    beginFetch(tr("Looking up '%1' on CurseForge...").arg(query),
               tr("Searching CurseForge..."));

    m_flame_search_job = FlameAPI{}.searchModpacks(query);
    connect(m_flame_search_job.get(), &NetJob::finished, this,
            &UpdateModpackDialog::onFlameSearchFinished);
    m_flame_search_job->start();
}

void UpdateModpackDialog::onFlameSearchFinished()
{
    auto job = std::move(m_flame_search_job);
    m_fetching = false;

    if (!job || !job->wasSuccessful())
    {
        setFailState(tr("Failed to look up this modpack on CurseForge."));
        return;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(job->response());
    const auto entries = Json::ensureArray(doc.object(), "data");
    m_flame_matches.clear();
    for (const auto& entry : entries)
    {
        auto obj = entry.toObject();
        Flame::IndexedPack pack;
        if (Flame::loadIndexedPack(pack, obj))
        {
            m_flame_matches.append(std::move(pack));
        }
    }

    if (m_flame_matches.isEmpty())
    {
        setFailState(
            tr("Could not find a matching modpack on CurseForge for '%1'.")
                .arg(effectivePackName()));
        return;
    }

    const QString target = effectivePackName();
    int exact_index = -1;
    int exact_count = 0;
    for (int i = 0; i < m_flame_matches.size(); ++i)
    {
        if (m_flame_matches.at(i).name.compare(target, Qt::CaseInsensitive) ==
            0)
        {
            exact_index = i;
            ++exact_count;
        }
    }

    if (exact_count == 1 || m_flame_matches.size() == 1)
    {
        ui->matchRowWidget->setVisible(false);
        onMatchChanged(exact_count == 1 ? exact_index : 0);
        return;
    }

    {
        const QSignalBlocker blocker(ui->matchComboBox);
        ui->matchComboBox->clear();
        for (const auto& match : std::as_const(m_flame_matches))
        {
            QString label = match.name;
            if (!match.authors.isEmpty())
            {
                label = tr("%1 by %2").arg(match.name,
                                           match.authors.first().name);
            }
            ui->matchComboBox->addItem(label, match.addonId);
        }
        ui->matchComboBox->setCurrentIndex(0);
    }
    ui->matchRowWidget->setVisible(true);
    onMatchChanged(0);
}

void UpdateModpackDialog::onMatchChanged(int index)
{
    if (index < 0 || index >= m_flame_matches.size())
    {
        return;
    }
    const auto& match = m_flame_matches.at(index);
    m_resolved_pack_id = QString::number(match.addonId);
    m_resolved_pack_name = match.name;
    m_resolved_website_url = match.extra.websiteUrl;
    m_changelog_cache.clear();
    updateHeader();
    startFetch();
}

void UpdateModpackDialog::onVersionsJobFinished()
{
    auto job = std::move(m_versions_job);
    m_fetching = false;

    if (!job || !job->wasSuccessful())
    {
        setFailState(tr("Failed to fetch available versions from %1.")
                         .arg(providerDisplayName()));
        return;
    }

    const QByteArray response = job->takeResponse();
    job.reset();

    switch (platform())
    {
        case Platform::Modrinth:
            parseModrinthVersions(response);
            return;
        case Platform::Flame:
            parseFlameVersions(response);
            return;
        case Platform::FTB:
            parseFtbVersions(response);
            return;
        case Platform::ATLauncher:
            parseAtlVersions(response);
            return;
        case Platform::GTNH:
        case Platform::Unknown:
            setFailState(
                tr("Online updates are not supported for this modpack."));
            return;
    }
}

void UpdateModpackDialog::parseModrinthVersions(const QByteArray& response)
{
    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError || !doc.isArray())
    {
        setFailState(tr("Failed to parse available versions from %1.")
                         .arg(providerDisplayName()));
        return;
    }

    ModPlatform::IndexedPack pack;
    pack.addonId = effectivePackId();
    if (const auto res =
            Modrinth::loadIndexedPackVersions(pack, doc.array(), m_inst.get());
        !res)
    {
        setFailState(tr("Failed to read version list: %1").arg(res.error()));
        return;
    }

    m_versions.reserve(pack.versions.size());
    for (const auto& ver : std::as_const(pack.versions))
    {
        if (ver.downloadUrl.isEmpty())
        {
            continue;
        }
        const QString ver_id = ver.fileId.toString();
        const QString ver_name =
            ver.version_number.isEmpty() ? ver.version : ver.version_number;
        m_versions.append({ver.displayLabel(), ver_id, ver_name,
                           ver.downloadUrl, ver.changelog, {}, 0,
                           matchesInstalledVersion(m_inst, ver_id, ver_name)});
    }
    populateVersions();
}

void UpdateModpackDialog::parseFlameVersions(const QByteArray& response)
{
    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError || !doc.isObject())
    {
        setFailState(tr("Failed to parse available versions from CurseForge."));
        return;
    }

    ModPlatform::IndexedPack pack;
    pack.addonId = effectivePackId();
    auto data_array = Json::ensureArray(doc.object(), "data");
    if (const auto res =
            FlameMod::loadIndexedPackVersions(pack, data_array, m_inst.get());
        !res)
    {
        setFailState(tr("Failed to read version list: %1").arg(res.error()));
        return;
    }

    m_versions.reserve(pack.versions.size());
    for (const auto& ver : std::as_const(pack.versions))
    {
        if (ver.downloadUrl.isEmpty())
        {
            continue;
        }
        const QString ver_id = ver.fileId.toString();
        m_versions.append({ver.displayLabel(), ver_id, ver.version,
                           ver.downloadUrl, {}, {}, ver.fileId.toLongLong(),
                           matchesInstalledVersion(m_inst, ver_id,
                                                   ver.version)});
    }

    if (m_versions.isEmpty() && !pack.versions.isEmpty())
    {
        setFailState(
            tr("This CurseForge modpack has disabled third-party downloads."));
        return;
    }
    populateVersions();
}

void UpdateModpackDialog::parseFtbVersions(const QByteArray& response)
{
    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError || !doc.isObject())
    {
        setFailState(tr("Failed to parse available versions from FTB."));
        return;
    }

    FTB::Modpack pack;
    if (const auto res = FTB::loadModpack(pack, doc.object()); !res)
    {
        setFailState(tr("Failed to read FTB modpack info: %1").arg(res.error()));
        return;
    }

    m_ftb_pack = std::move(pack);
    m_versions.reserve(m_ftb_pack.versions.size());
    // FTB returns versions oldest-first; reverse so newest is at index 0.
    for (qsizetype i = m_ftb_pack.versions.size(); i-- > 0;)
    {
        const auto& ver = m_ftb_pack.versions.at(i);
        const QString ver_id = QString::number(ver.id);
        QString label = ver.name;
        if (!ver.type.isEmpty() && ver.type != "Release"_L1)
        {
            label = u"%1 (%2)"_s.arg(ver.name, ver.type);
        }
        m_versions.append({label, ver_id, ver.name, {}, {}, {}, ver.id,
                           matchesInstalledVersion(m_inst, ver_id, ver.name)});
    }
    populateVersions();
}

void UpdateModpackDialog::parseAtlVersions(const QByteArray& response)
{
    QJsonParseError parse_error{};
    const QJsonDocument doc = QJsonDocument::fromJson(response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError || !doc.isArray())
    {
        setFailState(
            tr("Failed to parse available versions from ATLauncher."));
        return;
    }

    const QString pack_id = effectivePackId();
    const QString pack_name = effectivePackName();
    bool found = false;
    const auto packs = doc.array();
    for (const auto& item : packs)
    {
        ATLauncher::IndexedPack candidate;
        if (!ATLauncher::loadIndexedPack(candidate, item.toObject()))
        {
            continue;
        }
        if ((!pack_id.isEmpty() &&
             candidate.safeName.compare(pack_id, Qt::CaseInsensitive) == 0) ||
            candidate.name.compare(pack_name, Qt::CaseInsensitive) == 0)
        {
            m_atl_pack = std::move(candidate);
            found = true;
            break;
        }
    }

    if (!found)
    {
        setFailState(
            tr("Could not find available versions for this ATLauncher pack."));
        return;
    }

    m_versions.reserve(m_atl_pack.versions.size());
    for (const auto& ver : std::as_const(m_atl_pack.versions))
    {
        QString label = ver.version;
        if (!ver.minecraft.isEmpty())
        {
            label = u"%1 [MC %2]"_s.arg(ver.version, ver.minecraft);
        }
        m_versions.append(
            {label, ver.version, ver.version, {}, {}, {}, 0,
             matchesInstalledVersion(m_inst, ver.version, ver.version)});
    }
    populateVersions();
}

void UpdateModpackDialog::onGtnhVersionsLoaded()
{
    if (sender() && sender() != m_meta_task.data())
    {
        return;
    }
    m_meta_task.clear();
    m_fetching = false;

    const auto list = APPLICATION->metadataIndex()->get(effectivePackId());
    if (!list->isLoaded())
    {
        setFailState(
            tr("Failed to load GT New Horizons versions from metadata."));
        return;
    }

    auto all = list->versions();
    std::stable_sort(all.begin(), all.end(), Gtnh::newerVersion);

    // Match the installed release channel so stable installs aren't pushed to
    // nightlies, while beta/nightly installs still see their own channel.
    Gtnh::Channel max_channel = Gtnh::Channel::Release;
    for (const auto& ver : std::as_const(all))
    {
        if (matchesInstalledVersion(m_inst, ver->version(), ver->version()))
        {
            max_channel = Gtnh::channelFor(ver);
            break;
        }
    }

    m_gtnh_versions.clear();
    m_versions.clear();
    for (const auto& ver : std::as_const(all))
    {
        if (Gtnh::channelFor(ver) > max_channel)
        {
            continue;
        }
        m_gtnh_versions.append(ver);
        m_versions.append(
            {Gtnh::versionLabel(ver), ver->version(), ver->version(), {}, {},
             m_inst->getManagedPackSource(), 0,
             matchesInstalledVersion(m_inst, ver->version(), ver->version())});
    }
    populateVersions();
}

void UpdateModpackDialog::onGtnhVersionLoaded()
{
    if (sender() != m_meta_task.data())
    {
        return;
    }
    m_meta_task.clear();
    showGtnhVersion(ui->versionsComboBox->currentIndex());
}

void UpdateModpackDialog::showGtnhVersion(int index)
{
    if (index < 0 || index >= m_gtnh_versions.size() ||
        index >= m_versions.size())
    {
        updateControlsState();
        return;
    }

    const auto& version = m_gtnh_versions.at(index);
    if (!version || !version->isLoaded() || !version->data())
    {
        ui->changelogTextBrowser->setText(
            tr("Could not load details for this version."));
        updateControlsState();
        return;
    }

    const auto modpack = version->data()->modpack;
    const Gtnh::Download chosen = Gtnh::pickDownload(
        Gtnh::parseDownloads(modpack), m_inst->getManagedPackSource().toInt());

    auto& entry = m_versions[index];
    entry.download_url = chosen.url;
    if (chosen.min_java > 0)
    {
        entry.source = QString::number(chosen.min_java);
    }

    QString package_note;
    if (!chosen.url.isEmpty())
    {
        package_note = tr("Package: %1").arg(chosen.javaLabel());
    }

    showChangelog(Gtnh::formatInfoHtml(version, modpack, package_note), false);
    updateControlsState();
}

void UpdateModpackDialog::populateVersions()
{
    if (m_versions.isEmpty())
    {
        setFailState(tr("No versions were found for this modpack."));
        return;
    }

    m_loaded = true;
    m_current_index = -1;
    {
        const QSignalBlocker blocker(ui->versionsComboBox);
        ui->versionsComboBox->clear();
        for (int i = 0; i < m_versions.size(); ++i)
        {
            const auto& entry = m_versions.at(i);
            QString label = entry.label;
            if (entry.is_current)
            {
                if (m_current_index < 0)
                {
                    m_current_index = i;
                }
                label = tr("%1 (Current)").arg(label);
            }
            ui->versionsComboBox->addItem(label, entry.version_id);
        }
        ui->versionsComboBox->setCurrentIndex(0);
    }

    const QString latest = m_versions.first().version_name;
    const QString current = m_inst->getManagedPackVersionName();
    if (m_current_index == 0)
    {
        ui->statusLabel->setText(tr("Up to date (%1).").arg(latest));
    }
    else if (m_current_index > 0 && !current.isEmpty())
    {
        ui->statusLabel->setText(
            tr("Update available: %1 → %2").arg(current, latest));
    }
    else
    {
        ui->statusLabel->setText(
            tr("Latest available version: %1").arg(latest));
    }

    onVersionChanged(0);
}

void UpdateModpackDialog::setFailState(const QString& message)
{
    m_loaded = false;
    m_versions.clear();
    m_current_index = -1;

    ui->statusLabel->setText(message);
    {
        const QSignalBlocker blocker(ui->versionsComboBox);
        ui->versionsComboBox->clear();
        ui->versionsComboBox->addItem(tr("Unavailable"));
    }
    ui->changelogTextBrowser->setText(message);
    updateControlsState();
}

void UpdateModpackDialog::showChangelog(const QString& content, bool markdown)
{
    if (content.trimmed().isEmpty())
    {
        ui->changelogTextBrowser->clear();
        return;
    }
    if (markdown)
    {
        ui->changelogTextBrowser->setHtml(Markdown::toHtml(content.toUtf8()));
    }
    else
    {
        ui->changelogTextBrowser->setHtml(Markdown::lowerHtml(content));
    }
}

void UpdateModpackDialog::onVersionChanged(int index)
{
    abortUpdateDialogJob(m_changelog_job, this);
    if (m_meta_task)
    {
        disconnect(m_meta_task.data(), nullptr, this, nullptr);
        m_meta_task.clear();
    }
    updateControlsState();

    if (!m_loaded || index < 0 || index >= m_versions.size())
    {
        return;
    }

    const auto& entry = m_versions.at(index);
    const Platform kind = platform();
    if (kind == Platform::Modrinth)
    {
        showChangelog(entry.changelog, true);
        return;
    }
    if (kind == Platform::ATLauncher)
    {
        QString desc = m_atl_pack.description.toHtmlEscaped();
        desc.replace(u"\n"_s, u"<br>"_s);
        showChangelog(desc, false);
        return;
    }
    if (kind == Platform::GTNH)
    {
        if (index >= m_gtnh_versions.size())
        {
            return;
        }
        auto version = m_gtnh_versions.at(index);
        version->load(Net::Mode::Offline);
        if (!version->isLoaded() || !version->isUpToDate())
        {
            if (!version->getCurrentTask())
            {
                version->load(Net::Mode::Online);
            }
            if (auto* task = version->getCurrentTask())
            {
                m_meta_task = task;
                ui->changelogTextBrowser->setText(
                    tr("Loading version details..."));
                connect(m_meta_task.data(), &Task::finished, this,
                        &UpdateModpackDialog::onGtnhVersionLoaded,
                        Qt::QueuedConnection);
                return;
            }
        }
        showGtnhVersion(index);
        return;
    }
    if (kind != Platform::Flame && kind != Platform::FTB)
    {
        ui->changelogTextBrowser->clear();
        return;
    }

    if (const auto it = m_changelog_cache.constFind(entry.numeric_id);
        it != m_changelog_cache.cend())
    {
        showChangelog(it.value(), kind == Platform::FTB);
        return;
    }

    const int pack_num =
        kind == Platform::FTB ? m_ftb_pack.id : effectivePackId().toInt();
    if (pack_num <= 0 || entry.numeric_id <= 0)
    {
        ui->changelogTextBrowser->clear();
        return;
    }

    QUrl url;
    if (kind == Platform::Flame)
    {
        url = QUrl(FlameAPI{}.getModFileChangelogURL(
            pack_num, static_cast<int>(entry.numeric_id)));
    }
    else
    {
        url = QUrl(QString(QString::fromUtf8(BuildConfig.FTB_API_BASE_URL) +
                           u"/modpack/%1/%2/changelog"_s)
                       .arg(pack_num)
                       .arg(entry.numeric_id));
    }
    fetchChangelog(entry.numeric_id, url);
}

void UpdateModpackDialog::fetchChangelog(int64_t id, const QUrl& url)
{
    m_changelog_id = id;
    ui->changelogTextBrowser->setText(tr("Fetching changelog..."));

    m_changelog_job.reset(new NetJob(
        u"UpdateModpack::Changelog(%1)"_s.arg(id), APPLICATION->network()));
    m_changelog_job->addNetAction(Net::Request::makeByteArray(url));
    connect(m_changelog_job.get(), &NetJob::finished, this,
            &UpdateModpackDialog::onChangelogJobFinished);
    m_changelog_job->start();
}

void UpdateModpackDialog::onChangelogJobFinished()
{
    auto job = std::move(m_changelog_job);
    if (!job || !job->wasSuccessful())
    {
        ui->changelogTextBrowser->setText(
            tr("Failed to fetch changelog for this version."));
        return;
    }

    const QByteArray& response = job->response();
    const Platform kind = platform();
    QString content;
    if (kind == Platform::Flame)
    {
        if (auto changelog_res = FlameAPI::parseModFileChangelog(response);
            changelog_res)
        {
            content = std::move(changelog_res).value();
        }
        else
        {
            qCWarning(lcModPlatform) << "Failed to parse CurseForge changelog:"
                                     << changelog_res.error();
        }
    }
    else
    {
        const QJsonDocument doc = QJsonDocument::fromJson(response);
        content = Json::ensureString(doc.object(), "content");
    }
    m_changelog_cache.insert(m_changelog_id, content);

    const int selected = ui->versionsComboBox->currentIndex();
    if (selected >= 0 && selected < m_versions.size() &&
        m_versions.at(selected).numeric_id == m_changelog_id)
    {
        showChangelog(content, kind == Platform::FTB);
    }
}

void UpdateModpackDialog::onRefreshClicked()
{
    m_changelog_cache.clear();
    startFetch();
}

void UpdateModpackDialog::onUpdateClicked()
{
    const int index = ui->versionsComboBox->currentIndex();
    if (!m_loaded || m_fetching || m_inst->isRunning() || index < 0 ||
        index >= m_versions.size())
    {
        return;
    }

    const auto& entry = m_versions.at(index);
    InstanceTask* task = nullptr;

    switch (platform())
    {
        case Platform::Modrinth:
        {
            const auto source =
                Modrinth::findSource(m_inst->getManagedPackSource());
            const Modrinth::Source modrinth_source =
                source ? *source : Modrinth::Source{};
            auto* import_task = new InstanceImportTask(
                QUrl(entry.download_url, QUrl::TolerantMode),
                makeGuiPromptHandler(this), true);
            import_task->setModrinthSource(modrinth_source, effectivePackId(),
                                           entry.version_id);
            task = import_task;
            break;
        }
        case Platform::Flame:
        {
            auto* import_task = new InstanceImportTask(
                QUrl(entry.download_url, QUrl::TolerantMode),
                makeGuiPromptHandler(this), true);
            import_task->setFlamePack(effectivePackId(), entry.version_id);
            task = import_task;
            break;
        }
        case Platform::FTB:
            task = new FTB::PackInstallTask(m_ftb_pack, entry.version_name,
                                            makeGuiPromptHandler(this));
            break;
        case Platform::ATLauncher:
        {
            auto* support = new AtlUserInteractionSupportImpl(this);
            auto* atl_task = new ATLauncher::PackInstallTask(
                support, m_atl_pack.name, entry.version_name,
                ATLauncher::InstallMode::Update);
            atl_task->setPromptHandler(makeGuiPromptHandler(this));
            support->setParent(atl_task);
            task = atl_task;
            break;
        }
        case Platform::GTNH:
        {
            if (entry.download_url.isEmpty())
            {
                return;
            }
            auto* import_task = new InstanceImportTask(
                QUrl(entry.download_url, QUrl::TolerantMode),
                makeGuiPromptHandler(this), true);
            import_task->setManagedMultiMCPack(u"gtnh"_s, effectivePackId(),
                                               effectivePackName(),
                                               entry.version_name,
                                               entry.source);
            task = import_task;
            break;
        }
        case Platform::Unknown:
            return;
    }

    InstanceName inst_name(effectivePackName(), entry.version_name);
    inst_name.setName(m_inst->name());
    task->setName(inst_name);
    task->setIcon(m_inst->iconKey());
    task->setGroup(APPLICATION->instances()->getInstanceGroup(m_inst->id()));
    task->setTargetInstanceId(m_inst->id());

    const QPointer<UpdateModpackDialog> self(this);
    if (runUpdateTask(task) && self)
    {
        accept();
    }
}

bool UpdateModpackDialog::runUpdateTask(InstanceTask* task)
{
    Q_ASSERT(task);
    const unique_qobject_ptr<Task> wrapped(
        APPLICATION->instances()->wrapInstanceTask(task));

    ProgressDialog dialog(this);
    dialog.setSkipButton(true, tr("Abort"));
    dialog.execWithTask(wrapped.get());

    if (wrapped->wasSuccessful())
    {
        const QStringList warnings = wrapped->warnings();
        if (!warnings.isEmpty())
        {
            CustomMessageBox::selectable(this, tr("Warnings"),
                                         warnings.join(u'\n'),
                                         QMessageBox::Warning)
                ->exec();
        }
        return true;
    }

    if (wrapped->getState() == Task::State::Failed)
    {
        CustomMessageBox::selectable(this, tr("Error"), wrapped->failReason(),
                                     QMessageBox::Critical)
            ->exec();
    }
    return false;
}

#include "moc_UpdateModpackDialog.cpp"
