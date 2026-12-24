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
#include "ui_ExportInstanceDialog.h"
#include "minecraft/MinecraftInstance.h"
#include <MMCZip.h>
#include <QFileDialog>
#include <QFuture>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QFileSystemModel>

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
#include "BuildConfig.h"
#include "minecraft/Component.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "modplatform/ModpackExportTask.h"
#include "ui/dialogs/ModpackExportReviewDialog.h"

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

    const SeparatorPrefixTree<u'/'>& blockedPaths() const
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
    SeparatorPrefixTree<u'/'> blocked;
};

ExportInstanceDialog::ExportInstanceDialog(InstancePtr instance,
                                           QWidget* parent)
    : QDialog(parent), ui(new Ui::ExportInstanceDialog), m_instance(instance)
{
    ui->setupUi(this);
    auto* model = new QFileSystemModel(this);
    proxyModel = new PackIgnoreProxy(m_instance, this);
    loadPackIgnore();
    proxyModel->setSourceModel(model);
    const QString root = instance->instanceRoot();
    ui->treeView->setModel(proxyModel);
    ui->treeView->setRootIndex(proxyModel->mapFromSource(model->index(root)));
    ui->treeView->sortByColumn(0, Qt::AscendingOrder);

    connect(proxyModel, &QAbstractItemModel::rowsInserted, this,
            &ExportInstanceDialog::rowsInserted);

    model->setFilter(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::AllDirs |
                     QDir::Hidden);
    model->setRootPath(root);
    auto* header_view = ui->treeView->header();
    header_view->setSectionResizeMode(QHeaderView::ResizeToContents);
    header_view->setSectionResizeMode(0, QHeaderView::Stretch);

    // Only the modpack formats have item data
    ui->formatComboBox->addItem(
        tr("%1 instance (.zip)").arg(BuildConfig.LAUNCHER_DISPLAYNAME));
    {
        ui->formatComboBox->addItem(
            tr("Modrinth modpack (.mrpack)"),
            static_cast<int>(ModpackExport::Format::Modrinth));
        // Files can't be looked up on CurseForge without an API key
        if (APPLICATION->capabilities() & Application::SupportsFlame)
        {
            ui->formatComboBox->addItem(
                tr("CurseForge modpack (.zip)"),
                static_cast<int>(ModpackExport::Format::CurseForge));
        }
    }
    connect(ui->formatComboBox, &QComboBox::currentIndexChanged, this,
            &ExportInstanceDialog::formatChanged);

    const auto pack_version = m_instance->getManagedPackVersionName();
    ui->nameEdit->setText(m_instance->name());
    ui->versionEdit->setText(pack_version.isEmpty() ? u"1.0.0"_s : pack_version);
    formatChanged();
}

void ExportInstanceDialog::formatChanged()
{
    const auto format = ui->formatComboBox->currentData();
    const bool is_modpack = format.isValid();
    const bool is_modrinth =
        is_modpack &&
        format.toInt() == static_cast<int>(ModpackExport::Format::Modrinth);

    const std::pair<QWidget*, bool> fields[] = {
        {ui->nameEdit, is_modpack},
        {ui->versionEdit, is_modpack},
        {ui->authorEdit, is_modpack && !is_modrinth},
        {ui->summaryEdit, is_modrinth}};
    for (const auto& [field, visible] : fields)
    {
        field->setVisible(visible);
        ui->formLayout->labelForField(field)->setVisible(visible);
    }

    ui->disabledCheckBox->setVisible(is_modpack);

    // Full exports and modpacks each remember their own selection
    if (is_modpack != m_is_modpack)
    {
        savePackIgnore();
        m_is_modpack = is_modpack;
        loadPackIgnore();
    }

    // Modpacks only contain files from the game folder
    auto root = m_instance->instanceRoot();
    if (is_modpack && QFileInfo::exists(m_instance->gameRoot()))
    {
        root = m_instance->gameRoot();
    }
    auto model = qobject_cast<QFileSystemModel*>(proxyModel->sourceModel());
    ui->treeView->setRootIndex(proxyModel->mapFromSource(model->index(root)));
}

ExportInstanceDialog::~ExportInstanceDialog()
{
    delete ui;
}

