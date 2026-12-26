// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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

#include "InstanceWindow.h"
#include "Application.h"

#include <QHBoxLayout>
#include <QPushButton>
#include <QSpacerItem>
#include <QSizePolicy>
#include <QStyle>
#include <QCloseEvent>
#include <QByteArray>
#include <QString>
#include <memory>

#include "ui/widgets/PageContainer.h"

#include "InstancePageProvider.h"
#include "minecraft/MinecraftInstance.h"
#include "settings/SettingsObject.h"

#include "icons/IconList.h"

using namespace Qt::StringLiterals;

InstanceWindow::InstanceWindow(InstancePtr instance, QWidget* parent)
    : QMainWindow(parent), m_instance(instance)
{
    setAttribute(Qt::WA_DeleteOnClose);

    auto icon = APPLICATION->icons()->getIcon(m_instance->iconKey());
    QString windowTitle = tr("Console window for ") + m_instance->name();

    // Set window properties
    {
        setWindowIcon(icon);
        setWindowTitle(windowTitle);
    }

    // Add page container
    {
        auto provider = std::make_shared<InstancePageProvider>(m_instance);
        m_container = new PageContainer(provider.get(), u"console"_s, this);
        m_container->setParentContainer(this);
        setCentralWidget(m_container);
        setContentsMargins(0, 0, 0, 0);
    }

    // Add custom buttons to the page container layout.
    {
        auto horizontalLayout = new QHBoxLayout();
        horizontalLayout->setObjectName(QStringLiteral("horizontalLayout"));
        horizontalLayout->setContentsMargins(6, -1, 6, -1);

        auto btnHelp = new QPushButton();
        btnHelp->setText(tr("Help"));
        horizontalLayout->addWidget(btnHelp);
        connect(btnHelp, &QPushButton::clicked, m_container,
                &PageContainer::help);

        auto spacer = new QSpacerItem(40, 20, QSizePolicy::Expanding,
                                      QSizePolicy::Minimum);
        horizontalLayout->addSpacerItem(spacer);

        m_killButton = new QPushButton();
        horizontalLayout->addWidget(m_killButton);
        connect(m_killButton, &QPushButton::clicked, this,
                &InstanceWindow::on_btnKillMinecraft_clicked);

        m_pauseButton = new QPushButton();
        horizontalLayout->addWidget(m_pauseButton);
        connect(m_pauseButton, &QPushButton::clicked, this,
                &InstanceWindow::on_btnPauseMinecraft_clicked);

        m_launchOfflineButton = new QPushButton();
        horizontalLayout->addWidget(m_launchOfflineButton);
        m_launchOfflineButton->setText(tr("Launch Offline"));

        m_launchDemoButton = new QPushButton();
        horizontalLayout->addWidget(m_launchDemoButton);
        m_launchDemoButton->setText(tr("Launch Demo"));

        updateLaunchButtons();
        connect(m_launchOfflineButton, &QPushButton::clicked, this,
                &InstanceWindow::on_btnLaunchMinecraftOffline_clicked);
        connect(m_launchDemoButton, &QPushButton::clicked, this,
                &InstanceWindow::on_btnLaunchMinecraftDemo_clicked);

        m_closeButton = new QPushButton();
        m_closeButton->setText(tr("Close"));
        horizontalLayout->addWidget(m_closeButton);
        connect(m_closeButton, &QPushButton::clicked, this,
                &InstanceWindow::on_closeButton_clicked);

        m_container->addButtons(horizontalLayout);
    }

    // restore window state
    {
        auto base64State =
            APPLICATION->settings()->get(u"ConsoleWindowState"_s).toByteArray();
        restoreState(QByteArray::fromBase64(base64State));
        auto base64Geometry =
            APPLICATION->settings()->get(u"ConsoleWindowGeometry"_s).toByteArray();
        restoreGeometry(QByteArray::fromBase64(base64Geometry));
    }

    // set up instance and launch process recognition
    {
        connect(m_instance.get(), &BaseInstance::runningStatusChanged, this,
                &InstanceWindow::runningStateChanged);
        connect(m_instance.get(), &BaseInstance::suspendStatusChanged, this,
                &InstanceWindow::updateLaunchButtons);
    }

    // set up instance destruction detection
    {
        connect(m_instance.get(), &BaseInstance::statusChanged, this,
                &InstanceWindow::on_instanceStatusChanged);
    }
    show();
}

