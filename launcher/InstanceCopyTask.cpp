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
bool runFolderCopy(FS::copy copy)
{
    return copy.run();
}
}  // namespace

InstanceCopyTask::InstanceCopyTask(InstancePtr source, bool saves,
                                   bool playtime)
    : m_origInstance(std::move(source)),
      m_progress_reporter(this, this),
      m_keepPlaytime(playtime)
{
    if (!saves)
    {
        // FIXME: get this from the original instance type...
        auto* saves_matcher = new RegexpMatcher(u"[.]?minecraft/saves"_s);
        saves_matcher->caseSensitive(false);
        m_matcher.reset(saves_matcher);
    }
}

void InstanceCopyTask::executeTask()
{
    setStatus(tr("Copying instance"));
    setProgress(0, 0);

    auto progress = std::make_shared<TransferProgress>();
    m_progress_reporter.start(progress, tr("Copying instance"));

    FS::copy folder_copy(m_origInstance->instanceRoot(), m_stagingPath);
    folder_copy.followSymlinks(false).blacklist(m_matcher).progress(
        std::move(progress));

    m_copyFuture = QtConcurrent::run(QThreadPool::globalInstance(),
                                     &runFolderCopy, std::move(folder_copy));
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
    if (!m_copyFuture.result())
    {
        emitFailed(tr("Instance folder copy failed."));
        return;
    }
    // FIXME: shouldn't this be able to report errors?
    const auto instance_settings = std::make_shared<INISettingsObject>(
        FS::pathCombine(m_stagingPath, u"instance.cfg"_s));

    const InstancePtr instance(
        new NullInstance(m_globalSettings, instance_settings, m_stagingPath));
    instance->setName(name());
    instance->setIconKey(m_instIcon);
    if (!m_keepPlaytime)
    {
        instance->resetTimePlayed();
    }
    emitSucceeded();
}

void InstanceCopyTask::copyAborted()
{
    m_progress_reporter.stop();
    emitFailed(tr("Instance folder copy has been aborted."));
}

#include "moc_InstanceCopyTask.cpp"
