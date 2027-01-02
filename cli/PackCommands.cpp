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

#include "CliRuntime.h"
#include "Dispatch.h"

#include "FileSystem.h"
#include "InstanceList.h"
#include "InstanceStaging.h"
#include "InstanceTask.h"
#include "Json.h"
#include "MMCZip.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/mod/Resource.h"
#include "modplatform/flame/FileResolvingTask.h"
#include "modplatform/flame/PackManifest.h"
#include "modplatform/helpers/ModpackMetadata.h"
#include "modplatform/helpers/OverrideUtils.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthPackManifest.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "net/ChecksumValidator.h"
#include "net/FetchFlameAPIKey.h"
#include "net/NetJob.h"
#include "net/Request.h"
#include "settings/SettingsObject.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QTemporaryDir>
#include <QUrl>

#include <cstddef>
#include <utility>
#include <vector>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace
{

struct LastFetchMeta
{
    QString dest;
    QString pack_id;
    QString version_id;
};

thread_local LastFetchMeta g_last_fetch;

Result<QByteArray> httpGet(Runtime& rt, const QUrl& url)
{
    NetJob job(u"CliFetch"_s, rt.network());
    auto req = Net::Request::makeByteArray(url);
    auto* req_ptr = req.get();
    job.addNetAction(std::move(req));
    PTRY(rt.runTask(job));
    return req_ptr->response();
}

Result<> ensureFlameKey(Runtime& rt, bool allow_fetch)
{
    if (!rt.getFlameAPIKey().isEmpty())
    {
        return {};
    }
    if (!allow_fetch)
    {
        return Unexpected(
            u"CurseForge API key is not configured (pass --fetch-cf-key to fetch it)."_s);
    }
    NetJob job(u"FetchFlameKey"_s, rt.network());
    auto action = makeUniqueQObjectPtr<FetchFlameAPIKey>();
    auto* ptr = action.get();
    job.addNetAction(std::move(action));
    PTRY(rt.runTask(job));
    if (ptr->m_result.isEmpty())
    {
        return Unexpected(u"Fetched CurseForge API key was empty."_s);
    }
    rt.settings()->set(u"FlameKeyOverride"_s, ptr->m_result);
    return {};
}

struct DownloadSpec
{
    QUrl url;
    QString hash;
    QCryptographicHash::Algorithm hash_algo = QCryptographicHash::Sha512;
    QString pack_id;
    QString version_id;
};

struct ImportOptions
{
    QString name;
    QString group;
    QString pack_id;
    QString version_id;
    InstancePtr existing;
    bool allow_blocked = false;
    bool fetch_cf_key = false;
};

struct ImportResult
{
    QString name;
    QString id;
    bool updated = false;
};

Result<DownloadSpec> resolveModrinthPack(Runtime& rt, QStringView spec)
{
    const qsizetype at = spec.indexOf(u'@');
    const QString slug = (at >= 0 ? spec.left(at) : spec).toString();
    const QString wanted =
        (at >= 0 ? spec.sliced(at + 1) : QStringView()).toString();
    if (slug.isEmpty())
    {
        return Unexpected(u"Missing Modrinth pack slug."_s);
    }

    const ModrinthAPI api;
    const QUrl url(u"%1/project/%2/version"_s.arg(
        api.apiRoot(), QString::fromUtf8(QUrl::toPercentEncoding(slug))));
    PTRY_VAR(const QByteArray raw, httpGet(rt, url));
    PTRY_VAR(const QJsonDocument doc, Json::requireDocument(raw));
    PTRY_VAR(const QJsonArray versions, Json::requireArray(doc));
    if (versions.isEmpty())
    {
        return Unexpected(
            u"No versions found for Modrinth pack '%1'."_s.arg(slug));
    }

    QJsonObject chosen;
    if (wanted.isEmpty())
    {
        PTRY_ASSIGN(chosen, Json::requireObject(versions.first()));
    }
    else
    {
        for (const QJsonValue& item : versions)
        {
            const auto obj = Json::requireObject(item);
            if (!obj)
            {
                continue;
            }
            if (Json::ensureString(obj.value(), "id") == wanted ||
                Json::ensureString(obj.value(), "version_number") == wanted)
            {
                chosen = obj.value();
                break;
            }
        }
        if (chosen.isEmpty())
        {
            return Unexpected(
                u"Version '%1' not found for Modrinth pack '%2'."_s.arg(
                    wanted, slug));
        }
    }

    const QJsonArray files = Json::ensureArray(chosen, "files");
    QJsonObject primary;
    for (const QJsonValue& item : files)
    {
        const auto obj = Json::requireObject(item);
        if (!obj)
        {
            continue;
        }
        const bool is_primary =
            Json::ensureBoolean(obj.value(), "primary", false);
        if (primary.isEmpty() || is_primary)
        {
            primary = obj.value();
            if (is_primary)
            {
                break;
            }
        }
    }
    if (primary.isEmpty())
    {
        return Unexpected(u"Modrinth version has no downloadable file."_s);
    }

    DownloadSpec out;
    out.url = QUrl(Json::ensureString(primary, "url"));
    out.pack_id = Json::ensureString(chosen, "project_id", slug);
    out.version_id = Json::ensureString(chosen, "id");
    const QJsonObject hashes = Json::ensureObject(primary, "hashes");
    out.hash = Json::ensureString(hashes, "sha512");
    if (!out.hash.isEmpty())
    {
        out.hash_algo = QCryptographicHash::Sha512;
    }
    else
    {
        out.hash = Json::ensureString(hashes, "sha1");
        out.hash_algo = QCryptographicHash::Sha1;
    }
    if (!out.url.isValid() || out.url.scheme() != "https"_L1)
    {
        return Unexpected(u"Invalid Modrinth download URL."_s);
    }
    return out;
}

Result<int> resolveCurseForgeSlug(Runtime& rt, const QString& slug)
{
    const QUrl search_url(
        u"https://api.curseforge.com/v1/mods/search?gameId=432&classId=4471&slug=%1"_s
            .arg(QString::fromUtf8(QUrl::toPercentEncoding(slug))));
    PTRY_VAR(const QByteArray raw, httpGet(rt, search_url));
    PTRY_VAR(const QJsonDocument doc, Json::requireDocument(raw));
    PTRY_VAR(const QJsonObject root, Json::requireObject(doc));
    PTRY_VAR(const QJsonArray data, Json::requireArray(root, "data"));

    int fallback_id = 0;
    for (const QJsonValue& item : data)
    {
        const auto obj = Json::requireObject(item);
        if (!obj)
        {
            continue;
        }
        const int id = Json::ensureInteger(obj.value(), "id", 0);
        if (id <= 0)
        {
            continue;
        }
        if (Json::ensureString(obj.value(), "slug")
                .compare(slug, Qt::CaseInsensitive) == 0)
        {
            return id;
        }
        if (fallback_id == 0)
        {
            fallback_id = id;
        }
    }
    if (data.size() == 1 && fallback_id > 0)
    {
        return fallback_id;
    }
    return Unexpected(u"CurseForge modpack '%1' not found."_s.arg(slug));
}

Result<DownloadSpec> resolveCurseForgePack(Runtime& rt, QStringView spec,
                                           bool fetch_cf_key)
{
    PTRY(ensureFlameKey(rt, fetch_cf_key));

    const qsizetype at = spec.indexOf(u'@');
    const QString id_str = (at >= 0 ? spec.left(at) : spec).toString();
    const QString wanted =
        (at >= 0 ? spec.sliced(at + 1) : QStringView()).toString();
    if (id_str.isEmpty())
    {
        return Unexpected(u"Missing CurseForge pack ID or slug."_s);
    }

    bool ok_id = false;
    int project_id = id_str.toInt(&ok_id);
    if (!ok_id || project_id <= 0)
    {
        PTRY_ASSIGN(project_id, resolveCurseForgeSlug(rt, id_str));
    }

    const QUrl url(
        u"https://api.curseforge.com/v1/mods/%1/files?pageSize=50"_s.arg(
            project_id));
    PTRY_VAR(const QByteArray raw, httpGet(rt, url));
    PTRY_VAR(const QJsonDocument doc, Json::requireDocument(raw));
    PTRY_VAR(const QJsonObject root, Json::requireObject(doc));
    PTRY_VAR(const QJsonArray files, Json::requireArray(root, "data"));
    if (files.isEmpty())
    {
        return Unexpected(
            u"No files found for CurseForge pack %1."_s.arg(project_id));
    }

    QJsonObject chosen;
    if (wanted.isEmpty())
    {
        PTRY_ASSIGN(chosen, Json::requireObject(files.first()));
    }
    else
    {
        for (const QJsonValue& item : files)
        {
            const auto obj = Json::requireObject(item);
            if (!obj)
            {
                continue;
            }
            const int fid = Json::ensureInteger(obj.value(), "id", 0);
            if (QString::number(fid) == wanted ||
                Json::ensureString(obj.value(), "displayName") == wanted)
            {
                chosen = obj.value();
                break;
            }
        }
        if (chosen.isEmpty())
        {
            return Unexpected(
                u"File '%1' not found for CurseForge pack %2."_s.arg(
                    wanted, id_str));
        }
    }

    Flame::File parsed;
    PTRY(parsed.parseFromObject(chosen, true));
    DownloadSpec out;
    out.url = parsed.url;
    out.hash = parsed.hash;
    out.hash_algo = parsed.hashAlgorithm;
    out.pack_id = QString::number(project_id);
    out.version_id = QString::number(Json::ensureInteger(chosen, "id", 0));
    return out;
}

Result<> removeScheduledPackFiles(const QStringList& files)
{
    QMap<QString, QStringList> removed_mods;
    for (const QString& path : files)
    {
        const QFileInfo info(path);
        if (info.dir().dirName() == "mods"_L1)
        {
            removed_mods[info.absolutePath()].append(
                Resource::stripDisabledSuffix(info.fileName()));
        }
        if (QFile::exists(path) && !QFile::remove(path))
        {
            return Unexpected(
                u"Failed to remove outdated pack file: %1"_s.arg(path));
        }
    }
    for (auto it = removed_mods.cbegin(); it != removed_mods.cend(); ++it)
    {
        ModpackMetadata::remove(QDir(it.key()), it.value());
    }
    return {};
}

Result<ImportResult> commitStagedPack(InstanceList* list,
                                      const QString& staging,
                                      const QString& name,
                                      const ImportOptions& opts,
                                      const QStringList& files_to_remove)
{
    if (!files_to_remove.isEmpty())
    {
        if (const auto rm_res = removeScheduledPackFiles(files_to_remove);
            !rm_res)
        {
            InstanceStaging::destroyStagingPath(staging);
            return Unexpected(rm_res.error());
        }
    }

    const QString target_id = opts.existing ? opts.existing->id() : QString();
    QString effective_group = opts.group;
    if (effective_group.isEmpty() && opts.existing)
    {
        effective_group = list->getInstanceGroup(target_id);
    }
    InstanceName inst_name;
    inst_name.setName(name);
    if (!list->commitStagedInstance(staging, inst_name, effective_group,
                                    opts.existing != nullptr, target_id))
    {
        InstanceStaging::destroyStagingPath(staging);
        return Unexpected(u"Failed to commit imported instance."_s);
    }

    ImportResult out;
    out.name = name;
    out.id = target_id;
    out.updated = (opts.existing != nullptr);
    return out;
}

void runModpackMetadata(Runtime& rt, const QString& game_root,
                        const QList<ModpackMetadata::Entry>& entries)
{
    if (entries.isEmpty() ||
        rt.settings()->get(u"ModMetadataDisabled"_s).toBool())
    {
        return;
    }
    auto task = ModpackMetadata::createTask(
        QDir(FS::pathCombine(game_root, u"mods"_s)), entries);
    if (task)
    {
        (void)rt.runTask(*task);
    }
}

struct MrFileSpec
{
    QString rel_path;
    QString target;
    QList<QUrl> urls;
    qsizetype url_index = 0;
    QString hash;
    QCryptographicHash::Algorithm hash_algo = QCryptographicHash::Sha512;
    qint64 file_size = 0;
};

struct OldMrFile
{
    QString rel_path;
    QString hash;
    QCryptographicHash::Algorithm hash_algo = QCryptographicHash::Sha512;
    bool kept = false;
};

void readOldMrIndex(const QString& old_index_path,
                    std::vector<OldMrFile>& old_files)
{
    const auto doc = Json::requireDocument(old_index_path);
    if (!doc)
    {
        return;
    }
    const auto root = Json::requireObject(doc.value());
    if (!root)
    {
        return;
    }
    const QJsonArray files = Json::ensureArray(root.value(), "files");
    for (const QJsonValue& item : files)
    {
        const auto obj = Json::requireObject(item);
        if (!obj)
        {
            continue;
        }
        const QString rel =
            FS::cleanRelativePath(Json::ensureString(obj.value(), "path"));
        if (rel.isEmpty())
        {
            continue;
        }
        OldMrFile entry;
        entry.rel_path = rel;
        const QJsonObject hashes = Json::ensureObject(obj.value(), "hashes");
        const QString sha512 = Json::ensureString(hashes, "sha512");
        if (!sha512.isEmpty())
        {
            entry.hash = sha512;
            entry.hash_algo = QCryptographicHash::Sha512;
        }
        else
        {
            entry.hash = Json::ensureString(hashes, "sha1");
            entry.hash_algo = QCryptographicHash::Sha1;
        }
        old_files.push_back(std::move(entry));
    }
}

Result<ImportResult> importModrinthArchive(Runtime& rt, const QString& archive,
                                           const QByteArray& index_bytes,
                                           const ImportOptions& opts)
{
    PTRY_VAR(const QJsonDocument doc, Json::requireDocument(index_bytes));
    PTRY_VAR(const QJsonObject root, Json::requireObject(doc));

    const QString pack_name = Json::ensureString(root, "name", u"Modpack"_s);
    QString name = opts.name;
    if (name.isEmpty() && opts.existing)
    {
        name = opts.existing->name();
    }
    if (name.isEmpty())
    {
        name = pack_name;
    }

    auto* list = rt.instances();
    const QString staging = list->getStagedInstancePath();
    if (staging.isEmpty())
    {
        return Unexpected(u"Failed to allocate staging folder."_s);
    }

    const QString game_dir_name =
        InstanceTask::gameDirName(opts.existing.get(), u".minecraft");
    const QString game_root = FS::pathCombine(staging, game_dir_name);
    const QString mrpack_dir = FS::pathCombine(staging, u"mrpack"_s);
    if (!FS::ensureFolderPathExists(game_root) ||
        !FS::ensureFolderPathExists(mrpack_dir))
    {
        InstanceStaging::destroyStagingPath(staging);
        return Unexpected(u"Failed to create staged instance folders."_s);
    }
    if (const auto res = FS::write(
            FS::pathCombine(mrpack_dir, u"modrinth.index.json"_s), index_bytes);
        !res)
    {
        InstanceStaging::destroyStagingPath(staging);
        return Unexpected(res.error());
    }

    // If updating an existing Modrinth instance, diff against the previous
    // index and schedule removal of outdated pack files and overrides.
    std::vector<OldMrFile> old_files;
    QHash<QString, std::vector<size_t>> old_by_path;
    QStringList files_to_remove;
    QString old_game_root;
    if (opts.existing)
    {
        old_game_root = opts.existing->gameRoot();
        const QString old_mrpack =
            FS::pathCombine(opts.existing->instanceRoot(), u"mrpack"_s);
        const QString old_index =
            FS::pathCombine(old_mrpack, u"modrinth.index.json"_s);
        if (QFileInfo::exists(old_index))
        {
            readOldMrIndex(old_index, old_files);
            for (size_t i = 0; i < old_files.size(); ++i)
            {
                old_by_path[old_files[i].rel_path].push_back(i);
            }
            for (const QString& ov : {u"overrides"_s, u"client-overrides"_s})
            {
                const QStringList old_ov =
                    Override::readOverrides(ov, old_mrpack);
                for (const QString& entry : old_ov)
                {
                    InstanceTask::schedulePackFileRemoval(old_game_root, entry,
                                                          files_to_remove);
                }
            }
        }
    }

    std::vector<MrFileSpec> downloads;
    QList<ModpackMetadata::Entry> metadata_entries;
    const QJsonArray files = Json::ensureArray(root, "files");
    for (const QJsonValue& item : files)
    {
        const auto obj = Json::requireObject(item);
        if (!obj)
        {
            InstanceStaging::destroyStagingPath(staging);
            return Unexpected(obj.error());
        }
        const QJsonObject env = Json::ensureObject(obj.value(), "env");
        if (Json::ensureString(env, "client") == "unsupported"_L1)
        {
            continue;
        }
        const QString raw_rel = Json::ensureString(obj.value(), "path");
        const QString rel = FS::cleanRelativePath(raw_rel);
        const auto target = FS::resolvePathInside(game_root, rel);
        if (rel.isEmpty() || !target)
        {
            InstanceStaging::destroyStagingPath(staging);
            return Unexpected(
                u"Refusing unsafe path in modrinth.index.json: %1"_s.arg(
                    raw_rel));
        }

        const QJsonArray dl_arr = Json::ensureArray(obj.value(), "downloads");
        QList<QUrl> valid_urls;
        for (const QJsonValue& u : dl_arr)
        {
            const QUrl candidate(u.toString());
            if (Modrinth::validateDownloadUrl(candidate))
            {
                valid_urls.append(candidate);
            }
        }
        if (valid_urls.isEmpty())
        {
            InstanceStaging::destroyStagingPath(staging);
            return Unexpected(
                u"No valid download URL for '%1' in modrinth.index.json."_s.arg(
                    rel));
        }

        const QJsonObject hashes = Json::ensureObject(obj.value(), "hashes");
        QString hash = Json::ensureString(hashes, "sha512");
        QCryptographicHash::Algorithm algo = QCryptographicHash::Sha512;
        if (hash.isEmpty())
        {
            hash = Json::ensureString(hashes, "sha1");
            algo = QCryptographicHash::Sha1;
        }

        // Skip re-downloading identical files that still exist on disk.
        bool already_present = false;
        if (opts.existing && !hash.isEmpty())
        {
            const auto it = old_by_path.find(rel);
            if (it != old_by_path.end())
            {
                for (const size_t idx : it.value())
                {
                    if (!old_files[idx].kept &&
                        old_files[idx].hash_algo == algo &&
                        old_files[idx].hash == hash &&
                        InstanceTask::hasPackFile(old_game_root, rel))
                    {
                        old_files[idx].kept = true;
                        already_present = true;
                        break;
                    }
                }
            }
        }
        if (already_present)
        {
            continue;
        }

        const QFileInfo rel_info(rel);
        if (rel_info.path() == "mods"_L1)
        {
            const auto custom_src =
                Modrinth::findSourceByHost(valid_urls.first());
            metadata_entries.append(
                {rel_info.fileName(), ModPlatform::Provider::MODRINTH,
                 custom_src.value_or(Modrinth::officialSource())});
        }

        MrFileSpec spec;
        spec.rel_path = rel;
        spec.target = *target;
        spec.urls = std::move(valid_urls);
        spec.hash = hash;
        spec.hash_algo = algo;
        spec.file_size = Json::ensureInteger64(obj.value(), "fileSize", 0);
        downloads.push_back(std::move(spec));
    }

    for (const OldMrFile& old_f : old_files)
    {
        if (!old_f.kept)
        {
            InstanceTask::schedulePackFileRemoval(old_game_root, old_f.rel_path,
                                                  files_to_remove);
        }
    }

    // Download files in parallel rounds, falling back across mirror URLs.
    std::vector<size_t> pending;
    pending.reserve(downloads.size());
    for (size_t i = 0; i < downloads.size(); ++i)
    {
        pending.push_back(i);
    }
    while (!pending.empty())
    {
        NetJob dl_job(u"ModrinthImport"_s, rt.network());
        std::vector<std::pair<size_t, Net::Request*>> round;
        round.reserve(pending.size());
        for (const size_t idx : pending)
        {
            const MrFileSpec& f = downloads[idx];
            auto req = Net::Request::makeFile(f.urls.at(f.url_index), f.target);
            if (f.file_size > 0)
            {
                req->setExpectedSize(f.file_size);
            }
            if (!f.hash.isEmpty())
            {
                auto v = Net::ChecksumValidator::create(f.hash_algo, f.hash);
                if (!v)
                {
                    InstanceStaging::destroyStagingPath(staging);
                    return Unexpected(v.error());
                }
                req->addValidator(std::move(v).value());
            }
            round.emplace_back(idx, req.get());
            dl_job.addNetAction(std::move(req));
        }

        const auto res = rt.runTask(dl_job);
        if (res)
        {
            break;
        }

        std::vector<size_t> next_pending;
        for (const auto& [idx, req_ptr] : round)
        {
            if (req_ptr->wasSuccessful())
            {
                continue;
            }
            MrFileSpec& f = downloads[idx];
            if (f.url_index + 1 < f.urls.size())
            {
                ++f.url_index;
                next_pending.push_back(idx);
            }
            else
            {
                InstanceStaging::destroyStagingPath(staging);
                return Unexpected(res.error());
            }
        }
        pending = std::move(next_pending);
    }

    // Apply overrides and client-overrides, recording their file lists.
    for (const QString& ov : {u"overrides"_s, u"client-overrides"_s})
    {
        const QString ov_tmp = FS::pathCombine(staging, u".extract-"_s + ov);
        if (const auto res = MMCZip::extractDirToStaging(archive, ov, ov_tmp);
            res && QDir(ov_tmp).exists())
        {
            Override::createOverrides(ov, mrpack_dir, ov_tmp);
            FS::mergeFolders(game_root, ov_tmp);
            FS::deletePath(ov_tmp);
        }
        else if (opts.existing)
        {
            (void)FS::write(FS::pathCombine(mrpack_dir, ov + u".txt"_s),
                            QByteArray());
        }
    }

    runModpackMetadata(rt, game_root, metadata_entries);

    InstanceTask::copyInstanceConfig(opts.existing.get(), staging);
    auto inst_settings = std::make_shared<SettingsObject>(
        FS::pathCombine(staging, u"instance.cfg"_s));
    MinecraftInstance inst(rt.settings(), inst_settings, staging);
    if (!opts.existing)
    {
        inst.setIconKey(u"modrinth"_s);
        inst.setName(name);
    }
    else if (!opts.name.isEmpty())
    {
        inst.setName(name);
    }

    auto* profile = inst.getPackProfile();
    profile->buildingFromScratch();
    const QJsonObject deps = Json::ensureObject(root, "dependencies");
    struct DepMap
    {
        QLatin1StringView key;
        QLatin1StringView uid;
    };
    constexpr DepMap k_deps[] = {
        {"minecraft"_L1, "net.minecraft"_L1},
        {"forge"_L1, "net.minecraftforge"_L1},
        {"neoforge"_L1, "net.neoforged.neoforge"_L1},
        {"fabric-loader"_L1, "net.fabricmc.fabric-loader"_L1},
        {"quilt-loader"_L1, "org.quiltmc.quilt-loader"_L1},
    };
    for (const DepMap& d : k_deps)
    {
        const QString ver = Json::ensureString(deps, d.key);
        if (!ver.isEmpty())
        {
            profile->setComponentVersion(QString::fromLatin1(d.uid), ver, true);
        }
    }

    const QString version_name = Json::ensureString(root, "versionId");
    QString effective_pack_id = opts.pack_id;
    if (effective_pack_id.isEmpty() && opts.existing)
    {
        effective_pack_id = opts.existing->getManagedPackID();
    }
    const QString effective_ver_id =
        !opts.version_id.isEmpty() ? opts.version_id : version_name;
    inst.setManagedPack(u"modrinth"_s, effective_pack_id, pack_name,
                        effective_ver_id, version_name);
    inst.setManagedPackSource(opts.existing
                                  ? opts.existing->getManagedPackSource()
                                  : QString());
    profile->saveNow();
    inst.saveNow();

    return commitStagedPack(list, staging, name, opts, files_to_remove);
}

Result<ImportResult> importCurseForgeArchive(Runtime& rt,
                                             const QString& archive,
                                             const ImportOptions& opts)
{
    PTRY(ensureFlameKey(rt, opts.fetch_cf_key));

    QTemporaryDir manifest_dir;
    if (!manifest_dir.isValid())
    {
        return Unexpected(u"Failed to create temp dir for manifest."_s);
    }
    const QString manifest_path =
        FS::pathCombine(manifest_dir.path(), u"manifest.json"_s);
    PTRY(MMCZip::extractFile(archive, u"manifest.json"_s, manifest_path));

    Flame::Manifest pack;
    PTRY(Flame::loadManifest(pack, manifest_path));
    QString name = opts.name;
    if (name.isEmpty() && opts.existing)
    {
        name = opts.existing->name();
    }
    if (name.isEmpty())
    {
        name = pack.name;
    }

    Flame::FileResolvingTask resolver(rt.network(), pack);
    PTRY(rt.runTask(resolver));
    pack = resolver.getResults();

    QStringList blocked;
    for (const Flame::File& f : std::as_const(pack.files))
    {
        if (!f.resolved || f.url.isEmpty())
        {
            blocked.append(f.websiteUrl.isEmpty() ? f.fileName : f.websiteUrl);
        }
    }
    if (!blocked.isEmpty() && !opts.allow_blocked)
    {
        return Unexpected(
            u"Blocked CurseForge mods require manual download (pass --allow-blocked to skip):\n%1"_s
                .arg(blocked.join(u"\n"_s)));
    }

    auto* list = rt.instances();
    const QString staging = list->getStagedInstancePath();
    if (staging.isEmpty())
    {
        return Unexpected(u"Failed to allocate staging folder."_s);
    }

    const QString game_dir_name = InstanceTask::gameDirName(opts.existing.get());
    const QString game_root = FS::pathCombine(staging, game_dir_name);
    const QString flame_dir = FS::pathCombine(staging, u"flame"_s);
    if (!FS::ensureFolderPathExists(game_root) ||
        !FS::ensureFolderPathExists(flame_dir))
    {
        InstanceStaging::destroyStagingPath(staging);
        return Unexpected(u"Failed to create staged instance folders."_s);
    }
    QFile::copy(manifest_path, FS::pathCombine(flame_dir, u"manifest.json"_s));

    QStringList files_to_remove;
    if (opts.existing)
    {
        const QString old_game_root = opts.existing->gameRoot();
        const QString old_flame =
            FS::pathCombine(opts.existing->instanceRoot(), u"flame"_s);
        const QStringList old_ov =
            Override::readOverrides(u"overrides"_s, old_flame);
        for (const QString& entry : old_ov)
        {
            InstanceTask::schedulePackFileRemoval(old_game_root, entry,
                                                  files_to_remove);
        }
    }

    NetJob dl_job(u"CurseForgeImport"_s, rt.network());
    QList<ModpackMetadata::Entry> metadata_entries;
    for (const Flame::File& f : std::as_const(pack.files))
    {
        if (f.fileName.isEmpty() || !FS::isSafeFileName(f.fileName) ||
            !FS::isSafeRelativePath(f.targetFolder))
        {
            continue;
        }
        QString filename = f.fileName;
        if (!f.required)
        {
            filename = Resource::withDisabledSuffix(std::move(filename));
        }

        if (f.type == Flame::File::Type::Mod && f.targetFolder == "mods"_L1)
        {
            metadata_entries.append(
                {filename, ModPlatform::Provider::FLAME, {}});
        }

        if (!f.resolved || f.url.isEmpty())
        {
            continue;
        }
        const auto target = FS::resolvePathInside(
            game_root, FS::pathCombine(f.targetFolder, filename));
        if (!target)
        {
            continue;
        }
        auto req = Net::Request::makeFile(f.url, *target);
        if (f.fileLength > 0)
        {
            req->setExpectedSize(f.fileLength);
        }
        if (!f.hash.isEmpty())
        {
            auto v = Net::ChecksumValidator::create(f.hashAlgorithm, f.hash);
            if (!v)
            {
                InstanceStaging::destroyStagingPath(staging);
                return Unexpected(v.error());
            }
            req->addValidator(std::move(v).value());
        }
        dl_job.addNetAction(std::move(req));
    }

    if (dl_job.size() > 0)
    {
        if (const auto res = rt.runTask(dl_job); !res)
        {
            InstanceStaging::destroyStagingPath(staging);
            return Unexpected(res.error());
        }
    }

    bool wrote_overrides = false;
    if (!pack.overrides.isEmpty() && FS::isSafeRelativePath(pack.overrides))
    {
        const QString ov_tmp = FS::pathCombine(staging, u".extract-overrides"_s);
        if (const auto res =
                MMCZip::extractDirToStaging(archive, pack.overrides, ov_tmp);
            res && QDir(ov_tmp).exists())
        {
            Override::createOverrides(u"overrides"_s, flame_dir, ov_tmp);
            FS::mergeFolders(game_root, ov_tmp);
            FS::deletePath(ov_tmp);
            wrote_overrides = true;
        }
    }
    if (!wrote_overrides && opts.existing)
    {
        (void)FS::write(FS::pathCombine(flame_dir, u"overrides.txt"_s),
                        QByteArray());
    }

    runModpackMetadata(rt, game_root, metadata_entries);

    InstanceTask::copyInstanceConfig(opts.existing.get(), staging);
    auto inst_settings = std::make_shared<SettingsObject>(
        FS::pathCombine(staging, u"instance.cfg"_s));
    MinecraftInstance inst(rt.settings(), inst_settings, staging);
    if (!opts.existing)
    {
        inst.setIconKey(u"flame"_s);
        inst.setName(name);
    }
    else if (!opts.name.isEmpty())
    {
        inst.setName(name);
    }

    auto* profile = inst.getPackProfile();
    profile->buildingFromScratch();
    profile->setComponentVersion(u"net.minecraft"_s, pack.minecraft.version,
                                 true);
    for (const auto& loader : std::as_const(pack.minecraft.modLoaders))
    {
        const QStringView id(loader.id);
        if (id.startsWith("forge-"_L1))
        {
            profile->setComponentVersion(u"net.minecraftforge"_s,
                                         id.sliced(6).toString(), true);
        }
        else if (id.startsWith("neoforge-"_L1))
        {
            profile->setComponentVersion(u"net.neoforged.neoforge"_s,
                                         id.sliced(9).toString(), true);
        }
        else if (id.startsWith("fabric-"_L1))
        {
            profile->setComponentVersion(u"net.fabricmc.fabric-loader"_s,
                                         id.sliced(7).toString(), true);
        }
        else if (id.startsWith("quilt-"_L1))
        {
            profile->setComponentVersion(u"org.quiltmc.quilt-loader"_s,
                                         id.sliced(6).toString(), true);
        }
    }

    QString effective_pack_id = opts.pack_id;
    if (effective_pack_id.isEmpty() && opts.existing)
    {
        effective_pack_id = opts.existing->getManagedPackID();
    }
    inst.setManagedPack(u"flame"_s, effective_pack_id, pack.name,
                        opts.version_id, pack.version);
    profile->saveNow();
    inst.saveNow();

    return commitStagedPack(list, staging, name, opts, files_to_remove);
}

Result<ImportResult> importMultiMCArchive(Runtime& rt, const QString& archive,
                                          const ImportOptions& opts)
{
    auto* list = rt.instances();
    const QString staging = list->getStagedInstancePath();
    if (staging.isEmpty())
    {
        return Unexpected(u"Failed to allocate staging folder."_s);
    }

    if (const auto res = MMCZip::extractDirToStaging(archive, staging); !res)
    {
        InstanceStaging::destroyStagingPath(staging);
        return Unexpected(res.error());
    }

    QString root = staging;
    if (!QFileInfo::exists(FS::pathCombine(staging, u"instance.cfg"_s)))
    {
        const QFileInfoList subdirs =
            QDir(staging).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
        if (subdirs.size() == 1 &&
            QFileInfo::exists(
                FS::pathCombine(subdirs.first().filePath(), u"instance.cfg"_s)))
        {
            root = subdirs.first().filePath();
        }
        else
        {
            InstanceStaging::destroyStagingPath(staging);
            return Unexpected(
                u"Archive does not contain instance.cfg, modrinth.index.json, or manifest.json."_s);
        }
    }

    if (opts.existing)
    {
        const QString want_dir = InstanceTask::gameDirName(opts.existing.get());
        const QString alt_dir =
            (want_dir == ".minecraft"_L1) ? u"minecraft"_s : u".minecraft"_s;
        const QString want_path = FS::pathCombine(root, want_dir);
        const QString alt_path = FS::pathCombine(root, alt_dir);
        if (!QFileInfo::exists(want_path) && QFileInfo::exists(alt_path))
        {
            FS::move(alt_path, want_path);
        }
    }

    auto inst_settings = std::make_shared<SettingsObject>(
        FS::pathCombine(root, u"instance.cfg"_s));
    MinecraftInstance inst(rt.settings(), inst_settings, root);
    QString name = opts.name;
    if (name.isEmpty() && opts.existing)
    {
        name = opts.existing->name();
    }
    if (name.isEmpty())
    {
        name = inst.name();
    }
    if (name.isEmpty())
    {
        name = QFileInfo(archive).completeBaseName();
    }
    inst.setName(name);
    inst.saveNow();

    const auto result = commitStagedPack(list, root, name, opts, {});
    if (root != staging)
    {
        InstanceStaging::destroyStagingPath(staging);
    }
    return result;
}

int runFetchAndImport(Runtime& rt, const QString& source,
                      QStringList import_flags, bool fetch_cf_key)
{
    // Local archive: re-entrantly dispatch directly to `import`.
    if (QFileInfo::exists(source))
    {
        QStringList import_args = {u"import"_s, source};
        import_args.append(import_flags);
        return dispatch(rt, import_args);
    }

    // Remote pack or URL: re-entrant 2-stage pipeline (`fetch` -> `import`).
    QTemporaryDir tmp_dir;
    if (!tmp_dir.isValid())
    {
        return rt.fail(u"Failed to create temporary directory."_s);
    }
    const QString tmp_archive =
        QFileInfo(FS::pathCombine(tmp_dir.path(), u"pack.zip"_s))
            .absoluteFilePath();

    QStringList fetch_args = {u"fetch"_s, source, u"-o"_s, tmp_archive};
    if (fetch_cf_key)
    {
        fetch_args << u"--fetch-cf-key"_s;
    }

    const bool saved_json = rt.json();
    const bool saved_quiet = rt.quiet();
    if (saved_json)
    {
        rt.setJson(false);
        rt.setQuiet(true);
    }
    const int fetch_rc = dispatch(rt, fetch_args);
    rt.setJson(saved_json);
    rt.setQuiet(saved_quiet);
    if (fetch_rc != 0)
    {
        return fetch_rc;
    }

    QStringList import_args = {u"import"_s, tmp_archive};
    if (g_last_fetch.dest == tmp_archive)
    {
        if (!g_last_fetch.pack_id.isEmpty())
        {
            import_args << u"--pack-id"_s << g_last_fetch.pack_id;
        }
        if (!g_last_fetch.version_id.isEmpty())
        {
            import_args << u"--version-id"_s << g_last_fetch.version_id;
        }
        g_last_fetch = {};
    }
    import_args.append(import_flags);
    return dispatch(rt, import_args);
}

}  // namespace

