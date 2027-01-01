// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "ModpackResolver.h"

#include "Json.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <limits>
#include <utility>

using namespace Qt::StringLiterals;

namespace ModPlatform
{

namespace
{

QString normalizeLookupKey(const QString& value)
{
    QString out;
    out.reserve(value.size());
    for (const QChar ch : value)
    {
        if (ch.isLetterOrNumber())
        {
            out.append(ch.toLower());
        }
    }
    return out;
}

void setFailureKind(ResolveFailureKind* out, ResolveFailureKind kind) noexcept
{
    if (out)
    {
        *out = kind;
    }
}

Result<int> resolveUniqueIndex(const QVector<int>& exact,
                               const QVector<int>& ci,
                               const QString& not_found_msg,
                               const QString& ambiguous_msg,
                               ResolveFailureKind* failure_kind,
                               const QVector<int>& fallback = {})
{
    const QVector<int>& matches =
        !exact.isEmpty() ? exact : (!ci.isEmpty() ? ci : fallback);
    if (matches.size() == 1)
    {
        return matches.first();
    }
    if (matches.size() > 1)
    {
        setFailureKind(failure_kind, ResolveFailureKind::UsageError);
        return Unexpected(ambiguous_msg);
    }
    setFailureKind(failure_kind, ResolveFailureKind::NotFound);
    return Unexpected(not_found_msg);
}

bool compareFlameFileDesc(const Flame::IndexedVersion& lhs,
                          const Flame::IndexedVersion& rhs) noexcept
{
    return lhs.fileId > rhs.fileId;
}

bool isGtnhDefaultAlias(const QString& lower_pack)
{
    return lower_pack == "gtnh"_L1 || lower_pack == "gt-new-horizons"_L1 ||
           lower_pack == "gtnewhorizons"_L1 || lower_pack == Gtnh::k_meta_uid;
}

}  // namespace

bool isAllAsciiDigits(QStringView value) noexcept
{
    if (value.isEmpty())
    {
        return false;
    }
    for (const QChar ch : value)
    {
        if (ch < u'0' || ch > u'9')
        {
            return false;
        }
    }
    return true;
}

bool parsePositiveInt32(QStringView value, int& out) noexcept
{
    if (!isAllAsciiDigits(value))
    {
        return false;
    }
    bool ok = false;
    const int parsed = value.toInt(&ok);
    if (!ok || parsed <= 0)
    {
        return false;
    }
    out = parsed;
    return true;
}

bool parsePositiveInt64(QStringView value, int64_t& out) noexcept
{
    if (!isAllAsciiDigits(value))
    {
        return false;
    }
    bool ok = false;
    const qint64 parsed = value.toLongLong(&ok);
    if (!ok || parsed <= 0)
    {
        return false;
    }
    out = parsed;
    return true;
}

Result<> validateRemoteModpackUrl(const QUrl& url, bool allow_http)
{
    if (!url.isValid() || url.isEmpty())
    {
        return Unexpected(u"Resolved modpack URL is invalid."_s);
    }
    const QString scheme = url.scheme().toLower();
    if (url.isLocalFile() || scheme == "file"_L1)
    {
        return Unexpected(
            u"Refusing local file:// URL returned by remote modpack API."_s);
    }
    const bool scheme_ok =
        scheme == "https"_L1 || (allow_http && scheme == "http"_L1);
    if (!scheme_ok)
    {
        return Unexpected(
            allow_http
                ? u"Refusing modpack URL with unsupported scheme '%1' "
                  "(expected http or https)."_s.arg(scheme)
                : u"Refusing modpack URL with unsupported scheme '%1' "
                  "(expected https)."_s.arg(scheme));
    }
    if (url.host().isEmpty())
    {
        return Unexpected(u"Refusing modpack URL without a host."_s);
    }
    if (!url.userInfo().isEmpty())
    {
        return Unexpected(
            u"Refusing modpack URL containing embedded credentials."_s);
    }
    return {};
}

Result<QUrl> validateSolderBaseUrl(const QString& raw)
{
    const QString trimmed = raw.trimmed();
    const QUrl url(trimmed, QUrl::TolerantMode);
    if (const auto res = validateRemoteModpackUrl(url, true); !res)
    {
        return Unexpected(res.error());
    }
    if (url.hasQuery() || url.hasFragment())
    {
        return Unexpected(
            u"Refusing Technic Solder base URL with query or fragment."_s);
    }
    QUrl normalized = url;
    QString path = normalized.path(QUrl::FullyEncoded);
    while (path.endsWith(u'/'))
    {
        path.chop(1);
    }
    normalized.setPath(path, QUrl::StrictMode);
    return normalized;
}

QUrl appendEncodedUrlPath(const QUrl& base,
                          const QStringList& encoded_segments)
{
    QUrl out = base;
    QString path = out.path(QUrl::FullyEncoded);
    while (path.endsWith(u'/'))
    {
        path.chop(1);
    }
    for (const QString& seg : encoded_segments)
    {
        path.append(u'/');
        path.append(seg);
    }
    out.setPath(path, QUrl::TolerantMode);
    return out;
}

QString sanitizeRemoteDisplayUrl(const QString& raw)
{
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty())
    {
        return {};
    }
    for (const QChar ch : trimmed)
    {
        const ushort code = ch.unicode();
        if (code < 0x20U || code == 0x7fU)
        {
            return {};
        }
    }
    const QUrl url(trimmed, QUrl::TolerantMode);
    if (!url.isValid() || url.isLocalFile() || url.host().isEmpty())
    {
        return {};
    }
    const QString scheme = url.scheme().toLower();
    if (scheme != "http"_L1 && scheme != "https"_L1)
    {
        return {};
    }
    return url.toString(QUrl::RemoveUserInfo | QUrl::RemoveQuery |
                        QUrl::RemoveFragment);
}

