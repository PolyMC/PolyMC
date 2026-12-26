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

#include "VersionList.h"
#include "Logging.h"

#include <QDebug>

#include <algorithm>
#include <utility>

#include "JsonFormat.h"
#include "Version.h"

using namespace Qt::StringLiterals;

namespace Meta
{
namespace
{
bool isMinecraftRequire(const Require& req)
{
    return req.uid == "net.minecraft"_L1;
}

bool isNewerVersion(const VersionPtr& first, const VersionPtr& second)
{
    return first->rawTime() > second->rawTime();
}

bool isReleaseVersion(const VersionPtr& version)
{
    return version->type() == "release"_L1;
}

// FIXME: this is dumb, we have 'recommended' as part of the metadata already...
const Meta::VersionPtr& getBetterVersion(const Meta::VersionPtr& first,
                                         const Meta::VersionPtr& second)
{
    if (!first)
    {
        return second;
    }
    if (first->type() == second->type())
    {
        // newer of same type wins
        return (first->rawTime() > second->rawTime() ? first : second);
    }
    // 'release' type wins over non-release types
    if (first->type() == "release"_L1)
    {
        return first;
    }
    if (second->type() == "release"_L1)
    {
        return second;
    }
    return (first->rawTime() > second->rawTime() ? first : second);
}
}  // namespace

VersionList::VersionList(const QString& uid, QObject* parent)
    : BaseVersionList(parent), m_uid(uid)
{
    setObjectName(u"Version list: "_s + uid);
}

VersionList::~VersionList()
{
    detachAllVersions();
}

void VersionList::detachAllVersions() noexcept
{
    for (const VersionPtr& version : std::as_const(m_versions))
    {
        version->detachFromList(this);
    }
}

Task* VersionList::getLoadTask()
{
    load(Net::Mode::Online);
    return getCurrentTask();
}

bool VersionList::isLoaded()
{
    return BaseEntity::isLoaded();
}

const BaseVersionPtr VersionList::at(int i) const
{
    return m_versions.at(i);
}

int VersionList::count() const
{
    return m_versions.size();
}

QVariant VersionList::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 ||
        index.row() >= m_versions.size() || index.parent().isValid())
    {
        return QVariant();
    }

    const VersionPtr& version = m_versions.at(index.row());

    switch (role)
    {
        case VersionPointerRole:
            return QVariant::fromValue(
                std::static_pointer_cast<BaseVersion>(version));
        case VersionRole:
        case VersionIdRole:
            return version->version();
        case ParentVersionRole:
        {
            // FIXME: HACK: this should be generic and be replaced by something
            // else. Anything that is a hard 'equals' dep is a 'parent uid'.
            const auto& requirements = version->required();
            const auto requirement_it = std::find_if(
                requirements.begin(), requirements.end(), isMinecraftRequire);
            if (requirement_it != requirements.end())
            {
                return requirement_it->equalsVersion;
            }
            return QVariant();
        }
        case TypeRole:
            return version->type();

        case UidRole:
            return version->uid();
        case TimeRole:
            return version->time();
        case RequiresRole:
            return QVariant::fromValue(version->required());
        case SortRole:
            return version->rawTime();
        case VersionPtrRole:
            return QVariant::fromValue(version);
        case RecommendedRole:
            return version->isRecommended();
        // FIXME: this should be determined in whatever view/proxy is used...
        // case LatestRole: return version == getLatestStable();
        default:
            return QVariant();
    }
}

BaseVersionList::RoleList VersionList::providesRoles() const
{
    return {VersionPointerRole, VersionRole,     VersionIdRole,
            ParentVersionRole,  TypeRole,        UidRole,
            TimeRole,           RequiresRole,    SortRole,
            RecommendedRole,    VersionPtrRole};
}

QHash<int, QByteArray> VersionList::roleNames() const
{
    QHash<int, QByteArray> roles = BaseVersionList::roleNames();
    roles.insert(UidRole, "uid");
    roles.insert(TimeRole, "time");
    roles.insert(SortRole, "sort");
    roles.insert(RequiresRole, "requires");
    return roles;
}

