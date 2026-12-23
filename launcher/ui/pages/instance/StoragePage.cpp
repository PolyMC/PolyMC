// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Slendi <slendi@socopon.com>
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

#include "StoragePage.h"
#include <QMessageBox>
#include <QStorageInfo>
#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QEvent>
#include <QMargins>
#include <QPainter>
#include <QString>
#include <QtCharts/QPieSlice>
#include <QtConcurrentRun>
#include "ui_StoragePage.h"

static qint64 getDirectorySize(const QString& path,
                               const std::atomic_bool& cancelled)
{
    QDirIterator it(path, QDir::Files | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                    QDirIterator::Subdirectories);
    qint64 fileSizeTotal = 0;
    while (it.hasNext())
    {
        if (cancelled.load(std::memory_order_relaxed))
        {
            return 0;
        }
        it.next();
        fileSizeTotal += it.fileInfo().size();
    }
    return fileSizeTotal;
}

StoragePage::StoragePage(BaseInstance* inst, QWidget* parent)
    : QWidget(parent), ui(new Ui::StoragePage), m_inst(inst)
{
    ui->setupUi(this);

    m_confirmation_box = new QMessageBox(this);
    m_confirmation_box->setWindowTitle(tr("Confirmation"));
    m_confirmation_box->setIcon(QMessageBox::Warning);
    m_confirmation_box->setText(tr("Are you sure you want to proceed?"));
    m_confirmation_box->setStandardButtons(QMessageBox::Yes);
    m_confirmation_box->addButton(QMessageBox::No);
    m_confirmation_box->setDefaultButton(QMessageBox::No);

    connect(ui->button_goto_resouce_packs, &QPushButton::clicked, this,
            &StoragePage::gotoResourcePacks);
    connect(ui->button_goto_mods, &QPushButton::clicked, this,
            &StoragePage::gotoMods);
    connect(ui->button_goto_worlds, &QPushButton::clicked, this,
            &StoragePage::gotoWorlds);
    connect(ui->button_goto_screenshots, &QPushButton::clicked, this,
            &StoragePage::gotoScreenshots);
    connect(ui->button_goto_other_logs, &QPushButton::clicked, this,
            &StoragePage::gotoOtherLogs);

    connect(ui->button_clear_screenshots, &QPushButton::clicked, this,
            &StoragePage::handleClearScreenshotsButton);
    connect(ui->button_clear_logs, &QPushButton::clicked, this,
            &StoragePage::handleClearLogsButton);
    connect(ui->button_clear_all, &QPushButton::clicked, this,
            &StoragePage::handleClearAllButton);

    connect(&m_calcWatcher, &QFutureWatcher<StorageUsage>::finished, this,
            &StoragePage::onCalculationFinished);
}

StoragePage::~StoragePage()
{
    if (m_calcCancelled)
    {
        m_calcCancelled->store(true, std::memory_order_relaxed);
    }
    m_calcWatcher.disconnect();
    delete ui;
}

void StoragePage::gotoResourcePacks()
{
    m_container->selectPage("resourcepacks");
}

void StoragePage::gotoMods()
{
    m_container->selectPage("mods");
}

void StoragePage::gotoWorlds()
{
    m_container->selectPage("worlds");
}

void StoragePage::gotoScreenshots()
{
    m_container->selectPage("screenshots");
}

void StoragePage::gotoOtherLogs()
{
    m_container->selectPage("logs");
}

void StoragePage::openedImpl()
{
    if (!m_chart)
    {
        m_series = new QPieSeries();
        m_series->setLabelsVisible();
        m_series->setLabelsPosition(QPieSlice::LabelInsideHorizontal);
        m_chart_view = new QChartView(this);
        m_chart = new QChart();
        m_chart->addSeries(m_series);
        m_chart->setBackgroundVisible(false);
        m_chart->setMargins(QMargins(0, 0, 0, 0));
        m_chart->legend()->setAlignment(Qt::AlignLeft);
        m_chart->legend()->setLabelColor(
            QApplication::palette().text().color());
        m_chart_view->setChart(m_chart);
        m_chart_view->setRenderHint(QPainter::Antialiasing);
        m_chart_view->installEventFilter(this);

        ui->verticalLayout->addWidget(m_chart_view);
    }

    updateCalculations();
}

bool StoragePage::apply()
{
    return true;
}

void StoragePage::retranslate()
{
    ui->retranslateUi(this);
    if (m_confirmation_box)
    {
        m_confirmation_box->setWindowTitle(tr("Confirmation"));
        m_confirmation_box->setText(tr("Are you sure you want to proceed?"));
    }
}

void StoragePage::clearScreenshots()
{
    auto path = m_inst->gameRoot() + "/screenshots";
    QDir(path).removeRecursively();
}

