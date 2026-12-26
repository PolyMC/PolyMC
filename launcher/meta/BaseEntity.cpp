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
#include "Logging.h"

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
#include "FileSystem.h"
#include "Json.h"

#include "BuildConfig.h"
#include "Application.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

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
    bool write(QByteArray& chunk) override
    {
        data.append(chunk);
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
        if (!*m_entity)
        {
            return false;
        }
        auto* entity = *m_entity;
        const QString filename = entity->localFilename();
        const auto document = Json::requireDocument(payload, filename);
        if (!document)
        {
            qCWarning(lcMeta)
                << "Unable to parse response:" << document.error();
            return false;
        }
        const auto object = Json::requireObject(document.value(), filename);
        if (!object)
        {
            qCWarning(lcMeta) << "Unable to parse response:" << object.error();
            return false;
        }
        if (const auto res = entity->parseRemote(object.value(), payload); !res)
        {
            qCWarning(lcMeta) << "Unable to parse response:" << res.error();
            return false;
        }
        return true;
    }

private: /* data */
    QByteArray data;
    std::shared_ptr<Meta::BaseEntity*> m_entity;
};

static QString metaFileSha256(const QByteArray& data)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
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
        if (!*m_entityGuard)
        {
            return;
        }
        (*m_entityGuard)->onUpdateTaskSucceeded(m_task);
    }

    void onFinished()
    {
        if (!*m_entityGuard)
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
    *m_entityGuard = nullptr;
    if (m_updateTask && m_updateTask->isRunning())
    {
        m_updateTask->abort();
    }
}

QUrl Meta::BaseEntity::url() const
{
    const auto settings = APPLICATION->settings();
    const QString meta_override =
        settings->get(u"MetaURLOverride"_s).toString();
    if (meta_override.isEmpty())
    {
        return QUrl(BuildConfig.META_URL).resolved(QUrl(localFilename()));
    }
    else
    {
        return QUrl(meta_override).resolved(QUrl(localFilename()));
    }
}

bool Meta::BaseEntity::loadLocalFile()
{
    const QString relative_path = localFilename();
    const auto resolved =
        relative_path.contains(u':')
            ? std::nullopt
            : FS::resolvePathInside(QStringLiteral("meta"), relative_path);
    if (!resolved)
    {
        qCWarning(lcMeta) << "Refusing to load unsafe meta path:"
                          << relative_path;
        return false;
    }
    const QString filename = *resolved;

    if (!QFile::exists(filename))
    {
        return false;
    }
    const auto data = FS::read(filename);
    if (!data)
    {
        qCDebug(lcMeta)
            << u"Unable to parse file %1: %2"_s.arg(filename, data.error());
        // just make sure it's gone and we never consider it again.
        QFile::remove(filename);
        return false;
    }
    const auto document = Json::requireDocument(data.value(), filename);
    if (!document)
    {
        qCDebug(lcMeta)
            << u"Unable to parse file %1: %2"_s.arg(filename, document.error());
        // just make sure it's gone and we never consider it again.
        QFile::remove(filename);
        return false;
    }
    const auto object = Json::requireObject(document.value(), filename);
    if (!object)
    {
        qCDebug(lcMeta)
            << u"Unable to parse file %1: %2"_s.arg(filename, object.error());
        // just make sure it's gone and we never consider it again.
        QFile::remove(filename);
        return false;
    }
    if (const auto res = parse(object.value()); !res)
    {
        qCDebug(lcMeta)
            << u"Unable to parse file %1: %2"_s.arg(filename, res.error());
        // just make sure it's gone and we never consider it again.
        QFile::remove(filename);
        return false;
    }
    m_fileSha256 = metaFileSha256(data.value());
    return true;
}

void Meta::BaseEntity::load(Net::Mode mode)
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
    if (mode == Net::Mode::Offline || !shouldStartRemoteUpdate())
    {
        return;
    }
    m_updateTask.reset(
        new NetJob(QObject::tr("Download of meta file %1").arg(localFilename()),
                   APPLICATION->network()));
    const QUrl url = this->url();
    auto entry =
        APPLICATION->metacache()->resolveEntry(u"meta"_s, localFilename());
    entry->setStale(true);
    auto download = Net::Download::makeCached(url, entry);
    /*
     * The validator parses the file and loads it into the object.
     * If that fails, the file is not written to storage.
     */
    download->addValidator(new ParsingValidator(m_entityGuard));
    m_updateTask->addNetAction(std::move(download));
    auto* task = m_updateTask.get();
    auto* watcher = new BaseEntityUpdateWatcher(m_entityGuard, task);
    QObject::connect(task, &Task::succeeded, watcher,
                     &BaseEntityUpdateWatcher::onSucceeded);
    QObject::connect(task, &Task::finished, watcher,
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

Result<> Meta::BaseEntity::parseRemote(const QJsonObject& obj,
                                       const QByteArray& data) noexcept
{
    if (auto res = parse(obj); !res)
    {
        return Unexpected(std::move(res).error());
    }
    m_fileSha256 = metaFileSha256(data);
    m_loadStatus = LoadStatus::Remote;
    return {};
}

bool Meta::BaseEntity::isLoaded() const noexcept
{
    return m_loadStatus > LoadStatus::NotLoaded;
}

bool Meta::BaseEntity::isUpToDate() const noexcept
{
    return m_sha256.isEmpty() || m_sha256 == m_fileSha256;
}

void Meta::BaseEntity::setSha256(const QString& sha256) noexcept
{
    m_sha256 = sha256;
}

bool Meta::BaseEntity::shouldStartRemoteUpdate() const noexcept
{
    // TODO: version-locks and offline mode?
    return !m_updateTask || !m_updateTask->isRunning();
}

Task* Meta::BaseEntity::getCurrentTask() const
{
    if (m_updateTask && m_updateTask->isRunning())
    {
        return m_updateTask.get();
    }
    return nullptr;
}
