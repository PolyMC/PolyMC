#pragma once

#include "net/NetJob.h"
#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QNetworkAccessManager>
#include <memory>
#include <unordered_map>
#include "PackHelpers.h"
#include "QObjectPtr.h"
#include "Result.h"

namespace LegacyFTB
{

class PackFetchTask : public QObject
{
    Q_OBJECT

public:
    PackFetchTask(QNetworkAccessManager* network)
        : QObject(nullptr), m_network(network)
    {
    }
    virtual ~PackFetchTask();

    void fetch();
    void fetchPrivate(const QStringList& codes);

private:
    struct PrivatePackJob
    {
        NetJob::Ptr job;
        std::shared_ptr<QByteArray> data;
        QString code;
    };

    QNetworkAccessManager* m_network = nullptr;
    NetJob::Ptr jobPtr;
    std::unordered_map<QObject*, PrivatePackJob> m_private_jobs;

    QByteArray publicModpacksXmlFileData;
    QByteArray thirdPartyModpacksXmlFileData;

    [[nodiscard]] Result<ModpackList> parsePacks(const QByteArray& data,
                                                 PackType type) const;
    void onPrivatePackFinished();
    ModpackList publicPacks;
    ModpackList thirdPartyPacks;

protected Q_SLOTS:
    void fileDownloadFinished();
    void fileDownloadFailed(QString reason);
    void fileDownloadAborted();

Q_SIGNALS:
    void finished(ModpackList official, ModpackList thirdparty);
    void failed(QString reason);
    void aborted();

    void privateFileDownloadFinished(const Modpack& modpack);
    void privateFileDownloadFailed(QString reason, QString code);
};

}  // namespace LegacyFTB
