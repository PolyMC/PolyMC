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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 */

#pragma once

#include <QFutureWatcher>
#include <QIcon>
#include <QString>
#include <QWidget>
#include <QtCharts/QChart>
#include <QtCharts/QChartView>
#include <QtCharts/QPieSeries>

#include <atomic>
#include <memory>

#include "BaseInstance.h"
#include "ui/pages/BasePage.h"
#include <Application.h>
#include <QMessageBox>

namespace Ui
{
class StoragePage;
}

class StoragePage : public QWidget, public BasePage
{
    Q_OBJECT

public:
    explicit StoragePage(BaseInstance* inst, QWidget* parent = nullptr);
    virtual ~StoragePage();
    virtual QString displayName() const override
    {
        return tr("Storage");
    }
    virtual QIcon icon() const override
    {
        auto icon = APPLICATION->getThemedIcon(QStringLiteral("storage"));
        if (icon.isNull())
        {
            {
                icon = APPLICATION->getThemedIcon(QStringLiteral("news"));
            }
        }
        return icon;
    }
    virtual QString id() const override
    {
        return QStringLiteral("storage");
    }
    virtual bool apply() override;
    virtual QString helpPage() const override
    {
        return QStringLiteral("Storage");
    }
    void retranslate() override;
    void openedImpl() override;

    void handleClearScreenshotsButton();
    void handleClearLogsButton();
    void handleClearAllButton();

    void updateCalculations();

protected:
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    struct StorageUsage
    {
        qint64 resourcePacks = 0;
        qint64 mods = 0;
        qint64 saves = 0;
        qint64 screenshots = 0;
        qint64 logs = 0;
        qint64 used = 0;
        qint64 remaining = 0;
        bool hasStorageInfo = false;
    };

    static StorageUsage calculateStorageUsage(
        QString gameRoot, QString instanceRoot, QString modsRoot,
        std::shared_ptr<std::atomic_bool> cancelled);

    void clearScreenshots();
    void clearLogs();

    void onCalculationFinished();
    void applyCalculations(const StorageUsage& usage);

    void gotoResourcePacks();
    void gotoMods();
    void gotoWorlds();
    void gotoScreenshots();
    void gotoOtherLogs();

    Ui::StoragePage* ui;
    BaseInstance* m_inst;

    QPieSeries* m_series = nullptr;
    QChart* m_chart = nullptr;
    QChartView* m_chart_view = nullptr;

    QMessageBox* m_confirmation_box;

    QFutureWatcher<StorageUsage> m_calcWatcher;
    std::shared_ptr<std::atomic_bool> m_calcCancelled;
};