FlameFilesPageInfo parseFlameFilesPagination(const QJsonObject& root,
                                             int current_index,
                                             int fetched_count,
                                             int pages_fetched) noexcept
{
    constexpr int k_default_page_size = 50;
    constexpr int k_max_pages = 20;

    if (pages_fetched >= k_max_pages || fetched_count <= 0 ||
        current_index < 0)
    {
        return {};
    }

    const QJsonObject pagination = Json::ensureObject(root, "pagination");
    if (pagination.isEmpty())
    {
        return {};
    }

    const int result_count =
        Json::ensureInteger(pagination, "resultCount", fetched_count);
    const int total_count = Json::ensureInteger(pagination, "totalCount", 0);
    const int page_size =
        Json::ensureInteger(pagination, "pageSize", k_default_page_size);

    const int effective_count =
        result_count > 0 ? qMin(result_count, fetched_count) : fetched_count;
    if (effective_count <= 0 ||
        current_index > std::numeric_limits<int>::max() - effective_count)
    {
        return {};
    }

    const int next_index = current_index + effective_count;
    const bool has_more = total_count > 0
                              ? (next_index < total_count)
                              : (page_size > 0 && effective_count >= page_size);
    return {next_index, has_more};
}

QString packPlatformKey(PackPlatform platform)
{
    switch (platform)
    {
        case PackPlatform::CurseForge:
            return u"curseforge"_s;
        case PackPlatform::Modrinth:
            return u"modrinth"_s;
        case PackPlatform::FTB:
            return u"ftb"_s;
        case PackPlatform::ATLauncher:
            return u"atlauncher"_s;
        case PackPlatform::Technic:
            return u"technic"_s;
        case PackPlatform::GTNH:
            return u"gtnh"_s;
    }
    return u"unknown"_s;
}

Result<ModpackSpec> parseModpackSpec(const QString& raw)
{
    const QString trimmed = raw.trimmed();
    const qsizetype colon = trimmed.indexOf(u':');
    if (colon <= 0)
    {
        return Unexpected(
            u"Invalid modpack specifier '%1'. Expected "
            "<platform>:<pack>[@version]."_s.arg(raw));
    }

    const QString platform_text = trimmed.left(colon).trimmed().toLower();
    const QString remainder = trimmed.mid(colon + 1).trimmed();
    if (remainder.isEmpty())
    {
        return Unexpected(
            u"Missing pack identifier in '%1'. Expected "
            "<platform>:<pack>[@version]."_s.arg(raw));
    }

    ModpackSpec spec;
    if (platform_text == "curseforge"_L1 || platform_text == "cf"_L1 ||
        platform_text == "flame"_L1)
    {
        spec.platform = PackPlatform::CurseForge;
    }
    else if (platform_text == "modrinth"_L1 || platform_text == "mr"_L1)
    {
        spec.platform = PackPlatform::Modrinth;
    }
    else if (platform_text == "ftb"_L1)
    {
        spec.platform = PackPlatform::FTB;
    }
    else if (platform_text == "atlauncher"_L1 || platform_text == "atl"_L1)
    {
        spec.platform = PackPlatform::ATLauncher;
    }
    else if (platform_text == "technic"_L1)
    {
        spec.platform = PackPlatform::Technic;
    }
    else if (platform_text == "gtnh"_L1)
    {
        spec.platform = PackPlatform::GTNH;
    }
    else
    {
        return Unexpected(
            u"Unknown modpack platform '%1'. Supported platforms: curseforge, "
            "modrinth, ftb, atlauncher, technic, gtnh."_s.arg(platform_text));
    }

    const qsizetype at_pos = remainder.lastIndexOf(u'@');
    if (at_pos >= 0)
    {
        spec.pack = remainder.left(at_pos).trimmed();
        spec.version = remainder.mid(at_pos + 1).trimmed();
        if (spec.pack.isEmpty())
        {
            return Unexpected(
                u"Pack identifier before '@' must not be empty in '%1'."_s.arg(
                    raw));
        }
        if (spec.version.isEmpty())
        {
            return Unexpected(
                u"Version after '@' must not be empty in '%1'."_s.arg(raw));
        }
    }
    else
    {
        spec.pack = remainder;
    }

    return spec;
}

