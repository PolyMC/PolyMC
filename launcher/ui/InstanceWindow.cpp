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

#include <QByteArray>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSizePolicy>
#include <QSpacerItem>
#include <QString>
#include <QStyle>
#include <QTimer>
#include <memory>

#include "ui/themes/AssetColorSampler.h"
#include "ui/themes/ThemeUtils.h"
#include "ui/widgets/PageContainer.h"

#ifdef Q_OS_WIN
#include "BitCast.h"
#include <cstdint>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include "FileSystem.h"
#include "InstancePageProvider.h"
#include "minecraft/InstanceContentClassifier.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/WorldList.h"
#include "minecraft/mod/ModFolderModel.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "minecraft/mod/ResourcePackFolderModel.h"
#include "minecraft/mod/ShaderPackFolderModel.h"
#include "minecraft/mod/TexturePackFolderModel.h"
#include "settings/SettingsObject.h"

#include "icons/IconList.h"

using namespace Qt::StringLiterals;

namespace
{
#ifdef Q_OS_WIN
void applyWin11BorderTint(QWidget* widget, const QColor& color)
{
    if (!widget || !widget->testAttribute(Qt::WA_WState_Created))
    {
        return;
    }
    const HWND hwnd =
        bitCast<HWND>(static_cast<uintptr_t>(widget->winId()));
    if (!hwnd)
    {
        return;
    }
    using FnDwmSetWindowAttribute =
        HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    if (HMODULE dwmapi = LoadLibraryW(L"dwmapi.dll"))
    {
        const auto dwm_set_attr = bitCast<FnDwmSetWindowAttribute>(
            GetProcAddress(dwmapi, "DwmSetWindowAttribute"));
        if (dwm_set_attr)
        {
            constexpr DWORD k_dwmwa_border_color = 34;
            constexpr DWORD k_dwmwa_color_default = 0xFFFFFFFFu;
            DWORD border_ref = k_dwmwa_color_default;
            if (color.isValid())
            {
                const QColor rgb = color.toRgb();
                border_ref = RGB(rgb.red(), rgb.green(), rgb.blue());
            }
            dwm_set_attr(hwnd, k_dwmwa_border_color, &border_ref,
                         sizeof(border_ref));
        }
        FreeLibrary(dwmapi);
    }
}
#endif

void acceptCopyOrProposed(QDropEvent* event)
{
    if (event->possibleActions().testFlag(Qt::CopyAction))
    {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    }
    else
    {
        event->acceptProposedAction();
    }
}

ResourceFolderModel* resourceModelForPageId(MinecraftInstance* instance,
                                            QStringView page)
{
    if (!instance)
    {
        return nullptr;
    }
    if (page == "mods"_L1)
    {
        return instance->loaderModList();
    }
    if (page == "coremods"_L1)
    {
        return instance->coreModList();
    }
    if (page == "resourcepacks"_L1)
    {
        return instance->resourcePackList();
    }
    if (page == "texturepacks"_L1)
    {
        return instance->texturePackList();
    }
    if (page == "shaderpacks"_L1)
    {
        return instance->shaderPackList();
    }
    return nullptr;
}
}  // namespace

