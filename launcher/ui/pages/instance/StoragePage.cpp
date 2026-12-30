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
#include "Application.h"
#include "FileSystem.h"
#include "MinMax.h"
#include <QColor>
#include <QFontMetrics>
#include <QList>
#include <QMessageBox>
#include <QPainter>
#include <QPen>
#include <QPointer>
#include <QRectF>
#include <QSizePolicy>
#include <QStorageInfo>
#include <QString>
#include <QStringList>
#include <QtConcurrentRun>
#include "ui_StoragePage.h"

#include <algorithm>
#include <cmath>
#include <utility>

using namespace Qt::StringLiterals;

QIcon StoragePage::icon() const
{
    auto icon = APPLICATION->getThemedIcon(u"storage"_s);
    if (icon.isNull())
    {
        icon = APPLICATION->getThemedIcon(u"news"_s);
    }
    return icon;
}

class StoragePieChart : public QWidget
{
public:
    struct Slice
    {
        QString m_label;
        qint64 m_value = 0;
        QColor m_color;
    };

    explicit StoragePieChart(QWidget* parent = nullptr) : QWidget(parent)
    {
        setObjectName(QStringLiteral("storagePieChart"));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
#ifndef QT_NO_ACCESSIBILITY
        setAccessibleName(StoragePage::tr("Storage usage breakdown"));
#endif
    }

    QSize sizeHint() const override
    {
        return QSize(360, 200);
    }

    QSize minimumSizeHint() const override
    {
        return QSize(240, 140);
    }

