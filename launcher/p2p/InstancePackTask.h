// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QFutureWatcher>
#include <QString>
#include <QStringList>

#include "Result.h"
#include "tasks/Task.h"

// Packs a whole instance for sharing, in the format of exported instances.
// Contains every mod itself, so that nothing has to be downloaded from the
// platforms they came from.
class InstancePackTask : public Task
{
    Q_OBJECT

public:
    struct Options
    {
        QString instanceRoot;
        // Relative to the instance root
        QStringList blockedPaths;
        // Empty if the launcher comes with the icon
        QString iconPath;
        QString outputPath;
    };

    explicit InstancePackTask(Options options, QObject* parent = nullptr);
    ~InstancePackTask() override;

    bool abort() override;

    // Only keeps the settings in an instance.cfg that are meant for others.
    // The rest is about this computer, like accounts and the Java path, or runs
    // commands. Also used for received instances, which can contain anything.
    static QByteArray filterConfig(const QByteArray& config);

protected:
    void executeTask() override;

private:
    void onProgress(int value);
    void onFinished();

private:
    const Options m_options;
    QFutureWatcher<Result<>> m_watcher;
};
