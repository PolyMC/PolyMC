#include "RecursiveFileSystemWatcher.h"

#include <QFileInfo>
#include <QSet>

namespace
{
void addDirToWatcherRecursive(QFileSystemWatcher* watcher, bool watch,
                              const QDir& current, bool initial,
                              QSet<QString>& dirs, QSet<QString>& files,
                              QSet<QString>& visited)
{
    const QString canonical_path = current.canonicalPath();
    if (canonical_path.isEmpty() || visited.contains(canonical_path))
    {
        return;
    }
    visited.insert(canonical_path);

    const QString absolute_path = current.absolutePath();
    const bool already_watched = dirs.contains(absolute_path);
    if (!already_watched)
    {
        watcher->addPath(absolute_path);
        dirs.insert(absolute_path);
    }
    if (!already_watched || initial)
    {
        for (const QString& subdirectory : current.entryList(
                 QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden))
        {
            addDirToWatcherRecursive(
                watcher, watch, QDir(current.absoluteFilePath(subdirectory)),
                false, dirs, files, visited);
        }
        if (watch)
        {
            for (const QFileInfo& info :
                 current.entryInfoList(QDir::Files | QDir::Hidden))
            {
                const QString file_path = info.absoluteFilePath();
                if (!files.contains(file_path))
                {
                    watcher->addPath(file_path);
                    files.insert(file_path);
                }
            }
        }
    }
}

void scanDirectoryRecursive(const QDir& root,
                            const std::shared_ptr<IPathMatcher>& matcher,
                            const QDir& directory, QSet<QString>& visited,
                            QStringList& out)
{
    const QString canonical_path = directory.canonicalPath();
    if (canonical_path.isEmpty() || visited.contains(canonical_path))
    {
        return;
    }
    visited.insert(canonical_path);

    for (const QString& subdirectory :
         directory.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden))
    {
        scanDirectoryRecursive(root, matcher,
                               QDir(directory.absoluteFilePath(subdirectory)),
                               visited, out);
    }
    for (const QString& file : directory.entryList(QDir::Files | QDir::Hidden))
    {
        const QString relative_path =
            root.relativeFilePath(directory.absoluteFilePath(file));
        if (matcher->matches(relative_path))
        {
            out.append(relative_path);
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
    const bool was_enabled = m_isEnabled;
    disable();
    m_root = root;
    setFiles(scanRecursive(m_root));
    if (was_enabled)
    {
        enable();
    }
}
void RecursiveFileSystemWatcher::setWatchFiles(const bool watch)
{
    const bool was_enabled = m_isEnabled;
    disable();
    m_watchFiles = watch;
    if (was_enabled)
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
    const auto directories = m_watcher->directories();
    if (!directories.isEmpty())
    {
        m_watcher->removePaths(directories);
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

void RecursiveFileSystemWatcher::addFilesToWatcherRecursive(
    const QDir& directory)
{
    const auto existing_dirs = m_watcher->directories();
    QSet<QString> watched_dirs(existing_dirs.begin(), existing_dirs.end());
    const auto existing_files =
        m_watchFiles ? m_watcher->files() : QStringList();
    QSet<QString> watched_files(existing_files.begin(), existing_files.end());
    QSet<QString> visited_canonical_dirs;

    addDirToWatcherRecursive(m_watcher, m_watchFiles, directory, true,
                             watched_dirs, watched_files,
                             visited_canonical_dirs);
}
QStringList RecursiveFileSystemWatcher::scanRecursive(
    const QDir& directory) const
{
    if (!m_matcher)
    {
        return {};
    }
    QStringList result;
    QSet<QString> visited_canonical_dirs;
    scanDirectoryRecursive(m_root, m_matcher, directory, visited_canonical_dirs,
                           result);
    return result;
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
