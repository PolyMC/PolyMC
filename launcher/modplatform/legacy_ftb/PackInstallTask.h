#pragma once
#include "InstanceTask.h"
#include "net/NetJob.h"
#include "tasks/TransferProgress.h"
#include "PackHelpers.h"
#include "QObjectPtr.h"

#include <QFuture>
#include <QFutureWatcher>
#include <QNetworkAccessManager>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

namespace LegacyFTB
{

class PackInstallTask : public InstanceTask
{
    Q_OBJECT

public:
    explicit PackInstallTask(shared_qobject_ptr<QNetworkAccessManager> network,
                             const Modpack& pack, QString version);
    ~PackInstallTask() override;

    bool canAbort() const override
    {
        return true;
    }
    bool abort() override;

protected:
    //! Entry point for tasks.
    virtual void executeTask() override;

private:
    void downloadPack();
    void unzip();
    void install();

private slots:
    void onDownloadSucceeded();
    void onDownloadFailed(QString reason);
    void onDownloadProgress(qint64 current, qint64 total);
    void onDownloadAborted();

    void onUnzipFinished();
    void onUnzipCanceled();

private: /* data */
    shared_qobject_ptr<QNetworkAccessManager> m_network;
    bool abortable = false;
    QFuture<std::optional<QStringList>> m_extractFuture;
    QFutureWatcher<std::optional<QStringList>> m_extractFutureWatcher;
    TransferProgressReporter m_progress_reporter;
    NetJob::Ptr netJobContainer;
    QString archivePath;

    Modpack m_pack;
    QString m_version;
};

}  // namespace LegacyFTB