InstanceWindow::InstanceWindow(InstancePtr instance, QWidget* parent)
    : QMainWindow(parent), m_instance(instance)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setAcceptDrops(true);

    auto icon = APPLICATION->icons()->getIcon(m_instance->iconKey());
    const QString window_title = tr("Console window for ") + m_instance->name();

    setWindowIcon(icon);
    setWindowTitle(window_title);

    // Add page container
    {
        auto provider = std::make_shared<InstancePageProvider>(m_instance);
        m_container = new PageContainer(provider.get(), u"console"_s, this);
        m_container->setParentContainer(this);
        setCentralWidget(m_container);
        setContentsMargins(0, 0, 0, 0);

        m_container->installEventFilter(this);
        const auto child_widgets = m_container->findChildren<QWidget*>();
        for (auto* child : child_widgets)
        {
            child->installEventFilter(this);
        }
    }

    // Add custom buttons to the page container layout.
    {
        auto horizontal_layout = new QHBoxLayout();
        horizontal_layout->setObjectName(QStringLiteral("horizontalLayout"));
        horizontal_layout->setContentsMargins(6, -1, 6, -1);

        auto help_button = new QPushButton();
        help_button->setText(tr("Help"));
        horizontal_layout->addWidget(help_button);
        connect(help_button, &QPushButton::clicked, m_container,
                &PageContainer::help);

        auto spacer = new QSpacerItem(40, 20, QSizePolicy::Expanding,
                                      QSizePolicy::Minimum);
        horizontal_layout->addSpacerItem(spacer);

        m_killButton = new QPushButton();
        horizontal_layout->addWidget(m_killButton);
        connect(m_killButton, &QPushButton::clicked, this,
                &InstanceWindow::on_btnKillMinecraft_clicked);

        m_pauseButton = new QPushButton();
        horizontal_layout->addWidget(m_pauseButton);
        connect(m_pauseButton, &QPushButton::clicked, this,
                &InstanceWindow::on_btnPauseMinecraft_clicked);

        m_launchOfflineButton = new QPushButton();
        horizontal_layout->addWidget(m_launchOfflineButton);
        m_launchOfflineButton->setText(tr("Launch Offline"));

        m_launchDemoButton = new QPushButton();
        horizontal_layout->addWidget(m_launchDemoButton);
        m_launchDemoButton->setText(tr("Launch Demo"));

        updateLaunchButtons();
        connect(m_launchOfflineButton, &QPushButton::clicked, this,
                &InstanceWindow::on_btnLaunchMinecraftOffline_clicked);
        connect(m_launchDemoButton, &QPushButton::clicked, this,
                &InstanceWindow::on_btnLaunchMinecraftDemo_clicked);

        m_closeButton = new QPushButton();
        m_closeButton->setText(tr("Close"));
        horizontal_layout->addWidget(m_closeButton);
        connect(m_closeButton, &QPushButton::clicked, this,
                &InstanceWindow::on_closeButton_clicked);

        m_container->addButtons(horizontal_layout);
    }

    // restore window state
    {
        const auto state_base64 =
            APPLICATION->settings()->get(u"ConsoleWindowState"_s).toByteArray();
        restoreState(QByteArray::fromBase64(state_base64));
        const auto geometry_base64 =
            APPLICATION->settings()
                ->get(u"ConsoleWindowGeometry"_s)
                .toByteArray();
        restoreGeometry(QByteArray::fromBase64(geometry_base64));
    }

    // set up instance and launch process recognition
    connect(m_instance.get(), &MinecraftInstance::runningStatusChanged, this,
            &InstanceWindow::runningStateChanged);
    connect(m_instance.get(), &MinecraftInstance::suspendStatusChanged, this,
            &InstanceWindow::updateLaunchButtons);

    // set up instance destruction detection
    connect(m_instance.get(), &MinecraftInstance::statusChanged, this,
            &InstanceWindow::on_instanceStatusChanged);
    connect(m_instance.get(), &MinecraftInstance::propertiesChanged, this,
            &InstanceWindow::onInstancePropertiesChanged);
    connect(APPLICATION->icons(), &IconList::iconUpdated, this,
            &InstanceWindow::onIconUpdated);
    connect(APPLICATION, &Application::applicationThemeChanged, this,
            &InstanceWindow::updateLocalAccent);
    connect(APPLICATION, &Application::dynamicAccentChanged, this,
            &InstanceWindow::updateLocalAccent);
    show();
    updateLocalAccent();
}

void InstanceWindow::onIconUpdated(QString key)
{
    if (m_instance && m_instance->iconKey() == key)
    {
        setWindowIcon(APPLICATION->icons()->getIcon(key));
        updateLocalAccent();
    }
}

