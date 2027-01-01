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
#include <cstring>
#include <utility>

#include "net/Request.h"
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
    void init() override
    {
        // Downloads can be retried with the same validator, don't keep the data
        // of an earlier attempt
        data.clear();
    }
    void write(const QByteArray& chunk) override
    {
        data.append(chunk);
    }
    void abort() override
    {
        QByteArray{}.swap(data);
    }
    Result<> validate() override
    {
        QByteArray payload;
        payload.swap(data);
        if (!*m_entity)
        {
            return Unexpected(u"Metadata entity is no longer valid."_s);
        }
        auto* entity = *m_entity;
        const QString filename = entity->localFilename();
        auto document = Json::requireDocument(payload, filename);
        if (!document)
        {
            qCWarning(lcMeta)
                << "Unable to parse response:" << document.error();
            return document.takeError();
        }
        auto object = Json::requireObject(document.value(), filename);
        if (!object)
        {
            qCWarning(lcMeta) << "Unable to parse response:" << object.error();
            return object.takeError();
        }
        if (auto res = entity->parseRemote(object.value(), payload); !res)
        {
            qCWarning(lcMeta) << "Unable to parse response:" << res.error();
            return res.takeError();
        }
        return {};
    }

private: /* data */
    QByteArray data;
    std::shared_ptr<Meta::BaseEntity*> m_entity;
};

static int hexDigitValue(char16_t ch) noexcept
{
    if (ch >= u'0' && ch <= u'9')
    {
        return ch - u'0';
    }
    if (ch >= u'a' && ch <= u'f')
    {
        return 10 + (ch - u'a');
    }
    if (ch >= u'A' && ch <= u'F')
    {
        return 10 + (ch - u'A');
    }
    return -1;
}

static QByteArray metaFileSha256(const QByteArray& data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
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
        if (BaseEntity* entity = *m_entityGuard)
        {
            entity->onUpdateTaskSucceeded(m_task);
        }
    }

    void onFailed(QString reason)
    {
        if (BaseEntity* entity = *m_entityGuard)
        {
            entity->onUpdateTaskFailed(m_task, reason);
        }
    }

    void onAborted()
    {
        if (BaseEntity* entity = *m_entityGuard)
        {
            entity->onUpdateTaskAborted(m_task);
        }
    }

    void onFinished()
    {
        if (BaseEntity* entity = *m_entityGuard)
        {
            entity->onUpdateTaskFinished(m_task);
        }
    }

private:
    std::shared_ptr<BaseEntity*> m_entityGuard;
    NetJob* m_task;
};
}  // namespace Meta

