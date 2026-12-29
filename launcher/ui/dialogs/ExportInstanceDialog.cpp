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

#include "ExportInstanceDialog.h"
#include "Logging.h"
#include "minecraft/MinecraftInstance.h"
#include <MMCZip.h>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFuture>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QFileSystemModel>
#include <QTreeView>
#include <QVBoxLayout>

#include <QSortFilterProxyModel>
#include <QDebug>
#include <QStack>
#include <QAbstractItemModel>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHeaderView>
#include <QSize>
#include <QStringList>
#include <QThreadPool>
#include <QVariant>
#include <QtConcurrentRun>
#include <utility>
#include "MMCStrings.h"
#include "ProgressDialog.h"
#include "SeparatorPrefixTree.h"
#include "Application.h"
#include "tasks/Task.h"
#include "tasks/TransferProgress.h"
#include <icons/IconList.h>
#include <FileSystem.h>

using namespace Qt::StringLiterals;

class PackIgnoreProxy : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    PackIgnoreProxy(InstancePtr instance, QObject* parent)
        : QSortFilterProxyModel(parent), m_instance(std::move(instance))
    {
    }
    // NOTE: Sadly, we have to do sorting ourselves.
    bool lessThan(const QModelIndex& left,
                  const QModelIndex& right) const override
    {
        const auto* fsm = qobject_cast<QFileSystemModel*>(sourceModel());
        if (!fsm)
        {
            return QSortFilterProxyModel::lessThan(left, right);
        }
        const bool ascending = sortOrder() == Qt::AscendingOrder;

        const QFileInfo left_file_info = fsm->fileInfo(left);
        const QFileInfo right_file_info = fsm->fileInfo(right);

        if (!left_file_info.isDir() && right_file_info.isDir())
        {
            return !ascending;
        }
        if (left_file_info.isDir() && !right_file_info.isDir())
        {
            return ascending;
        }

        // sort and proxy model breaks the original model...
        if (sortColumn() == 0)
        {
            return Strings::naturalCompare(left_file_info.fileName(),
                                           right_file_info.fileName(),
                                           Qt::CaseInsensitive) < 0;
        }
        if (sortColumn() == 1)
        {
            const auto left_size = left_file_info.size();
            const auto right_size = right_file_info.size();
            if ((left_size == right_size) ||
                (left_file_info.isDir() && right_file_info.isDir()))
            {
                return Strings::naturalCompare(left_file_info.fileName(),
                                               right_file_info.fileName(),
                                               Qt::CaseInsensitive) < 0
                           ? ascending
                           : !ascending;
            }
            return left_size < right_size;
        }
        return QSortFilterProxyModel::lessThan(left, right);
    }

    Qt::ItemFlags flags(const QModelIndex& index) const override
    {
        if (!index.isValid())
        {
            return Qt::NoItemFlags;
        }

        const QModelIndex source_index = mapToSource(index);
        Qt::ItemFlags item_flags = source_index.flags();
        if (index.column() == 0)
        {
            item_flags |= Qt::ItemIsUserCheckable;
            if (source_index.model()->hasChildren(source_index))
            {
                item_flags |= Qt::ItemIsAutoTristate;
            }
        }

        return item_flags;
    }

    QVariant data(const QModelIndex& index,
                  int role = Qt::DisplayRole) const override
    {
        const QModelIndex source_index = mapToSource(index);

        if (index.column() == 0 && role == Qt::CheckStateRole)
        {
            const auto* fsm = qobject_cast<QFileSystemModel*>(sourceModel());
            if (!fsm)
            {
                return {};
            }
            const QString blocked_path = relPath(fsm->filePath(source_index));
            const QString cover = blocked.cover(blocked_path);
            if (!cover.isNull())
            {
                return QVariant(Qt::Unchecked);
            }
            else if (blocked.exists(blocked_path))
            {
                return QVariant(Qt::PartiallyChecked);
            }
            else
            {
                return QVariant(Qt::Checked);
            }
        }

        return source_index.data(role);
    }

    bool setData(const QModelIndex& index, const QVariant& value,
                 int role = Qt::EditRole) override
    {
        if (index.column() == 0 && role == Qt::CheckStateRole)
        {
            const auto state = static_cast<Qt::CheckState>(value.toInt());
            return setFilterState(index, state);
        }

        if (!sourceModel())
        {
            return false;
        }
        const QModelIndex source_index = mapToSource(index);
        return QSortFilterProxyModel::sourceModel()->setData(source_index,
                                                             value, role);
    }

    QString relPath(const QString& path) const
    {
        QString prefix = QDir().absoluteFilePath(m_instance->instanceRoot());
        prefix += u'/';
        if (!path.startsWith(prefix))
        {
            return QString();
        }
        return path.mid(prefix.size());
    }

    bool setFilterState(const QModelIndex& index, Qt::CheckState state)
    {
        const auto* fsm = qobject_cast<QFileSystemModel*>(sourceModel());

        if (!fsm)
        {
            return false;
        }

        const QModelIndex source_index = mapToSource(index);
        const QString blocked_path = relPath(fsm->filePath(source_index));
        bool changed = false;
        if (state == Qt::Unchecked)
        {
            // blocking a path
            auto& node = blocked.insert(blocked_path);
            // get rid of all blocked nodes below
            node.clear();
            changed = true;
        }
        else if (state == Qt::Checked || state == Qt::PartiallyChecked)
        {
            if (!blocked.remove(blocked_path))
            {
                const QString cover = blocked.cover(blocked_path);
                if (!cover.isNull())
                {
                    qCDebug(lcLauncher) << "Blocked by cover" << cover;
                    // uncover
                    blocked.remove(cover);
                    // block all contents, except for any cover
                    const QModelIndex root_index = fsm->index(
                        FS::pathCombine(m_instance->instanceRoot(), cover));
                    QModelIndex doing = root_index;
                    int row = 0;
                    QStack<QModelIndex> todo;
                    while (true)
                    {
                        const QModelIndex node = fsm->index(row, 0, doing);
                        if (!node.isValid())
                        {
                            if (todo.isEmpty())
                            {
                                break;
                            }
                            else
                            {
                                doing = todo.pop();
                                row = 0;
                                continue;
                            }
                        }
                        const QString relative_path =
                            relPath(fsm->filePath(node));
                        if (!relative_path.isEmpty())
                        {
                            if (relative_path == blocked_path)
                            {
                                // reached the target path; leave it and its
                                // descendants unblocked
                            }
                            else if (blocked_path.startsWith(relative_path +
                                                             u'/'))
                            {
                                // continue processing cover later
                                todo.push(node);
                            }
                            else
                            {
                                // or just block this one.
                                blocked.insert(relative_path);
                            }
                        }
                        row++;
                    }
                }
            }
            changed = true;
        }
        if (changed)
        {
            // update the thing
            Q_EMIT dataChanged(index, index, {Qt::CheckStateRole});
            // update everything above index
            QModelIndex up = index.parent();
            while (up.isValid())
            {
                Q_EMIT dataChanged(up, up, {Qt::CheckStateRole});
                up = up.parent();
            }
            // and everything below the index
            QModelIndex doing = index;
            int row = 0;
            QStack<QModelIndex> todo;
            while (true)
            {
                const QModelIndex node = this->index(row, 0, doing);
                if (!node.isValid())
                {
                    if (todo.isEmpty())
                    {
                        break;
                    }
                    else
                    {
                        doing = todo.pop();
                        row = 0;
                        continue;
                    }
                }
                Q_EMIT dataChanged(node, node, {Qt::CheckStateRole});
                todo.push(node);
                row++;
            }
            // siblings and unrelated nodes are ignored
        }
        return true;
    }

    bool shouldExpand(const QModelIndex& index) const
    {
        const QModelIndex source_index = mapToSource(index);
        const auto* fsm = qobject_cast<QFileSystemModel*>(sourceModel());
        if (!fsm)
        {
            return false;
        }
        const QString blocked_path = relPath(fsm->filePath(source_index));
        const auto* found = blocked.find(blocked_path);
        if (found)
        {
            return !found->leaf();
        }
        return false;
    }

    void setBlockedPaths(const QStringList& paths)
    {
        beginResetModel();
        blocked.clear();
        blocked.insert(paths);
        endResetModel();
    }

    const SeparatorPrefixTree<'/'>& blockedPaths() const
    {
        return blocked;
    }