void InstanceWindow::onInstancePropertiesChanged(MinecraftInstance* instance)
{
    if (instance == m_instance.get())
    {
        setWindowIcon(APPLICATION->icons()->getIcon(m_instance->iconKey()));
        updateLocalAccent();
    }
}

void InstanceWindow::updateLocalAccent()
{
    if (!m_instance || !APPLICATION->isDynamicAccentEnabled())
    {
        ThemeUtils::clearSparseAccentPalette(this);
        if (m_container)
        {
            m_container->setHeaderAccent(QColor());
        }
#ifdef Q_OS_WIN
        applyWin11BorderTint(this, QColor());
#endif
        return;
    }

    const QString icon_key = m_instance->iconKey();
    const QColor raw_color = AssetColorSampler::cachedColorForIcon(
        u"instance:"_s + icon_key, APPLICATION->icons()->getIcon(icon_key));
    if (!raw_color.isValid())
    {
        ThemeUtils::clearSparseAccentPalette(this);
        if (m_container)
        {
            m_container->setHeaderAccent(QColor());
        }
#ifdef Q_OS_WIN
        applyWin11BorderTint(this, QColor());
#endif
        return;
    }

    const QPalette app_palette = QApplication::palette();
    const AssetColorSampler::SampledAccent tuned =
        AssetColorSampler::tuneForPalette(raw_color, app_palette);
    ThemeUtils::applySparseAccentPalette(this, tuned.m_accent, app_palette);
    if (m_container)
    {
        m_container->setHeaderAccent(tuned.m_accent);
    }
#ifdef Q_OS_WIN
    applyWin11BorderTint(this, tuned.m_border);
#endif
}