Result<Modrinth::ModpackVersion> selectModrinthVersion(
    const QVector<Modrinth::ModpackVersion>& versions, const QString& requested,
    ResolveFailureKind* failure_kind)
{
    if (versions.isEmpty())
    {
        setFailureKind(failure_kind, ResolveFailureKind::NotFound);
        return Unexpected(u"Modrinth modpack has no downloadable versions."_s);
    }
    if (requested.isEmpty())
    {
        for (const auto& ver : versions)
        {
            if (ver.release_type == ReleaseType::Release)
            {
                return ver;
            }
        }
        return versions.first();
    }

    QVector<int> exact;
    QVector<int> ci;
    for (int i = 0; i < versions.size(); ++i)
    {
        const auto& ver = versions.at(i);
        if (ver.id == requested)
        {
            return ver;
        }
        if (ver.version == requested)
        {
            exact.append(i);
        }
        if (ver.version.compare(requested, Qt::CaseInsensitive) == 0 ||
            ver.name.compare(requested, Qt::CaseInsensitive) == 0)
        {
            ci.append(i);
        }
    }
    const auto idx = resolveUniqueIndex(
        exact, ci, u"Modrinth version '%1' not found."_s.arg(requested),
        u"Ambiguous Modrinth version '%1'; specify the exact version ID "
        "instead."_s.arg(requested),
        failure_kind);
    if (!idx)
    {
        return Unexpected(idx.error());
    }
    return versions.at(idx.value());
}

Result<QVector<Flame::IndexedVersion>> parseFlameFileList(
    const QJsonArray& array, int addon_id) noexcept
{
    QVector<Flame::IndexedVersion> versions;
    versions.reserve(array.size());
    QSet<int> seen_ids;
    for (const auto& entry : array)
    {
        auto obj_res = Json::requireObject(entry);
        if (!obj_res)
        {
            return Unexpected(std::move(obj_res).error());
        }
        const QJsonObject& obj = obj_res.value();

        Flame::IndexedVersion file;
        file.addonId = addon_id;
        auto id_res = Json::requireInteger(obj, "id");
        if (!id_res)
        {
            return Unexpected(std::move(id_res).error());
        }
        file.fileId = id_res.value();
        if (seen_ids.contains(file.fileId))
        {
            continue;
        }
        seen_ids.insert(file.fileId);

        const QJsonArray game_versions = Json::ensureArray(obj, "gameVersions");
        if (!game_versions.isEmpty())
        {
            file.mcVersion = game_versions.at(0).toString();
        }
        file.version = Json::ensureString(obj, "displayName");
        if (file.version.isEmpty())
        {
            file.version = Json::ensureString(obj, "fileName");
        }
        file.downloadUrl = Json::ensureString(obj, "downloadUrl");
        file.releaseType =
            releaseTypeFromFlame(Json::ensureInteger(obj, "releaseType", 0));
        versions.append(std::move(file));
    }

    std::sort(versions.begin(), versions.end(), compareFlameFileDesc);
    return versions;
}

