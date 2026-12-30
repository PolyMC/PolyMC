// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "ScreenshotsPage.h"
#include "ui_ScreenshotsPage.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QHash>
#include <QIdentityProxyModel>
#include <QImage>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineEdit>
#include <QList>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QMetaObject>
#include <QMimeData>
#include <QModelIndex>
#include <QObject>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QRunnable>
#include <QSet>
#include <QSize>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVariant>
#include <QWidget>

#include <atomic>
#include <memory>
#include <utility>

#include "Application.h"
#include "DesktopServices.h"
#include "FileSystem.h"
#include "net/NetJob.h"
#include "screenshots/ImgurAlbumCreation.h"
#include "screenshots/ImgurUpload.h"
#include "screenshots/Screenshot.h"
#include "tasks/SequentialTask.h"
#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/ProgressDialog.h"

using namespace Qt::StringLiterals;

QIcon ScreenshotsPage::icon() const
{
    return APPLICATION->getThemedIcon(u"screenshots"_s);
}

namespace
{
class ThumbnailRunnable : public QRunnable
{
public:
    ThumbnailRunnable(QObject* target,
                      std::shared_ptr<std::atomic_bool> cancelled, QString path,
                      qint64 mtime, qint64 size)
        : m_target(target),
          m_cancelled(std::move(cancelled)),
          m_path(std::move(path)),
          m_mtime(mtime),
          m_size(size)
    {
    }

    void run() override
    {
        if (m_cancelled->load(std::memory_order_acquire))
        {
            return;
        }
        const QFileInfo info(m_path);
        if (info.isDir() ||
            info.suffix().compare("png"_L1, Qt::CaseInsensitive) != 0)
        {
            if (!m_cancelled->load(std::memory_order_acquire))
            {
                QMetaObject::invokeMethod(m_target, "thumbnailFailed",
                                          Qt::QueuedConnection,
                                          Q_ARG(QString, m_path),
                                          Q_ARG(bool, false));
            }
            return;
        }
        const QImage image(m_path);
        if (m_cancelled->load(std::memory_order_acquire))
        {
            return;
        }
        if (image.isNull())
        {
            QMetaObject::invokeMethod(m_target, "thumbnailFailed",
                                      Qt::QueuedConnection,
                                      Q_ARG(QString, m_path),
                                      Q_ARG(bool, true));
            return;
        }
        QImage scaled;
        if (image.width() > image.height())
        {
            scaled = image.scaledToWidth(512).scaledToWidth(
                256, Qt::SmoothTransformation);
        }
        else
        {
            scaled = image.scaledToHeight(512).scaledToHeight(
                256, Qt::SmoothTransformation);
        }
        const QPoint offset((256 - scaled.width()) / 2,
                            (256 - scaled.height()) / 2);
        QImage square(QSize(256, 256), QImage::Format_ARGB32);
        square.fill(Qt::transparent);

        QPainter painter(&square);
        painter.drawImage(offset, scaled);
        painter.end();

        if (!m_cancelled->load(std::memory_order_acquire))
        {
            QMetaObject::invokeMethod(
                m_target, "thumbnailReady", Qt::QueuedConnection,
                Q_ARG(QString, m_path), Q_ARG(qint64, m_mtime),
                Q_ARG(qint64, m_size), Q_ARG(QImage, square));
        }
    }

private:
    QObject* m_target = nullptr;
    std::shared_ptr<std::atomic_bool> m_cancelled;
    QString m_path;
    qint64 m_mtime = 0;
    qint64 m_size = 0;
};
}  // namespace

class ScreenshotFilterModel : public QIdentityProxyModel
{
    Q_OBJECT
public:
    explicit ScreenshotFilterModel(QObject* parent = nullptr)
        : QIdentityProxyModel(parent),
          m_cancelled(std::make_shared<std::atomic_bool>(false))
    {
        m_thumbnailing_pool.setMaxThreadCount(4);
        m_placeholder = APPLICATION->getThemedIcon(u"screenshot-placeholder"_s);
        m_retry_timer.setSingleShot(true);
        connect(&m_retry_timer, &QTimer::timeout, this,
                &ScreenshotFilterModel::processRetries);
    }

