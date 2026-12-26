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

#include "Version.h"

#include <QDateTime>
#include <QTimeZone>

#include <utility>

#include "JsonFormat.h"
#include "VersionList.h"

using namespace Qt::StringLiterals;

Meta::Version::Version(const QString& uid, const QString& version)
    : BaseVersion(), m_uid(uid), m_version(version)
{
}

Meta::Version::~Version() = default;

QString Meta::Version::descriptor()
{
    return m_version;
}

QString Meta::Version::name()
{
    if (m_data)
    {
        return m_data->name;
    }
    return m_uid;
}

QString Meta::Version::typeString() const
{
    return m_type;
}

QDateTime Meta::Version::time() const
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return QDateTime::fromMSecsSinceEpoch(m_time * 1000, QTimeZone::UTC);
#else
    return QDateTime::fromMSecsSinceEpoch(m_time * 1000, Qt::UTC);
#endif
}

Result<> Meta::Version::parse(const QJsonObject& obj) noexcept
{
    return parseVersion(obj, this);
}

void Meta::Version::mergeFromList(const Meta::VersionPtr& other)
{
    if (other->m_provides_recommendations)
    {
        if (m_recommended != other->m_recommended)
        {
            setRecommended(other->m_recommended);
        }
    }
    if (m_type != other->m_type)
    {
        setType(other->m_type);
    }
    if (m_time != other->m_time)
    {
        setTime(other->m_time);
    }
    if (!m_requires.deepEquals(other->m_requires) ||
        !m_conflicts.deepEquals(other->m_conflicts))
    {
        setRequires(other->m_requires, other->m_conflicts);
    }
    if (m_volatile != other->m_volatile)
    {
        setVolatile(other->m_volatile);
    }
    // Only package indexes list the hash; parsed version files don't
    copySha256From(*other);
}

void Meta::Version::merge(const VersionPtr& other)
{
    mergeFromList(other);
    if (other->m_data)
    {
        setData(other->m_data);
    }
}

QString Meta::Version::localFilename() const
{
    return m_uid + u'/' + m_version + u".json"_s;
}

void Meta::Version::setType(const QString& type)
{
    m_type = type;
    if (m_parent)
    {
        m_parent->notifyVersionChanged(m_row, {BaseVersionList::TypeRole});
    }
}

void Meta::Version::setTime(qint64 time)
{
    m_time = time;
    if (m_parent)
    {
        m_parent->notifyVersionChanged(
            m_row, {VersionList::TimeRole, BaseVersionList::SortRole});
    }
}

void Meta::Version::setRequires(Meta::RequireSet required,
                                Meta::RequireSet conflicts)
{
    m_requires = std::move(required);
    m_conflicts = std::move(conflicts);
    if (m_parent)
    {
        m_parent->notifyVersionChanged(m_row, {VersionList::RequiresRole});
    }
}

void Meta::Version::setVolatile(bool value) noexcept
{
    m_volatile = value;
}

void Meta::Version::setData(const VersionFilePtr& data)
{
    m_data = data;
}

void Meta::Version::setProvidesRecommendations() noexcept
{
    m_provides_recommendations = true;
}

void Meta::Version::setRecommended(bool recommended) noexcept
{
    m_recommended = recommended;
}

void Meta::Version::attachToList(VersionList* list, int row) noexcept
{
    m_parent = list;
    m_row = row;
}

void Meta::Version::detachFromList(const VersionList* list) noexcept
{
    if (m_parent == list)
    {
        m_parent = nullptr;
        m_row = -1;
    }
}
