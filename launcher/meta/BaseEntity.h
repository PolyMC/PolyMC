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

#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QStringView>
#include <QUrl>

#include <array>
#include <cstdint>
#include <memory>

#include "Result.h"
#include "net/Mode.h"
#include "net/NetJob.h"
#include "tasks/Task.h"

namespace Meta
{
class BaseEntity
{
public: /* types */
    using Ptr = std::shared_ptr<BaseEntity>;
    enum class LoadStatus : uint8_t
    {
        NotLoaded,
        Local,
        Remote
    };

public:
    BaseEntity() = default;
    BaseEntity(const BaseEntity&) = delete;
    BaseEntity& operator=(const BaseEntity&) = delete;
    BaseEntity(BaseEntity&&) = delete;
    BaseEntity& operator=(BaseEntity&&) = delete;
    virtual ~BaseEntity();

    [[nodiscard]] virtual Result<> parse(const QJsonObject& obj) noexcept = 0;
    [[nodiscard]] Result<> parseRemote(const QJsonObject& obj,
                                       const QByteArray& data) noexcept;

    virtual QString localFilename() const = 0;
    virtual QUrl url() const;

    bool isLoaded() const noexcept;
    // False when the index that lists this entity expects a different file
    bool isUpToDate() const noexcept;
    bool shouldStartRemoteUpdate() const noexcept;

    void load(Net::Mode mode);
    Task* getCurrentTask() const;
    [[nodiscard]] bool lastUpdateFailed() const noexcept
    {
        return m_last_update_failed;
    }
    [[nodiscard]] bool lastUpdateAborted() const noexcept
    {
        return m_last_update_aborted;
    }
    [[nodiscard]] const QString& lastUpdateError() const noexcept
    {
        return m_last_update_error;
    }

public: /* for parsers */
    void setSha256(QStringView sha256) noexcept;

protected: /* methods */
    bool loadLocalFile();
    void copySha256From(const BaseEntity& other) noexcept;

protected: /* data */
    // The SHA-256 the parent index lists, and that of the loaded file (raw 32B)
    std::array<uint8_t, 32> m_sha256{};
    QByteArray m_file_sha256;

private:
    friend class BaseEntityUpdateWatcher;
    void onUpdateTaskSucceeded(NetJob* task);
    void onUpdateTaskFailed(NetJob* task, const QString& reason);
    void onUpdateTaskAborted(NetJob* task);
    void onUpdateTaskFinished(NetJob* task);

    NetJob::Ptr m_update_task;
    // Lazily allocated only when an async download is started in load()
    std::shared_ptr<BaseEntity*> m_entity_guard;
    QString m_last_update_error;
    LoadStatus m_load_status = LoadStatus::NotLoaded;
    bool m_has_sha256 = false;
    bool m_last_update_failed = false;
    bool m_last_update_aborted = false;
};
}  // namespace Meta