Result<Flame::IndexedVersion> selectFlameVersion(
    const QVector<Flame::IndexedVersion>& all_versions,
    const QString& requested, bool allow_mod_distribution,
    ResolveFailureKind* failure_kind)
{
    if (!allow_mod_distribution)
    {
        setFailureKind(failure_kind, ResolveFailureKind::ActionRequired);
        return Unexpected(
            u"This CurseForge modpack has third-party distribution disabled. "
            "Download it manually from CurseForge and import the archive."_s);
    }

    if (all_versions.isEmpty())
    {
        setFailureKind(failure_kind, ResolveFailureKind::NotFound);
        return Unexpected(u"CurseForge modpack has no files."_s);
    }

    if (requested.isEmpty())
    {
        const Flame::IndexedVersion* newest_downloadable = nullptr;
        for (const auto& ver : all_versions)
        {
            if (ver.downloadUrl.isEmpty())
            {
                continue;
            }
            if (ver.releaseType == ReleaseType::Release)
            {
                return ver;
            }
            if (!newest_downloadable)
            {
                newest_downloadable = &ver;
            }
        }
        if (newest_downloadable)
        {
            return *newest_downloadable;
        }
        setFailureKind(failure_kind, ResolveFailureKind::ActionRequired);
        return Unexpected(
            u"This CurseForge modpack has third-party distribution disabled. "
            "Download it manually from CurseForge and import the archive."_s);
    }

    int requested_id = 0;
    const bool has_requested_id = parsePositiveInt32(requested, requested_id);
    QVector<int> exact;
    QVector<int> ci;
    for (int i = 0; i < all_versions.size(); ++i)
    {
        const auto& ver = all_versions.at(i);
        if ((has_requested_id && ver.fileId == requested_id) ||
            QString::number(ver.fileId) == requested)
        {
            exact = {i};
            break;
        }
        if (ver.version == requested)
        {
            exact.append(i);
        }
        if (ver.version.compare(requested, Qt::CaseInsensitive) == 0)
        {
            ci.append(i);
        }
    }

    const auto idx = resolveUniqueIndex(
        exact, ci, u"CurseForge version '%1' not found."_s.arg(requested),
        u"Ambiguous CurseForge version '%1'; specify the numeric file ID "
        "instead."_s.arg(requested),
        failure_kind);
    if (!idx)
    {
        return Unexpected(idx.error());
    }

    const auto& chosen = all_versions.at(idx.value());
    if (chosen.downloadUrl.isEmpty())
    {
        setFailureKind(failure_kind, ResolveFailureKind::ActionRequired);
        return Unexpected(
            u"CurseForge file '%1' (ID %2) has third-party distribution "
            "disabled. Download it manually from CurseForge and import the "
            "archive."_s.arg(chosen.version)
                .arg(chosen.fileId));
    }
    return chosen;
}

Result<FTB::Modpack> selectFtbPack(const QVector<FTB::Modpack>& packs,
                                   const QString& query,
                                   ResolveFailureKind* failure_kind)
{
    const QString normalized_query = normalizeLookupKey(query);
    QVector<int> exact;
    QVector<int> ci;
    QVector<int> norm;
    for (int i = 0; i < packs.size(); ++i)
    {
        const QString& name = packs.at(i).name;
        if (name == query)
        {
            exact.append(i);
        }
        if (name.compare(query, Qt::CaseInsensitive) == 0)
        {
            ci.append(i);
        }
        if (!normalized_query.isEmpty() &&
            normalizeLookupKey(name) == normalized_query)
        {
            norm.append(i);
        }
    }

    const auto idx = resolveUniqueIndex(
        exact, ci, u"FTB modpack '%1' not found."_s.arg(query),
        u"Ambiguous FTB modpack name '%1'; specify the numeric pack ID "
        "instead."_s.arg(query),
        failure_kind, norm);
    if (!idx)
    {
        return Unexpected(idx.error());
    }
    return packs.at(idx.value());
}

Result<FTB::VersionInfo> selectFtbVersion(const FTB::Modpack& pack,
                                          const QString& requested,
                                          ResolveFailureKind* failure_kind)
{
    if (pack.versions.isEmpty())
    {
        setFailureKind(failure_kind, ResolveFailureKind::NotFound);
        return Unexpected(
            u"FTB modpack '%1' has no published versions."_s.arg(pack.name));
    }
    // FTB versions are returned oldest-first; last is newest.
    if (requested.isEmpty())
    {
        return pack.versions.last();
    }

    QVector<int> exact;
    QVector<int> ci;
    for (int i = 0; i < pack.versions.size(); ++i)
    {
        const auto& ver = pack.versions.at(i);
        if (QString::number(ver.id) == requested)
        {
            return ver;
        }
        if (ver.name == requested)
        {
            exact.append(i);
        }
        if (ver.name.compare(requested, Qt::CaseInsensitive) == 0)
        {
            ci.append(i);
        }
    }
    const auto idx = resolveUniqueIndex(
        exact, ci,
        u"Version '%1' not found for FTB modpack '%2'."_s.arg(requested,
                                                              pack.name),
        u"Ambiguous FTB version '%1'; specify the numeric version ID "
        "instead."_s.arg(requested),
        failure_kind);
    if (!idx)
    {
        return Unexpected(idx.error());
    }
    return pack.versions.at(idx.value());
}

