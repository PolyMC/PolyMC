/* Copyright 2015-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "BaseEntity.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <utility>

#include "net/Download.h"
#include "net/HttpMetaCache.h"
#include "net/NetJob.h"
#include "net/Validator.h"
#include "Exception.h"
#include "FileSystem.h"
#include "Json.h"

#include "BuildConfig.h"
#include "Application.h"

class ParsingValidator : public Net::Validator
{
public: /* con/des */
    explicit ParsingValidator(std::shared_ptr<Meta::BaseEntity*> entity)
        : m_entity(std::move(entity)) {};
    virtual ~ParsingValidator() {};

public: /* methods */
    bool init(QNetworkRequest&) override
    {
        // Downloads can be retried with the same validator, don't keep the data
        // of an earlier attempt
        data.clear();
        return true;
    }
    bool write(QByteArray& newData) override
    {
        this->data.append(newData);
        return true;
    }
    bool abort() override
    {
        QByteArray{}.swap(data);
        return true;
    }
    bool validate(QNetworkReply&) override
    {
        QByteArray payload;
        payload.swap(data);
        if (!m_entity || !*m_entity)
        {
            return false;
        }
        auto* entity = *m_entity;
        auto fname = entity->localFilename();
        try
        {
            auto doc = Json::requireDocument(payload, fname);
            auto obj = Json::requireObject(doc, fname);
            entity->parseRemote(obj, payload);
            return true;
        }
        catch (const Exception& e)
        {
            qWarning() << "Unable to parse response:" << e.cause();
            return false;
        }
    }

private: /* data */
    QByteArray data;
    std::shared_ptr<Meta::BaseEntity*> m_entity;
};

static QString metaFileSha256(const QByteArray& data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
}

namespace Meta
{
class BaseEntityUpdateWatcher : public QObject
{
public:
    BaseEntityUpdateWatcher(std::shared_ptr<BaseEntity*> guard, NetJob* task)
        : QObject(task), m_entityGuard(std::move(guard)), m_task(task)
    {
    }

    void onSucceeded()
    {
        if (!m_entityGuard || !*m_entityGuard)
        {
            return;
        }
        (*m_entityGuard)->onUpdateTaskSucceeded(m_task);
    }

    void onFinished()
    {
        if (!m_entityGuard || !*m_entityGuard)
        {
            return;
        }
        (*m_entityGuard)->onUpdateTaskFinished(m_task);
    }

private:
    std::shared_ptr<BaseEntity*> m_entityGuard;
    NetJob* m_task;
};
}  // namespace Meta

Meta::BaseEntity::~BaseEntity()
{
    if (m_entityGuard)
    {
        *m_entityGuard = nullptr;
    }
    if (m_updateTask && m_updateTask->isRunning())
    {
        m_updateTask->abort();
    }
}

QUrl Meta::BaseEntity::url() const
{
    auto s = APPLICATION->settings();
    QString metaOverride = s->get("MetaURLOverride").toString();
    if (metaOverride.isEmpty())
    {
        return QUrl(BuildConfig.META_URL).resolved(localFilename());
    }
    else
    {
        return QUrl(metaOverride).resolved(localFilename());
    }
}

bool Meta::BaseEntity::loadLocalFile()
{
    const QString relPath = localFilename();
    if (relPath.isEmpty() || QDir::isAbsolutePath(relPath) ||
        relPath.contains(':') || !FS::isSafeRelativePath(relPath))
    {
        qWarning() << "Refusing to load unsafe meta path:" << relPath;
        return false;
    }

    const QDir metaDir("meta");
    const QString metaRoot = QDir::cleanPath(metaDir.absolutePath());
    const QString metaPrefix =
        metaRoot.endsWith('/') ? metaRoot : metaRoot + '/';
    const QString fname = QDir::cleanPath(metaDir.absoluteFilePath(relPath));
    if (!fname.startsWith(metaPrefix))
    {
        qWarning() << "Refusing to load meta path outside meta dir:" << fname;
        return false;
    }

    if (!QFile::exists(fname))
    {
        return false;
    }
    try
    {
        const QByteArray data = FS::read(fname);
        auto doc = Json::requireDocument(data, fname);
        auto obj = Json::requireObject(doc, fname);
        parse(obj);
        m_fileSha256 = metaFileSha256(data);
        return true;
    }
    catch (const Exception& e)
    {
        qDebug()
            << QString("Unable to parse file %1: %2").arg(fname, e.cause());
        // just make sure it's gone and we never consider it again.
        QFile::remove(fname);
        return false;
    }
}

void Meta::BaseEntity::load(Net::Mode loadType)
{
    // load local file if nothing is loaded yet
    if (!isLoaded())
    {
        if (loadLocalFile())
        {
            m_loadStatus = LoadStatus::Local;
        }
    }
    // if we need remote update, run the update task
    if (loadType == Net::Mode::Offline || !shouldStartRemoteUpdate())
    {
        return;
    }
    m_updateTask =
        new NetJob(QObject::tr("Download of meta file %1").arg(localFilename()),
                   APPLICATION->network());
    auto url = this->url();
    auto entry =
        APPLICATION->metacache()->resolveEntry("meta", localFilename());
    entry->setStale(true);
    auto dl = Net::Download::makeCached(url, entry);
    /*
     * The validator parses the file and loads it into the object.
     * If that fails, the file is not written to storage.
     */
    dl->addValidator(new ParsingValidator(m_entityGuard));
    m_updateTask->addNetAction(dl);
    auto* taskPtr = m_updateTask.get();
    auto* watcher = new BaseEntityUpdateWatcher(m_entityGuard, taskPtr);
    QObject::connect(taskPtr, &Task::succeeded, watcher,
                     &BaseEntityUpdateWatcher::onSucceeded);
    QObject::connect(taskPtr, &Task::finished, watcher,
                     &BaseEntityUpdateWatcher::onFinished);
    m_updateTask->start();
}

void Meta::BaseEntity::onUpdateTaskSucceeded(NetJob* task)
{
    if (m_updateTask.get() != task)
    {
        return;
    }
    m_loadStatus = LoadStatus::Remote;
}

void Meta::BaseEntity::onUpdateTaskFinished(NetJob* task)
{
    if (m_updateTask.get() != task)
    {
        return;
    }
    m_updateTask.reset();
}

void Meta::BaseEntity::parseRemote(const QJsonObject& obj,
                                   const QByteArray& data)
{
    parse(obj);
    m_fileSha256 = metaFileSha256(data);
    m_loadStatus = LoadStatus::Remote;
}

bool Meta::BaseEntity::isLoaded() const
{
    return m_loadStatus > LoadStatus::NotLoaded;
}

bool Meta::BaseEntity::isUpToDate() const
{
    return m_sha256.isEmpty() || m_sha256 == m_fileSha256;
}

void Meta::BaseEntity::setSha256(const QString& sha256)
{
    m_sha256 = sha256;
}

bool Meta::BaseEntity::shouldStartRemoteUpdate() const
{
    // TODO: version-locks and offline mode?
    return !m_updateTask || !m_updateTask->isRunning();
}

Task::Ptr Meta::BaseEntity::getCurrentTask()
{
    if (m_updateTask && m_updateTask->isRunning())
    {
        return m_updateTask;
    }
    return nullptr;
}
