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

#include <QModelIndex>
#include <QSet>
#include <QFileSystemModel>
#include <QStyledItemDelegate>
#include <QLineEdit>
#include <QEvent>
#include <QPainter>
#include <QClipboard>
#include <QKeyEvent>
#include <QMenu>
#include <QAbstractItemView>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHash>
#include <QIdentityProxyModel>
#include <QImage>
#include <QItemSelectionModel>
#include <QKeySequence>
#include <QList>
#include <QListView>
#include <QMessageBox>
#include <QMimeData>
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QRunnable>
#include <QSize>
#include <QStyleOptionViewItem>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVariant>
#include <QWidget>

#include <memory>
#include <utility>

#include "Application.h"
#include "ui/dialogs/ProgressDialog.h"
#include "ui/dialogs/CustomMessageBox.h"

#include "net/NetJob.h"
#include "screenshots/Screenshot.h"
#include "screenshots/ImgurUpload.h"
#include "screenshots/ImgurAlbumCreation.h"
#include "tasks/SequentialTask.h"

#include "RWStorage.h"
#include <FileSystem.h>
#include <DesktopServices.h>

using namespace Qt::StringLiterals;

QIcon ScreenshotsPage::icon() const
{
    return APPLICATION->getThemedIcon(u"screenshots"_s);
}

typedef RWStorage<QString, QImage> SharedImageCache;
typedef std::shared_ptr<SharedImageCache> SharedImageCachePtr;

class ThumbnailingResult : public QObject
{
    Q_OBJECT
public Q_SLOTS:
    inline void emitResultsReady(const QString& path)
    {
        Q_EMIT resultsReady(path);
    }
    inline void emitResultsFailed(const QString& path, bool retryable)
    {
        Q_EMIT resultsFailed(path, retryable);
    }
Q_SIGNALS:
    void resultsReady(const QString& path);
    void resultsFailed(const QString& path, bool retryable);
};