    void setSlices(QList<Slice> slices)
    {
        m_slices = std::move(slices);
#ifndef QT_NO_ACCESSIBILITY
        qint64 total = 0;
        for (const auto& slice : std::as_const(m_slices))
        {
            if (slice.m_value > 0)
            {
                total += slice.m_value;
            }
        }
        if (total <= 0)
        {
            setAccessibleDescription(StoragePage::tr("No storage usage data."));
        }
        else
        {
            QStringList parts;
            parts.reserve(m_slices.size());
            for (const auto& slice : std::as_const(m_slices))
            {
                const double pct =
                    100.0 * static_cast<double>(slice.m_value) /
                    static_cast<double>(total);
                parts.append(
                    u"%1 %2%"_s.arg(slice.m_label).arg(pct, 0, 'f', 1));
            }
            setAccessibleDescription(parts.join(u", "_s));
        }
#endif
        update();
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const QRect bounds = rect().adjusted(8, 8, -8, -8);
        if (bounds.width() <= 0 || bounds.height() <= 0)
        {
            return;
        }

        qint64 total = 0;
        int nonzero_count = 0;
        for (const auto& slice : std::as_const(m_slices))
        {
            if (slice.m_value > 0)
            {
                total += slice.m_value;
                ++nonzero_count;
            }
        }

        const QFontMetrics metrics(font());
        const int ascent = metrics.ascent();
        const int swatch_size = PMC_MAX(10, ascent);
        const int row_gap = 6;
        const int text_height = metrics.height();
        const int row_height = PMC_MAX(swatch_size, text_height) + row_gap;

        QList<QString> legend_texts;
        legend_texts.reserve(m_slices.size());
        int legend_width = 0;
        for (const auto& slice : std::as_const(m_slices))
        {
            const double pct =
                total > 0 ? (100.0 * static_cast<double>(slice.m_value) /
                             static_cast<double>(total))
                          : 0.0;
            const QString text =
                u"%1 %2%"_s.arg(slice.m_label).arg(pct, 0, 'f', 1);
            const int text_width = metrics.horizontalAdvance(text);
            legend_width = PMC_MAX(legend_width, text_width);
            legend_texts.append(text);
        }

        const int swatch_gap = 8;
        const int legend_total_width =
            m_slices.isEmpty() ? 0 : (swatch_size + swatch_gap + legend_width);
        const int legend_total_height =
            m_slices.isEmpty()
                ? 0
                : (static_cast<int>(m_slices.size()) * row_height - row_gap);
        const int legend_offset = (bounds.height() - legend_total_height) / 2;
        const int legend_top = bounds.top() + PMC_MAX(0, legend_offset);

        const QColor text_color = palette().text().color();
        for (qsizetype i = 0; i < m_slices.size(); ++i)
        {
            const int row_y = legend_top + static_cast<int>(i) * row_height;
            const int swatch_y =
                row_y + (metrics.height() - swatch_size) / 2;
            painter.setPen(Qt::NoPen);
            painter.setBrush(m_slices.at(i).m_color);
            painter.drawRoundedRect(
                QRectF(bounds.left(), swatch_y, swatch_size, swatch_size), 2.0,
                2.0);

            painter.setPen(text_color);
            const QRect text_rect(bounds.left() + swatch_size + swatch_gap,
                                  row_y, legend_width + 4, metrics.height());
            painter.drawText(text_rect, Qt::AlignVCenter | Qt::AlignLeft,
                             legend_texts.at(i));
        }

        const int pie_left = bounds.left() + legend_total_width + 16;
        const int pie_avail_width = bounds.right() - pie_left + 1;
        const int bounds_height = bounds.height();
        const int pie_diameter = PMC_MIN(pie_avail_width, bounds_height) - 8;
        if (pie_diameter <= 16)
        {
            return;
        }

        const QRectF pie_rect(
            pie_left + (pie_avail_width - pie_diameter) / 2.0,
            bounds.top() + (bounds.height() - pie_diameter) / 2.0,
            pie_diameter, pie_diameter);

        if (total <= 0)
        {
            QColor muted = palette().mid().color();
            muted.setAlpha(96);
            painter.setPen(QPen(muted, 2.0));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(pie_rect);
            return;
        }

        constexpr int k_full_circle = 360 * 16;
        constexpr double k_deg_to_rad = 3.14159265358979323846 / 180.0;
        int start_angle = 90 * 16;
        int remaining_span = k_full_circle;
        int seen_nonzero = 0;

        const QPen border_pen = nonzero_count > 1
                                    ? QPen(palette().window().color(), 1.0)
                                    : QPen(Qt::NoPen);

        for (const auto& slice : std::as_const(m_slices))
        {
            if (slice.m_value <= 0)
            {
                continue;
            }
            ++seen_nonzero;
            const double fraction =
                static_cast<double>(slice.m_value) / static_cast<double>(total);
            int span = (seen_nonzero == nonzero_count)
                           ? remaining_span
                           : static_cast<int>(std::llround(
                                 fraction * static_cast<double>(k_full_circle)));
            span = std::clamp(span, 0, remaining_span);
            remaining_span -= span;
            if (span <= 0)
            {
                continue;
            }

            painter.setPen(border_pen);
            painter.setBrush(slice.m_color);
            painter.drawPie(pie_rect, start_angle, -span);

            if (fraction >= 0.06)
            {
                const double mid_deg =
                    (static_cast<double>(start_angle) -
                     static_cast<double>(span) * 0.5) /
                    16.0;
                const double mid_rad = mid_deg * k_deg_to_rad;
                const double radius = pie_diameter * 0.32;
                const QPointF center = pie_rect.center();
                const QPointF label_pos(
                    center.x() + radius * std::cos(mid_rad),
                    center.y() - radius * std::sin(mid_rad));

                const QString pct_text =
                    u"%1%"_s.arg(fraction * 100.0, 0, 'f', 1);
                const int text_w = metrics.horizontalAdvance(pct_text);
                const int text_h = metrics.height();
                const QRectF label_rect(label_pos.x() - text_w * 0.5,
                                        label_pos.y() - text_h * 0.5, text_w,
                                        text_h);

                const double luminance =
                    0.299 * slice.m_color.redF() +
                    0.587 * slice.m_color.greenF() +
                    0.114 * slice.m_color.blueF();
                painter.setPen(luminance > 0.55 ? Qt::black : Qt::white);
                painter.drawText(label_rect, Qt::AlignCenter, pct_text);
            }

            start_angle -= span;
        }
    }

private:
    QList<Slice> m_slices;
};

StoragePage::StoragePage(MinecraftInstance* instance, QWidget* parent)
    : QWidget(parent), ui(new Ui::StoragePage), m_inst(instance)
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
    if (m_container)
    {
        m_container->selectPage(u"resourcepacks"_s);
    }
}

void StoragePage::gotoMods()
{
    if (m_container)
    {
        m_container->selectPage(u"mods"_s);
    }
}

void StoragePage::gotoWorlds()
{
    if (m_container)
    {
        m_container->selectPage(u"worlds"_s);
    }
}

void StoragePage::gotoScreenshots()
{
    if (m_container)
    {
        m_container->selectPage(u"screenshots"_s);
    }
}

void StoragePage::gotoOtherLogs()
{
    if (m_container)
    {
        m_container->selectPage(u"logs"_s);
    }
}