QString VersionList::localFilename() const
{
    return m_uid + u"/index.json"_s;
}

QString VersionList::humanReadable() const noexcept
{
    return m_name.isEmpty() ? m_uid : m_name;
}

VersionPtr VersionList::getVersion(const QString& version)
{
    VersionPtr out = m_lookup.value(version, nullptr);
    if (!out)
    {
        out = std::make_shared<Version>(m_uid, version);
        m_lookup[version] = out;
    }
    return out;
}

bool VersionList::hasVersion(const QString& version) const noexcept
{
    for (const VersionPtr& entry : m_versions)
    {
        if (entry->version() == version)
        {
            return true;
        }
    }
    return false;
}

void VersionList::setName(const QString& name)
{
    m_name = name;
    Q_EMIT nameChanged(name);
}

void VersionList::setVersions(const QVector<VersionPtr>& versions)
{
    beginResetModel();
    detachAllVersions();
    m_versions = versions;
    std::sort(m_versions.begin(), m_versions.end(), isNewerVersion);
    m_lookup.reserve(m_versions.size());
    for (int i = 0; i < m_versions.size(); ++i)
    {
        const VersionPtr& version = m_versions.at(i);
        m_lookup.insert(version->version(), version);
        version->attachToList(this, i);
    }

    // FIXME: this is dumb, we have 'recommended' as part of the metadata
    // already...
    const auto recommended_it = std::find_if(
        m_versions.constBegin(), m_versions.constEnd(), isReleaseVersion);
    m_recommended =
        recommended_it == m_versions.constEnd() ? nullptr : *recommended_it;
    endResetModel();
}

Result<> VersionList::parse(const QJsonObject& obj) noexcept
{
    return parseVersionList(obj, this);
}

void VersionList::mergeFromIndex(const VersionListPtr& other)
{
    if (m_name != other->m_name)
    {
        setName(other->m_name);
    }
    copySha256From(*other);
}

void VersionList::merge(const VersionListPtr& other)
{
    QVector<VersionPtr> incoming = other->m_versions;
    mergeParsed(other->m_name, incoming);
}

void VersionList::mergeParsed(const QString& name,
                              QVector<VersionPtr>& versions)
{
    if (m_name != name)
    {
        setName(name);
    }

    std::sort(versions.begin(), versions.end(), isNewerVersion);

    // TODO: do not reset the whole model. maybe?
    beginResetModel();
    detachAllVersions();
    m_versions.clear();
    m_recommended.reset();
    m_versions.reserve(versions.size());
    m_lookup.reserve(versions.size());
    if (versions.isEmpty())
    {
        qCWarning(lcMeta) << "Empty list loaded ...";
    }
    for (VersionPtr& version : versions)
    {
        // we already have the version. merge the contents, and keep using the
        // object everyone already has
        const auto existing_it = m_lookup.constFind(version->version());
        if (existing_it != m_lookup.cend())
        {
            const VersionPtr existing = existing_it.value();
            existing->detachFromList(this);
            existing->mergeFromList(version);
            version = existing;
        }
        else
        {
            // keyed by version, like everywhere else (getVersion() looks it up
            // like that)
            m_lookup.insert(version->version(), version);
        }
        version->attachToList(this, static_cast<int>(m_versions.size()));
        m_versions.append(version);
        m_recommended = getBetterVersion(m_recommended, version);
    }
    m_versions.shrink_to_fit();
    endResetModel();
}

void VersionList::notifyVersionChanged(int row, const QList<int>& roles)
{
    if (row < 0 || row >= m_versions.size())
    {
        return;
    }
    Q_EMIT dataChanged(index(row), index(row), roles);
}

BaseVersionPtr VersionList::getRecommended() const
{
    return m_recommended;
}

}  // namespace Meta

#include "moc_VersionList.cpp"