/// Save icon to instance's folder is needed
namespace
{
int areaOf(QSize size)
{
    return size.width() * size.height();
}

bool exportInstanceFiles(const QString& root, const QString& output,
                         const QStringList& blocked,
                         std::shared_ptr<TransferProgress> progress)
{
    QFileInfoList all_files;
    if (!MMCZip::collectFileListRecursively(root, QString(), &all_files))
    {
        return false;
    }

    const SeparatorPrefixTree<u'/'> blocked_tree(blocked);
    const QDir root_dir(root);
    QFileInfoList files;
    files.reserve(all_files.size());
    for (const auto& file : std::as_const(all_files))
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
        connect(&m_watcher, &QFutureWatcher<bool>::finished, this,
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
        if (m_future.result())
        {
            emitSucceeded();
        }
        else
        {
            emitFailed(tr("Unable to export instance"));
        }
    }

private:
    QString m_instanceName;
    QString m_instanceRoot;
    QString m_outputPath;
    QStringList m_blockedPaths;
    QFuture<bool> m_future;
    QFutureWatcher<bool> m_watcher;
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

namespace
{
bool reviewModpack(ModpackExport::Format format,
                   const QList<ModpackExport::ReviewEntry>& entries,
                   QWidget* parent)
{
    ModpackExportReviewDialog review(
        format == ModpackExport::Format::Modrinth ? u"Modrinth"_s
                                                  : u"CurseForge"_s,
        entries, parent);
    return review.exec() == QDialog::Accepted;
}
}  // namespace

bool ExportInstanceDialog::doModpackExport()
{
    const auto& instance = m_instance;

    ModpackExport::Options options;
    options.format = static_cast<ModpackExport::Format>(
        ui->formatComboBox->currentData().toInt());
    options.name = ui->nameEdit->text().trimmed();
    options.version = ui->versionEdit->text().trimmed();
    options.author = ui->authorEdit->text().trimmed();
    options.summary = ui->summaryEdit->text().trimmed();
    if (options.name.isEmpty() || options.version.isEmpty())
    {
        QMessageBox::warning(this, tr("Error"),
                             tr("The modpack needs a name and a version."));
        return false;
    }

    const bool is_modrinth = options.format == ModpackExport::Format::Modrinth;
    const QString suffix = is_modrinth ? u"mrpack"_s : u"zip"_s;
    const auto file_name = FS::removeInvalidFilenameChars(
        u"%1-%2.%3"_s.arg(options.name, options.version, suffix));
    QFileDialog file_dialog(this, tr("Export %1").arg(m_instance->name()),
                            FS::pathCombine(QDir::homePath(), file_name),
                            is_modrinth ? tr("Modrinth modpack (*.mrpack)")
                                        : tr("CurseForge modpack (*.zip)"));
    file_dialog.setAcceptMode(QFileDialog::AcceptSave);
    file_dialog.setDefaultSuffix(suffix);
    if (file_dialog.exec() != QDialog::Accepted ||
        file_dialog.selectedFiles().isEmpty())
    {
        return false;
    }
    options.outputPath = file_dialog.selectedFiles().first();

    options.instanceRoot = instance->instanceRoot();
    options.gameRoot = instance->gameRoot();
    options.blockedPaths = proxyModel->blockedPaths().toStringList();
    options.includeDisabled = ui->disabledCheckBox->isChecked();

    auto profile = instance->getPackProfile();
    if (profile->rowCount() == 0)
    {
        // The components are only loaded once something needs them
        profile->reload(Net::Mode::Offline);
    }
    const QHash<QString, QString*> versions{
        {u"net.minecraft"_s, &options.minecraftVersion},
        {u"net.minecraftforge"_s, &options.forgeVersion},
        {u"net.neoforged.neoforge"_s, &options.neoforgeVersion},
        {u"net.fabricmc.fabric-loader"_s, &options.fabricVersion},
        {u"org.quiltmc.quilt-loader"_s, &options.quiltVersion}};
    QStringList unsupported;
    for (int i = 0; i < profile->rowCount(); i++)
    {
        auto component = profile->getComponent(i);
        if (!component->isEnabled())
        {
            continue;
        }
        if (auto version = versions.value(component->getID()))
        {
            // The cached version is empty until the metadata was loaded once
            *version = component->getVersion();
            if (version->isEmpty())
            {
                *version = component->m_version;
            }
        }
        else if (!component->m_dependencyOnly)
        {
            const auto name = component->getName();
            unsupported.append(name.isEmpty() ? component->getID() : name);
        }
    }

    ModpackExportTask task(options);
    ProgressDialog progress(this);
    progress.setWindowTitle(tr("Exporting %1").arg(m_instance->name()));
    progress.setSkipButton(true, tr("Abort"));
    task.setReviewFunction(
&reviewModpack, &progress);
    if (progress.execWithTask(&task) != QDialog::Accepted)
    {
        if (task.getState() != Task::State::AbortedByUser)
        {
            QMessageBox::warning(this, tr("Error"), task.failReason());
        }
        return false;
    }

    if (!unsupported.isEmpty())
    {
        QMessageBox::information(
            this, tr("Modpack exported"),
            tr("The modpack format doesn't support these components of the "
               "instance, so they were left out: %1")
                .arg(unsupported.join(u", "_s)));
    }
    return true;
}

bool ExportInstanceDialog::doExport()
{
    if (ui->formatComboBox->currentData().isValid())
    {
        return doModpackExport();
    }

    const QString name = FS::removeInvalidFilenameChars(m_instance->name());

    const QString output = QFileDialog::getSaveFileName(
        this, tr("Export %1").arg(m_instance->name()),
        FS::pathCombine(QDir::homePath(), name + u".zip"_s), u"Zip (*.zip)"_s);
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
            ui->treeView->expand(node);
        }
    }
}

QString ExportInstanceDialog::ignoreFileName() const
{
    return FS::pathCombine(m_instance->instanceRoot(),
                           m_is_modpack ? u".modpackignore"_s : u".packignore"_s);
}

void ExportInstanceDialog::loadPackIgnore()
{
    const QString filename = ignoreFileName();
    QFile ignore_file(filename);
    if (!ignore_file.open(QIODevice::ReadOnly))
    {
        QStringList blocked;
        if (m_is_modpack)
        {
            const auto game_folder =
                QDir(m_instance->instanceRoot())
                    .relativeFilePath(m_instance->gameRoot());
            for (const auto& path : ModpackExport::defaultBlockedPaths())
            {
                blocked.append(FS::pathCombine(game_folder, path));
            }
        }
        proxyModel->setBlockedPaths(blocked);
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
