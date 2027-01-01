#include "InstanceCopyTask.h"
#include "settings/SettingsObject.h"
#include "FileSystem.h"
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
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
        const QString game_dir = QRegularExpression::escape(
            InstanceTask::gameDirName(m_origInstance.get()));
        m_matcher = PathMatcher(u"^"_s + game_dir + u"/saves(?:/|$)"_s, false);
    }
}

InstanceCopyTask::~InstanceCopyTask()
{
    m_progress_reporter.stop();
    disconnect(&m_copyFutureWatcher, nullptr, this, nullptr);
    if (m_copyFuture.isRunning())
    {
        m_copyFuture.waitForFinished();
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
    const QString staged_cfg = FS::pathCombine(m_stagingPath, u"instance.cfg"_s);
    if (QFileInfo(staged_cfg).isSymLink())
    {
        const QString orig_cfg =
            FS::pathCombine(m_origInstance->instanceRoot(), u"instance.cfg"_s);
        const auto cfg_bytes = FS::read(orig_cfg);
        if (!cfg_bytes || !QFile::remove(staged_cfg) ||
            !FS::write(staged_cfg, cfg_bytes.value()))
        {
            emitFailed(tr("Failed to detach copied instance configuration."));
            return;
        }
    }
    const auto instance_settings = std::make_shared<SettingsObject>(staged_cfg);
    instance_settings->suspendSave();

    const InstancePtr instance = MinecraftInstance::createInvalid(
        m_globalSettings, instance_settings, m_stagingPath);
    instance->setName(name());
    instance->setIconKey(m_instIcon);
    if (!m_keepPlaytime)
    {
        instance->resetTimePlayed();
    }
    if (!instance_settings->resumeSave())
    {
        emitFailed(tr("Failed to save copied instance configuration."));
        return;
    }
    emitSucceeded();
}

void InstanceCopyTask::copyAborted()
{
    m_progress_reporter.stop();
    emitFailed(tr("Instance folder copy has been aborted."));
}

#include "moc_InstanceCopyTask.cpp"
