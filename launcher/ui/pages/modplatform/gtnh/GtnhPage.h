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

#pragma once

#include <QIcon>
#include <QPointer>
#include <QString>
#include <QVector>
#include <QWidget>

#include "Application.h"
#include "meta/Version.h"
#include "tasks/Task.h"
#include "ui/pages/BasePage.h"

class NewInstanceDialog;
class QCheckBox;
class QComboBox;
class QLabel;
class QTreeWidget;

// Installs GregTech: New Horizons. The versions and the links to their
// MultiMC/Prism zips come from the com.gtnewhorizons.gtnh component of the
// metadata server.
class GtnhPage : public QWidget, public BasePage
{
    Q_OBJECT

public:
    explicit GtnhPage(NewInstanceDialog* dialog, QWidget* parent = nullptr);

    QString displayName() const override
    {
        return QStringLiteral("GT New Horizons");
    }
    QIcon icon() const override
    {
        return APPLICATION->getThemedIcon(QStringLiteral("gtnh"));
    }
    QString id() const override
    {
        return QStringLiteral("gtnh");
    }
    bool shouldDisplay() const override
    {
        return true;
    }
    void retranslate() override;
    void openedImpl() override;

private Q_SLOTS:
    void onVersionsLoaded();
    void onVersionLoaded();
    void onJavaChanged();
    void populateList();
    void onSelectionChanged();
    void suggestCurrent();

private:
    void fetchVersions();
    // Shows the selected version once its file is loaded
    void showSelected();
    Meta::VersionPtr selectedVersion() const;

    NewInstanceDialog* m_dialog = nullptr;

    QTreeWidget* m_versionList = nullptr;
    QCheckBox* m_showBetas = nullptr;
    QCheckBox* m_showNightlies = nullptr;
    QComboBox* m_javaBox = nullptr;
    QLabel* m_javaLabel = nullptr;
    QLabel* m_infoLabel = nullptr;

    QVector<Meta::VersionPtr> m_versions;
    QPointer<Task> m_versionTask;
    // The oldest Java of the download the user picked, kept between versions
    int m_preferredJava = 0;
    bool m_loading = false;
    bool m_loaded = false;
};
