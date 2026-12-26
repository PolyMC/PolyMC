#pragma once

#include <QFileSystemWatcher>
#include <QDir>
#include <QObject>
#include <QString>
#include <QStringList>
#include <utility>
#include "PathMatcher.h"

class RecursiveFileSystemWatcher : public QObject
{
    Q_OBJECT
public:
    RecursiveFileSystemWatcher(QObject* parent);

    void setRootDir(const QDir& root);
    QDir rootDir() const
    {
        return m_root;
    }

    // WARNING: setting this to true may be bad for performance
    void setWatchFiles(const bool watch);
    bool watchFiles() const
    {
        return m_watchFiles;
    }

    void setMatcher(PathMatcher matcher) noexcept
    {
        m_matcher = std::move(matcher);
    }

    QStringList files() const
    {
        return m_files;
    }

Q_SIGNALS:
    void filesChanged();
    void fileChanged(const QString& path);

public Q_SLOTS:
    void enable();
    void disable();

private:
    QDir m_root;
    bool m_watchFiles = false;
    bool m_isEnabled = false;
    PathMatcher m_matcher;

    QFileSystemWatcher* m_watcher;

    QStringList m_files;
    void setFiles(const QStringList& files);

    void addFilesToWatcherRecursive(const QDir& directory);
    QStringList scanRecursive(const QDir& directory) const;

private Q_SLOTS:
    void fileChange(const QString& path);
    void directoryChange(const QString& path);
};
