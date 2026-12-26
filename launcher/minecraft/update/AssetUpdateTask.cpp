#include "AssetUpdateTask.h"
#include "Logging.h"

#include "minecraft/LaunchProfile.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "net/ChecksumValidator.h"
#include "net/Download.h"
#include "minecraft/AssetsUtils.h"

#include "Application.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDebug>
#include <QFile>
#include <QUrl>

using namespace Qt::StringLiterals;

static bool localFileMatches(const QString& path, const QByteArray& sha1)
{
    QFile file(path);
    if (sha1.isEmpty() || !file.open(QIODevice::ReadOnly))
    {
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha1);
    return hash.addData(&file) && hash.result() == sha1;
}

AssetUpdateTask::AssetUpdateTask(MinecraftInstance* instance)
    : m_inst(instance)
{
}

AssetUpdateTask::~AssetUpdateTask()
{
}

void AssetUpdateTask::executeTask()
{
    setStatus(tr("Updating assets index"));
    const auto components = m_inst->getPackProfile();
    const auto profile = components->getProfile();
    const auto assets = profile->getMinecraftAssets();
    if (!AssetsUtils::isValidAssetsId(assets->id))
    {
        emitFailed(tr("Invalid assets index ID: %1").arg(assets->id));
        return;
    }
    const QUrl index_url(assets->url);
    const QString local_path = assets->id + u".json"_s;
    auto job = new NetJob(tr("Asset index for %1").arg(m_inst->name()),
                          APPLICATION->network());
    job->setStatusSubject(tr("Updating assets index"));

    auto metacache = APPLICATION->metacache();
    auto entry = metacache->resolveEntry(u"asset_indexes"_s, local_path);
    const auto hex_sha1 = assets->sha1.toLatin1();
    qCDebug(lcMinecraft) << "Asset index SHA1:" << hex_sha1;
    const auto raw_sha1 = QByteArray::fromHex(hex_sha1);
    entry->setStale(!localFileMatches(entry->getFullPath(), raw_sha1));
    auto download = Net::Download::makeCached(index_url, entry);
    if (assets->size > 0)
    {
        download->setExpectedSize(assets->size);
    }
    download->addValidator(
        new Net::ChecksumValidator(QCryptographicHash::Sha1, raw_sha1));
    job->addNetAction(std::move(download));

    downloadJob.reset(job);

    connect(downloadJob.get(), &NetJob::succeeded, this,
            &AssetUpdateTask::assetIndexFinished);
    connect(downloadJob.get(), &NetJob::failed, this,
            &AssetUpdateTask::assetIndexFailed);
    connect(downloadJob.get(), &NetJob::aborted, this,
            &AssetUpdateTask::downloadAborted);
    connect(downloadJob.get(), &NetJob::status, this,
            &AssetUpdateTask::setStatus);
    connect(downloadJob.get(), &NetJob::progress, this,
            &AssetUpdateTask::setProgress);
    connect(downloadJob.get(), &NetJob::progressFormat, this,
            &AssetUpdateTask::setProgressFormat);
    connect(downloadJob.get(), &NetJob::details, this, &Task::details);

    qCDebug(lcMinecraft) << m_inst->name() << ": Starting asset index download";
    downloadJob->start();
}

bool AssetUpdateTask::canAbort() const
{
    return true;
}

void AssetUpdateTask::assetIndexFinished()
{
    AssetsIndex index;
    qCDebug(lcMinecraft) << m_inst->name() << ": Finished asset index download";

    const auto components = m_inst->getPackProfile();
    const auto profile = components->getProfile();
    const auto assets = profile->getMinecraftAssets();
    if (!AssetsUtils::isValidAssetsId(assets->id))
    {
        emitFailed(tr("Invalid assets index ID: %1").arg(assets->id));
        return;
    }

    auto metacache = APPLICATION->metacache();
    const auto entry =
        metacache->resolveEntry(u"asset_indexes"_s, assets->id + u".json"_s);
    // FIXME: this looks like a job for a generic validator based on json
    // schema?
    if (!AssetsUtils::loadAssetsIndexJson(assets->id, entry->getFullPath(),
                                          index))
    {
        metacache->evictEntry(entry);
        emitFailed(tr("Failed to read the assets index!"));
        return;
    }

    auto job = index.getDownloadJob();
    if (job)
    {
        job->setStatusSubject(tr("Downloading"), tr("asset"), tr("assets"));
        downloadJob = std::move(job);
        connect(downloadJob.get(), &NetJob::succeeded, this,
                &AssetUpdateTask::emitSucceeded);
        connect(downloadJob.get(), &NetJob::failed, this,
                &AssetUpdateTask::assetsFailed);
        connect(downloadJob.get(), &NetJob::aborted, this,
                &AssetUpdateTask::downloadAborted);
        connect(downloadJob.get(), &NetJob::status, this,
                &AssetUpdateTask::setStatus);
        connect(downloadJob.get(), &NetJob::progress, this,
                &AssetUpdateTask::setProgress);
        connect(downloadJob.get(), &NetJob::progressFormat, this,
                &AssetUpdateTask::setProgressFormat);
        connect(downloadJob.get(), &NetJob::details, this, &Task::details);
        downloadJob->start();
        return;
    }
    emitSucceeded();
}

void AssetUpdateTask::assetIndexFailed(QString reason)
{
    qCDebug(lcMinecraft) << m_inst->name() << ": Failed asset index download";
    // Keep going with the index we already have, if any. This fails properly if
    // there is none.
    logWarning(tr("Failed to download the assets index:\n%1").arg(reason));
    assetIndexFinished();
}

void AssetUpdateTask::downloadAborted()
{
    emitFailed(tr("Aborted"));
}

void AssetUpdateTask::assetsFailed(QString reason)
{
    // Missing assets only mean missing sounds or translations, so don't stop
    // the game from launching
    logWarning(tr("Failed to download assets:\n%1").arg(reason));
    emitSucceeded();
}

bool AssetUpdateTask::abort()
{
    if (downloadJob)
    {
        return downloadJob->abort();
    }
    else
    {
        qCWarning(lcMinecraft) << "Prematurely aborted AssetUpdateTask";
        if (isRunning())
        {
            emitAborted();
        }
    }
    return true;
}

#include "moc_AssetUpdateTask.cpp"
