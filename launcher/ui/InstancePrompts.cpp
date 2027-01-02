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

#include "InstancePrompts.h"

#include "Application.h"
#include "settings/SettingsObject.h"
#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/ScrollMessageBox.h"
#include "ui/dialogs/UntrustedModsDialog.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QUrl>

using namespace Qt::StringLiterals;

GuiInstancePromptHandler::GuiInstancePromptHandler(QWidget* parent)
    : m_parent(parent)
{
}

ExistingInstanceAction GuiInstancePromptHandler::askExistingInstanceUpdate(
    const QString& version)
{
    const QString message =
        version.isEmpty()
            ? QCoreApplication::translate(
                  "InstanceTask",
                  "One or more of your instances are from this same modpack. "
                  "Do you want to create a separate instance, or update the "
                  "existing one?\n\nNOTE: Make sure you made a backup of your "
                  "important instance data before updating, as worlds can be "
                  "corrupted and some configuration may be lost (due to pack "
                  "overrides).")
            : QCoreApplication::translate(
                  "InstanceTask",
                  "One or more of your instances are from this same modpack "
                  "(version %1). Do you want to create a separate instance, or "
                  "update the existing one?\n\nNOTE: Make sure you made a "
                  "backup of your important instance data before updating, as "
                  "worlds can be corrupted and some configuration may be lost "
                  "(due to pack overrides).")
                  .arg(version);

    auto* info = CustomMessageBox::selectable(
        m_parent,
        QCoreApplication::translate("InstanceTask",
                                    "Similar modpack was found!"),
        message, QMessageBox::Information, QMessageBox::Cancel);
    QPushButton* update_button = info->addButton(
        QCoreApplication::translate("InstanceTask", "Update existing instance"),
        QMessageBox::AcceptRole);
    QPushButton* create_button = info->addButton(
        QCoreApplication::translate("InstanceTask", "Create new instance"),
        QMessageBox::ResetRole);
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

InstanceNameChange GuiInstancePromptHandler::askChangeInstanceName(
    const QString& previous, const QString& updated)
{
    auto* dialog = CustomMessageBox::selectable(
        m_parent, QObject::tr("Change instance name"),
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

bool GuiInstancePromptHandler::confirmMissingIndexFile()
{
    auto* dialog = CustomMessageBox::selectable(
        m_parent,
        QCoreApplication::translate("InstanceCreationTask", "No index file."),
        QCoreApplication::translate(
            "InstanceCreationTask",
            "We couldn't find a suitable index file for the older version. "
            "This may cause some of the files to be duplicated. Do you want "
            "to continue?"),
        QMessageBox::Warning, QMessageBox::Ok | QMessageBox::Cancel);
    return dialog->exec() == QMessageBox::Ok;
}

bool GuiInstancePromptHandler::confirmDangerousOverridePath(
    const QString& overridepath, const QString& stagingpath)
{
    const QPointer<QMessageBox> warning_dialog = CustomMessageBox::selectable(
        m_parent,
        QCoreApplication::translate("FlameCreationTask",
                                    "Dangerous Path Override!"),
        QCoreApplication::translate(
            "FlameCreationTask",
            "This pack has an override path located outside of its dedicated "
            "directory (%1). This is DANGEROUS! You should only proceed if you "
            "are 100% POSITIVE this is safe.")
            .arg(overridepath),
        QMessageBox::Critical, QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    warning_dialog->button(QMessageBox::Yes)
        ->setText(QCoreApplication::translate("FlameCreationTask",
                                              "I know what I'm doing"));
    warning_dialog->button(QMessageBox::No)
        ->setText(QCoreApplication::translate("FlameCreationTask", "Cancel"));
    warning_dialog->exec();

    if (!warning_dialog || warning_dialog->clickedButton() !=
                               warning_dialog->button(QMessageBox::Yes))
    {
        return false;
    }

    const QPointer<QMessageBox> confirm_dialog = CustomMessageBox::selectable(
        m_parent,
        QCoreApplication::translate("FlameCreationTask",
                                    "Are you really sure?!"),
        QCoreApplication::translate(
            "FlameCreationTask",
            "The override path (%1) is outside of its dedicated directory "
            "(%2). This is a security risk! Are you sure you want to continue?")
            .arg(overridepath, stagingpath),
        QMessageBox::Critical, QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    confirm_dialog->button(QMessageBox::Yes)
        ->setText(
            QCoreApplication::translate("FlameCreationTask", "Yes, I'm sure"));
    confirm_dialog->button(QMessageBox::No)
        ->setText(QCoreApplication::translate("FlameCreationTask", "Cancel"));
    confirm_dialog->exec();

    return confirm_dialog && confirm_dialog->clickedButton() ==
                                 confirm_dialog->button(QMessageBox::Yes);
}

bool GuiInstancePromptHandler::confirmUntrustedMods(const QStringList& mods)
{
    UntrustedModsDialog dialog(mods, m_parent);
    return dialog.exec() == QDialog::Accepted;
}

bool GuiInstancePromptHandler::confirmNonModrinthDownloads(
    const QString& sourcename, bool isofficial, const QStringList& entries)
{
    auto settings = APPLICATION->settings();
    if (settings->get(u"IgnoreNonModrinthDownloadsWarning"_s).toBool())
    {
        return true;
    }

    QString title = QCoreApplication::translate("ModrinthCreationTask",
                                                "Mods from outside Modrinth");
    QString text = QCoreApplication::translate(
        "ModrinthCreationTask",
        "%n mod(s) in this modpack will be downloaded from outside of "
        "Modrinth.\n\n"
        "Modrinth does not host or check these files, so they could be "
        "unsafe. Only continue if you trust the creator of this modpack.\n\n"
        "Click \"Show Details...\" to see which mods and where they come "
        "from.",
        nullptr, static_cast<int>(entries.size()));
    if (!isofficial)
    {
        title = QCoreApplication::translate("ModrinthCreationTask",
                                            "Mods from outside %1")
                    .arg(sourcename);
        text = QCoreApplication::translate(
                   "ModrinthCreationTask",
                   "%n mod(s) in this modpack will be downloaded from outside "
                   "of %1 and Modrinth.\n\n"
                   "Neither %1 nor Modrinth hosts or checks these files, so "
                   "they could be unsafe. Only continue if you trust the "
                   "creator of this modpack.\n\n"
                   "Click \"Show Details...\" to see which mods and where they "
                   "come from.",
                   nullptr, static_cast<int>(entries.size()))
                   .arg(sourcename);
    }

    const QPointer<QMessageBox> dialog = CustomMessageBox::selectable(
        m_parent, title, text, QMessageBox::Warning,
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    dialog->setDetailedText(entries.join(u"\n\n"_s));
    dialog->button(QMessageBox::Yes)
        ->setText(
            QCoreApplication::translate("ModrinthCreationTask", "Continue"));
    dialog->button(QMessageBox::No)
        ->setText(
            QCoreApplication::translate("ModrinthCreationTask", "Cancel"));
    dialog->setEscapeButton(dialog->button(QMessageBox::No));
    dialog->setCheckBox(new QCheckBox(
        QCoreApplication::translate("ModrinthCreationTask",
                                    "Don't warn me again"),
        dialog));

    dialog->exec();
    const bool accepted =
        dialog && dialog->clickedButton() == dialog->button(QMessageBox::Yes);
    const bool dont_warn_again =
        dialog && dialog->checkBox() && dialog->checkBox()->isChecked();
    if (dialog)
    {
        dialog->deleteLater();
    }

    if (accepted && dont_warn_again)
    {
        settings->set(u"IgnoreNonModrinthDownloadsWarning"_s, true);
    }

    return accepted;
}

bool GuiInstancePromptHandler::confirmBlockedDownloads(
    const QString& title, const QString& summary,
    const QList<BlockedDownload>& items)
{
    QString text;
    QList<QUrl> urls;
    for (const BlockedDownload& item : items)
    {
        if (!item.type.isEmpty())
        {
            text += u"%1: %2 - <a href=\"%3\">%3</a><br/>"_s.arg(
                item.type.toHtmlEscaped(), item.name.toHtmlEscaped(),
                item.url.toHtmlEscaped());
        }
        else
        {
            const QString display_name =
                !item.folder.isEmpty() && item.folder != "mods"_L1
                    ? u"%1 (%2)"_s.arg(item.name, item.folder)
                    : item.name;
            text += u"%1: <a href=\"%2\">%2</a><br/>"_s.arg(
                display_name.toHtmlEscaped(), item.url.toHtmlEscaped());
        }
        urls.append(QUrl(item.url));
    }

    QPointer<ScrollMessageBox> message_dialog =
        new ScrollMessageBox(m_parent, title, summary, text, urls);
    message_dialog->setModal(true);
    const int result = message_dialog->exec();
    delete message_dialog;
    return result == QDialog::Accepted;
}

void GuiInstancePromptHandler::notifyOptionalModsDisabled()
{
    auto* info = CustomMessageBox::selectable(
        m_parent,
        QCoreApplication::translate("ModrinthCreationTask",
                                    "Optional mod detected!"),
        QCoreApplication::translate(
            "ModrinthCreationTask",
            "One or more mods from this modpack are optional. They will be "
            "downloaded, but disabled by default!"),
        QMessageBox::Information);
    info->exec();
}

std::shared_ptr<InstancePromptHandler> makeGuiPromptHandler(QWidget* parent)
{
    return std::make_shared<GuiInstancePromptHandler>(parent);
}