void StoragePage::openedImpl()
{
    if (!m_chart)
    {
        m_chart = new StoragePieChart(this);
        ui->verticalLayout->addWidget(m_chart);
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
    m_confirmation_box->setWindowTitle(tr("Confirmation"));
    m_confirmation_box->setText(tr("Are you sure you want to proceed?"));
#ifndef QT_NO_ACCESSIBILITY
    if (m_chart)
    {
        m_chart->setAccessibleName(tr("Storage usage breakdown"));
    }
#endif
}

void StoragePage::clearScreenshots()
{
    const QString path = FS::pathCombine(m_inst->gameRoot(), u"screenshots"_s);
    FS::deletePath(path);
}

void StoragePage::clearLogs()
{
    const QString path = FS::pathCombine(m_inst->gameRoot(), u"logs"_s);
    FS::deletePath(path);
}

void StoragePage::handleClearScreenshotsButton()
{
    if (m_inst->isRunning())
    {
        return;
    }
    const QPointer<StoragePage> self(this);
    if (m_confirmation_box->exec() != QMessageBox::Yes || !self ||
        m_inst->isRunning())
    {
        return;
    }

    clearScreenshots();
    updateCalculations();
}

void StoragePage::handleClearLogsButton()
{
    if (m_inst->isRunning())
    {
        return;
    }
    const QPointer<StoragePage> self(this);
    if (m_confirmation_box->exec() != QMessageBox::Yes || !self ||
        m_inst->isRunning())
    {
        return;
    }

    clearLogs();
    updateCalculations();
}

void StoragePage::handleClearAllButton()
{
    if (m_inst->isRunning())
    {
        return;
    }
    const QPointer<StoragePage> self(this);
    if (m_confirmation_box->exec() != QMessageBox::Yes || !self ||
        m_inst->isRunning())
    {
        return;
    }

    clearScreenshots();
    clearLogs();
    updateCalculations();
}

StoragePage::StorageUsage StoragePage::calculateStorageUsage(
    QString game, QString instance, QString mods,
    std::shared_ptr<std::atomic_bool> cancelled)
{
    StorageUsage usage;
    usage.resourcePacks =
        FS::directorySize(FS::pathCombine(game, u"texturepacks"_s),
                          cancelled.get()) +
        FS::directorySize(FS::pathCombine(game, u"resourcepacks"_s),
                          cancelled.get());
    usage.mods = FS::directorySize(mods, cancelled.get());
    usage.saves =
        FS::directorySize(FS::pathCombine(game, u"saves"_s), cancelled.get());
    usage.screenshots = FS::directorySize(
        FS::pathCombine(game, u"screenshots"_s), cancelled.get());
    usage.logs =
        FS::directorySize(FS::pathCombine(game, u"logs"_s), cancelled.get());

    if (!cancelled->load(std::memory_order_relaxed))
    {
        QStorageInfo storage_info(game);
        if (!storage_info.isValid())
        {
            storage_info = QStorageInfo(instance);
        }
        if (storage_info.isValid())
        {
            const qint64 available = storage_info.bytesAvailable();
            const qint64 total = storage_info.bytesTotal();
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

    const QString game_root = m_inst->gameRoot();
    const QString instance_root = m_inst->instanceRoot();
    const QString mods_root = m_inst->modsRoot();

    m_calcWatcher.setFuture(
        QtConcurrent::run(&StoragePage::calculateStorageUsage, game_root,
                          instance_root, mods_root, cancelled));
}

void StoragePage::applyCalculations(const StorageUsage& usage)
{
    const auto locale = this->locale();
    ui->label_resource_packs->setText(
        locale.formattedDataSize(usage.resourcePacks));
    ui->label_mods->setText(locale.formattedDataSize(usage.mods));
    ui->label_saves->setText(locale.formattedDataSize(usage.saves));
    ui->label_screenshots->setText(locale.formattedDataSize(usage.screenshots));
    ui->label_logs->setText(locale.formattedDataSize(usage.logs));
    ui->label_combined->setText(
        locale.formattedDataSize(usage.resourcePacks + usage.mods +
                                 usage.saves + usage.screenshots + usage.logs));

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

    m_chart->setSlices({
        {tr("Resource packs"), usage.resourcePacks, QColor(0x20, 0x9f, 0xdf)},
        {tr("Mods"), usage.mods, QColor(0x99, 0xca, 0x53)},
        {tr("Saves"), usage.saves, QColor(0xf6, 0xa6, 0x25)},
        {tr("Screenshots"), usage.screenshots, QColor(0x6d, 0x5f, 0xd5)},
        {tr("Logs"), usage.logs, QColor(0xbf, 0x59, 0x3e)},
    });
}

#include "moc_StoragePage.cpp"