Result<ATLauncher::IndexedPack> selectAtlPack(
    const QVector<ATLauncher::IndexedPack>& packs, const QString& query,
    ResolveFailureKind* failure_kind)
{
    if (isAllAsciiDigits(query))
    {
        bool ok = false;
        const int target_id = query.toInt(&ok);
        if (ok)
        {
            for (const auto& pack : packs)
            {
                if (pack.id == target_id)
                {
                    return pack;
                }
            }
        }
    }

    const QString norm_query = normalizeLookupKey(query);
    QVector<int> exact;
    QVector<int> ci;
    for (int i = 0; i < packs.size(); ++i)
    {
        const auto& pack = packs.at(i);
        if (pack.safeName == query || pack.name == query)
        {
            exact.append(i);
        }
        if (pack.safeName.compare(query, Qt::CaseInsensitive) == 0 ||
            pack.name.compare(query, Qt::CaseInsensitive) == 0 ||
            (!norm_query.isEmpty() &&
             pack.safeName.compare(norm_query, Qt::CaseInsensitive) == 0))
        {
            ci.append(i);
        }
    }

    const auto idx = resolveUniqueIndex(
        exact, ci, u"ATLauncher modpack '%1' not found."_s.arg(query),
        u"Ambiguous ATLauncher pack '%1'; specify its numeric ID instead."_s
            .arg(query),
        failure_kind);
    if (!idx)
    {
        return Unexpected(idx.error());
    }
    return packs.at(idx.value());
}

Result<ATLauncher::IndexedVersion> selectAtlVersion(
    const ATLauncher::IndexedPack& pack, const QString& requested,
    ResolveFailureKind* failure_kind)
{
    if (pack.versions.isEmpty())
    {
        setFailureKind(failure_kind, ResolveFailureKind::NotFound);
        return Unexpected(
            u"ATLauncher modpack '%1' has no published versions."_s.arg(
                pack.name));
    }
    if (requested.isEmpty())
    {
        return pack.versions.first();
    }

    QVector<int> ci;
    for (int i = 0; i < pack.versions.size(); ++i)
    {
        const auto& ver = pack.versions.at(i);
        if (ver.version == requested)
        {
            return ver;
        }
        if (ver.version.compare(requested, Qt::CaseInsensitive) == 0)
        {
            ci.append(i);
        }
    }
    const auto idx = resolveUniqueIndex(
        {}, ci,
        u"Version '%1' not found for ATLauncher modpack '%2'."_s.arg(requested,
                                                                     pack.name),
        u"Ambiguous ATLauncher version '%1' for '%2'."_s.arg(requested,
                                                             pack.name),
        failure_kind);
    if (!idx)
    {
        return Unexpected(idx.error());
    }
    return pack.versions.at(idx.value());
}

Result<QString> selectTechnicSolderVersion(const TechnicSolder::Pack& pack,
                                           const QString& requested,
                                           const QString& fallback_current,
                                           ResolveFailureKind* failure_kind)
{
    if (requested.isEmpty())
    {
        if (!pack.recommended.isEmpty())
        {
            return pack.recommended;
        }
        if (!pack.latest.isEmpty())
        {
            return pack.latest;
        }
        if (!pack.builds.isEmpty())
        {
            return pack.builds.last();
        }
        if (!fallback_current.isEmpty())
        {
            return fallback_current;
        }
        setFailureKind(failure_kind, ResolveFailureKind::NotFound);
        return Unexpected(u"Technic Solder pack has no builds."_s);
    }

    if (pack.builds.contains(requested))
    {
        return requested;
    }
    if (requested.compare("recommended"_L1, Qt::CaseInsensitive) == 0 &&
        !pack.recommended.isEmpty())
    {
        return pack.recommended;
    }
    if (requested.compare("latest"_L1, Qt::CaseInsensitive) == 0 &&
        !pack.latest.isEmpty())
    {
        return pack.latest;
    }
    if (pack.builds.isEmpty() && requested == fallback_current)
    {
        return requested;
    }

    setFailureKind(failure_kind, ResolveFailureKind::NotFound);
    return Unexpected(
        u"Build '%1' not found in Technic Solder pack."_s.arg(requested));
}

