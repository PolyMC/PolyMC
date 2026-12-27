#include "MinecraftLoadAndCheck.h"
#include "Logging.h"
#include <QDebug>
#include "MinecraftInstance.h"
#include "PackProfile.h"
#include "net/Mode.h"

MinecraftLoadAndCheck::MinecraftLoadAndCheck(MinecraftInstance* inst,
                                             bool fallback,
                                             QObject* parent)
    : Task(parent),
      m_inst(inst),
      m_allow_online_fallback(fallback)
{
}

void MinecraftLoadAndCheck::executeTask()
{
    m_tried_online_fallback = false;
    m_abort = false;
    startReload(Net::Mode::Offline);
}

void MinecraftLoadAndCheck::startReload(Net::Mode mode)
{
    if (m_task)
    {
        disconnect(m_task.data(), nullptr, this, nullptr);
        m_task.clear();
    }

    auto* components = m_inst->getPackProfile();
    components->reload(mode);
    m_task = components->getCurrentTask();

    if (!m_task)
    {
        if (components->lastUpdateSucceeded())
        {
            emitSucceeded();
        }
        else
        {
            handleReloadFailure(components->lastUpdateError());
        }
        return;
    }

    connect(m_task.data(), &Task::succeeded, this,
            &MinecraftLoadAndCheck::subtaskSucceeded);
    connect(m_task.data(), &Task::failed, this,
            &MinecraftLoadAndCheck::subtaskFailed);
    connect(m_task.data(), &Task::aborted, this,
            &MinecraftLoadAndCheck::subtaskAborted);
    connect(m_task.data(), &Task::progress, this,
            &MinecraftLoadAndCheck::setProgress);
    connect(m_task.data(), &Task::progressFormat, this,
            &MinecraftLoadAndCheck::setProgressFormat);
    connect(m_task.data(), &Task::status, this,
            &MinecraftLoadAndCheck::setStatus);
    connect(m_task.data(), &Task::details, this, &Task::details);
}

void MinecraftLoadAndCheck::handleReloadFailure(const QString& error)
{
    if (m_allow_online_fallback && !m_tried_online_fallback && !m_abort)
    {
        m_tried_online_fallback = true;
        qCDebug(lcMinecraft)
            << "Offline component load failed (" << error
            << "), retrying online to fetch missing metadata.";
        startReload(Net::Mode::Online);
        return;
    }
    emitFailed(error);
}

bool MinecraftLoadAndCheck::canAbort() const
{
    return true;
}

bool MinecraftLoadAndCheck::abort()
{
    if (!m_abort)
    {
        m_abort = true;
        if (m_task && m_task->canAbort())
        {
            return m_task->abort();
        }
    }
    return true;
}

void MinecraftLoadAndCheck::subtaskSucceeded()
{
    if (isFinished())
    {
        qCCritical(lcMinecraft) << "MinecraftUpdate: Subtask" << sender()
                    << "succeeded, but work was already done!";
        return;
    }
    if (m_task && sender() != m_task.data())
    {
        return;
    }
    emitSucceeded();
}

void MinecraftLoadAndCheck::subtaskFailed(QString error)
{
    if (isFinished())
    {
        qCCritical(lcMinecraft) << "MinecraftUpdate: Subtask" << sender()
                    << "failed, but work was already done!";
        return;
    }
    if (m_task && sender() != m_task.data())
    {
        return;
    }
    handleReloadFailure(error);
}

void MinecraftLoadAndCheck::subtaskAborted()
{
    if (isFinished())
    {
        return;
    }
    m_abort = true;
    emitAborted();
}

#include "moc_MinecraftLoadAndCheck.cpp"
