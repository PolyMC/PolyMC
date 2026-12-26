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

#include "GtnhPage.h"
#include "Logging.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDebug>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonObject>
#include <QLabel>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

#include "InstanceImportTask.h"
#include "meta/Index.h"
#include "meta/VersionList.h"
#include "minecraft/VersionFile.h"
#include "ui/dialogs/NewInstanceDialog.h"

using namespace Qt::StringLiterals;

namespace
{
const QString META_UID = QStringLiteral("com.gtnewhorizons.gtnh");

// Bundled logo, copied into the icon list when the instance is created
const QString GTNH_ICON_PATH =
    QStringLiteral(":/icons/multimc/128x128/gtnh.png");

constexpr int VersionRole = Qt::UserRole;
constexpr int MinJavaRole = Qt::UserRole + 1;

bool isNightly(const Meta::VersionPtr& version)
{
    return version->type() == "nightly"_L1;
}

bool isBeta(const Meta::VersionPtr& version)
{
    return !isNightly(version) && version->type() != "release"_L1;
}

bool newerVersion(const Meta::VersionPtr& a, const Meta::VersionPtr& b)
{
    if (a->rawTime() != b->rawTime())
    {
        return a->rawTime() > b->rawTime();
    }
    return a->version() > b->version();
}
}

GtnhPage::GtnhPage(NewInstanceDialog* dialog, QWidget* parent)
    : QWidget(parent), m_dialog(dialog)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_versionList = new QTreeWidget(this);
    m_versionList->setColumnCount(3);
    m_versionList->setRootIsDecorated(false);
    m_versionList->setUniformRowHeights(true);
    m_versionList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_versionList->header()->setStretchLastSection(false);
    m_versionList->header()->setSectionResizeMode(0,
                                                  QHeaderView::Stretch);
    m_versionList->header()->setSectionResizeMode(
        1, QHeaderView::ResizeToContents);
    m_versionList->header()->setSectionResizeMode(
        2, QHeaderView::ResizeToContents);
    layout->addWidget(m_versionList);

    m_infoLabel = new QLabel(this);
    m_infoLabel->setWordWrap(true);
    m_infoLabel->setTextFormat(Qt::RichText);
    m_infoLabel->setOpenExternalLinks(true);
    layout->addWidget(m_infoLabel);

    auto* optionsLayout = new QHBoxLayout();
    m_showBetas = new QCheckBox(this);
    optionsLayout->addWidget(m_showBetas);
    m_showNightlies = new QCheckBox(this);
    optionsLayout->addWidget(m_showNightlies);
    optionsLayout->addStretch();
    m_javaLabel = new QLabel(this);
    optionsLayout->addWidget(m_javaLabel);
    m_javaBox = new QComboBox(this);
    m_javaBox->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_javaLabel->setBuddy(m_javaBox);
    optionsLayout->addWidget(m_javaBox);
    layout->addLayout(optionsLayout);

    retranslate();

    connect(m_versionList, &QTreeWidget::itemSelectionChanged, this,
            &GtnhPage::onSelectionChanged);
    connect(m_showBetas, &QCheckBox::toggled, this, &GtnhPage::populateList);
    connect(m_showNightlies, &QCheckBox::toggled, this,
            &GtnhPage::populateList);
    connect(m_javaBox, &QComboBox::activated, this, &GtnhPage::onJavaChanged);
}

void GtnhPage::onJavaChanged()
{
    m_preferredJava = m_javaBox->currentData(MinJavaRole).toInt();
    suggestCurrent();
}

void GtnhPage::retranslate()
{
    m_versionList->setHeaderLabels(
        {tr("Version"), tr("Type"), tr("Released")});
    m_showBetas->setText(tr("Show beta releases"));
    m_showNightlies->setText(tr("Show nightly releases"));
    m_showNightlies->setToolTip(
        tr("Nightly builds are for testing only and may break your world."));
    m_javaLabel->setText(tr("&Java version:"));
}

void GtnhPage::openedImpl()
{
    // Replaces the suggestion of the previous page, also while there is no
    // version to suggest yet
    suggestCurrent();
    if (!m_loaded)
    {
        fetchVersions();
    }
}

void GtnhPage::fetchVersions()
{
    if (m_loading)
    {
        return;
    }
    m_loading = true;
    m_infoLabel->setText(tr("Loading versions..."));

    auto list = APPLICATION->metadataIndex()->get(META_UID);
    list->load(Net::Mode::Online);
    if (auto* task = list->getCurrentTask())
    {
        connect(task, &Task::finished, this, &GtnhPage::onVersionsLoaded,
                Qt::QueuedConnection);
        return;
    }
    onVersionsLoaded();
}

void GtnhPage::onVersionsLoaded()
{
    m_loading = false;

    // Without a connection, this is the list of the last time
    auto list = APPLICATION->metadataIndex()->get(META_UID);
    if (!list->isLoaded())
    {
        qCWarning(lcModPlatform) << "Failed to load the GTNH versions from the metadata"
                   << "server";
        m_infoLabel->setText(
            tr("Could not load the versions from the metadata server."));
        return;
    }

    m_versions = list->versions();
    std::stable_sort(m_versions.begin(), m_versions.end(), newerVersion);

    m_loaded = true;
    populateList();
}