Result<Meta::VersionPtr> selectGtnhVersion(
    const QVector<Meta::VersionPtr>& sorted_versions, const QString& pack_part,
    const QString& requested_version, ResolveFailureKind* failure_kind)
{
    if (sorted_versions.isEmpty())
    {
        setFailureKind(failure_kind, ResolveFailureKind::NotFound);
        return Unexpected(u"No GTNH versions are available."_s);
    }

    const QString lower_pack = pack_part.trimmed().toLower();
    bool filter_channel = false;
    Gtnh::Channel target_channel = Gtnh::Channel::Release;

    if (lower_pack == "release"_L1 || lower_pack == "stable"_L1)
    {
        filter_channel = true;
        target_channel = Gtnh::Channel::Release;
    }
    else if (lower_pack == "beta"_L1)
    {
        filter_channel = true;
        target_channel = Gtnh::Channel::Beta;
    }
    else if (lower_pack == "nightly"_L1)
    {
        filter_channel = true;
        target_channel = Gtnh::Channel::Nightly;
    }

    const bool known_pack_alias =
        isGtnhDefaultAlias(lower_pack) || filter_channel;

    // Allow shorthand `gtnh:<version>` when no `@version` is provided.
    QString effective_version = requested_version.trimmed();
    if (!known_pack_alias)
    {
        if (!effective_version.isEmpty())
        {
            setFailureKind(failure_kind, ResolveFailureKind::NotFound);
            return Unexpected(
                u"Unknown GTNH pack '%1'. Use 'gtnh:gtnh[@version]', "
                "'gtnh:release', 'gtnh:beta', 'gtnh:nightly', or "
                "'gtnh:<version>'."_s.arg(pack_part));
        }
        effective_version = pack_part.trimmed();
    }

    if (effective_version.isEmpty())
    {
        const Gtnh::Channel channel =
            filter_channel ? target_channel : Gtnh::Channel::Release;
        for (const auto& ver : sorted_versions)
        {
            if (Gtnh::channelFor(ver) == channel)
            {
                return ver;
            }
        }
        setFailureKind(failure_kind, ResolveFailureKind::NotFound);
        return Unexpected(u"No GTNH versions found for requested channel."_s);
    }

    QVector<int> exact;
    QVector<int> ci;
    for (int i = 0; i < sorted_versions.size(); ++i)
    {
        const auto& ver = sorted_versions.at(i);
        if (filter_channel && Gtnh::channelFor(ver) != target_channel)
        {
            continue;
        }
        if (ver->version() == effective_version)
        {
            exact.append(i);
        }
        if (ver->version().compare(effective_version, Qt::CaseInsensitive) == 0)
        {
            ci.append(i);
        }
    }

    const auto idx = resolveUniqueIndex(
        exact, ci, u"GTNH version '%1' not found."_s.arg(effective_version),
        u"Ambiguous GTNH version '%1'."_s.arg(effective_version), failure_kind);
    if (!idx)
    {
        return Unexpected(idx.error());
    }
    return sorted_versions.at(idx.value());
}

Result<Gtnh::Download> selectGtnhDownload(
    const QVector<Gtnh::Download>& downloads, int preferred_java,
    ResolveFailureKind* failure_kind)
{
    if (downloads.isEmpty())
    {
        setFailureKind(failure_kind, ResolveFailureKind::NotFound);
        return Unexpected(u"Selected GTNH version has no downloads."_s);
    }
    if (preferred_java <= 0)
    {
        return Gtnh::pickDownload(downloads, 0);
    }

    for (const auto& dl : downloads)
    {
        if (dl.min_java == preferred_java)
        {
            return dl;
        }
    }
    for (const auto& dl : downloads)
    {
        const bool meets_min = dl.min_java <= 0 || preferred_java >= dl.min_java;
        const bool meets_max = dl.max_java <= 0 || preferred_java <= dl.max_java;
        if (meets_min && meets_max)
        {
            return dl;
        }
    }

    QStringList labels;
    for (const auto& dl : downloads)
    {
        labels.append(dl.javaLabel());
    }
    setFailureKind(failure_kind, ResolveFailureKind::NotFound);
    return Unexpected(
        u"No GTNH download matches Java %1. Available: %2."_s
            .arg(preferred_java)
            .arg(labels.join(u", "_s)));
}

}  // namespace ModPlatform
