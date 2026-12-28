// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QList>
#include <QMutex>
#include <QSemaphore>
#include <QString>
#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <memory>

#include "Result.h"
#include "tasks/Task.h"

struct Connection;

namespace Iroh
{
class Endpoint;
enum class Network;
}  // namespace Iroh

// What the share code of a modpack is made from. Sharing with the same identity
// again results in the same code.
struct ModpackShareIdentity
{
    QByteArray key;
    // Guests have to know this to get the modpack
    QByteArray secret;

    static ModpackShareIdentity generate();
    bool isValid() const;
};

// Whether this looks like a share code. Doesn't need the network.
bool isModpackShareCode(const QString& text);

// Offers an exported modpack to everyone who has the share code. Runs until it
// is aborted.
class ModpackShareTask : public Task
{
    Q_OBJECT

public:
    ModpackShareTask(QString pack_path, ModpackShareIdentity identity,
                     Iroh::Network network, QObject* parent = nullptr);
    ~ModpackShareTask() override;

    bool abort() override;

Q_SIGNALS:
    void shareCodeReady(QString code);
    void downloadsChanged(int active, int completed);

    // Only for the worker threads to call the task
    void codeCreated(QString code, QPrivateSignal);
    void downloadStarted(QPrivateSignal);
    void downloadFinished(bool completed, QPrivateSignal);

protected:
    void executeTask() override;

private:
    // These run on worker threads.
    Result<> share();
    void serveGuests();
    void serveGuest(struct Connection* raw_connection);
    void interruptAccept();

    void onCodeCreated(const QString& code);
    void onDownloadStarted();
    void onDownloadFinished(bool completed);
    void onShareFinished();

private:
    const QString m_pack_path;
    const ModpackShareIdentity m_identity;
    const Iroh::Network m_network;

    std::atomic_bool m_aborted = false;
    // Guards the pointer, which is only set while guests can connect
    QMutex m_endpoint_mutex;
    std::unique_ptr<Iroh::Endpoint> m_endpoint;

    int m_active = 0;
    int m_completed = 0;

    QSemaphore m_download_slots;
    // One thread for sharing and one for interrupting it
    QThreadPool m_pool;
    QThreadPool m_guest_pool;
    QFutureWatcher<Result<>> m_watcher;
};

// Downloads a modpack from someone else's ModpackShareTask
class ModpackReceiveTask : public Task
{
    Q_OBJECT

public:
    ModpackReceiveTask(QString share_code, QString output_path,
                       Iroh::Network network, QObject* parent = nullptr);
    ~ModpackReceiveTask() override;

    bool abort() override;

    // What the pack is called on the other side. Only for showing it, don't
    // use this as a path.
    QString packName() const
    {
        return m_pack_name;
    }

protected:
    void executeTask() override;

private:
    void onProgress();
    void updateDetails();
    void onFinished();

private:
    const QString m_share_code;
    const QString m_output_path;
    const Iroh::Network m_network;
    QString m_pack_name;
    // Shared with the worker, which may outlive the task
    std::shared_ptr<std::atomic_bool> m_cancelled;
    // The name of the pack
    QFutureWatcher<Result<QString>> m_watcher;

    struct Sample
    {
        qint64 time;
        qint64 received;
    };
    // The last few seconds, for the speed
    QList<Sample> m_samples;
    QElapsedTimer m_download_time;
    QTimer m_speed_timer;
};
