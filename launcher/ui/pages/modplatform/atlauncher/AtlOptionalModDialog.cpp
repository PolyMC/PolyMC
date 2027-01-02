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
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLineEdit>
#include <QPushButton>
#include <QUrl>
#include <utility>
#include "BuildConfig.h"
#include "Json.h"
#include "modplatform/atlauncher/ATLShareCode.h"
#include "net/Request.h"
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
      m_mods(std::move(mods))
{
    // fill mod index
    for (int i = 0; i < m_mods.size(); i++)
    {
        const auto& mod = m_mods.at(i);
        m_index[mod.name] = i;
        m_selection[mod.name] = false;
    }

    // set initial state
    for (int i = 0; i < m_mods.size(); i++)
    {
        const auto& mod = m_mods.at(i);
        if (mod.selected)
        {
            setMod(mod, i, true, false);
        }
    }
}

AtlOptionalModListModel::~AtlOptionalModListModel()
{
    if (m_jobPtr && m_jobPtr->isRunning())
    {
        m_jobPtr->disconnect(this);
        m_jobPtr->abort();
    }
}

QVector<QString> AtlOptionalModListModel::getResult() const
{
    QVector<QString> result;

    for (const auto& mod : std::as_const(m_mods))
    {
        if (m_selection.value(mod.name))
        {
            result.push_back(mod.name);
        }
    }

    return result;
}

int AtlOptionalModListModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : m_mods.size();
}

int AtlOptionalModListModel::columnCount(const QModelIndex& parent) const
{
    // Enabled, Name, Description
    return parent.isValid() ? 0 : 3;
}

QVariant AtlOptionalModListModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_mods.size())
    {
        return {};
    }

    const int row = index.row();
    const auto& mod = m_mods.at(row);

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
            return m_selection[mod.name] ? Qt::Checked : Qt::Unchecked;
        }
    }

    return {};
}