    ~ScreenshotFilterModel() override
    {
        m_cancelled->store(true, std::memory_order_release);
        m_retry_timer.stop();
        m_thumbnailing_pool.clear();
        m_thumbnailing_pool.waitForDone();
    }

    void setSourceModel(QAbstractItemModel* model) override
    {
        if (auto* old_model = sourceModel())
        {
            disconnect(old_model, &QAbstractItemModel::rowsAboutToBeRemoved,
                       this, &ScreenshotFilterModel::onSourceRowsRemoved);
        }
        QIdentityProxyModel::setSourceModel(model);
        if (model)
        {
            connect(model, &QAbstractItemModel::rowsAboutToBeRemoved, this,
                    &ScreenshotFilterModel::onSourceRowsRemoved);
        }
    }

    QVariant data(const QModelIndex& index,
                  int role = Qt::DisplayRole) const override
    {
        auto* model = sourceModel();
        if (!model)
        {
            return {};
        }
        const QModelIndex source_index = mapToSource(index);
        if (role == Qt::DisplayRole || role == Qt::EditRole)
        {
            QString name = model->data(source_index, role).toString();
            if (name.endsWith(".png"_L1, Qt::CaseInsensitive))
            {
                name.chop(4);
            }
            return name;
        }
        if (role == Qt::DecorationRole)
        {
            auto* fs_model = qobject_cast<QFileSystemModel*>(model);
            if (!fs_model)
            {
                return m_placeholder;
            }
            const QFileInfo info = fs_model->fileInfo(source_index);
            const QString file_path = info.absoluteFilePath();
            const qint64 mtime = info.lastModified().toMSecsSinceEpoch();
            const qint64 size = info.size();

            const auto it = m_icon_cache.constFind(file_path);
            if (it != m_icon_cache.cend() && it->m_mtime == mtime &&
                it->m_size == size)
            {
                return it->m_icon;
            }

            if (!m_failed.contains(file_path) &&
                !m_pending.contains(file_path) &&
                !m_retry_queue.contains(file_path))
            {
                m_pending.insert(file_path);
                QMetaObject::invokeMethod(
                    const_cast<ScreenshotFilterModel*>(this), "requestThumbnail",
                    Qt::QueuedConnection, Q_ARG(QString, file_path),
                    Q_ARG(qint64, mtime), Q_ARG(qint64, size));
            }
            return it != m_icon_cache.cend() ? it->m_icon : m_placeholder;
        }
        return model->data(source_index, role);
    }

    bool setData(const QModelIndex& index, const QVariant& value,
                 int role = Qt::EditRole) override
    {
        auto* fs_model = qobject_cast<QFileSystemModel*>(sourceModel());
        if (!fs_model || role != Qt::EditRole)
        {
            return false;
        }
        QString new_name = value.toString().trimmed();
        if (new_name.isEmpty())
        {
            return false;
        }
        if (!new_name.endsWith(".png"_L1, Qt::CaseInsensitive))
        {
            new_name += u".png"_s;
        }
        if (!FS::isSafeFileName(new_name))
        {
            return false;
        }
        const QModelIndex source_index = mapToSource(index);
        if (!fs_model->setData(source_index, new_name, role))
        {
            return false;
        }
        return true;
    }

private Q_SLOTS:
    void requestThumbnail(const QString& path, qint64 mtime, qint64 size)
    {
        if (m_cancelled->load(std::memory_order_acquire))
        {
            return;
        }
        m_pending.insert(path);
        m_thumbnailing_pool.start(new ThumbnailRunnable(
            this, m_cancelled, path, mtime, size));
    }

