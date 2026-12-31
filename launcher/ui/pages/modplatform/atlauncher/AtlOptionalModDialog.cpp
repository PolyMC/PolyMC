// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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
 *      Copyright 2021 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "AtlOptionalModDialog.h"
#include "Logging.h"
#include "ui_AtlOptionalModDialog.h"

#include <QInputDialog>
#include <QMessageBox>
#include <QColor>
#include <QDebug>
#include <QHeaderView>
#include <QLineEdit>
#include <QPushButton>
#include <utility>
#include "Application.h"

using namespace Qt::StringLiterals;

AtlOptionalModListModel::AtlOptionalModListModel(
    QWidget* parent, QString pack, QString safename,
    const ATLauncher::PackVersion& version,
    QVector<ATLauncher::VersionMod> mods)
    : QAbstractListModel(parent),
      m_pack_name(std::move(pack)),
      m_pack_safe_name(std::move(safename)),
      m_version(version),
      m_selection(std::move(mods))
{
}

AtlOptionalModListModel::~AtlOptionalModListModel()
{
    if (m_share_code_task && m_share_code_task->isRunning())
    {
        m_share_code_task->disconnect(this);
        m_share_code_task->abort();
    }
}

QVector<QString> AtlOptionalModListModel::getResult() const
{
    return m_selection.selectedMods();
}

int AtlOptionalModListModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : m_selection.mods().size();
}

int AtlOptionalModListModel::columnCount(const QModelIndex& parent) const
{
    // Enabled, Name, Description
    return parent.isValid() ? 0 : 3;
}

QVariant AtlOptionalModListModel::data(const QModelIndex& index, int role) const
{
    const auto& mods = m_selection.mods();
    if (!index.isValid() || index.row() < 0 || index.row() >= mods.size())
    {
        return {};
    }

    const int row = index.row();
    const auto& mod = mods.at(row);

    if (role == Qt::DisplayRole)
    {
        if (index.column() == NameColumn)
        {
            return mod.name;
        }
        if (index.column() == DescriptionColumn)
        {
            return mod.description;
        }
    }
    else if (role == Qt::ToolTipRole)
    {
        if (index.column() == DescriptionColumn)
        {
            return mod.description;
        }
    }
    else if (role == Qt::ForegroundRole)
    {
        if (!mod.colour.isEmpty() && m_version.colours.contains(mod.colour))
        {
            return QColor(u"#%1"_s.arg(m_version.colours[mod.colour]));
        }
    }
    else if (role == Qt::CheckStateRole)
    {
        if (index.column() == EnabledColumn)
        {
            return m_selection.isSelected(mod.name) ? Qt::Checked
                                                    : Qt::Unchecked;
        }
    }

    return {};
}

bool AtlOptionalModListModel::setData(const QModelIndex& index,
                                      const QVariant& value, int role)
{
    const auto& mods = m_selection.mods();
    if (!index.isValid() || index.column() != EnabledColumn ||
        index.row() < 0 || index.row() >= mods.size())
    {
        return false;
    }

    if (role == Qt::CheckStateRole)
    {
        const int row = index.row();
        const auto& mod = mods.at(row);
        const bool enable = value.toInt() == Qt::Checked;
        if (m_selection.isSelected(mod.name) != enable)
        {
            toggleMod(mod, row);
        }
        return true;
    }

    return false;
}

QVariant AtlOptionalModListModel::headerData(int section,
                                             Qt::Orientation orientation,
                                             int role) const
{
    if (role == Qt::DisplayRole && orientation == Qt::Horizontal)
    {
        switch (section)
        {
            case EnabledColumn:
                return QString();
            case NameColumn:
                return tr("Name");
            case DescriptionColumn:
                return tr("Description");
        }
    }

    return {};
}

Qt::ItemFlags AtlOptionalModListModel::flags(const QModelIndex& index) const
{
    auto flags = QAbstractListModel::flags(index);
    if (index.isValid() && index.column() == EnabledColumn)
    {
        flags |= Qt::ItemIsUserCheckable;
    }
    return flags;
}

void AtlOptionalModListModel::useShareCode(const QString& code)
{
    if (m_share_code_task && m_share_code_task->isRunning())
    {
        m_share_code_task->disconnect(this);
        m_share_code_task->abort();
    }
    m_share_code_task.reset(
        new ATLauncher::ShareCodeFetchTask(APPLICATION->network(), code));

    connect(m_share_code_task.get(), &Task::succeeded, this,
            &AtlOptionalModListModel::shareCodeSuccess);
    connect(m_share_code_task.get(), &Task::failed, this,
            &AtlOptionalModListModel::shareCodeFailure);

    m_share_code_task->start();
}

void AtlOptionalModListModel::shareCodeSuccess()
{
    if (!m_share_code_task)
    {
        return;
    }
    const ATLauncher::ShareCode share_code = m_share_code_task->shareCode();
    m_share_code_task.reset();

    const bool pack_matches =
        share_code.pack.compare(m_pack_name, Qt::CaseInsensitive) == 0 ||
        share_code.pack.compare(m_pack_safe_name, Qt::CaseInsensitive) == 0;
    if (!pack_matches || share_code.version != m_version.version)
    {
        Q_EMIT shareCodeFailed(
            tr("This share code is for %1 (%2), not %3 (%4).")
                .arg(share_code.pack, share_code.version, m_pack_name,
                     m_version.version));
        return;
    }

    m_selection.applyShareCode(share_code);

    if (!m_selection.mods().isEmpty())
    {
        Q_EMIT dataChanged(
            AtlOptionalModListModel::index(0, EnabledColumn),
            AtlOptionalModListModel::index(m_selection.mods().size() - 1,
                                           EnabledColumn),
            {Qt::CheckStateRole});
    }
}