void StoragePage::clearLogs()
{
    auto path = m_inst->gameRoot() + "/logs";
    QDir(path).removeRecursively();
}

void StoragePage::handleClearScreenshotsButton()
{
    if (m_confirmation_box->exec() != QMessageBox::Yes)
    {
        return;
    }

    clearScreenshots();
    updateCalculations();
}

void StoragePage::handleClearLogsButton()
{
    if (m_confirmation_box->exec() != QMessageBox::Yes)
    {
        return;
    }

    clearLogs();
    updateCalculations();
}

void StoragePage::handleClearAllButton()
{
    if (m_confirmation_box->exec() != QMessageBox::Yes)
    {
        return;
    }

    clearScreenshots();
    clearLogs();
    updateCalculations();
}

StoragePage::StorageUsage StoragePage::calculateStorageUsage(
    QString gameRoot, QString instanceRoot, QString modsRoot,
    std::shared_ptr<std::atomic_bool> cancelled)
{
    StorageUsage usage;
    usage.resourcePacks =
        getDirectorySize(gameRoot + "/texturepacks", *cancelled) +
        getDirectorySize(gameRoot + "/resourcepacks", *cancelled);
    usage.mods = getDirectorySize(modsRoot, *cancelled);
    usage.saves = getDirectorySize(gameRoot + "/saves", *cancelled);
    usage.screenshots =
        getDirectorySize(gameRoot + "/screenshots", *cancelled);
    usage.logs = getDirectorySize(gameRoot + "/logs", *cancelled);

    if (!cancelled->load(std::memory_order_relaxed))
    {
        QStorageInfo storageInfo(gameRoot);
        if (!storageInfo.isValid())
        {
            storageInfo = QStorageInfo(instanceRoot);
        }
        if (storageInfo.isValid())
        {
            const qint64 available = storageInfo.bytesAvailable();
            const qint64 total = storageInfo.bytesTotal();
            if (available >= 0 && total >= available)
            {
                usage.hasStorageInfo = true;
                usage.remaining = available;
                usage.used = total - available;
            }
        }
    }
    return usage;
}

void StoragePage::onCalculationFinished()
{
    if (m_calcWatcher.isCanceled())
    {
        return;
    }
    applyCalculations(m_calcWatcher.result());
}

void StoragePage::updateCalculations()
{
    if (!m_chart)
    {
        return;
    }

    if (m_calcCancelled)
    {
        m_calcCancelled->store(true, std::memory_order_relaxed);
    }
    auto cancelled = std::make_shared<std::atomic_bool>(false);
    m_calcCancelled = cancelled;

    const QString gameRoot = m_inst->gameRoot();
    const QString instanceRoot = m_inst->instanceRoot();
    const QString modsRoot = m_inst->modsRoot();

    m_calcWatcher.setFuture(QtConcurrent::run(
        &StoragePage::calculateStorageUsage, gameRoot, instanceRoot, modsRoot,
        cancelled));
}

void StoragePage::applyCalculations(const StorageUsage& usage)
{
    if (!m_series || !m_chart_view)
    {
        return;
    }

    auto locale = this->locale();
    ui->label_resource_packs->setText(
        locale.formattedDataSize(usage.resourcePacks));
    ui->label_mods->setText(locale.formattedDataSize(usage.mods));
    ui->label_saves->setText(locale.formattedDataSize(usage.saves));
    ui->label_screenshots->setText(locale.formattedDataSize(usage.screenshots));
    ui->label_logs->setText(locale.formattedDataSize(usage.logs));
    ui->label_combined->setText(locale.formattedDataSize(
        usage.resourcePacks + usage.mods + usage.saves + usage.screenshots +
        usage.logs));

    if (usage.hasStorageInfo)
    {
        ui->label_used->setText(locale.formattedDataSize(usage.used));
        ui->label_remaining->setText(locale.formattedDataSize(usage.remaining));
    }
    else
    {
        ui->label_used->setText(tr("Unknown"));
        ui->label_remaining->setText(tr("Unknown"));
    }

    m_series->clear();
    m_series->append(tr("Resource packs"), usage.resourcePacks);
    m_series->append(tr("Mods"), usage.mods);
    m_series->append(tr("Saves"), usage.saves);
    m_series->append(tr("Screenshots"), usage.screenshots);
    m_series->append(tr("Logs"), usage.logs);

    for (auto slice : m_series->slices())
    {
        slice->setLabel(
            slice->label() + " " +
            QString("%1%").arg(100 * slice->percentage(), 0, 'f', 1));
    }
}

bool StoragePage::eventFilter(QObject* /*object*/, QEvent* event)
{
    if (event->type() == QEvent::PaletteChange)
    {
        m_chart->legend()->setLabelColor(
            QApplication::palette().text().color());
        return true;
    }
    return false;
}

#include "moc_StoragePage.cpp"
