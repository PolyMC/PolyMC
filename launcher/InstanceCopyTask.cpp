#include "InstanceCopyTask.h"
#include "settings/INISettingsObject.h"
#include "FileSystem.h"
#include "NullInstance.h"
#include "pathmatcher/RegexpMatcher.h"
#include <QThreadPool>
#include <QtConcurrentRun>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
bool runFolderCopy(FS::copy folderCopy)
{
    return folderCopy.run();
}
}  // namespace

InstanceCopyTask::InstanceCopyTask(InstancePtr origInstance, bool copySaves,
                                   bool keepPlaytime)
    : m_progress_reporter(this, this)
{
    m_origInstance = origInstance;
    m_keepPlaytime = keepPlaytime;

    if (!copySaves)
    {
        // FIXME: get this from the original instance type...
        auto matcherReal = new RegexpMatcher(u"[.]?minecraft/saves"_s);
        matcherReal->caseSensitive(false);
        m_matcher.reset(matcherReal);
    }
}

void InstanceCopyTask::executeTask()
{
    setStatus(tr("Copying instance"));
    setProgress(0, 0);

    auto progress = std::make_shared<TransferProgress>();
    m_progress_reporter.start(progress, tr("Copying instance"));

    FS::copy folderCopy(m_origInstance->instanceRoot(), m_stagingPath);
    folderCopy.followSymlinks(false).blacklist(m_matcher).progress(
        std::move(progress));

    m_copyFuture = QtConcurrent::run(QThreadPool::globalInstance(),
                                     &runFolderCopy, std::move(folderCopy));
    connect(&m_copyFutureWatcher, &QFutureWatcher<bool>::finished, this,
            &InstanceCopyTask::copyFinished);
    connect(&m_copyFutureWatcher, &QFutureWatcher<bool>::canceled, this,
            &InstanceCopyTask::copyAborted);
    m_copyFutureWatcher.setFuture(m_copyFuture);
}

void InstanceCopyTask::copyFinished()
{
    m_progress_reporter.stop();
    if (m_copyFuture.isCanceled())
    {
        return;
    }
    auto successful = m_copyFuture.result();
    if (!successful)
    {
        emitFailed(tr("Instance folder copy failed."));
        return;
    }
    // FIXME: shouldn't this be able to report errors?
    auto instanceSettings = std::make_shared<INISettingsObject>(
        FS::pathCombine(m_stagingPath, u"instance.cfg"_s));

    InstancePtr inst(
        new NullInstance(m_globalSettings, instanceSettings, m_stagingPath));
    inst->setName(name());
    inst->setIconKey(m_instIcon);
    if (!m_keepPlaytime)
    {
        inst->resetTimePlayed();
    }
    emitSucceeded();
}

void InstanceCopyTask::copyAborted()
{
    m_progress_reporter.stop();
    emitFailed(tr("Instance folder copy has been aborted."));
    return;
}

#include "moc_InstanceCopyTask.cpp"
