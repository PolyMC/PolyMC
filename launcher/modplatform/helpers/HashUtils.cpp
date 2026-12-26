#include "HashUtils.h"
#include "Logging.h"

#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QtConcurrentRun>

#include <filesystem>
#include <fstream>
#include <utility>

#include <MurmurHash2.h>

using namespace Qt::StringLiterals;

namespace Hashing
{

static ModPlatform::ProviderCapabilities HashProviderCaps;

Hasher::Ptr createHasher(QString file_path, ModPlatform::Provider provider)
{
    switch (provider)
    {
        case ModPlatform::Provider::MODRINTH:
            return createModrinthHasher(file_path);
        case ModPlatform::Provider::FLAME:
            return createFlameHasher(file_path);
        default:
            qCCritical(lcModPlatform) << "[Hashing]"
                        << "Unrecognized mod platform!";
            return nullptr;
    }
}

Hasher::Ptr createModrinthHasher(QString file_path)
{
    return makeUniqueQObjectPtr<ModrinthHasher>(file_path);
}

Hasher::Ptr createFlameHasher(QString file_path)
{
    return makeUniqueQObjectPtr<FlameHasher>(file_path);
}

static QString hashModrinthFile(const QString& path)
{
    QFile file(path);

    // QFile::open() doesn't throw, it reports failure through its return value
    if (!file.open(QFile::ReadOnly))
    {
        qCCritical(lcModPlatform) << u"Failed to open JAR file in %1"_s.arg(path);
        qCCritical(lcModPlatform) << u"Reason: "_s << file.errorString();
        return {};
    }

    auto hash_type =
        HashProviderCaps.hashType(ModPlatform::Provider::MODRINTH).first();
    return HashProviderCaps.hash(ModPlatform::Provider::MODRINTH, &file,
                                 hash_type);
}

// CF-specific
static bool shouldFilterOut(char c)
{
    return (c == 9 || c == 10 || c == 13 || c == 32);
}

static QString hashFlameFile(const QString& path)
{
    std::ifstream file_stream(QFileInfo(path).filesystemFilePath(),
                              std::ifstream::binary);
    if (!file_stream.is_open())
    {
        qCCritical(lcModPlatform) << u"Failed to open JAR file in %1"_s.arg(path);
        return {};
    }
    return QString::number(
        MurmurHash2(std::move(file_stream), 4 * MiB, shouldFilterOut));
}

Hasher::Hasher(QString file_path, HashFunction hash_function)
    : m_path(std::move(file_path)), m_hash_function(hash_function)
{
    connect(&m_watcher, &QFutureWatcher<QString>::finished, this,
            &Hasher::onHashFinished);
}

void Hasher::onHashFinished()
{
    if (!isRunning())
    {
        return;
    }
    m_hash = m_watcher.result();
    if (m_hash.isEmpty())
    {
        emitFailed(u"Failed to hash file."_s);
    }
    else
    {
        emitSucceeded();
    }
}

void Hasher::executeTask()
{
    m_watcher.setFuture(QtConcurrent::run(m_hash_function, m_path));
}

FlameHasher::FlameHasher(QString file_path) : Hasher(file_path, hashFlameFile)
{
    setObjectName(u"FlameHasher: %1"_s.arg(file_path));
}

ModrinthHasher::ModrinthHasher(QString file_path)
    : Hasher(file_path, hashModrinthFile)
{
    setObjectName(u"ModrinthHasher: %1"_s.arg(file_path));
}

}  // namespace Hashing