void InstanceWindow::on_instanceStatusChanged(BaseInstance::Status,
                                              BaseInstance::Status newStatus)
{
    if (newStatus == BaseInstance::Status::Gone)
    {
        m_doNotSave = true;
        close();
    }
}

void InstanceWindow::updateLaunchButtons()
{
    if (m_instance->isRunning())
    {
        m_launchOfflineButton->setEnabled(false);
        m_launchDemoButton->setEnabled(false);
        m_killButton->setText(tr("Kill"));
        m_killButton->setObjectName("killButton");
        m_killButton->setToolTip(tr("Kill the running instance"));
        m_killButton->setEnabled(true);
    }
    else if (!m_instance->canLaunch())
    {
        m_launchOfflineButton->setEnabled(false);
        m_launchDemoButton->setEnabled(false);
        m_killButton->setText(tr("Launch"));
        m_killButton->setObjectName("launchButton");
        m_killButton->setToolTip(tr("Launch the instance"));
        m_killButton->setEnabled(false);
    }
    else
    {
        m_launchOfflineButton->setEnabled(true);

        // Disable demo-mode if not available.
        auto instance = qobject_cast<MinecraftInstance*>(m_instance.get());
        m_launchDemoButton->setEnabled(instance && instance->supportsDemo());

        m_killButton->setText(tr("Launch"));
        m_killButton->setObjectName("launchButton");
        m_killButton->setToolTip(tr("Launch the instance"));
        m_killButton->setEnabled(true);
    }
    m_pauseButton->setVisible(m_instance->canSuspend());
    if (m_instance->isSuspended())
    {
        m_pauseButton->setText(tr("Resume"));
        m_pauseButton->setToolTip(tr("Resume the paused instance"));
    }
    else
    {
        m_pauseButton->setText(tr("Pause"));
        m_pauseButton->setToolTip(tr("Pause the running instance"));
    }
    m_killButton->style()->unpolish(m_killButton);
    m_killButton->style()->polish(m_killButton);
    m_killButton->update();
}

void InstanceWindow::on_btnLaunchMinecraftOffline_clicked()
{
    APPLICATION->launch(m_instance, false, false, nullptr);
}

void InstanceWindow::on_btnLaunchMinecraftDemo_clicked()
{
    APPLICATION->launch(m_instance, false, true, nullptr);
}

void InstanceWindow::runningStateChanged(bool running)
{
    updateLaunchButtons();
    m_container->refreshContainer();
    if (running)
    {
        selectPage(u"log"_s);
    }
}

void InstanceWindow::on_closeButton_clicked()
{
    close();
}

void InstanceWindow::closeEvent(QCloseEvent* event)
{
    bool proceed = true;
    if (!m_doNotSave)
    {
        proceed &= m_container->prepareToClose();
    }

    if (!proceed)
    {
        // Close events are accepted by default, so this has to be explicit to
        // keep the window open
        event->ignore();
        return;
    }

    APPLICATION->settings()->set(u"ConsoleWindowState"_s, saveState().toBase64());
    APPLICATION->settings()->set(u"ConsoleWindowGeometry"_s,
                                 saveGeometry().toBase64());
    Q_EMIT isClosing();
    event->accept();
}

bool InstanceWindow::saveAll()
{
    return m_container->saveAll();
}

void InstanceWindow::on_btnPauseMinecraft_clicked()
{
    auto launchTask = m_instance->getLaunchTask();
    if (!launchTask || !m_instance->canSuspend())
    {
        return;
    }
    if (m_instance->isSuspended())
    {
        launchTask->resume();
    }
    else
    {
        launchTask->suspend();
    }
}

void InstanceWindow::on_btnKillMinecraft_clicked()
{
    if (m_instance->isRunning())
    {
        APPLICATION->kill(m_instance);
    }
    else
    {
        APPLICATION->launch(m_instance, true, false, nullptr);
    }
}

QString InstanceWindow::instanceId() const
{
    return m_instance->id();
}

bool InstanceWindow::selectPage(QString pageId)
{
    return m_container->selectPage(pageId);
}

void InstanceWindow::refreshContainer()
{
    m_container->refreshContainer();
}

InstanceWindow::~InstanceWindow()
{
}

bool InstanceWindow::requestClose()
{
    if (m_container->prepareToClose())
    {
        m_doNotSave = true;
        close();
        return true;
    }
    return false;
}

#include "moc_InstanceWindow.cpp"