void GtnhPage::populateList()
{
    if (!m_loaded)
    {
        return;
    }

    // Keep the selection when the filters change
    const auto previous = selectedVersion();

    {
        const QSignalBlocker blocker(m_versionList);
        m_versionList->clear();
        QTreeWidgetItem* toSelect = nullptr;

        for (const auto& version : std::as_const(m_versions))
        {
            if ((isNightly(version) && !m_showNightlies->isChecked()) ||
                (isBeta(version) && !m_showBetas->isChecked()))
            {
                continue;
            }

            auto* item = new QTreeWidgetItem(m_versionList);
            item->setText(0, version->version());
            item->setText(1, isNightly(version) ? tr("Nightly build")
                             : isBeta(version)  ? tr("Beta release")
                                                : tr("Stable release"));
            item->setText(2, version->time().toString(u"yyyy/MM/dd"_s));
            item->setData(0, VersionRole, QVariant::fromValue(version));
            if (version == previous)
            {
                toSelect = item;
            }
        }

        if (!toSelect && m_versionList->topLevelItemCount() > 0)
        {
            toSelect = m_versionList->topLevelItem(0);
        }
        if (toSelect)
        {
            m_versionList->setCurrentItem(toSelect);
        }
    }
    onSelectionChanged();
}

Meta::VersionPtr GtnhPage::selectedVersion() const
{
    auto* item = m_versionList->currentItem();
    if (!item || !item->isSelected())
    {
        return nullptr;
    }
    return item->data(0, VersionRole).value<Meta::VersionPtr>();
}

void GtnhPage::onSelectionChanged()
{
    if (m_versionTask)
    {
        disconnect(m_versionTask.data(), nullptr, this, nullptr);
        m_versionTask.clear();
    }

    m_javaBox->clear();
    m_infoLabel->clear();
    suggestCurrent();

    auto version = selectedVersion();
    if (!version)
    {
        return;
    }

    // The list only has the names, the downloads are in the version's own file
    version->load(Net::Mode::Offline);
    if (!version->isLoaded() || !version->isUpToDate())
    {
        if (!version->getCurrentTask())
        {
            version->load(Net::Mode::Online);
        }
        if (auto* task = version->getCurrentTask())
        {
            m_versionTask = task;
            m_infoLabel->setText(tr("Loading version..."));
            connect(m_versionTask.data(), &Task::finished, this,
                    &GtnhPage::onVersionLoaded, Qt::QueuedConnection);
            return;
        }
    }
    showSelected();
}

void GtnhPage::onVersionLoaded()
{
    if (sender() != m_versionTask.data())
    {
        return;
    }
    m_versionTask.clear();
    showSelected();
}

void GtnhPage::showSelected()
{
    m_javaBox->clear();

    auto version = selectedVersion();
    if (!version || !version->isLoaded())
    {
        m_infoLabel->setText(
            tr("Could not load this version from the metadata server."));
        suggestCurrent();
        return;
    }

    const auto modpack = version->data()->modpack;
    for (const auto& value : modpack.value(u"downloads"_s).toArray())
    {
        const auto download = value.toObject();
        const auto url = download.value(u"url"_s).toString();
        if (url.isEmpty())
        {
            continue;
        }
        const int minJava = download.value(u"minJavaMajor"_s).toInt();
        const int maxJava = download.value(u"maxJavaMajor"_s).toInt();
        const auto label =
            maxJava == minJava ? tr("Java %1").arg(minJava)
            : maxJava > 0      ? tr("Java %1-%2").arg(minJava).arg(maxJava)
                               : tr("Java %1+").arg(minJava);
        m_javaBox->addItem(label, url);
        m_javaBox->setItemData(m_javaBox->count() - 1, minJava, MinJavaRole);
    }

    const int preferred = m_javaBox->findData(m_preferredJava, MinJavaRole);
    if (preferred >= 0)
    {
        m_javaBox->setCurrentIndex(preferred);
    }

    QStringList info;
    const auto description = modpack.value(u"description"_s).toString();
    if (!description.isEmpty())
    {
        info.append(description.toHtmlEscaped());
    }
    const auto url = modpack.value(u"url"_s).toString();
    if (!url.isEmpty())
    {
        info.append(u"<a href=\"%1\">%2</a>"_s
                        .arg(url.toHtmlEscaped(),
                             isNightly(version) ? tr("View this build on GitHub")
                                                : tr("View the changelog")));
    }
    m_infoLabel->setText(info.join(u"<br>"_s));
    suggestCurrent();
}

void GtnhPage::suggestCurrent()
{
    if (!isOpened)
    {
        return;
    }

    const auto version = selectedVersion();
    const QUrl url(m_javaBox->currentData().toString());
    if (!version || url.isEmpty())
    {
        m_dialog->setSuggestedPack();
        return;
    }

    QString name = u"GT New Horizons %1"_s.arg(version->version());
    if (m_javaBox->currentData(MinJavaRole).toInt() == 8)
    {
        name += u" (Java 8)"_s;
    }

    // The (name, version, task) overload appends the version to the name,
    // so use the plain one; the name already contains the version.
    m_dialog->setSuggestedPack(name, new InstanceImportTask(url, this));
    m_dialog->setSuggestedIconFromFile(GTNH_ICON_PATH, u"gtnh"_s);
}

#include "moc_GtnhPage.cpp"