    void thumbnailReady(const QString& path, qint64 mtime, qint64 size,
                        const QImage& image)
    {
        constexpr qsizetype k_max_cached_thumbnails = 512;
        m_pending.remove(path);
        m_retry_counts.remove(path);
        m_retry_queue.remove(path);
        m_failed.remove(path);
        if (m_icon_cache.size() >= k_max_cached_thumbnails &&
            !m_icon_cache.contains(path))
        {
            m_icon_cache.erase(m_icon_cache.begin());
        }
        m_icon_cache.insert(path,
                            {QIcon(QPixmap::fromImage(image)), mtime, size});

        if (auto* fs_model = qobject_cast<QFileSystemModel*>(sourceModel()))
        {
            const QModelIndex source_index = fs_model->index(path);
            if (source_index.isValid())
            {
                const QModelIndex proxy_index = mapFromSource(source_index);
                if (proxy_index.isValid())
                {
                    Q_EMIT dataChanged(proxy_index, proxy_index,
                                       {Qt::DecorationRole});
                }
            }
        }
    }

    void thumbnailFailed(const QString& path, bool retryable)
    {
        constexpr int k_max_retries = 5;
        constexpr int k_retry_delay_ms = 500;

        m_pending.remove(path);
        if (retryable)
        {
            const int attempts = m_retry_counts.value(path, 0) + 1;
            if (attempts < k_max_retries)
            {
                m_retry_counts.insert(path, attempts);
                m_retry_queue.insert(path);
                if (!m_retry_timer.isActive())
                {
                    m_retry_timer.start(k_retry_delay_ms);
                }
                return;
            }
        }
        m_retry_counts.remove(path);
        m_retry_queue.remove(path);
        m_failed.insert(path);
    }

    void processRetries()
    {
        QSet<QString> queued;
        queued.swap(m_retry_queue);
        for (const QString& path : std::as_const(queued))
        {
            if (!m_failed.contains(path))
            {
                const QFileInfo info(path);
                requestThumbnail(path, info.lastModified().toMSecsSinceEpoch(),
                                 info.size());
            }
        }
    }

    void onSourceRowsRemoved(const QModelIndex& parent, int first, int last)
    {
        auto* fs_model = qobject_cast<QFileSystemModel*>(sourceModel());
        if (!fs_model)
        {
            return;
        }
        for (int row = first; row <= last; ++row)
        {
            const QString path =
                fs_model->filePath(fs_model->index(row, 0, parent));
            m_icon_cache.remove(path);
            m_failed.remove(path);
            m_retry_counts.remove(path);
            m_retry_queue.remove(path);
        }
    }

private:
    struct CachedIcon
    {
        QIcon m_icon;
        qint64 m_mtime = 0;
        qint64 m_size = 0;
    };

    std::shared_ptr<std::atomic_bool> m_cancelled;
    QHash<QString, CachedIcon> m_icon_cache;
    QIcon m_placeholder;
    QThreadPool m_thumbnailing_pool;
    QTimer m_retry_timer;
    QHash<QString, int> m_retry_counts;
    QSet<QString> m_retry_queue;
    mutable QSet<QString> m_pending;
    QSet<QString> m_failed;
};

namespace
{
class CenteredEditingDelegate : public QStyledItemDelegate
{
public:
    explicit CenteredEditingDelegate(QObject* parent = nullptr)
        : QStyledItemDelegate(parent)
    {
    }
    ~CenteredEditingDelegate() override = default;
    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option,
                          const QModelIndex& index) const override
    {
        auto* widget = QStyledItemDelegate::createEditor(parent, option, index);
        auto* line_edit = qobject_cast<QLineEdit*>(widget);
        if (line_edit)
        {
            line_edit->setAlignment(Qt::AlignHCenter);
            line_edit->setFrame(true);
            line_edit->setMaximumWidth(192);
        }
        return widget;
    }
};
}  // namespace