class ThumbnailRunnable : public QRunnable
{
public:
    ThumbnailRunnable(const QString& path, SharedImageCachePtr cache)
        : m_path(path), m_cache(std::move(cache))
    {
    }
    void run()
    {
        const QFileInfo info(m_path);
        if (info.isDir())
        {
            m_resultEmitter.emitResultsFailed(m_path, false);
            return;
        }
        if (info.suffix().compare(u"png"_s, Qt::CaseInsensitive) != 0)
        {
            m_resultEmitter.emitResultsFailed(m_path, false);
            return;
        }
        if (!m_cache->stale(m_path))
        {
            m_resultEmitter.emitResultsReady(m_path);
            return;
        }
        const QImage image(m_path);
        if (image.isNull())
        {
            m_resultEmitter.emitResultsFailed(m_path, true);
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

        m_cache->add(m_path, square);
        m_resultEmitter.emitResultsReady(m_path);
    }
    QString m_path;
    SharedImageCachePtr m_cache;
    ThumbnailingResult m_resultEmitter;
};

// this is about as elegant and well written as a bag of bricks with scribbles
// done by insane asylum patients.
class FilterModel : public QIdentityProxyModel
{
    Q_OBJECT
public:
    explicit FilterModel(QObject* parent = nullptr) : QIdentityProxyModel(parent)
    {
        m_thumbnailingPool.setMaxThreadCount(4);
        m_thumbnailCache = std::make_shared<SharedImageCache>();
        m_placeholder = APPLICATION->getThemedIcon(u"screenshot-placeholder"_s);
        connect(&watcher, &QFileSystemWatcher::fileChanged, this,
                &FilterModel::fileChanged);
        m_retry_timer.setSingleShot(true);
        connect(&m_retry_timer, &QTimer::timeout, this,
                &FilterModel::processRetries);
        // FIXME: the watched file set is not updated when files are removed
    }
    virtual ~FilterModel()
    {
        m_retry_timer.stop();
        m_thumbnailingPool.clear();
        m_thumbnailingPool.waitForDone(500);
    }
    virtual QVariant data(const QModelIndex& index,
                          int role = Qt::DisplayRole) const
    {
        auto* model = sourceModel();
        if (!model)
        {
            return QVariant();
        }
        if (role == Qt::DisplayRole || role == Qt::EditRole)
        {
            QString name = model->data(mapToSource(index), role).toString();
            if (name.endsWith(QLatin1String(".png"), Qt::CaseInsensitive))
            {
                name.chop(4);
            }
            return name;
        }
        if (role == Qt::DecorationRole)
        {
            const QVariant result = model->data(
                mapToSource(index), QFileSystemModel::FilePathRole);
            const QString file_path = result.toString();
            if (!watched.contains(file_path))
            {
                ((QFileSystemWatcher&)watcher).addPath(file_path);
                ((QSet<QString>&)watched).insert(file_path);
            }
            const auto it = m_iconCache.constFind(file_path);
            if (it != m_iconCache.cend())
            {
                return it.value();
            }
            QImage thumbnail;
            if (m_thumbnailCache->get(file_path, thumbnail))
            {
                const QIcon icon(QPixmap::fromImage(thumbnail));
                m_iconCache.insert(file_path, icon);
                return icon;
            }
            if (!m_failed.contains(file_path) &&
                !m_pending.contains(file_path) &&
                !m_retry_queue.contains(file_path))
            {
                ((FilterModel*)this)->thumbnailImage(file_path);
            }
            return m_placeholder;
        }
        return model->data(mapToSource(index), role);
    }
    virtual bool setData(const QModelIndex& index, const QVariant& value,
                         int role = Qt::EditRole)
    {
        auto* model = sourceModel();
        if (!model)
        {
            return false;
        }
        if (role != Qt::EditRole)
        {
            return false;
        }
        // FIXME: this is a workaround for a bug in QFileSystemModel, where it
        // doesn't sort after renames
        ((QFileSystemModel*)model)->setNameFilterDisables(true);
        ((QFileSystemModel*)model)->setNameFilterDisables(false);
        return model->setData(mapToSource(index),
                              QString(value.toString() + u".png"_s), role);
    }

private:
    void thumbnailImage(const QString& path)
    {
        if (m_pending.contains(path))
        {
            return;
        }
        m_pending.insert(path);
        auto* runnable = new ThumbnailRunnable(path, m_thumbnailCache);
        connect(&(runnable->m_resultEmitter), &ThumbnailingResult::resultsReady,
                this, &FilterModel::thumbnailReady);
        connect(&(runnable->m_resultEmitter),
                &ThumbnailingResult::resultsFailed, this,
                &FilterModel::thumbnailFailed);
        m_thumbnailingPool.start(runnable);
    }
private Q_SLOTS:
    void thumbnailReady(QString path)
    {
        m_pending.remove(path);
        m_retry_counts.remove(path);
        m_retry_queue.remove(path);
        QImage image;
        if (m_thumbnailCache->get(path, image))
        {
            m_iconCache.insert(path, QIcon(QPixmap::fromImage(image)));
        }
        if (auto* file_system_model =
                qobject_cast<QFileSystemModel*>(sourceModel()))
        {
            const QModelIndex source_index = file_system_model->index(path);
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
        if (m_needsReload.remove(path))
        {
            thumbnailImage(path);
        }
    }
    void thumbnailFailed(QString path, bool retryable)
    {
        constexpr int k_max_retries = 5;
        constexpr int k_retry_delay_ms = 500;

        m_pending.remove(path);
        if (m_needsReload.remove(path))
        {
            m_retry_counts.remove(path);
            m_retry_queue.remove(path);
            thumbnailImage(path);
            return;
        }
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
                thumbnailImage(path);
            }
        }
    }
    void fileChanged(QString filepath)
    {
        m_failed.remove(filepath);
        m_retry_counts.remove(filepath);
        m_retry_queue.remove(filepath);
        m_thumbnailCache->setStale(filepath);
        m_iconCache.remove(filepath);
        if (m_pending.contains(filepath))
        {
            m_needsReload.insert(filepath);
        }
        else
        {
            thumbnailImage(filepath);
        }
        // reinsert the path...
        watcher.removePath(filepath);
        watcher.addPath(filepath);
    }

private:
    SharedImageCachePtr m_thumbnailCache;
    mutable QHash<QString, QIcon> m_iconCache;
    QIcon m_placeholder;
    QThreadPool m_thumbnailingPool;
    QTimer m_retry_timer;
    QHash<QString, int> m_retry_counts;
    QSet<QString> m_retry_queue;
    QSet<QString> m_pending;
    QSet<QString> m_needsReload;
    QSet<QString> m_failed;
    QSet<QString> watched;
    QFileSystemWatcher watcher;
};

