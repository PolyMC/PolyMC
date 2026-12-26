#include "MinecraftLoadAndCheck.h"
#include "Logging.h"
#include <QDebug>
#include "MinecraftInstance.h"
#include "PackProfile.h"
#include "net/Mode.h"

MinecraftLoadAndCheck::MinecraftLoadAndCheck(MinecraftInstance* inst,
                                             QObject* parent)
    : Task(parent), m_inst(inst)
{
}

void MinecraftLoadAndCheck::executeTask()
{
    // add offline metadata load task
    auto components = m_inst->getPackProfile();
    components->reload(Net::Mode::Offline);
    m_task = components->getCurrentTask();

    if (!m_task)
    {
        emitSucceeded();
        return;
    }
    connect(m_task.data(), &Task::succeeded, this,
            &MinecraftLoadAndCheck::subtaskSucceeded);
    connect(m_task.data(), &Task::failed, this,
            &MinecraftLoadAndCheck::subtaskFailed);
    connect(m_task.data(), &Task::aborted, this,
            &MinecraftLoadAndCheck::subtaskAborted);
    connect(m_task.data(), &Task::progress, this,
            &MinecraftLoadAndCheck::progress);
    connect(m_task.data(), &Task::status, this,
            &MinecraftLoadAndCheck::setStatus);
}

void MinecraftLoadAndCheck::subtaskSucceeded()
{
    if (isFinished())
    {
        qCCritical(lcMinecraft) << "MinecraftUpdate: Subtask" << sender()
                    << "succeeded, but work was already done!";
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
    emitFailed(error);
}

void MinecraftLoadAndCheck::subtaskAborted()
{
    subtaskFailed(tr("Aborted"));
}

#include "moc_MinecraftLoadAndCheck.cpp"
