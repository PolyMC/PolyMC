#include "InstanceCreationTask.h"
#include "Logging.h"

#include "ui/dialogs/CustomMessageBox.h"

#include <QDebug>
#include <QMessageBox>

InstanceCreationTask::InstanceCreationTask() = default;

bool InstanceCreationTask::promptMissingIndexFile(QWidget* parent)
{
    if (m_install_policy.isHeadless())
    {
        if (m_install_policy.allow_missing_index)
        {
            return true;
        }
        ModPlatform::ModpackActionRequired action;
        action.kind = ModPlatform::ActionRequiredKind::MissingIndexFile;
        action.message = tr(
            "No index file was found for the existing instance. Updating "
            "without it may leave duplicate files behind.");
        setActionRequired(std::move(action));
        return false;
    }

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

void InstanceCreationTask::finishUpdate(Result<UpdateOutcome> outcome)
{
    if (!isRunning())
    {
        return;
    }

    // When the user aborted in the update stage.
    if (m_abort || isAbortRequested())
    {
        emitAborted();
        return;
    }

    if (!outcome)
    {
        qCWarning(lcLauncher) << "Instance update failed:" << outcome.error();
        emitFailed(outcome.error().isEmpty()
                       ? tr("Error while updating instance.")
                       : outcome.error());
        return;
    }

    if (outcome.value() == UpdateOutcome::Updated)
    {
        emitSucceeded();
        return;
    }

    startCreation();
}

void InstanceCreationTask::finishCreation(Result<> result)
{
    if (!isRunning())
    {
        return;
    }

    if (m_abort || isAbortRequested())
    {
        emitAborted();
        return;
    }

    if (!result)
    {
        qCWarning(lcLauncher) << "Instance creation failed!";
        if (!result.error().isEmpty())
        {
            qCWarning(lcLauncher) << "Reason: " << result.error();
        }
        emitFailed(result.error().isEmpty()
                       ? tr("Error while creating new instance.")
                       : result.error());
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
