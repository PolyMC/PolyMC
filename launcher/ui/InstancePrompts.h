// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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
 */

#pragma once

#include "InstancePromptHandler.h"

#include <QPointer>
#include <QWidget>

#include <memory>

class GuiInstancePromptHandler final : public InstancePromptHandler
{
public:
    explicit GuiInstancePromptHandler(QWidget* parent = nullptr);

    [[nodiscard]] ExistingInstanceAction askExistingInstanceUpdate(
        const QString& version) override;
    [[nodiscard]] InstanceNameChange askChangeInstanceName(
        const QString& previous, const QString& updated) override;
    [[nodiscard]] bool confirmMissingIndexFile() override;
    [[nodiscard]] bool confirmDangerousOverridePath(
        const QString& overridepath, const QString& stagingpath) override;
    [[nodiscard]] bool confirmUntrustedMods(const QStringList& mods) override;
    [[nodiscard]] bool confirmNonModrinthDownloads(
        const QString& sourcename, bool isofficial,
        const QStringList& entries) override;
    [[nodiscard]] bool confirmBlockedDownloads(
        const QString& title, const QString& summary,
        const QList<BlockedDownload>& items) override;
    void notifyOptionalModsDisabled() override;

private:
    QPointer<QWidget> m_parent;
};

[[nodiscard]] std::shared_ptr<InstancePromptHandler> makeGuiPromptHandler(
    QWidget* parent = nullptr);
