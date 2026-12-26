#include "RecursiveFileSystemWatcher.h"

#include <QFileInfo>
#include <QSet>

namespace
{
void addDirToWatcherRecursive(QFileSystemWatcher* watcher, bool watchFiles,
                              const QDir& current, bool isRootCall,
                              QSet<QString>& watchedDirs,
                              QSet<QString>& watchedFiles,
                              QSet<QString>& visitedCanonicalDirs)
{
    const QString canonicalPath = current.canonicalPath();
    if (canonicalPath.isEmpty() || visitedCanonicalDirs.contains(canonicalPath))
    {
        return;
    }
    visitedCanonicalDirs.insert(canonicalPath);

    const QString absPath = current.absolutePath();
    const bool alreadyWatched = watchedDirs.contains(absPath);
    if (!alreadyWatched)
    {
        watcher->addPath(absPath);
        watchedDirs.insert(absPath);
    }
    if (!alreadyWatched || isRootCall)
    {
        for (const QString& directory : current.entryList(
                 QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden))
        {
            addDirToWatcherRecursive(watcher, watchFiles,
                                     QDir(current.absoluteFilePath(directory)),
                                     false, watchedDirs, watchedFiles,
                                     visitedCanonicalDirs);
        }
        if (watchFiles)
        {
            for (const QFileInfo& info :
                 current.entryInfoList(QDir::Files | QDir::Hidden))
            {
                const QString filePath = info.absoluteFilePath();
                if (!watchedFiles.contains(filePath))
                {
                    watcher->addPath(filePath);
                    watchedFiles.insert(filePath);
                }
            }
        }
    }
}

void scanDirectoryRecursive(const QDir& root,
                            const std::shared_ptr<IPathMatcher>& matcher,
                            const QDir& directory,
                            QSet<QString>& visitedCanonicalDirs,
                            QStringList& out)
{
    const QString canonicalPath = directory.canonicalPath();
    if (canonicalPath.isEmpty() || visitedCanonicalDirs.contains(canonicalPath))
    {
        return;
    }
    visitedCanonicalDirs.insert(canonicalPath);

    for (const QString& dir :
         directory.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden))
    {
        scanDirectoryRecursive(root, matcher,
                               QDir(directory.absoluteFilePath(dir)),
                               visitedCanonicalDirs, out);
    }
    for (const QString& file : directory.entryList(QDir::Files | QDir::Hidden))
    {
        auto relPath =
            root.relativeFilePath(directory.absoluteFilePath(file));
        if (matcher->matches(relPath))
        {
            out.append(relPath);
        }
    }
}
}  // namespace

RecursiveFileSystemWatcher::RecursiveFileSystemWatcher(QObject* parent)
    : QObject(parent), m_watcher(new QFileSystemWatcher(this))
{
    connect(m_watcher, &QFileSystemWatcher::fileChanged, this,
            &RecursiveFileSystemWatcher::fileChange);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this,
            &RecursiveFileSystemWatcher::directoryChange);
}

void RecursiveFileSystemWatcher::setRootDir(const QDir& root)
{
    bool wasEnabled = m_isEnabled;
    disable();
    m_root = root;
    setFiles(scanRecursive(m_root));
    if (wasEnabled)
    {
        enable();
    }
}
void RecursiveFileSystemWatcher::setWatchFiles(const bool watchFiles)
{
    bool wasEnabled = m_isEnabled;
    disable();
    m_watchFiles = watchFiles;
    if (wasEnabled)
    {
        enable();
    }
}

void RecursiveFileSystemWatcher::enable()
{
    if (m_isEnabled)
    {
        return;
    }
    Q_ASSERT(m_root != QDir::root());
    addFilesToWatcherRecursive(m_root);
    m_isEnabled = true;
}
void RecursiveFileSystemWatcher::disable()
{
    if (!m_isEnabled)
    {
        return;
    }
    m_isEnabled = false;
    const auto files = m_watcher->files();
    if (!files.isEmpty())
    {
        m_watcher->removePaths(files);
    }
    const auto dirs = m_watcher->directories();
    if (!dirs.isEmpty())
    {
        m_watcher->removePaths(dirs);
    }
}

void RecursiveFileSystemWatcher::setFiles(const QStringList& files)
{
    if (files != m_files)
    {
        m_files = files;
        Q_EMIT filesChanged();
    }
}

void RecursiveFileSystemWatcher::addFilesToWatcherRecursive(const QDir& dir)
{
    const auto existingDirs = m_watcher->directories();
    QSet<QString> watchedDirs(existingDirs.begin(), existingDirs.end());
    const auto existingFiles =
        m_watchFiles ? m_watcher->files() : QStringList();
    QSet<QString> watchedFiles(existingFiles.begin(), existingFiles.end());
    QSet<QString> visitedCanonicalDirs;

    addDirToWatcherRecursive(m_watcher, m_watchFiles, dir, true, watchedDirs,
                             watchedFiles, visitedCanonicalDirs);
}
QStringList RecursiveFileSystemWatcher::scanRecursive(const QDir& directory)
{
    QStringList ret;
    if (!m_matcher)
    {
        return {};
    }
    QSet<QString> visitedCanonicalDirs;
    scanDirectoryRecursive(m_root, m_matcher, directory, visitedCanonicalDirs,
                           ret);
    return ret;
}

void RecursiveFileSystemWatcher::fileChange(const QString& path)
{
    Q_EMIT fileChanged(path);
}
void RecursiveFileSystemWatcher::directoryChange(const QString& path)
{
    if (m_isEnabled && QFileInfo::exists(path))
    {
        addFilesToWatcherRecursive(QDir(path));
    }
    setFiles(scanRecursive(m_root));
}

#include "moc_RecursiveFileSystemWatcher.cpp"