ScreenshotsPage::ScreenshotsPage(const QString& path, QWidget* parent)
    : QMainWindow(parent), ui(std::make_unique<Ui::ScreenshotsPage>())
{
    m_model = new QFileSystemModel(this);
    m_filterModel = new ScreenshotFilterModel(this);
    m_filterModel->setSourceModel(m_model);
    m_model->setFilter(QDir::Files);
    m_model->setReadOnly(false);
    m_model->setNameFilters({u"*.png"_s});
    m_model->setNameFilterDisables(false);
    m_folder = path;
    m_valid = FS::ensureFolderPathExists(m_folder);

    ui->setupUi(this);
    connect(ui->actionUpload, &QAction::triggered, this,
            &ScreenshotsPage::onActionUploadTriggered);
    connect(ui->actionCopy_Image, &QAction::triggered, this,
            &ScreenshotsPage::onActionCopyImageTriggered);
    connect(ui->actionCopy_File_s, &QAction::triggered, this,
            &ScreenshotsPage::onActionCopyFilesTriggered);
    connect(ui->actionDelete, &QAction::triggered, this,
            &ScreenshotsPage::onActionDeleteTriggered);
    connect(ui->actionRename, &QAction::triggered, this,
            &ScreenshotsPage::onActionRenameTriggered);
    connect(ui->actionView_Folder, &QAction::triggered, this,
            &ScreenshotsPage::onActionViewFolderTriggered);
    ui->toolBar->insertSpacer(ui->actionView_Folder);

    ui->listView->setIconSize(QSize(128, 128));
    ui->listView->setGridSize(QSize(192, 160));
    ui->listView->setSpacing(9);
    // ui->listView->setUniformItemSizes(true);
    ui->listView->setLayoutMode(QListView::Batched);
    ui->listView->setViewMode(QListView::IconMode);
    ui->listView->setResizeMode(QListView::Adjust);
    ui->listView->installEventFilter(this);
    ui->listView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->listView->setItemDelegate(new CenteredEditingDelegate(this));
    ui->listView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->listView, &QListView::customContextMenuRequested, this,
            &ScreenshotsPage::ShowContextMenu);
    connect(ui->listView, &QAbstractItemView::activated, this,
            &ScreenshotsPage::onItemActivated);
}

bool ScreenshotsPage::eventFilter(QObject* object, QEvent* event)
{
    if (object != ui->listView)
    {
        return QWidget::eventFilter(object, event);
    }
    if (event->type() != QEvent::KeyPress)
    {
        return QWidget::eventFilter(object, event);
    }
    const auto* key_event = static_cast<const QKeyEvent*>(event);

    if (key_event->matches(QKeySequence::Copy))
    {
        onActionCopyFilesTriggered();
        return true;
    }

    switch (key_event->key())
    {
        case Qt::Key_Delete:
            onActionDeleteTriggered();
            return true;
        case Qt::Key_F2:
            onActionRenameTriggered();
            return true;
        default:
            break;
    }
    return QWidget::eventFilter(object, event);
}

void ScreenshotsPage::retranslate()
{
    ui->retranslateUi(this);
}

ScreenshotsPage::~ScreenshotsPage() = default;

void ScreenshotsPage::ShowContextMenu(const QPoint& pos)
{
    QPointer<QMenu> menu =
        ui->toolBar->createContextMenu(this, tr("Context menu"));

    if (ui->listView->selectionModel()->selectedRows().size() > 1)
    {
        menu->removeAction(ui->actionCopy_Image);
    }

    menu->exec(ui->listView->mapToGlobal(pos));
    delete menu.data();
}

QMenu* ScreenshotsPage::createPopupMenu()
{
    QMenu* filtered_menu = QMainWindow::createPopupMenu();
    filtered_menu->removeAction(ui->toolBar->toggleViewAction());
    return filtered_menu;
}

void ScreenshotsPage::onItemActivated(QModelIndex index)
{
    if (!index.isValid())
    {
        return;
    }
    const auto source_index = m_filterModel->mapToSource(index);
    if (!source_index.isValid())
    {
        return;
    }
    const auto info = m_model->fileInfo(source_index);
    DesktopServices::openPath(info.absoluteFilePath());
}

