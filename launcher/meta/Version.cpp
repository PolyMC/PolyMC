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

#include "JsonFormat.h"

using namespace Qt::StringLiterals;

namespace
{
bool requireSetsEqual(const Meta::RequireSet& first,
                      const Meta::RequireSet& second)
{
    if (first.size() != second.size())
    {
        return false;
    }
    auto first_it = first.cbegin();
    auto second_it = second.cbegin();
    for (; first_it != first.cend(); ++first_it, ++second_it)
    {
        if (!first_it->deepEquals(*second_it))
        {
            return false;
        }
    }
    return true;
}
}  // namespace

Meta::Version::Version(const QString& uid, const QString& version)
    : BaseVersion(), m_uid(uid), m_version(version)
{
}

Meta::Version::~Version()
{
}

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
    if (other->m_providesRecommendations)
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
    if (!requireSetsEqual(m_requires, other->m_requires) ||
        !requireSetsEqual(m_conflicts, other->m_conflicts))
    {
        setRequires(other->m_requires, other->m_conflicts);
    }
    if (m_volatile != other->m_volatile)
    {
        setVolatile(other->m_volatile);
    }
    // Only package indexes list the hash; parsed version files don't
    if (!other->m_sha256.isEmpty())
    {
        m_sha256 = other->m_sha256;
    }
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
    Q_EMIT typeChanged();
}

void Meta::Version::setTime(const qint64 time)
{
    m_time = time;
    Q_EMIT timeChanged();
}

void Meta::Version::setRequires(const Meta::RequireSet& required,
                                const Meta::RequireSet& conflicts)
{
    m_requires = required;
    m_conflicts = conflicts;
    Q_EMIT requiresChanged();
}

void Meta::Version::setVolatile(bool value)
{
    m_volatile = value;
}

void Meta::Version::setData(const VersionFilePtr& data)
{
    m_data = data;
}

void Meta::Version::setProvidesRecommendations()
{
    m_providesRecommendations = true;
}

void Meta::Version::setRecommended(bool recommended)
{
    m_recommended = recommended;
}

#include "moc_Version.cpp"