void AtlOptionalModListModel::shareCodeFailure(const QString& reason)
{
    m_share_code_task.reset();
    qCWarning(lcModPlatform) << "ATLauncher share code failed:" << reason;
    Q_EMIT shareCodeFailed(reason);
}

void AtlOptionalModListModel::selectRecommended()
{
    m_selection.selectRecommended();

    if (!m_selection.mods().isEmpty())
    {
        Q_EMIT dataChanged(
            AtlOptionalModListModel::index(0, EnabledColumn),
            AtlOptionalModListModel::index(m_selection.mods().size() - 1,
                                           EnabledColumn),
            {Qt::CheckStateRole});
    }
}

void AtlOptionalModListModel::clearAll()
{
    m_selection.clearAll();

    if (!m_selection.mods().isEmpty())
    {
        Q_EMIT dataChanged(
            AtlOptionalModListModel::index(0, EnabledColumn),
            AtlOptionalModListModel::index(m_selection.mods().size() - 1,
                                           EnabledColumn),
            {Qt::CheckStateRole});
    }
}

void AtlOptionalModListModel::toggleMod(const ATLauncher::VersionMod& mod,
                                        int index)
{
    const bool enable = !m_selection.isSelected(mod.name);

    // If there is a warning for the mod, display that first (if we would be
    // enabling the mod)
    if (enable && !mod.warning.isEmpty() &&
        m_version.warnings.contains(mod.warning))
    {
        const QString message =
            u"%1<br><br>%2"_s
                .arg(m_version.warnings[mod.warning],
                     tr("Are you sure that you want to enable this mod?"));

        const auto result = QMessageBox::warning(
            qobject_cast<QWidget*>(this->parent()), tr("Warning"), message,
            QMessageBox::Yes | QMessageBox::No);
        if (result != QMessageBox::Yes)
        {
            return;
        }
    }

    setMod(index, enable);
}

void AtlOptionalModListModel::setMod(int index, bool enable, bool notify)
{
    QVector<int> changed_rows;
    m_selection.setMod(index, enable, notify ? &changed_rows : nullptr);
    if (notify)
    {
        for (const int row : changed_rows)
        {
            const QModelIndex cell =
                AtlOptionalModListModel::index(row, EnabledColumn);
            Q_EMIT dataChanged(cell, cell);
        }
    }
}

AtlOptionalModDialog::AtlOptionalModDialog(
    QWidget* parent, const QString& pack, const QString& safename,
    const ATLauncher::PackVersion& version,
    QVector<ATLauncher::VersionMod> mods)
    : QDialog(parent), ui(std::make_unique<Ui::AtlOptionalModDialog>())
{
    ui->setupUi(this);

    listModel = new AtlOptionalModListModel(this, pack, safename, version,
                                            std::move(mods));
    ui->treeView->setModel(listModel);

    ui->treeView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui->treeView->header()->setSectionResizeMode(
        AtlOptionalModListModel::NameColumn, QHeaderView::ResizeToContents);
    ui->treeView->header()->setSectionResizeMode(
        AtlOptionalModListModel::DescriptionColumn, QHeaderView::Stretch);

    connect(ui->shareCodeButton, &QPushButton::clicked, this,
            &AtlOptionalModDialog::useShareCode);
    connect(ui->selectRecommendedButton, &QPushButton::clicked, listModel,
            &AtlOptionalModListModel::selectRecommended);
    connect(ui->clearAllButton, &QPushButton::clicked, listModel,
            &AtlOptionalModListModel::clearAll);
    connect(ui->installButton, &QPushButton::clicked, this, &QDialog::close);
    connect(listModel, &AtlOptionalModListModel::shareCodeFailed, this,
            &AtlOptionalModDialog::onShareCodeFailed);
}

AtlOptionalModDialog::~AtlOptionalModDialog() = default;

void AtlOptionalModDialog::onShareCodeFailed(const QString& reason)
{
    QMessageBox::warning(
        this, tr("Share Code"),
        tr("Failed to load share code: %1").arg(reason));
}

void AtlOptionalModDialog::useShareCode()
{
    bool ok = false;
    const QString share_code =
        QInputDialog::getText(this, tr("Select a share code"),
                              tr("Share code:"), QLineEdit::Normal, u""_s, &ok);

    if (!ok)
    {
        // If the user cancels the dialog, we don't need to show any error
        // dialogs.
        return;
    }

    if (share_code.isEmpty())
    {
        QMessageBox box;
        box.setIcon(QMessageBox::Warning);
        box.setText(tr("No share code specified!"));
        box.exec();
        return;
    }

    listModel->useShareCode(share_code);
}

#include "moc_AtlOptionalModDialog.cpp"