void InstanceWindow::on_instanceStatusChanged(MinecraftInstance::Status,
                                              MinecraftInstance::Status status)
{
    if (status == MinecraftInstance::Status::Gone)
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
    auto launch_task = m_instance->getLaunchTask();
    if (!launch_task || !m_instance->canSuspend())
    {
        return;
    }
    if (m_instance->isSuspended())
    {
        launch_task->resume();
    }
    else
    {
        launch_task->suspend();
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

bool InstanceWindow::selectPage(QString page)
{
    return m_container->selectPage(page);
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

bool InstanceWindow::isInternalDrag(const QDropEvent* event) const
{
    if (!event)
    {
        return false;
    }
    const auto* source = qobject_cast<const QWidget*>(event->source());
    return source != nullptr && (source == this || isAncestorOf(source));
}

bool InstanceWindow::canAcceptDropMime(const QMimeData* mime) const
{
    if (!m_instance || !m_instance->isValid() || !mime || !mime->hasUrls())
    {
        return false;
    }

    const auto urls = mime->urls();
    for (const auto& url : urls)
    {
        if (!url.isLocalFile())
        {
            continue;
        }
        if (isCandidateInstanceDrop(QFileInfo(url.toLocalFile())))
        {
            return true;
        }
    }
    return false;
}

void InstanceWindow::enqueueDroppedUrls(const QList<QUrl>& urls)
{
    const bool was_empty = m_pending_drop_paths.isEmpty();
    for (const auto& url : urls)
    {
        if (!url.isLocalFile())
        {
            continue;
        }
        const QString local_path = url.toLocalFile();
        if (!local_path.isEmpty() && !m_pending_drop_paths.contains(local_path))
        {
            m_pending_drop_paths.append(local_path);
        }
    }
    if (was_empty && !m_pending_drop_paths.isEmpty())
    {
        QTimer::singleShot(0, this, &InstanceWindow::processPendingDrops);
    }
}

void InstanceWindow::dragEnterEvent(QDragEnterEvent* event)
{
    m_handling_external_drop =
        !isInternalDrag(event) && canAcceptDropMime(event->mimeData());
    if (m_handling_external_drop)
    {
        acceptCopyOrProposed(event);
        return;
    }
    QMainWindow::dragEnterEvent(event);
}

void InstanceWindow::dragMoveEvent(QDragMoveEvent* event)
{
    if (m_handling_external_drop && !isInternalDrag(event))
    {
        acceptCopyOrProposed(event);
        return;
    }
    QMainWindow::dragMoveEvent(event);
}

void InstanceWindow::dragLeaveEvent(QDragLeaveEvent* event)
{
    m_handling_external_drop = false;
    QMainWindow::dragLeaveEvent(event);
}

void InstanceWindow::dropEvent(QDropEvent* event)
{
    m_handling_external_drop = false;
    if (!isInternalDrag(event) && canAcceptDropMime(event->mimeData()))
    {
        acceptCopyOrProposed(event);
        enqueueDroppedUrls(event->mimeData()->urls());
        return;
    }
    QMainWindow::dropEvent(event);
}

bool InstanceWindow::eventFilter(QObject* object, QEvent* event)
{
    switch (event->type())
    {
        case QEvent::DragEnter:
        {
            auto* drag_event = static_cast<QDragEnterEvent*>(event);
            m_handling_external_drop =
                !isInternalDrag(drag_event) &&
                canAcceptDropMime(drag_event->mimeData());
            if (m_handling_external_drop)
            {
                acceptCopyOrProposed(drag_event);
                return true;
            }
            break;
        }
        case QEvent::DragMove:
        {
            auto* move_event = static_cast<QDragMoveEvent*>(event);
            if (m_handling_external_drop && !isInternalDrag(move_event))
            {
                acceptCopyOrProposed(move_event);
                return true;
            }
            break;
        }
        case QEvent::DragLeave:
            m_handling_external_drop = false;
            break;
        case QEvent::Drop:
        {
            m_handling_external_drop = false;
            auto* drop_event = static_cast<QDropEvent*>(event);
            if (!isInternalDrag(drop_event) &&
                canAcceptDropMime(drop_event->mimeData()))
            {
                acceptCopyOrProposed(drop_event);
                enqueueDroppedUrls(drop_event->mimeData()->urls());
                return true;
            }
            break;
        }
        default:
            break;
    }
    return QMainWindow::eventFilter(object, event);
}

void InstanceWindow::processPendingDrops()
{
    QStringList paths;
    paths.swap(m_pending_drop_paths);
    if (paths.isEmpty() || !m_instance || !m_instance->isValid())
    {
        return;
    }

    const QString current_page_id =
        m_container && m_container->currentPage()
            ? m_container->currentPage()->id()
            : QString();
    const QSet<QString> traits = m_instance->traits();
    const bool supports_texture_packs = traits.contains("texturepacks"_L1);
    const bool supports_resource_packs =
        !traits.contains("no-texturepacks"_L1) && !supports_texture_packs;

    int installed_count = 0;
    QString target_page_id;
    QList<QFileInfo> worlds_to_install;
    QStringList notes;
    bool saw_datapack = false;

    for (const QString& path : std::as_const(paths))
    {
        const QFileInfo info(path);
        const QString file_name = info.fileName();
        const InstanceContentType content_type = classifyInstanceContent(info);

        ResourceFolderModel* target_model = nullptr;
        QString destination_page;
        QString running_label;

        switch (content_type)
        {
            case InstanceContentType::Mod:
                if (current_page_id == "coremods"_L1)
                {
                    target_model = m_instance->coreModList();
                    destination_page = u"coremods"_s;
                    running_label = tr("core mods");
                }
                else
                {
                    target_model = m_instance->loaderModList();
                    destination_page = u"mods"_s;
                    running_label = tr("mods");
                }
                break;

            case InstanceContentType::ResourcePack:
                if (!supports_resource_packs)
                {
                    notes.append(
                        tr("%1: this Minecraft version does not support "
                           "resource packs.")
                            .arg(file_name));
                    continue;
                }
                target_model = m_instance->resourcePackList();
                destination_page = u"resourcepacks"_s;
                running_label = tr("resource packs");
                break;

            case InstanceContentType::TexturePack:
                if (!supports_texture_packs)
                {
                    notes.append(
                        tr("%1: legacy texture packs are only supported by "
                           "older Minecraft versions.")
                            .arg(file_name));
                    continue;
                }
                target_model = m_instance->texturePackList();
                destination_page = u"texturepacks"_s;
                running_label = tr("texture packs");
                break;

            case InstanceContentType::ShaderPack:
                target_model = m_instance->shaderPackList();
                destination_page = u"shaderpacks"_s;
                running_label = tr("shader packs");
                break;

            case InstanceContentType::World:
                if (m_instance->isRunning())
                {
                    notes.append(
                        tr("%1: cannot add worlds while the instance is "
                           "running.")
                            .arg(file_name));
                    continue;
                }
                worlds_to_install.append(info);
                ++installed_count;
                if (target_page_id.isEmpty() ||
                    current_page_id == "worlds"_L1)
                {
                    target_page_id = u"worlds"_s;
                }
                continue;

            case InstanceContentType::DataPack:
                saw_datapack = true;
                notes.append(
                    tr("%1: data packs are installed per world. Select a world "
                       "on the Worlds page and click Datapacks.")
                        .arg(file_name));
                continue;

            case InstanceContentType::Modpack:
                notes.append(
                    tr("%1: modpacks must be imported from the main window "
                       "using Add Instance or Update from File.")
                        .arg(file_name));
                continue;

            case InstanceContentType::Unknown:
                target_model =
                    resourceModelForPageId(m_instance.get(), current_page_id);
                if (!target_model)
                {
                    notes.append(
                        tr("%1: could not identify what kind of Minecraft file "
                           "this is.")
                            .arg(file_name));
                    continue;
                }
                destination_page = current_page_id;
                running_label = tr("files");
                break;
        }

        if (!target_model)
        {
            continue;
        }

        if (!target_model->canAdd())
        {
            notes.append(
                tr("%1: cannot add %2 while the instance is running.")
                    .arg(file_name, running_label));
            continue;
        }

        const QString normalized_src = FS::normalizePath(path);
        const QString normalized_dst =
            FS::normalizePath(target_model->dir().filePath(file_name));
        if (normalized_src == normalized_dst)
        {
            notes.append(
                tr("%1: already in this folder.").arg(file_name));
            continue;
        }

        if (!target_model->canInteract() &&
            (QFile::exists(normalized_dst) ||
             QFile::exists(normalized_dst + u".disabled"_s)))
        {
            notes.append(
                tr("%1: cannot overwrite an existing file while the instance "
                   "is running.")
                    .arg(file_name));
            continue;
        }

        if (target_model->installResource(path))
        {
            ++installed_count;
            if (target_page_id.isEmpty() ||
                destination_page == current_page_id)
            {
                target_page_id = destination_page;
            }
        }
        else
        {
            notes.append(tr("%1: failed to install.").arg(file_name));
        }
    }

    if (!worlds_to_install.isEmpty())
    {
        m_instance->worldList()->queueWorldInstalls(worlds_to_install);
    }

    if (target_page_id.isEmpty() && saw_datapack)
    {
        target_page_id = u"worlds"_s;
    }

    if (!target_page_id.isEmpty() && target_page_id != current_page_id)
    {
        selectPage(target_page_id);
    }

    if (!notes.isEmpty())
    {
        constexpr qsizetype k_max_visible_notes = 10;
        QStringList shown = notes.mid(0, k_max_visible_notes);
        if (notes.size() > k_max_visible_notes)
        {
            shown.append(
                tr("... and %1 more.")
                    .arg(notes.size() - k_max_visible_notes));
        }
        const QString message = shown.join(u'\n');
        if (installed_count > 0)
        {
            QMessageBox::information(this, tr("Drag and Drop"), message);
        }
        else
        {
            QMessageBox::warning(this, tr("Drag and Drop"), message);
        }
    }
}

#include "moc_InstanceWindow.cpp"
