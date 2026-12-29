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

namespace
{
[[nodiscard]] Result<QString> hashModrinthFile(const QString& path)
{
    QFile file(path);

    // QFile::open() doesn't throw, it reports failure through its return value
    if (!file.open(QFile::ReadOnly))
    {
        qCCritical(lcModPlatform)
            << u"Failed to open JAR file in %1"_s.arg(path);
        qCCritical(lcModPlatform) << u"Reason: "_s << file.errorString();
        return Unexpected(
            u"Failed to open %1: %2"_s.arg(path, file.errorString()));
    }

    const auto hash_type = ModPlatform::ProviderCapabilities::hashType(
                               ModPlatform::Provider::MODRINTH)
                               .first();
    return ModPlatform::ProviderCapabilities::hash(
        ModPlatform::Provider::MODRINTH, &file, hash_type);
}

// CF-specific
bool shouldFilterOut(char c)
{
    return (c == 9 || c == 10 || c == 13 || c == 32);
}

[[nodiscard]] Result<QString> hashFlameFile(const QString& path)
{
    std::ifstream file_stream(QFileInfo(path).filesystemFilePath(),
                              std::ifstream::binary);
    if (!file_stream.is_open())
    {
        qCCritical(lcModPlatform)
            << u"Failed to open JAR file in %1"_s.arg(path);
        return Unexpected(u"Failed to open %1"_s.arg(path));
    }
    return QString::number(
        MurmurHash2(std::move(file_stream), 4 * MiB, shouldFilterOut));
}
}  // namespace

Hasher::Ptr createHasher(const QString& path, ModPlatform::Provider provider)
{
    switch (provider)
    {
        case ModPlatform::Provider::MODRINTH:
            return createModrinthHasher(path);
        case ModPlatform::Provider::FLAME:
            return createFlameHasher(path);
        default:
            qCCritical(lcModPlatform) << "[Hashing]"
                        << "Unrecognized mod platform!";
            return nullptr;
    }
}

Hasher::Ptr createModrinthHasher(const QString& path)
{
    return makeUniqueQObjectPtr<ModrinthHasher>(path);
}

Hasher::Ptr createFlameHasher(const QString& path)
{
    return makeUniqueQObjectPtr<FlameHasher>(path);
}

Hasher::Hasher(const QString& path, HashFunction function)
    : m_path(path), m_hash_function(function)
{
    connect(&m_watcher, &QFutureWatcherBase::finished, this,
            &Hasher::onHashFinished);
}

void Hasher::onHashFinished()
{
    if (!isRunning())
    {
        return;
    }
    auto res = m_watcher.result();
    if (!res)
    {
        emitFailed(res.error());
    }
    else
    {
        m_hash = std::move(res).value();
        emitSucceeded();
    }
}

void Hasher::executeTask()
{
    m_watcher.setFuture(QtConcurrent::run(m_hash_function, m_path));
}

FlameHasher::FlameHasher(const QString& path) : Hasher(path, hashFlameFile)
{
    setObjectName(u"FlameHasher: %1"_s.arg(path));
}

ModrinthHasher::ModrinthHasher(const QString& path)
    : Hasher(path, hashModrinthFile)
{
    setObjectName(u"ModrinthHasher: %1"_s.arg(path));
}

}  // namespace Hashing
