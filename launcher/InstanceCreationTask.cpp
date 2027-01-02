#include "InstanceCreationTask.h"
#include "Logging.h"

#include <QDebug>

InstanceCreationTask::InstanceCreationTask() = default;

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
    if (m_abort)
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

    if (m_abort)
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

bool InstanceCreationTask::promptMissingIndexFile() const
{
    if (m_prompt_handler)
    {
        return m_prompt_handler->confirmMissingIndexFile();
    }
    return true;
}

#include "moc_InstanceCreationTask.cpp"