int cmdFetch(Runtime& rt, const QStringList& args)
{
    QString source;
    QString out_path;
    bool fetch_cf_key = false;

    for (qsizetype i = 0; i < args.size(); ++i)
    {
        const QString& arg = args.at(i);
        if ((arg == "-o"_L1 || arg == "--output"_L1) && i + 1 < args.size())
        {
            out_path = args.at(++i);
        }
        else if (arg == "--fetch-cf-key"_L1)
        {
            fetch_cf_key = true;
        }
        else if (arg.startsWith(u'-'))
        {
            return rt.fail(u"Unknown option for 'fetch': %1"_s.arg(arg), 2);
        }
        else if (source.isEmpty())
        {
            source = arg;
        }
        else
        {
            return rt.fail(u"Unexpected argument: %1"_s.arg(arg), 2);
        }
    }

    if (source.isEmpty() || out_path.isEmpty())
    {
        return rt.fail(u"Usage: polymc fetch <source> -o <file>"_s, 2);
    }

    DownloadSpec spec;
    if (source.startsWith("modrinth:"_L1, Qt::CaseInsensitive) ||
        source.startsWith("mr:"_L1, Qt::CaseInsensitive))
    {
        const qsizetype colon = source.indexOf(u':');
        const auto res =
            resolveModrinthPack(rt, QStringView(source).sliced(colon + 1));
        if (!res)
        {
            return rt.fail(res.error());
        }
        spec = res.value();
    }
    else if (source.startsWith("curseforge:"_L1, Qt::CaseInsensitive) ||
             source.startsWith("cf:"_L1, Qt::CaseInsensitive))
    {
        const qsizetype colon = source.indexOf(u':');
        const auto res = resolveCurseForgePack(
            rt, QStringView(source).sliced(colon + 1), fetch_cf_key);
        if (!res)
        {
            return rt.fail(res.error());
        }
        spec = res.value();
    }
    else
    {
        spec.url = QUrl(source);
        if (!spec.url.isValid() ||
            (spec.url.scheme() != "https"_L1 &&
             spec.url.scheme() != "http"_L1))
        {
            return rt.fail(u"Unsupported fetch source: %1"_s.arg(source), 2);
        }
    }

    const QString dest = QFileInfo(out_path).absoluteFilePath();
    NetJob dl_job(u"CliFetchArchive"_s, rt.network());
    auto req = Net::Request::makeFile(spec.url, dest);
    if (!spec.hash.isEmpty())
    {
        auto v = Net::ChecksumValidator::create(spec.hash_algo, spec.hash);
        if (!v)
        {
            return rt.fail(v.error());
        }
        req->addValidator(std::move(v).value());
    }
    dl_job.addNetAction(std::move(req));
    if (const auto res = rt.runTask(dl_job); !res)
    {
        return rt.fail(res.error());
    }

    g_last_fetch = {dest, spec.pack_id, spec.version_id};

    if (rt.json())
    {
        QJsonObject obj;
        obj[u"fetched"_s] = dest;
        obj[u"url"_s] = spec.url.toString();
        if (!spec.pack_id.isEmpty())
        {
            obj[u"packId"_s] = spec.pack_id;
        }
        if (!spec.version_id.isEmpty())
        {
            obj[u"versionId"_s] = spec.version_id;
        }
        rt.printJson(obj);
    }
    else
    {
        rt.printLine(u"Fetched %1"_s.arg(dest));
    }
    return 0;
}

