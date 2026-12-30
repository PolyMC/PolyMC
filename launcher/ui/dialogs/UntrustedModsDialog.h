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

#include <memory>
#include <QDialog>
#include <QString>
#include <QStringList>

namespace Ui
{
class UntrustedModsDialog;
}

class UntrustedModsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit UntrustedModsDialog(const QStringList& paths,
                                 QWidget* parent = nullptr);
    ~UntrustedModsDialog() override;

    // Collects files bundled under <gameroot>/mods as paths relative to
    // <gameroot> (compatible with Qt 6.5+).
    static QStringList collectBundledMods(const QString& gameroot);

private Q_SLOTS:
    void enableConfirmation();

private:
    std::unique_ptr<Ui::UntrustedModsDialog> m_ui;
};
