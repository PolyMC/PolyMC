#include "InstanceCreationTask.h"
#include "Logging.h"

#include "ui/dialogs/CustomMessageBox.h"

#include <QAbstractButton>
#include <QDebug>
#include <QMessageBox>

InstanceCreationTask::InstanceCreationTask() = default;

InstanceCreationTask::ExistingInstanceAction
InstanceCreationTask::promptExistingInstanceUpdate(
    QWidget* parent, const QString& versionname) const
{
    const QString version_text =
        !versionname.isEmpty() ? tr(" (version %1)").arg(versionname)
                               : QString();

    auto* info = CustomMessageBox::selectable(
        parent, tr("Similar modpack was found!"),
        tr("One or more of your instances are from this same modpack%1. Do you "
           "want to create a separate instance, or update the existing "
           "one?\n\nNOTE: Make sure you made a backup of your important "
           "instance data before updating, as worlds can be corrupted and some "
           "configuration may be lost (due to pack overrides).")
            .arg(version_text),
        QMessageBox::Information,
        QMessageBox::Ok | QMessageBox::Reset | QMessageBox::Abort);
    info->button(QMessageBox::Ok)->setText(tr("Create new instance"));
    info->button(QMessageBox::Abort)->setText(tr("Update existing instance"));
    info->button(QMessageBox::Reset)->setText(tr("Cancel"));
    info->setEscapeButton(info->button(QMessageBox::Reset));
    info->exec();

    if (info->clickedButton() == info->button(QMessageBox::Ok))
    {
        return ExistingInstanceAction::CreateNew;
    }
    if (info->clickedButton() == info->button(QMessageBox::Reset))
    {
        return ExistingInstanceAction::Cancel;
    }
    return ExistingInstanceAction::UpdateExisting;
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

void InstanceCreationTask::executeTask()
{
    setAbortable(true);
    startUpdate();
}

void InstanceCreationTask::finishUpdate(bool updated)
{
    if (!isRunning())
    {
        return;
    }

    if (updated)
    {
        emitSucceeded();
        return;
    }

    // When the user aborted in the update stage.
    if (m_abort)
    {
        emitAborted();
        return;
    }

    startCreation();
}

void InstanceCreationTask::finishCreation(bool succeeded)
{
    if (!isRunning())
    {
        return;
    }

    if (!succeeded)
    {
        if (m_abort)
        {
            emitAborted();
            return;
        }

        qCWarning(lcLauncher) << "Instance creation failed!";
        if (!m_error_message.isEmpty())
        {
            qCWarning(lcLauncher) << "Reason: " << m_error_message;
        }
        emitFailed(tr("Error while creating new instance."));
        return;
    }

    // If this is set, it means we're updating an instance. So, we now need to
    // remove the files scheduled to, and we'd better not let the user abort in
    // the middle of it, since it'd put the instance in an invalid state.
    if (shouldOverride() && !removeScheduledFiles(m_files_to_remove))
    {
        return;
    }

    emitSucceeded();
}

#include "moc_InstanceCreationTask.cpp"