int cmdImport(Runtime& rt, const QStringList& args)
{
    QString archive;
    QString update_target;
    ImportOptions opts;

    for (qsizetype i = 0; i < args.size(); ++i)
    {
        const QString& arg = args.at(i);
        if ((arg == "-n"_L1 || arg == "--name"_L1) && i + 1 < args.size())
        {
            opts.name = args.at(++i);
        }
        else if ((arg == "-g"_L1 || arg == "--group"_L1) &&
                 i + 1 < args.size())
        {
            opts.group = args.at(++i);
        }
        else if (arg == "--update"_L1 && i + 1 < args.size())
        {
            update_target = args.at(++i);
        }
        else if (arg == "--pack-id"_L1 && i + 1 < args.size())
        {
            opts.pack_id = args.at(++i);
        }
        else if (arg == "--version-id"_L1 && i + 1 < args.size())
        {
            opts.version_id = args.at(++i);
        }
        else if (arg == "--allow-blocked"_L1)
        {
            opts.allow_blocked = true;
        }
        else if (arg == "--fetch-cf-key"_L1)
        {
            opts.fetch_cf_key = true;
        }
        else if (arg.startsWith(u'-'))
        {
            return rt.fail(u"Unknown option for 'import': %1"_s.arg(arg), 2);
        }
        else if (archive.isEmpty())
        {
            archive = arg;
        }
        else
        {
            return rt.fail(u"Unexpected argument: %1"_s.arg(arg), 2);
        }
    }

    if (archive.isEmpty())
    {
        return rt.fail(
            u"Usage: polymc import <archive> [--name <name>] [--update <instance>]"_s,
            2);
    }
    const QString abs_archive = QFileInfo(archive).absoluteFilePath();
    if (!QFileInfo::exists(abs_archive))
    {
        return rt.fail(u"Archive not found: %1"_s.arg(archive), 3);
    }

    if (const auto lock = rt.acquireWriteLock(); !lock)
    {
        return rt.fail(lock.error(), 7);
    }

    if (!update_target.isEmpty())
    {
        const auto existing_res = rt.findInstance(update_target);
        if (!existing_res)
        {
            return rt.fail(existing_res.error(), 3);
        }
        opts.existing = existing_res.value();
    }

    Result<ImportResult> imported = Unexpected(QString());
    if (const auto mr_index =
            MMCZip::readFile(abs_archive, u"modrinth.index.json"_s))
    {
        imported = importModrinthArchive(rt, abs_archive, *mr_index, opts);
    }
    else if (MMCZip::readFile(abs_archive, u"manifest.json"_s).has_value())
    {
        imported = importCurseForgeArchive(rt, abs_archive, opts);
    }
    else
    {
        imported = importMultiMCArchive(rt, abs_archive, opts);
    }

    if (!imported)
    {
        return rt.fail(imported.error());
    }

    const ImportResult& res = imported.value();
    if (rt.json())
    {
        QJsonObject obj;
        if (res.updated)
        {
            obj[u"updated"_s] = res.id;
            obj[u"name"_s] = res.name;
        }
        else
        {
            obj[u"imported"_s] = res.name;
        }
        rt.printJson(obj);
    }
    else if (res.updated)
    {
        rt.printLine(u"Updated instance '%1'"_s.arg(res.name));
    }
    else
    {
        rt.printLine(u"Imported instance '%1'"_s.arg(res.name));
    }
    return 0;
}