class CenteredEditingDelegate : public QStyledItemDelegate
{
public:
    explicit CenteredEditingDelegate(QObject* parent = nullptr)
        : QStyledItemDelegate(parent)
    {
    }
    virtual ~CenteredEditingDelegate()
    {
    }
    virtual QWidget* createEditor(QWidget* parent,
                                  const QStyleOptionViewItem& option,
                                  const QModelIndex& index) const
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

ScreenshotsPage::ScreenshotsPage(const QString& path, QWidget* parent)
    : QMainWindow(parent), ui(new Ui::ScreenshotsPage)
{
    m_model = new QFileSystemModel(this);
    m_filterModel = new FilterModel(this);
    m_filterModel->setSourceModel(m_model);
    m_model->setFilter(QDir::Files);
    m_model->setReadOnly(false);
    m_model->setNameFilters({u"*.png"_s});
    m_model->setNameFilterDisables(false);
    m_folder = path;
    m_valid = FS::ensureFolderPathExists(m_folder);

    ui->setupUi(this);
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
        on_actionCopy_File_s_triggered();
        return true;
    }

    switch (key_event->key())
    {
        case Qt::Key_Delete:
            on_actionDelete_triggered();
            return true;
        case Qt::Key_F2:
            on_actionRename_triggered();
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

ScreenshotsPage::~ScreenshotsPage()
{
    delete ui;
}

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
    ui->actionRename->setEnabled(all_writable);
}

void ScreenshotsPage::on_actionView_Folder_triggered()
{
    DesktopServices::openPath(m_folder, true);
}

void ScreenshotsPage::on_actionUpload_triggered()
{
    const auto selection = ui->listView->selectionModel()->selectedRows();
    if (selection.isEmpty())
    {
        return;
    }

    auto job =
        NetJob::Ptr(new NetJob(u"Screenshot Upload"_s, APPLICATION->network()));
    if (selection.size() < 2)
    {
        const auto item = m_filterModel->mapToSource(selection.at(0));
        const auto info = m_model->fileInfo(item);
        auto screenshot = std::make_shared<ScreenShot>(info);
        job->addNetAction(ImgurUpload::make(screenshot));

        m_uploadActive = true;
        ProgressDialog dialog(this);

        if (dialog.execWithTask(job.get()) != QDialog::Accepted)
        {
            CustomMessageBox::selectable(
                this, tr("Failed to upload screenshots!"), tr("Unknown error"),
                QMessageBox::Warning)
                ->exec();
        }
        else
        {
            const QString link = screenshot->m_url;
            QClipboard* clipboard = QApplication::clipboard();
            clipboard->setText(link);
            CustomMessageBox::selectable(
                this, tr("Upload finished"),
                tr("The <a href=\"%1\">link  to the uploaded screenshot</a> "
                   "has been placed in your clipboard.")
                    .arg(link),
                QMessageBox::Information)
                ->exec();
        }

        m_uploadActive = false;
        return;
    }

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
        new NetJob(u"Imgur Album Creation"_s, APPLICATION->network()));
    auto imgur_album = ImgurAlbumCreation::make(uploaded);
    auto* imgur_album_ptr = imgur_album.get();
    album_task->addNetAction(std::move(imgur_album));
    task.addTask(std::move(job));
    task.addTask(std::move(album_task));
    m_uploadActive = true;
    ProgressDialog dialog(this);
    if (dialog.execWithTask(&task) != QDialog::Accepted)
    {
        CustomMessageBox::selectable(this, tr("Failed to upload screenshots!"),
                                     tr("Unknown error"), QMessageBox::Warning)
            ->exec();
    }
    else
    {
        const QString link =
            u"https://imgur.com/a/%1"_s.arg(imgur_album_ptr->id());
        QClipboard* clipboard = QApplication::clipboard();
        clipboard->setText(link);
        CustomMessageBox::selectable(
            this, tr("Upload finished"),
            tr("The <a href=\"%1\">link  to the uploaded album</a> has been "
               "placed in your clipboard.")
                .arg(link),
            QMessageBox::Information)
            ->exec();
    }
    m_uploadActive = false;
}

void ScreenshotsPage::on_actionCopy_Image_triggered()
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

void ScreenshotsPage::on_actionCopy_File_s_triggered()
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

void ScreenshotsPage::on_actionDelete_triggered()
{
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
    for (const auto& item : selected)
    {
        const auto source_item = m_filterModel->mapToSource(item);
        if (source_item.isValid())
        {
            m_model->remove(source_item);
        }
    }
}

void ScreenshotsPage::on_actionRename_triggered()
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
