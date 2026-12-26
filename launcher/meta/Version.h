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
#include <QObject>
#include <QString>
#include <memory>

#include "minecraft/VersionFile.h"

#include "BaseEntity.h"

#include "JsonFormat.h"

namespace Meta
{
class Version;
using VersionPtr = std::shared_ptr<Version>;

class Version : public QObject, public BaseVersion, public BaseEntity
{
    Q_OBJECT

public: /* con/des */
    explicit Version(const QString& uid, const QString& version);
    virtual ~Version();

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

public:  // for usage by format parsers only
    void setType(const QString& type);
    void setTime(const qint64 time);
    void setRequires(const Meta::RequireSet& required,
                     const Meta::RequireSet& conflicts);
    void setVolatile(bool value);
    void setRecommended(bool recommended);
    void setProvidesRecommendations();
    void setData(const VersionFilePtr& data);

Q_SIGNALS:
    void typeChanged();
    void timeChanged();
    void requiresChanged();

private:
    bool m_providesRecommendations = false;
    bool m_recommended = false;
    QString m_name;
    QString m_uid;
    QString m_version;
    QString m_type;
    qint64 m_time = 0;
    Meta::RequireSet m_requires;
    Meta::RequireSet m_conflicts;
    bool m_volatile = false;
    VersionFilePtr m_data;
};
}  // namespace Meta
