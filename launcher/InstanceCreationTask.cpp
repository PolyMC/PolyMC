#include "InstanceCreationTask.h"
#include "Logging.h"

#include <QDebug>

InstanceCreationTask::InstanceCreationTask() = default;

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
