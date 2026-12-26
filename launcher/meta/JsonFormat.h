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

#include <QHash>
#include <QJsonObject>
#include <QString>

#include "Result.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace Meta
{
class Index;
class Version;
class VersionList;

enum class MetadataVersion
{
    Invalid = -1,
    InitialRelease = 1
};

struct Require
{
    bool operator==(const Require& rhs) const noexcept
    {
        return uid == rhs.uid;
    }
    bool operator<(const Require& rhs) const noexcept
    {
        return uid < rhs.uid;
    }
    bool deepEquals(const Require& rhs) const noexcept
    {
        return uid == rhs.uid && equalsVersion == rhs.equalsVersion &&
               suggests == rhs.suggests;
    }
    QString uid;
    QString equalsVersion;
    QString suggests;
};

inline Q_DECL_PURE_FUNCTION size_t qHash(const Require& key,
                                         size_t seed = 0) Q_DECL_NOTHROW
{
    return qHash(key.uid, seed);
}

class RequireSet
{
public:
    using value_type = Require;
    using const_iterator = std::vector<Require>::const_iterator;
    using iterator = std::vector<Require>::const_iterator;

    [[nodiscard]] bool empty() const noexcept
    {
        return m_items.empty();
    }
    [[nodiscard]] size_t size() const noexcept
    {
        return m_items.size();
    }
    void reserve(size_t count)
    {
        m_items.reserve(count);
    }
    void clear() noexcept
    {
        m_items.clear();
    }

    [[nodiscard]] const_iterator begin() const noexcept
    {
        return m_items.cbegin();
    }
    [[nodiscard]] const_iterator end() const noexcept
    {
        return m_items.cend();
    }
    [[nodiscard]] const_iterator cbegin() const noexcept
    {
        return m_items.cbegin();
    }
    [[nodiscard]] const_iterator cend() const noexcept
    {
        return m_items.cend();
    }

    [[nodiscard]] const_iterator find(const Require& key) const noexcept
    {
        const auto it = std::lower_bound(m_items.cbegin(), m_items.cend(), key);
        if (it != m_items.cend() && *it == key)
        {
            return it;
        }
        return m_items.cend();
    }

    [[nodiscard]] size_t count(const Require& key) const noexcept
    {
        return find(key) != m_items.cend() ? 1 : 0;
    }

    bool insert(const Require& value)
    {
        const auto it = std::lower_bound(m_items.begin(), m_items.end(), value);
        if (it != m_items.end() && *it == value)
        {
            return false;
        }
        m_items.insert(it, value);
        return true;
    }

    bool insert(Require&& value)
    {
        const auto it = std::lower_bound(m_items.begin(), m_items.end(), value);
        if (it != m_items.end() && *it == value)
        {
            return false;
        }
        m_items.insert(it, std::move(value));
        return true;
    }

    [[nodiscard]] bool operator==(const RequireSet& other) const noexcept
    {
        return m_items == other.m_items;
    }

    [[nodiscard]] bool deepEquals(const RequireSet& other) const noexcept
    {
        if (m_items.size() != other.m_items.size())
        {
            return false;
        }
        for (size_t i = 0; i < m_items.size(); ++i)
        {
            if (!m_items[i].deepEquals(other.m_items[i]))
            {
                return false;
            }
        }
        return true;
    }

private:
    std::vector<Require> m_items;
};

[[nodiscard]] Result<> parseIndex(const QJsonObject& obj, Index* ptr) noexcept;
[[nodiscard]] Result<> parseVersion(const QJsonObject& obj,
                                    Version* ptr) noexcept;
[[nodiscard]] Result<> parseVersionList(const QJsonObject& obj,
                                        VersionList* ptr) noexcept;

MetadataVersion parseFormatVersion(const QJsonObject& obj,
                                   bool required = true) noexcept;
void serializeFormatVersion(QJsonObject& obj, MetadataVersion version) noexcept;

// FIXME: this has a different shape than the others...FIX IT!?
[[nodiscard]] Result<> parseRequires(
    const QJsonObject& obj, RequireSet* ptr,
    const QString& key = QStringLiteral("requires")) noexcept;
void serializeRequires(
    QJsonObject& obj, const RequireSet* ptr,
    const QString& key = QStringLiteral("requires")) noexcept;
MetadataVersion currentFormatVersion() noexcept;
}  // namespace Meta