Meta::BaseEntity::~BaseEntity()
{
    if (m_entity_guard)
    {
        *m_entity_guard = nullptr;
    }
    if (m_update_task && m_update_task->isRunning())
    {
        m_update_task->abort();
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
    m_file_sha256 = metaFileSha256(data.value());
    return true;
}

void Meta::BaseEntity::load(Net::Mode mode)
{
    // load local file if nothing is loaded yet
    if (!isLoaded())
    {
        if (loadLocalFile())
        {
            m_load_status = LoadStatus::Local;
        }
    }
    // if we need remote update, run the update task
    if (mode == Net::Mode::Offline || !shouldStartRemoteUpdate())
    {
        if (mode == Net::Mode::Offline &&
            (!m_update_task || !m_update_task->isRunning()))
        {
            m_last_update_failed = false;
            m_last_update_aborted = false;
            m_last_update_error.clear();
        }
        return;
    }
    m_last_update_failed = false;
    m_last_update_aborted = false;
    m_last_update_error.clear();
    if (!m_entity_guard)
    {
        m_entity_guard = std::make_shared<BaseEntity*>(this);
    }
    m_update_task.reset(new NetJob(
        u"Meta::Download(%1)"_s.arg(localFilename()), APPLICATION->network()));
    m_update_task->setStatus(
        QObject::tr("Download of meta file %1").arg(localFilename()));
    const QUrl url = this->url();
    auto entry =
        APPLICATION->metacache()->resolveEntry(u"meta"_s, localFilename());
    entry->setStale(true);
    auto download = Net::Request::makeCached(url, entry);
    /*
     * The validator parses the file and loads it into the object.
     * If that fails, the file is not written to storage.
     */
    download->addValidator(new ParsingValidator(m_entity_guard));
    m_update_task->addNetAction(std::move(download));
    auto* task = m_update_task.get();
    auto* watcher = new BaseEntityUpdateWatcher(m_entity_guard, task);
    QObject::connect(task, &Task::succeeded, watcher,
                     &BaseEntityUpdateWatcher::onSucceeded);
    QObject::connect(task, &Task::failed, watcher,
                     &BaseEntityUpdateWatcher::onFailed);
    QObject::connect(task, &Task::aborted, watcher,
                     &BaseEntityUpdateWatcher::onAborted);
    QObject::connect(task, &Task::finished, watcher,
                     &BaseEntityUpdateWatcher::onFinished);
    m_update_task->start();
}

void Meta::BaseEntity::onUpdateTaskSucceeded(NetJob* task)
{
    if (m_update_task.get() != task)
    {
        return;
    }
    m_last_update_failed = false;
    m_last_update_aborted = false;
    m_last_update_error.clear();
    m_load_status = LoadStatus::Remote;
}

void Meta::BaseEntity::onUpdateTaskFailed(NetJob* task, const QString& reason)
{
    if (m_update_task.get() != task)
    {
        return;
    }
    m_last_update_failed = true;
    m_last_update_aborted = false;
    m_last_update_error = reason;
}

void Meta::BaseEntity::onUpdateTaskAborted(NetJob* task)
{
    if (m_update_task.get() != task)
    {
        return;
    }
    m_last_update_failed = false;
    m_last_update_aborted = true;
    m_last_update_error = QObject::tr("Metadata download aborted.");
}

void Meta::BaseEntity::onUpdateTaskFinished(NetJob* task)
{
    if (m_update_task.get() != task)
    {
        return;
    }
    m_update_task.reset();
}

Result<> Meta::BaseEntity::parseRemote(const QJsonObject& obj,
                                       const QByteArray& data) noexcept
{
    PTRY(parse(obj));
    m_file_sha256 = metaFileSha256(data);
    m_load_status = LoadStatus::Remote;
    return {};
}

bool Meta::BaseEntity::isLoaded() const noexcept
{
    return m_load_status > LoadStatus::NotLoaded;
}

bool Meta::BaseEntity::isUpToDate() const noexcept
{
    if (!m_has_sha256)
    {
        return true;
    }
    return m_file_sha256.size() == static_cast<qsizetype>(m_sha256.size()) &&
           std::memcmp(m_sha256.data(), m_file_sha256.constData(),
                       m_sha256.size()) == 0;
}

void Meta::BaseEntity::setSha256(QStringView sha256) noexcept
{
    if (sha256.size() != 64)
    {
        m_has_sha256 = false;
        return;
    }
    std::array<uint8_t, 32> parsed{};
    for (size_t i = 0; i < parsed.size(); ++i)
    {
        const int hi = hexDigitValue(sha256[static_cast<qsizetype>(i * 2)].unicode());
        const int lo =
            hexDigitValue(sha256[static_cast<qsizetype>(i * 2 + 1)].unicode());
        if (hi < 0 || lo < 0)
        {
            m_has_sha256 = false;
            return;
        }
        parsed[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    m_sha256 = parsed;
    m_has_sha256 = true;
}

void Meta::BaseEntity::copySha256From(const BaseEntity& other) noexcept
{
    if (other.m_has_sha256)
    {
        m_sha256 = other.m_sha256;
        m_has_sha256 = true;
    }
}

bool Meta::BaseEntity::shouldStartRemoteUpdate() const noexcept
{
    // TODO: version-locks and offline mode?
    return !m_update_task || !m_update_task->isRunning();
}

Task* Meta::BaseEntity::getCurrentTask() const
{
    if (m_update_task && m_update_task->isRunning())
    {
        return m_update_task.get();
    }
    return nullptr;
}