void ScreenshotsPage::onCurrentSelectionChanged()
{
    const auto selected = ui->listView->selectionModel()->selectedRows();
    bool all_readable = !selected.isEmpty();
    bool all_writable = !selected.isEmpty();

    for (const auto& index : selected)
    {
        const auto source_index = m_filterModel->mapToSource(index);
        if (!source_index.isValid())
        {
            all_readable = false;
            all_writable = false;
            break;
        }
        const auto info = m_model->fileInfo(source_index);
        if (!info.isReadable())
        {
            all_readable = false;
        }
        if (!info.isWritable())
        {
            all_writable = false;
        }
    }

    ui->actionUpload->setEnabled(all_readable);
    ui->actionCopy_Image->setEnabled(all_readable);
    ui->actionCopy_File_s->setEnabled(all_readable);
    ui->actionDelete->setEnabled(all_writable);
    ui->actionRename->setEnabled(all_writable && selected.size() == 1);
}

void ScreenshotsPage::onActionViewFolderTriggered()
{
    DesktopServices::openPath(m_folder, true);
}

bool ScreenshotsPage::runUploadTask(Task* task)
{
    const QPointer<ScreenshotsPage> self(this);
    m_uploadActive = true;
    ProgressDialog dialog(this);
    const bool accepted = dialog.execWithTask(task) == QDialog::Accepted;
    if (!self)
    {
        return false;
    }
    m_uploadActive = false;
    if (!accepted && task && task->getState() != Task::State::AbortedByUser)
    {
        const QString reason = task->failReason().isEmpty()
                                   ? tr("Unknown error")
                                   : task->failReason();
        CustomMessageBox::selectable(this, tr("Failed to upload screenshots!"),
                                     reason, QMessageBox::Warning)
            ->exec();
    }
    return accepted;
}

void ScreenshotsPage::showUploadLink(const QString& link, bool album)
{
    QApplication::clipboard()->setText(link);
    const QString message =
        album
            ? tr("The <a href=\"%1\">link to the uploaded album</a> has been "
                 "placed in your clipboard.")
            : tr("The <a href=\"%1\">link to the uploaded screenshot</a> has "
                 "been placed in your clipboard.");
    CustomMessageBox::selectable(this, tr("Upload finished"),
                                 message.arg(link.toHtmlEscaped()),
                                 QMessageBox::Information)
        ->exec();
}

void ScreenshotsPage::onActionUploadTriggered()
{
    const auto selection = ui->listView->selectionModel()->selectedRows();
    if (selection.isEmpty())
    {
        return;
    }

    auto job = NetJob::Ptr(
        new NetJob(u"Imgur::ScreenshotUpload"_s, APPLICATION->network()));
    if (selection.size() < 2)
    {
        job->setStatus(tr("Uploading screenshot"));
        const auto item = m_filterModel->mapToSource(selection.at(0));
        auto screenshot = std::make_shared<ScreenShot>(m_model->fileInfo(item));
        job->addNetAction(ImgurUpload::make(screenshot));
        if (runUploadTask(job.get()))
        {
            showUploadLink(screenshot->m_url, false);
        }
        return;
    }

    job->setStatus(tr("Uploading screenshots"));
    QList<ScreenShot::Ptr> uploaded;
    for (const auto& item : selection)
    {
        const auto info = m_model->fileInfo(m_filterModel->mapToSource(item));
        auto screenshot = std::make_shared<ScreenShot>(info);
        uploaded.push_back(screenshot);
        job->addNetAction(ImgurUpload::make(screenshot));
    }
    SequentialTask task;
    auto album_task = NetJob::Ptr(
        new NetJob(u"Imgur::AlbumCreation"_s, APPLICATION->network()));
    album_task->setStatus(tr("Creating Imgur album"));
    auto imgur_album = ImgurAlbumCreation::make(uploaded);
    auto* imgur_album_ptr = imgur_album.get();
    album_task->addNetAction(std::move(imgur_album));
    task.addTask(std::move(job));
    task.addTask(std::move(album_task));
    if (runUploadTask(&task))
    {
        showUploadLink(u"https://imgur.com/a/%1"_s.arg(imgur_album_ptr->id()),
                       true);
    }
}