protected:
    bool filterAcceptsColumn(int column,
                             const QModelIndex& /*parent*/) const override
    {
        // adjust the columns you want to filter out here
        // return false for those that will be hidden
        if (column == 2 || column == 3)
        {
            return false;
        }

        return true;
    }

private:
    InstancePtr m_instance;
    SeparatorPrefixTree<'/'> blocked;
};

ExportInstanceDialog::ExportInstanceDialog(InstancePtr instance,
                                           QWidget* parent)
    : QDialog(parent), m_instance(instance)
{
    setWindowTitle(tr("Export Instance"));
    resize(720, 625);

    auto* layout = new QVBoxLayout(this);
    m_tree_view = new QTreeView(this);
    m_tree_view->setAccessibleName(tr("Instance files"));
    m_tree_view->setAlternatingRowColors(true);
    m_tree_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree_view->setSortingEnabled(true);
    m_tree_view->header()->setStretchLastSection(false);
    layout->addWidget(m_tree_view);

    auto* button_box = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, Qt::Horizontal, this);
    connect(button_box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(button_box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(button_box);

    auto* model = new QFileSystemModel(this);
    proxyModel = new PackIgnoreProxy(m_instance, this);
    loadPackIgnore();
    proxyModel->setSourceModel(model);
    const QString root = instance->instanceRoot();
    m_tree_view->setModel(proxyModel);
    m_tree_view->setRootIndex(proxyModel->mapFromSource(model->index(root)));
    m_tree_view->sortByColumn(0, Qt::AscendingOrder);

    connect(proxyModel, &QAbstractItemModel::rowsInserted, this,
            &ExportInstanceDialog::rowsInserted);

    model->setFilter(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::AllDirs |
                     QDir::Hidden);
    model->setRootPath(root);
    auto* header_view = m_tree_view->header();
    header_view->setSectionResizeMode(QHeaderView::ResizeToContents);
    header_view->setSectionResizeMode(0, QHeaderView::Stretch);
}

/// Save icon to instance's folder is needed
namespace
{
int areaOf(QSize size)
{
    return size.width() * size.height();
}

Result<> exportInstanceFiles(const QString& root, const QString& output,
                             const QStringList& blocked,
                             std::shared_ptr<TransferProgress> progress)
{
    auto all_files_res = MMCZip::collectFileListRecursively(root);
    if (!all_files_res)
    {
        return Unexpected(std::move(all_files_res).error());
    }
    const QFileInfoList& all_files = all_files_res.value();

    const SeparatorPrefixTree<'/'> blocked_tree(blocked);
    const QDir root_dir(root);
    QFileInfoList files;
    files.reserve(all_files.size());
    for (const auto& file : all_files)
    {
        if (!blocked_tree.covers(
                root_dir.relativeFilePath(file.absoluteFilePath())))
        {
            files.append(file);
        }
    }

    return MMCZip::compressDirFiles(output, root, files, std::move(progress));
}
}  // namespace

class ExportInstanceTask : public Task
{
    Q_OBJECT

public:
    ExportInstanceTask(QString name, QString root, QString output,
                       QStringList blocked, QObject* parent = nullptr)
        : Task(parent),
          m_instanceName(std::move(name)),
          m_instanceRoot(std::move(root)),
          m_outputPath(std::move(output)),
          m_blockedPaths(std::move(blocked)),
          m_progress_reporter(this, this)
    {
        connect(&m_watcher, &QFutureWatcher<Result<>>::finished, this,
                &ExportInstanceTask::exportFinished);
    }

    ~ExportInstanceTask() override
    {
        m_progress_reporter.stop();
        if (m_future.isRunning())
        {
            m_future.waitForFinished();
        }
    }

protected:
    void executeTask() override
    {
        setStatus(tr("Exporting instance"));
        setProgress(0, 0);
        auto progress = std::make_shared<TransferProgress>();
        m_progress_reporter.start(progress, tr("Exporting instance"));
        m_future = QtConcurrent::run(
            QThreadPool::globalInstance(), &exportInstanceFiles, m_instanceRoot,
            m_outputPath, m_blockedPaths, std::move(progress));
        m_watcher.setFuture(m_future);
    }

private Q_SLOTS:
    void exportFinished()
    {
        m_progress_reporter.stop();
        if (const auto res = m_future.result(); res)
        {
            emitSucceeded();
        }
        else
        {
            emitFailed(tr("Unable to export instance: %1").arg(res.error()));
        }
    }

private:
    QString m_instanceName;
    QString m_instanceRoot;
    QString m_outputPath;
    QStringList m_blockedPaths;
    QFuture<Result<>> m_future;
    QFutureWatcher<Result<>> m_watcher;
    TransferProgressReporter m_progress_reporter;
};

void SaveIcon(InstancePtr instance)
{
    const QString icon_key = instance->iconKey();
    auto* icon_list = APPLICATION->icons();
    auto* mmc_icon = icon_list->icon(icon_key);
    if (!mmc_icon || mmc_icon->isBuiltIn())
    {
        return;
    }
    const QString path = mmc_icon->getFilePath();
    if (!path.isNull())
    {
        const QFileInfo input_info(path);
        FS::copy(
            path,
            FS::pathCombine(instance->instanceRoot(), input_info.fileName()))
            .run();
        return;
    }
    auto& image = mmc_icon->m_images[mmc_icon->type()];
    const auto& icon = image.icon;
    const auto sizes = icon.availableSizes();
    if (sizes.isEmpty())
    {
        return;
    }
    QSize largest = sizes[0];
    // find variant with largest area
    for (const auto& size : sizes)
    {
        if (areaOf(largest) < areaOf(size))
        {
            largest = size;
        }
    }
    const auto pixmap = icon.pixmap(largest);
    pixmap.save(FS::pathCombine(instance->instanceRoot(), icon_key + u".png"_s));
}

bool ExportInstanceDialog::doExport()
{
    const QString name = FS::removeInvalidFilenameChars(m_instance->name());

    const QString output = QFileDialog::getSaveFileName(
        this, tr("Export %1").arg(m_instance->name()),
        FS::pathCombine(QDir::homePath(), name + u".zip"_s),
        tr("Zip archive (*.zip)"));
    if (output.isEmpty())
    {
        return false;
    }

    SaveIcon(m_instance);

    ExportInstanceTask export_task(m_instance->name(),
                                   m_instance->instanceRoot(), output,
                                   proxyModel->blockedPaths().toStringList());
    ProgressDialog progress(this);
    progress.setWindowTitle(tr("Exporting %1").arg(m_instance->name()));
    if (progress.execWithTask(&export_task) != QDialog::Accepted)
    {
        const QString reason = export_task.failReason().isEmpty()
                                   ? tr("Unable to export instance")
                                   : export_task.failReason();
        QMessageBox::warning(this, tr("Error"), reason);
        return false;
    }
    return true;
}

void ExportInstanceDialog::done(int result)
{
    savePackIgnore();
    if (result == QDialog::Accepted)
    {
        if (doExport())
        {
            QDialog::done(QDialog::Accepted);
        }
        return;
    }
    QDialog::done(result);
}

void ExportInstanceDialog::rowsInserted(QModelIndex parent, int top, int bottom)
{
    // bottom is inclusive
    for (int i = top; i <= bottom; i++)
    {
        const QModelIndex node = proxyModel->index(i, 0, parent);
        if (proxyModel->shouldExpand(node))
        {
            const QModelIndex parent_node = node.parent();
            if (!parent_node.isValid())
            {
                continue;
            }
            m_tree_view->expand(node);
        }
    }
}

QString ExportInstanceDialog::ignoreFileName() const
{
    return FS::pathCombine(m_instance->instanceRoot(), u".packignore"_s);
}

void ExportInstanceDialog::loadPackIgnore()
{
    const QString filename = ignoreFileName();
    QFile ignore_file(filename);
    if (!ignore_file.open(QIODevice::ReadOnly))
    {
        return;
    }
    const QByteArray ignore_data = ignore_file.readAll();
    QString content = QString::fromUtf8(ignore_data);
    // The file may have been edited on Windows, don't leave a '\r' at the end
    // of every path
    content.remove(u'\r');

    proxyModel->setBlockedPaths(content.split(u'\n', Qt::SkipEmptyParts));
}

void ExportInstanceDialog::savePackIgnore()
{
    const QByteArray ignore_data =
        proxyModel->blockedPaths().toStringList().join(u'\n').toUtf8();
    const QString filename = ignoreFileName();
    if (const auto res = FS::write(filename, ignore_data); !res)
    {
        qCWarning(lcLauncher) << res.error();
    }
}

#include "ExportInstanceDialog.moc"

#include "moc_ExportInstanceDialog.cpp"