int cmdInstall(Runtime& rt, const QStringList& args)
{
    QString source;
    QStringList import_flags;
    bool fetch_cf_key = false;

    for (qsizetype i = 0; i < args.size(); ++i)
    {
        const QString& arg = args.at(i);
        if ((arg == "-n"_L1 || arg == "--name"_L1 || arg == "-g"_L1 ||
             arg == "--group"_L1) &&
            i + 1 < args.size())
        {
            import_flags << arg << args.at(++i);
        }
        else if (arg == "--allow-blocked"_L1)
        {
            import_flags << arg;
        }
        else if (arg == "--fetch-cf-key"_L1)
        {
            fetch_cf_key = true;
            import_flags << arg;
        }
        else if (arg.startsWith(u'-'))
        {
            return rt.fail(u"Unknown option for 'install': %1"_s.arg(arg), 2);
        }
        else if (source.isEmpty())
        {
            source = arg;
        }
        else
        {
            return rt.fail(u"Unexpected argument: %1"_s.arg(arg), 2);
        }
    }

    if (source.isEmpty())
    {
        return rt.fail(
            u"Usage: polymc install <source> [--name <name>] [--group <group>]"_s,
            2);
    }

    return runFetchAndImport(rt, source, std::move(import_flags), fetch_cf_key);
}

