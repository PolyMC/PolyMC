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

#include "BaseVersion.h"

#include <QDateTime>
#include <QJsonObject>
#include <QString>
#include <memory>

#include "minecraft/VersionFile.h"

#include "BaseEntity.h"
#include "JsonFormat.h"

namespace Meta
{
class Version;
class VersionList;
using VersionPtr = std::shared_ptr<Version>;

class Version : public BaseVersion, public BaseEntity
{
public: /* con/des */
    explicit Version(const QString& uid, const QString& version);
    ~Version() override;

    QString descriptor() override;
    QString name() override;
    QString typeString() const override;

    QString uid() const noexcept
    {
        return m_uid;
    }
    QString version() const noexcept
    {
        return m_version;
    }
    QString type() const noexcept
    {
        return m_type;
    }
    QDateTime time() const;
    qint64 rawTime() const noexcept
    {
        return m_time;
    }
    const Meta::RequireSet& required() const noexcept
    {
        return m_requires;
    }
    VersionFilePtr data() const noexcept
    {
        return m_data;
    }
    bool isRecommended() const noexcept
    {
        return m_recommended;
    }
    bool isLoaded() const noexcept
    {
        return m_data != nullptr;
    }

    void merge(const VersionPtr& other);
    void mergeFromList(const VersionPtr& other);
    [[nodiscard]] Result<> parse(const QJsonObject& obj) noexcept override;

    QString localFilename() const override;

public:  // for usage by format parsers and VersionList
    void setType(const QString& type);
    void setTime(qint64 time);
    void setRequires(Meta::RequireSet required, Meta::RequireSet conflicts);
    void setVolatile(bool value) noexcept;
    void setData(const VersionFilePtr& data);
    void setProvidesRecommendations() noexcept;
    void setRecommended(bool recommended) noexcept;

    void attachToList(VersionList* list, int row) noexcept;
    void detachFromList(const VersionList* list) noexcept;

private:
    QString m_uid;
    QString m_version;
    QString m_type;
    qint64 m_time = 0;
    Meta::RequireSet m_requires;
    Meta::RequireSet m_conflicts;
    VersionFilePtr m_data;
    VersionList* m_parent = nullptr;
    int m_row = -1;
    bool m_provides_recommendations = false;
    bool m_recommended = false;
    bool m_volatile = false;
};
}  // namespace Meta