void ScreenshotsPage::onActionCopyImageTriggered()
{
    const auto selection = ui->listView->selectionModel()->selectedRows();
    if (selection.size() < 1)
    {
        return;
    }

    // You can only copy one image to the clipboard. In the case of multiple
    // selected files, only the first one gets copied.
    const auto item = m_filterModel->mapToSource(selection[0]);
    const auto info = m_model->fileInfo(item);
    const QImage image(info.absoluteFilePath());
    if (image.isNull())
    {
        CustomMessageBox::selectable(
            this, tr("Failed to copy image"),
            tr("Could not read %1.").arg(info.fileName()), QMessageBox::Warning)
            ->exec();
        return;
    }
    QApplication::clipboard()->setImage(image, QClipboard::Clipboard);
}

void ScreenshotsPage::onActionCopyFilesTriggered()
{
    const auto selection = ui->listView->selectionModel()->selectedRows();
    if (selection.size() < 1)
    {
        // Don't do anything so we don't empty the users clipboard
        return;
    }

    QList<QUrl> urls;
    urls.reserve(selection.size());
    for (const auto& item : selection)
    {
        const auto info = m_model->fileInfo(m_filterModel->mapToSource(item));
        urls.append(QUrl::fromLocalFile(info.absoluteFilePath()));
    }
    auto* mime_data = new QMimeData();
    mime_data->setUrls(urls);
    QApplication::clipboard()->setMimeData(mime_data);
}

void ScreenshotsPage::onActionDeleteTriggered()
{
    const auto initial_selected = ui->listView->selectionModel()->selectedRows();
    if (initial_selected.isEmpty())
    {
        return;
    }

    QPointer<ScreenshotsPage> self(this);
    auto* message_box = CustomMessageBox::selectable(
        this, tr("Are you sure?"),
        tr("This will delete all selected screenshots."), QMessageBox::Warning,
        QMessageBox::Yes | QMessageBox::No);

    if (message_box->exec() != QMessageBox::Yes || !self)
    {
        return;
    }

    const auto selected = ui->listView->selectionModel()->selectedRows();
    QList<QPersistentModelIndex> source_items;
    source_items.reserve(selected.size());
    for (const auto& item : selected)
    {
        const auto source_item = m_filterModel->mapToSource(item);
        if (source_item.isValid())
        {
            source_items.append(QPersistentModelIndex(source_item));
        }
    }
    for (const auto& source_item : source_items)
    {
        if (source_item.isValid())
        {
            m_model->remove(source_item);
        }
    }
}

void ScreenshotsPage::onActionRenameTriggered()
{
    const auto selection = ui->listView->selectionModel()->selectedIndexes();
    if (selection.isEmpty())
    {
        return;
    }
    ui->listView->edit(selection[0]);
    // TODO: mass renaming
}

void ScreenshotsPage::openedImpl()
{
    if (!m_valid)
    {
        m_valid = FS::ensureFolderPathExists(m_folder);
    }
    if (m_valid)
    {
        const QString path = QDir(m_folder).absolutePath();
        const auto root_index = m_model->setRootPath(path);
        if (root_index.isValid())
        {
            ui->listView->setModel(m_filterModel);
            connect(ui->listView->selectionModel(),
                    &QItemSelectionModel::selectionChanged, this,
                    &ScreenshotsPage::onCurrentSelectionChanged,
                    Qt::UniqueConnection);
            onCurrentSelectionChanged();  // set initial button enable states
            ui->listView->setRootIndex(m_filterModel->mapFromSource(root_index));
        }
        else
        {
            ui->listView->setModel(nullptr);
        }
    }
}

#include "ScreenshotsPage.moc"

#include "moc_ScreenshotsPage.cpp"
