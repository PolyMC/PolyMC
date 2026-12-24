
#pragma once

#include <QString>
#include <QFileSystemWatcher>

struct WatchLock
{
    WatchLock(QFileSystemWatcher& watcher, const QString& directory)
        : m_watcher(watcher), m_directory(directory)
    {
        m_watcher.removePath(m_directory);
    }
    ~WatchLock()
    {
        m_watcher.addPath(m_directory);
    }

    WatchLock(const WatchLock&) = delete;
    WatchLock& operator=(const WatchLock&) = delete;
    WatchLock(WatchLock&&) = delete;
    WatchLock& operator=(WatchLock&&) = delete;

    QFileSystemWatcher& m_watcher;
    QString m_directory;
};
