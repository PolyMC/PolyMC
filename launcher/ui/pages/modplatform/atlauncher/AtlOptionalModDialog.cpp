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
#include "net/Download.h"
#include "Application.h"

using namespace Qt::StringLiterals;

AtlOptionalModListModel::AtlOptionalModListModel(
    QWidget* parent, const ATLauncher::PackVersion& version,
    QVector<ATLauncher::VersionMod> mods)
    : QAbstractListModel(parent), m_version(version), m_mods(mods)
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

QVector<QString> AtlOptionalModListModel::getResult()
{
    QVector<QString> result;

    for (const auto& mod : std::as_const(m_mods))
    {
        if (m_selection[mod.name])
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

    auto row = index.row();
    auto mod = m_mods.at(row);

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
        auto row = index.row();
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
                return u"Name"_s;
            case DescriptionColumn:
                return u"Description"_s;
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
        BuildConfig.ATL_API_BASE_URL + u"share-codes/"_s +
        QString::fromUtf8(QUrl::toPercentEncoding(code.trimmed()));
    m_jobPtr->addNetAction(
        Net::Download::makeByteArray(QUrl(url), &m_response));

    connect(m_jobPtr.get(), &NetJob::succeeded, this,
            &AtlOptionalModListModel::shareCodeSuccess);
    connect(m_jobPtr.get(), &NetJob::failed, this,
            &AtlOptionalModListModel::shareCodeFailure);

    m_jobPtr->start();
}

void AtlOptionalModListModel::shareCodeSuccess()
{
    m_jobPtr.reset();

    QJsonParseError parse_error{};
    auto doc = QJsonDocument::fromJson(m_response, &parse_error);
    if (parse_error.error != QJsonParseError::NoError)
    {
        qCWarning(lcModPlatform) << "Error while parsing JSON response from ATL at "
                   << parse_error.offset
                   << " reason: " << parse_error.errorString();
        qCWarning(lcModPlatform) << m_response;
        return;
    }
    auto obj = doc.object();

    ATLauncher::ShareCodeResponse response;
    try
    {
        ATLauncher::loadShareCodeResponse(response, obj);
    }
    catch (const JSONValidationError& e)
    {
        qCDebug(lcModPlatform) << QString::fromUtf8(m_response);
        qCWarning(lcModPlatform) << "Error while reading response from ATLauncher: "
                   << e.cause();
        return;
    }

    if (response.error)
    {
        // fixme: plumb in an error message
        qCWarning(lcModPlatform) << "ATLauncher API Response Error" << response.message;
        return;
    }

    // FIXME: verify pack and version, error if not matching.

    // Clear the current selection
    for (const auto& mod : std::as_const(m_mods))
    {
        m_selection[mod.name] = false;
    }
    m_dependants.clear();

    // Make the selections, as per the share code.
    for (const auto& mod : std::as_const(response.data.mods))
    {
        if (mod.selected && m_index.contains(mod.name))
        {
            auto index = m_index[mod.name];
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

void AtlOptionalModListModel::shareCodeFailure(const QString& /*reason*/)
{
    m_jobPtr.reset();

    // fixme: plumb in an error message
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
    auto enable = !m_selection[mod.name];

    // If there is a warning for the mod, display that first (if we would be
    // enabling the mod)
    if (enable && !mod.warning.isEmpty() &&
        m_version.warnings.contains(mod.warning))
    {
        auto message =
            u"%1<br><br>%2"_s
                .arg(m_version.warnings[mod.warning],
                     tr("Are you sure that you want to enable this mod?"));

        auto result = QMessageBox::warning(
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
                                     int index, bool enable, bool shouldEmit)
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
            auto other = m_mods.at(i);

            if (mod.group == other.group)
            {
                setMod(other, i, false, shouldEmit);
            }
        }
    }

    for (const auto& dependencyName : std::as_const(mod.depends))
    {
        // Only optional mods are in this list, a dependency on a required mod
        // isn't ours to change. operator[] would make that row 0 instead.
        if (!m_index.contains(dependencyName))
        {
            continue;
        }
        auto dependencyIndex = m_index[dependencyName];
        auto dependencyMod = m_mods.at(dependencyIndex);

        // enable/disable dependencies
        if (enable)
        {
            setMod(dependencyMod, dependencyIndex, true, shouldEmit);
        }

        // if the dependency is 'effectively hidden', then track which mods
        // depend on it - so we can efficiently disable it when no more
        // dependents depend on it. (a reference, so the changes below are
        // actually kept)
        auto& dependants = m_dependants[dependencyName];

        if (enable)
        {
            dependants.append(mod.name);
        }
        else
        {
            dependants.removeAll(mod.name);

            // if there are no longer any dependents, let's disable the mod
            if (dependencyMod.effectively_hidden && dependants.isEmpty())
            {
                setMod(dependencyMod, dependencyIndex, false, shouldEmit);
            }
        }
    }

    // disable mods that depend on this one, if disabling
    if (!enable)
    {
        // A copy on purpose: disabling the dependants removes them from this
        // list while we loop over it
        const auto dependants = m_dependants.value(mod.name);
        for (const auto& dependencyName : dependants)
        {
            if (!m_index.contains(dependencyName))
            {
                continue;
            }
            auto dependencyIndex = m_index[dependencyName];
            auto dependencyMod = m_mods.at(dependencyIndex);

            setMod(dependencyMod, dependencyIndex, false, shouldEmit);
        }
    }

    if (shouldEmit)
    {
        Q_EMIT dataChanged(AtlOptionalModListModel::index(index, EnabledColumn),
                         AtlOptionalModListModel::index(index, EnabledColumn));
    }
}

AtlOptionalModDialog::AtlOptionalModDialog(
    QWidget* parent, const ATLauncher::PackVersion& version,
    QVector<ATLauncher::VersionMod> mods)
    : QDialog(parent), ui(new Ui::AtlOptionalModDialog)
{
    ui->setupUi(this);

    listModel = new AtlOptionalModListModel(this, version, mods);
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
}

AtlOptionalModDialog::~AtlOptionalModDialog()
{
    delete ui;
}

void AtlOptionalModDialog::useShareCode()
{
    bool ok;
    auto shareCode =
        QInputDialog::getText(this, tr("Select a share code"),
                              tr("Share code:"), QLineEdit::Normal, u""_s, &ok);

    if (!ok)
    {
        // If the user cancels the dialog, we don't need to show any error
        // dialogs.
        return;
    }

    if (shareCode.isEmpty())
    {
        QMessageBox box;
        box.setIcon(QMessageBox::Warning);
        box.setText(tr("No share code specified!"));
        box.exec();
        return;
    }

    listModel->useShareCode(shareCode);
}

#include "moc_AtlOptionalModDialog.cpp"
