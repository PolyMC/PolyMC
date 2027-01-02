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

#include "InstanceCreationTask.h"
#include "InstanceTask.h"
#include "ui/dialogs/CustomMessageBox.h"

#include <QAbstractButton>
#include <QMessageBox>
#include <QPushButton>

InstanceNameChange askForChangingInstanceName(QWidget* parent,
                                              const QString& previous,
                                              const QString& updated)
{
    auto* dialog = CustomMessageBox::selectable(
        parent, QObject::tr("Change instance name"),
        QObject::tr("The instance's name seems to include the old version. "
                    "Would you like to update it?\n\n"
                    "Old name: %1\n"
                    "New name: %2")
            .arg(previous, updated),
        QMessageBox::Question, QMessageBox::No | QMessageBox::Yes);
    if (dialog->exec() == QMessageBox::Yes)
    {
        return InstanceNameChange::ShouldChange;
    }
    return InstanceNameChange::ShouldKeep;
}

InstanceTask::ExistingInstanceAction InstanceTask::promptExistingInstanceUpdate(
    QWidget* parent, const QString& versionname) const
{
    const QString message =
        versionname.isEmpty()
            ? tr("One or more of your instances are from this same modpack. Do "
                 "you want to create a separate instance, or update the "
                 "existing one?\n\nNOTE: Make sure you made a backup of your "
                 "important instance data before updating, as worlds can be "
                 "corrupted and some configuration may be lost (due to pack "
                 "overrides).")
            : tr("One or more of your instances are from this same modpack "
                 "(version %1). Do you want to create a separate instance, or "
                 "update the existing one?\n\nNOTE: Make sure you made a backup "
                 "of your important instance data before updating, as worlds "
                 "can be corrupted and some configuration may be lost (due to "
                 "pack overrides).")
                  .arg(versionname);

    auto* info = CustomMessageBox::selectable(
        parent, tr("Similar modpack was found!"), message,
        QMessageBox::Information, QMessageBox::Cancel);
    QPushButton* update_button = info->addButton(tr("Update existing instance"),
                                                 QMessageBox::AcceptRole);
    QPushButton* create_button =
        info->addButton(tr("Create new instance"), QMessageBox::ResetRole);
    info->setDefaultButton(update_button);
    info->exec();

    if (info->clickedButton() == update_button)
    {
        return ExistingInstanceAction::UpdateExisting;
    }
    if (info->clickedButton() == create_button)
    {
        return ExistingInstanceAction::CreateNew;
    }
    return ExistingInstanceAction::Cancel;
}

bool InstanceCreationTask::promptMissingIndexFile(QWidget* parent) const
{
    auto* dialog = CustomMessageBox::selectable(
        parent, tr("No index file."),
        tr("We couldn't find a suitable index file for the older version. This "
           "may cause some of the files to be duplicated. Do you want to "
           "continue?"),
        QMessageBox::Warning, QMessageBox::Ok | QMessageBox::Cancel);
    return dialog->exec() == QMessageBox::Ok;
}
