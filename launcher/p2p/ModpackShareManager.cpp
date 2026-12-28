// SPDX-License-Identifier: GPL-3.0-only

#include "ModpackShareManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

#include "FileSystem.h"
#include "Logging.h"

using namespace Qt::StringLiterals;

void ModpackShare::start(const QString& pack_path, Iroh::Network network)
{
    task = std::make_unique<ModpackShareTask>(pack_path, identity, network);
    connect(task.get(), &ModpackShareTask::shareCodeReady, this,
            &ModpackShare::onCodeReady);
    connect(task.get(), &ModpackShareTask::downloadsChanged, this,
            &ModpackShare::onDownloadsChanged);
    connect(task.get(), &Task::failed, this, &ModpackShare::onFailed);
    task->start();
}

void ModpackShare::stopAndDelete(const QString& folder)
{
    m_deleted_folder = folder;
    if (!task->isRunning())
    {
        onStopped();
        return;
    }
    connect(task.get(), &Task::finished, this, &ModpackShare::onStopped);
    task->abort();
}

void ModpackShare::onCodeReady(const QString& new_code)
{
    code = new_code;
    state = State::Online;
    Q_EMIT changed();
}

void ModpackShare::onDownloadsChanged(int active, int completed)
{
    activeDownloads = active;
    completedDownloads = completed;
    Q_EMIT changed();
}

void ModpackShare::onFailed(const QString& reason)
{
    error = reason;
    state = State::Failed;
    Q_EMIT changed();
}

void ModpackShare::onStopped()
{
    FS::deletePath(m_deleted_folder);
    deleteLater();
}

ModpackShareManager::ModpackShareManager(QString folder, Iroh::Network network,
                                         QObject* parent)
    : QObject(parent), m_folder(std::move(folder)), m_network(network)
{
}

ModpackShareManager::~ModpackShareManager()
{
    // Stopping takes a moment, so let all of them do it at the same time
    for (const auto& share : m_shares)
    {
        share->disconnect(this);
        share->task->abort();
    }
    for (const auto& share : m_shares)
    {
        share->task.reset();
        if (!share->permanent)
        {
            FS::deletePath(FS::pathCombine(m_folder, share->id));
        }
    }
}

QString ModpackShareManager::indexPath() const
{
    return FS::pathCombine(m_folder, u"shares.json"_s);
}

void ModpackShareManager::load()
{
    QFile file(indexPath());
    if (file.exists())
    {
        QJsonParseError error;
        error.error = QJsonParseError::NoError;
        QJsonDocument document;
        if (file.open(QIODevice::ReadOnly))
        {
            document = QJsonDocument::fromJson(file.readAll(), &error);
        }
        if (!document.isObject())
        {
            // Don't delete packs that may still be shared
            qCWarning(lcNet)
                << "Can't load the shared instances:" << file.errorString()
                << error.errorString();
            return;
        }

        const auto entries = document.object().value(u"shares"_s).toArray();
        for (const auto& value : entries)
        {
            const auto entry = value.toObject();
            auto share = std::make_unique<ModpackShare>();
            share->id = entry.value(u"id"_s).toString();
            share->name = entry.value(u"name"_s).toString();
            share->fileName = entry.value(u"fileName"_s).toString();
            share->permanent = true;
            share->identity.key = entry.value(u"key"_s).toString().toLatin1();
            share->identity.secret = QByteArray::fromHex(
                entry.value(u"secret"_s).toString().toLatin1());
            // The ID is used as a path that gets deleted
            if (QUuid::fromString(share->id).isNull() ||
                !share->identity.isValid())
            {
                qCWarning(lcNet)
                    << "Ignoring an invalid shared instance" << share->id;
                continue;
            }
            m_shares.push_back(std::move(share));
        }
    }

    QSet<QString> known;
    for (const auto& share : m_shares)
    {
        known.insert(share->id);
    }
    const auto folders =
        QDir(m_folder).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const auto& folder : folders)
    {
        if (!known.contains(folder) && !QUuid::fromString(folder).isNull())
        {
            FS::deletePath(FS::pathCombine(m_folder, folder));
        }
    }

    for (const auto& share : m_shares)
    {
        start(*share);
    }
    Q_EMIT changed();
}

bool ModpackShareManager::save() const
{
    QJsonArray entries;
    for (const auto& share : m_shares)
    {
        if (!share->permanent)
        {
            continue;
        }
        entries.append(
            QJsonObject{{u"id"_s, share->id},
                        {u"name"_s, share->name},
                        {u"fileName"_s, share->fileName},
                        {u"key"_s, QString::fromLatin1(share->identity.key)},
                        {u"secret"_s,
                         QString::fromLatin1(share->identity.secret.toHex())}});
    }

    QSaveFile file(indexPath());
    // The keys are private
    if (!FS::ensureFolderPathExists(m_folder) ||
        !file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner) ||
        file.write(
            QJsonDocument(QJsonObject{{u"shares"_s, entries}}).toJson()) < 0 ||
        !file.commit())
    {
        qCWarning(lcNet) << "Can't save the shared instances:"
                         << file.errorString();
        return false;
    }
    return true;
}

QString ModpackShareManager::createPackPath(const QString& file_name)
{
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto folder = FS::pathCombine(m_folder, id);
    if (!FS::ensureFolderPathExists(folder))
    {
        return {};
    }
    return FS::pathCombine(folder, file_name);
}

void ModpackShareManager::discard(const QString& pack_path)
{
    FS::deletePath(QFileInfo(pack_path).path());
}

QString ModpackShareManager::add(const QString& pack_path, const QString& name,
                                 bool permanent)
{
    const QFileInfo pack(pack_path);
    auto share = std::make_unique<ModpackShare>();
    share->id = pack.dir().dirName();
    share->name = name;
    share->fileName = pack.fileName();
    share->permanent = permanent;
    share->identity = ModpackShareIdentity::generate();
    const auto id = share->id;

    m_shares.push_back(std::move(share));
    if (permanent && !save())
    {
        m_shares.pop_back();
        return {};
    }
    start(*m_shares.back());
    Q_EMIT changed();
    return id;
}

void ModpackShareManager::remove(const QString& id)
{
    auto it = m_shares.begin();
    while (it != m_shares.end() && (*it)->id != id)
    {
        ++it;
    }
    if (it == m_shares.end())
    {
        return;
    }
    auto* share = it->release();
    m_shares.erase(it);
    if (share->permanent)
    {
        save();
    }
    Q_EMIT changed();

    // Destroying the task would block until it stopped. Deleted with us if the
    // launcher quits before that.
    share->disconnect(this);
    share->setParent(this);
    share->stopAndDelete(FS::pathCombine(m_folder, share->id));
}

const ModpackShare* ModpackShareManager::find(const QString& id) const
{
    for (const auto& share : m_shares)
    {
        if (share->id == id)
        {
            return share.get();
        }
    }
    return nullptr;
}

void ModpackShareManager::start(ModpackShare& share)
{
    connect(&share, &ModpackShare::changed, this,
            &ModpackShareManager::changed);
    share.start(FS::pathCombine(m_folder, share.id, share.fileName), m_network);
}