int cmdUpdate(Runtime& rt, const QStringList& args)
{
    QString target_instance;
    QString source;
    QStringList import_flags;
    bool fetch_cf_key = false;

    for (qsizetype i = 0; i < args.size(); ++i)
    {
        const QString& arg = args.at(i);
        if (arg == "--allow-blocked"_L1)
        {
            import_flags << arg;
        }
        else if (arg == "--fetch-cf-key"_L1)
        {
            fetch_cf_key = true;
            import_flags << arg;
        }
        else if (arg.startsWith(u'-'))
        {
            return rt.fail(u"Unknown option for 'update': %1"_s.arg(arg), 2);
        }
        else if (target_instance.isEmpty())
        {
            target_instance = arg;
        }
        else if (source.isEmpty())
        {
            source = arg;
        }
        else
        {
            return rt.fail(u"Unexpected argument: %1"_s.arg(arg), 2);
        }
    }

    if (target_instance.isEmpty() || source.isEmpty())
    {
        return rt.fail(
            u"Usage: polymc update <instance> <source> [--allow-blocked] [--fetch-cf-key]"_s,
            2);
    }

    // Fail fast before fetching if the target instance does not exist.
    const auto existing = rt.findInstance(target_instance);
    if (!existing)
    {
        return rt.fail(existing.error(), 3);
    }

    import_flags << u"--update"_s << (u"id:"_s + existing.value()->id());
    return runFetchAndImport(rt, source, std::move(import_flags), fetch_cf_key);
}

}  // namespace Cli