bool AtlOptionalModListModel::setData(const QModelIndex& index,
                                      const QVariant& value, int role)
{
    if (!index.isValid() || index.column() != EnabledColumn ||
        index.row() < 0 || index.row() >= m_mods.size())
    {
        return false;
    }

    if (role == Qt::CheckStateRole)
    {
        const int row = index.row();
        const auto& mod = m_mods.at(row);
        const bool enable = value.toInt() == Qt::Checked;
        if (m_selection[mod.name] != enable)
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
    if (m_jobPtr && m_jobPtr->isRunning())
    {
        m_jobPtr->disconnect(this);
        m_jobPtr->abort();
    }
    m_jobPtr.reset(new NetJob(u"Atl::Request"_s, APPLICATION->network()));
    const QString url =
        QString::fromUtf8(BuildConfig.ATL_API_BASE_URL) + u"share-codes/"_s +
        QString::fromUtf8(QUrl::toPercentEncoding(code.trimmed()));
    m_jobPtr->addNetAction(Net::Request::makeByteArray(QUrl(url)));

    connect(m_jobPtr.get(), &NetJob::succeeded, this,
            &AtlOptionalModListModel::shareCodeSuccess);
    connect(m_jobPtr.get(), &NetJob::failed, this,
            &AtlOptionalModListModel::shareCodeFailure);

    m_jobPtr->start();
}

void AtlOptionalModListModel::shareCodeSuccess()
{
    auto job = std::move(m_jobPtr);
    const QByteArray response = job->takeResponse();
    job.reset();

    auto doc_res = Json::requireDocument(response, u"ATLauncher share code"_s);
    if (!doc_res)
    {
        qCWarning(lcModPlatform)
            << "Error while parsing JSON response from ATL:" << doc_res.error();
        qCWarning(lcModPlatform) << response;
        Q_EMIT shareCodeFailed(doc_res.error());
        return;
    }
    auto object_res =
        Json::requireObject(doc_res.value(), u"ATLauncher share code"_s);
    if (!object_res)
    {
        qCWarning(lcModPlatform)
            << "Error while reading response from ATLauncher:"
            << object_res.error();
        Q_EMIT shareCodeFailed(object_res.error());
        return;
    }

    auto share_code_res = ATLauncher::loadShareCode(object_res.value());
    if (!share_code_res)
    {
        qCDebug(lcModPlatform) << QString::fromUtf8(response);
        qCWarning(lcModPlatform)
            << "Error while reading share code from ATLauncher:"
            << share_code_res.error();
        Q_EMIT shareCodeFailed(share_code_res.error());
        return;
    }
    const auto share_code = std::move(share_code_res).value();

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

    // Clear the current selection
    for (const auto& mod : std::as_const(m_mods))
    {
        m_selection[mod.name] = false;
    }
    m_dependants.clear();

    // Make the selections, as per the share code.
    for (const auto& mod : std::as_const(share_code.mods))
    {
        if (mod.selected && m_index.contains(mod.name))
        {
            const int index = m_index[mod.name];
            setMod(m_mods.at(index), index, true, false);
        }
    }

    if (!m_mods.isEmpty())
    {
        Q_EMIT dataChanged(
            AtlOptionalModListModel::index(0, EnabledColumn),
            AtlOptionalModListModel::index(m_mods.size() - 1, EnabledColumn),
            {Qt::CheckStateRole});
    }
}

void AtlOptionalModListModel::shareCodeFailure(const QString& reason)
{
    m_jobPtr.reset();
    Q_EMIT shareCodeFailed(reason);
}

void AtlOptionalModListModel::selectRecommended()
{
    for (const auto& mod : std::as_const(m_mods))
    {
        m_selection[mod.name] = false;
    }
    m_dependants.clear();

    for (int i = 0; i < m_mods.size(); i++)
    {
        const auto& mod = m_mods.at(i);
        if (mod.recommended)
        {
            setMod(mod, i, true, false);
        }
    }

    if (!m_mods.isEmpty())
    {
        Q_EMIT dataChanged(
            AtlOptionalModListModel::index(0, EnabledColumn),
            AtlOptionalModListModel::index(m_mods.size() - 1, EnabledColumn),
            {Qt::CheckStateRole});
    }
}

void AtlOptionalModListModel::clearAll()
{
    for (const auto& mod : std::as_const(m_mods))
    {
        m_selection[mod.name] = false;
    }
    m_dependants.clear();

    if (!m_mods.isEmpty())
    {
        Q_EMIT dataChanged(
            AtlOptionalModListModel::index(0, EnabledColumn),
            AtlOptionalModListModel::index(m_mods.size() - 1, EnabledColumn),
            {Qt::CheckStateRole});
    }
}

void AtlOptionalModListModel::toggleMod(const ATLauncher::VersionMod& mod,
                                        int index)
{
    const bool enable = !m_selection[mod.name];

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

    setMod(mod, index, enable);
}

void AtlOptionalModListModel::setMod(const ATLauncher::VersionMod& mod,
                                     int index, bool enable, bool notify)
{
    if (m_selection[mod.name] == enable)
    {
        return;
    }

    m_selection[mod.name] = enable;

    // disable other mods in the group, if applicable
    if (enable && !mod.group.isEmpty())
    {
        for (int i = 0; i < m_mods.size(); i++)
        {
            if (index == i)
            {
                continue;
            }
            const auto& other = m_mods.at(i);

            if (mod.group == other.group)
            {
                setMod(other, i, false, notify);
            }
        }
    }

    for (const auto& dependency_name : std::as_const(mod.depends))
    {
        // Only optional mods are in this list, a dependency on a required mod
        // isn't ours to change. operator[] would make that row 0 instead.
        if (!m_index.contains(dependency_name))
        {
            continue;
        }
        const int dependency_index = m_index[dependency_name];
        const auto& dependency_mod = m_mods.at(dependency_index);

        // enable/disable dependencies
        if (enable)
        {
            setMod(dependency_mod, dependency_index, true, notify);
        }

        // if the dependency is 'effectively hidden', then track which mods
        // depend on it - so we can efficiently disable it when no more
        // dependents depend on it. (a reference, so the changes below are
        // actually kept)
        auto& dependants = m_dependants[dependency_name];

        if (enable)
        {
            dependants.append(mod.name);
        }
        else
        {
            dependants.removeAll(mod.name);

            // if there are no longer any dependents, let's disable the mod
            if (dependency_mod.effectively_hidden && dependants.isEmpty())
            {
                setMod(dependency_mod, dependency_index, false, notify);
            }
        }
    }

    // disable mods that depend on this one, if disabling
    if (!enable)
    {
        // A copy on purpose: disabling the dependants removes them from this
        // list while we loop over it
        const auto dependants = m_dependants.value(mod.name);
        for (const auto& dependant_name : dependants)
        {
            if (!m_index.contains(dependant_name))
            {
                continue;
            }
            const int dependant_index = m_index[dependant_name];
            const auto& dependant_mod = m_mods.at(dependant_index);

            setMod(dependant_mod, dependant_index, false, notify);
        }
    }

    if (notify)
    {
        Q_EMIT dataChanged(AtlOptionalModListModel::index(index, EnabledColumn),
                         AtlOptionalModListModel::index(index, EnabledColumn));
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
