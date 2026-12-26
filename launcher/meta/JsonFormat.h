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
#include <set>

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

using RequireSet = std::set<Require>;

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
