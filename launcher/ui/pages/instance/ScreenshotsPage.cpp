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
    ThumbnailRunnable(QString path, SharedImageCachePtr cache)
    {
        m_path = path;
        m_cache = cache;
    }
    void run()
    {
        QFileInfo info(m_path);
        if (info.isDir())
        {
            m_resultEmitter.emitResultsFailed(m_path, false);
            return;
        }
        if ((info.suffix().compare(u"png"_s, Qt::CaseInsensitive) != 0))
        {
            m_resultEmitter.emitResultsFailed(m_path, false);
            return;
        }
        if (!m_cache->stale(m_path))
        {
            m_resultEmitter.emitResultsReady(m_path);
            return;
        }
        QImage image(m_path);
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
        QPoint offset((256 - scaled.width()) / 2, (256 - scaled.height()) / 2);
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
    virtual QVariant data(const QModelIndex& proxyIndex,
                          int role = Qt::DisplayRole) const
    {
        auto model = sourceModel();
        if (!model)
        {
            return QVariant();
        }
        if (role == Qt::DisplayRole || role == Qt::EditRole)
        {
            QString name =
                sourceModel()->data(mapToSource(proxyIndex), role).toString();
            if (name.endsWith(QLatin1String(".png"), Qt::CaseInsensitive))
            {
                name.chop(4);
            }
            return name;
        }
        if (role == Qt::DecorationRole)
        {
            QVariant result = sourceModel()->data(
                mapToSource(proxyIndex), QFileSystemModel::FilePathRole);
            QString filePath = result.toString();
            if (!watched.contains(filePath))
            {
                ((QFileSystemWatcher&)watcher).addPath(filePath);
                ((QSet<QString>&)watched).insert(filePath);
            }
            auto it = m_iconCache.constFind(filePath);
            if (it != m_iconCache.cend())
            {
                return it.value();
            }
            QImage temp;
            if (m_thumbnailCache->get(filePath, temp))
            {
                QIcon icon(QPixmap::fromImage(temp));
                m_iconCache.insert(filePath, icon);
                return icon;
            }
            if (!m_failed.contains(filePath) && !m_pending.contains(filePath) &&
                !m_retry_queue.contains(filePath))
            {
                ((FilterModel*)this)->thumbnailImage(filePath);
            }
            return m_placeholder;
        }
        return sourceModel()->data(mapToSource(proxyIndex), role);
    }
    virtual bool setData(const QModelIndex& index, const QVariant& value,
                         int role = Qt::EditRole)
    {
        auto model = sourceModel();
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
        {
            ((QFileSystemModel*)model)->setNameFilterDisables(true);
            ((QFileSystemModel*)model)->setNameFilterDisables(false);
        }
        return model->setData(mapToSource(index),
                              QString(value.toString() + u".png"_s), role);
    }

private:
    void thumbnailImage(QString path)
    {
        if (m_pending.contains(path))
        {
            return;
        }
        m_pending.insert(path);
        auto runnable = new ThumbnailRunnable(path, m_thumbnailCache);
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
        if (auto* fsModel = qobject_cast<QFileSystemModel*>(sourceModel()))
        {
            QModelIndex sourceIdx = fsModel->index(path);
            if (sourceIdx.isValid())
            {
                QModelIndex proxyIdx = mapFromSource(sourceIdx);
                if (proxyIdx.isValid())
                {
                    Q_EMIT dataChanged(proxyIdx, proxyIdx, {Qt::DecorationRole});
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
        auto widget = QStyledItemDelegate::createEditor(parent, option, index);
        auto foo = qobject_cast<QLineEdit*>(widget);
        if (foo)
        {
            foo->setAlignment(Qt::AlignHCenter);
            foo->setFrame(true);
            foo->setMaximumWidth(192);
        }
        return widget;
    }
};

ScreenshotsPage::ScreenshotsPage(QString path, QWidget* parent)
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

bool ScreenshotsPage::eventFilter(QObject* obj, QEvent* evt)
{
    if (obj != ui->listView)
    {
        return QWidget::eventFilter(obj, evt);
    }
    if (evt->type() != QEvent::KeyPress)
    {
        return QWidget::eventFilter(obj, evt);
    }
    QKeyEvent* keyEvent = static_cast<QKeyEvent*>(evt);

    if (keyEvent->matches(QKeySequence::Copy))
    {
        on_actionCopy_File_s_triggered();
        return true;
    }

    switch (keyEvent->key())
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
    return QWidget::eventFilter(obj, evt);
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
    QMenu* filteredMenu = QMainWindow::createPopupMenu();
    filteredMenu->removeAction(ui->toolBar->toggleViewAction());
    return filteredMenu;
}

void ScreenshotsPage::onItemActivated(QModelIndex index)
{
    if (!index.isValid())
    {
        return;
    }
    auto sourceIndex = m_filterModel->mapToSource(index);
    if (!sourceIndex.isValid())
    {
        return;
    }
    auto info = m_model->fileInfo(sourceIndex);
    DesktopServices::openPath(info.absoluteFilePath());
}

void ScreenshotsPage::onCurrentSelectionChanged()
{
    const auto selected = ui->listView->selectionModel()->selectedRows();
    bool allReadable = !selected.isEmpty();
    bool allWritable = !selected.isEmpty();

    for (const auto& index : selected)
    {
        auto sourceIndex = m_filterModel->mapToSource(index);
        if (!sourceIndex.isValid())
        {
            allReadable = false;
            allWritable = false;
            break;
        }
        auto info = m_model->fileInfo(sourceIndex);
        if (!info.isReadable())
        {
            allReadable = false;
        }
        if (!info.isWritable())
        {
            allWritable = false;
        }
    }

    ui->actionUpload->setEnabled(allReadable);
    ui->actionCopy_Image->setEnabled(allReadable);
    ui->actionCopy_File_s->setEnabled(allReadable);
    ui->actionDelete->setEnabled(allWritable);
    ui->actionRename->setEnabled(allWritable);
}

void ScreenshotsPage::on_actionView_Folder_triggered()
{
    DesktopServices::openPath(m_folder, true);
}

void ScreenshotsPage::on_actionUpload_triggered()
{
    auto selection = ui->listView->selectionModel()->selectedRows();
    if (selection.isEmpty())
    {
        return;
    }

    QList<ScreenShot::Ptr> uploaded;
    auto job =
        NetJob::Ptr(new NetJob(u"Screenshot Upload"_s, APPLICATION->network()));
    if (selection.size() < 2)
    {
        auto item = m_filterModel->mapToSource(selection.at(0));
        auto info = m_model->fileInfo(item);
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
            auto link = screenshot->m_url;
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

    for (const auto& item : std::as_const(selection))
    {
        auto info = m_model->fileInfo(m_filterModel->mapToSource(item));
        auto screenshot = std::make_shared<ScreenShot>(info);
        uploaded.push_back(screenshot);
        job->addNetAction(ImgurUpload::make(screenshot));
    }
    SequentialTask task;
    auto albumTask =
        NetJob::Ptr(new NetJob(u"Imgur Album Creation"_s, APPLICATION->network()));
    auto imgurAlbum = ImgurAlbumCreation::make(uploaded);
    auto* imgurAlbumPtr = imgurAlbum.get();
    albumTask->addNetAction(std::move(imgurAlbum));
    task.addTask(std::move(job));
    task.addTask(std::move(albumTask));
    m_uploadActive = true;
    ProgressDialog prog(this);
    if (prog.execWithTask(&task) != QDialog::Accepted)
    {
        CustomMessageBox::selectable(this, tr("Failed to upload screenshots!"),
                                     tr("Unknown error"), QMessageBox::Warning)
            ->exec();
    }
    else
    {
        auto link = u"https://imgur.com/a/%1"_s.arg(imgurAlbumPtr->id());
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
    auto selection = ui->listView->selectionModel()->selectedRows();
    if (selection.size() < 1)
    {
        return;
    }

    // You can only copy one image to the clipboard. In the case of multiple
    // selected files, only the first one gets copied.
    auto item = m_filterModel->mapToSource(selection[0]);
    auto info = m_model->fileInfo(item);
    QImage image(info.absoluteFilePath());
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
    auto selection = ui->listView->selectionModel()->selectedRows();
    if (selection.size() < 1)
    {
        // Don't do anything so we don't empty the users clipboard
        return;
    }

    QList<QUrl> urls;
    urls.reserve(selection.size());
    for (const auto& item : std::as_const(selection))
    {
        auto info = m_model->fileInfo(m_filterModel->mapToSource(item));
        urls.append(QUrl::fromLocalFile(info.absoluteFilePath()));
    }
    QMimeData* mimeData = new QMimeData();
    mimeData->setUrls(urls);
    QApplication::clipboard()->setMimeData(mimeData);
}

void ScreenshotsPage::on_actionDelete_triggered()
{
    QPointer<ScreenshotsPage> self(this);
    auto mbox = CustomMessageBox::selectable(
        this, tr("Are you sure?"),
        tr("This will delete all selected screenshots."), QMessageBox::Warning,
        QMessageBox::Yes | QMessageBox::No);

    if (mbox->exec() != QMessageBox::Yes || !self)
    {
        return;
    }

    auto selected = ui->listView->selectionModel()->selectedRows();
    for (const auto& item : std::as_const(selected))
    {
        auto sourceItem = m_filterModel->mapToSource(item);
        if (sourceItem.isValid())
        {
            m_model->remove(sourceItem);
        }
    }
}

void ScreenshotsPage::on_actionRename_triggered()
{
    auto selection = ui->listView->selectionModel()->selectedIndexes();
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
        QString path = QDir(m_folder).absolutePath();
        auto idx = m_model->setRootPath(path);
        if (idx.isValid())
        {
            ui->listView->setModel(m_filterModel);
            connect(ui->listView->selectionModel(),
                    &QItemSelectionModel::selectionChanged, this,
                    &ScreenshotsPage::onCurrentSelectionChanged,
                    Qt::UniqueConnection);
            onCurrentSelectionChanged();  // set initial button enable states
            ui->listView->setRootIndex(m_filterModel->mapFromSource(idx));
        }
        else
        {
            ui->listView->setModel(nullptr);
        }
    }
}

#include "ScreenshotsPage.moc"

#include "moc_ScreenshotsPage.cpp"
