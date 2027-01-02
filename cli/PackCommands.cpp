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
#include "Json.h"
#include "MMCZip.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "modplatform/flame/FileResolvingTask.h"
#include "modplatform/flame/PackManifest.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthPackManifest.h"
#include "net/ChecksumValidator.h"
#include "net/FetchFlameAPIKey.h"
#include "net/NetJob.h"
#include "net/Request.h"
#include "settings/SettingsObject.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace
{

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
};

Result<DownloadSpec> resolveModrinthPack(Runtime& rt, QStringView spec)
{
    const qsizetype at = spec.indexOf(u'@');
    const QString slug = (at >= 0 ? spec.left(at) : spec).toString();
    const QString wanted = (at >= 0 ? spec.sliced(at + 1) : QStringView()).toString();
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
        return Unexpected(u"No versions found for Modrinth pack '%1'."_s.arg(slug));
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
        if (primary.isEmpty() || Json::ensureBoolean(obj.value(), "primary", false))
        {
            primary = obj.value();
            if (Json::ensureBoolean(obj.value(), "primary", false))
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

Result<DownloadSpec> resolveCurseForgePack(Runtime& rt, QStringView spec,
                                           bool fetch_cf_key)
{
    PTRY(ensureFlameKey(rt, fetch_cf_key));

    const qsizetype at = spec.indexOf(u'@');
    const QString id_str = (at >= 0 ? spec.left(at) : spec).toString();
    const QString wanted = (at >= 0 ? spec.sliced(at + 1) : QStringView()).toString();
    bool ok_id = false;
    const int project_id = id_str.toInt(&ok_id);
    if (!ok_id || project_id <= 0)
    {
        return Unexpected(
            u"CurseForge pack requires numeric project ID (got '%1')."_s.arg(
                id_str));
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
    return out;
}

Result<QString> importModrinthArchive(Runtime& rt, const QString& archive,
                                      const QByteArray& index_bytes,
                                      const QString& override_name,
                                      const QString& group)
{
    PTRY_VAR(const QJsonDocument doc, Json::requireDocument(index_bytes));
    PTRY_VAR(const QJsonObject root, Json::requireObject(doc));
    const QString name =
        override_name.isEmpty() ? Json::ensureString(root, "name", u"Modpack"_s)
                                : override_name;

    auto* list = rt.instances();
    const QString staging = list->getStagedInstancePath();
    if (staging.isEmpty())
    {
        return Unexpected(u"Failed to allocate staging folder."_s);
    }

    const QString game_root = FS::pathCombine(staging, u".minecraft"_s);
    if (!FS::ensureFolderPathExists(game_root))
    {
        InstanceStaging::destroyStagingPath(staging);
        return Unexpected(u"Failed to create staged .minecraft folder."_s);
    }

    NetJob dl_job(u"ModrinthImport"_s, rt.network());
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
        const QString rel = Json::ensureString(obj.value(), "path");
        const auto target = FS::resolvePathInside(game_root, rel);
        if (!target)
        {
            InstanceStaging::destroyStagingPath(staging);
            return Unexpected(
                u"Refusing unsafe path in modrinth.index.json: %1"_s.arg(rel));
        }

        const QJsonArray downloads = Json::ensureArray(obj.value(), "downloads");
        QUrl url;
        for (const QJsonValue& u : downloads)
        {
            const QUrl candidate(u.toString());
            if (Modrinth::validateDownloadUrl(candidate))
            {
                url = candidate;
                break;
            }
        }
        if (!url.isValid())
        {
            InstanceStaging::destroyStagingPath(staging);
            return Unexpected(
                u"No valid download URL for '%1' in modrinth.index.json."_s.arg(
                    rel));
        }

        auto req = Net::Request::makeFile(url, *target);
        const QJsonObject hashes = Json::ensureObject(obj.value(), "hashes");
        const QString sha512 = Json::ensureString(hashes, "sha512");
        const QString sha1 = Json::ensureString(hashes, "sha1");
        if (!sha512.isEmpty())
        {
            auto v = Net::ChecksumValidator::create(QCryptographicHash::Sha512,
                                                    sha512);
            if (!v)
            {
                InstanceStaging::destroyStagingPath(staging);
                return Unexpected(v.error());
            }
            req->addValidator(std::move(v).value());
        }
        else if (!sha1.isEmpty())
        {
            auto v = Net::ChecksumValidator::create(QCryptographicHash::Sha1,
                                                    sha1);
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

    // Apply overrides and client-overrides if present.
    for (const QString& ov : {u"overrides"_s, u"client-overrides"_s})
    {
        const QString ov_tmp = FS::pathCombine(staging, u".extract-"_s + ov);
        if (const auto res = MMCZip::extractDirToStaging(archive, ov, ov_tmp);
            res && QDir(ov_tmp).exists())
        {
            FS::mergeFolders(game_root, ov_tmp);
            FS::deletePath(ov_tmp);
        }
    }

    auto inst_settings = std::make_shared<SettingsObject>(
        FS::pathCombine(staging, u"instance.cfg"_s));
    MinecraftInstance inst(rt.settings(), inst_settings, staging);
    inst.setName(name);
    auto* profile = inst.getPackProfile();
    const QJsonObject deps = Json::ensureObject(root, "dependencies");
    struct DepMap
    {
        QLatin1StringView key;
        QLatin1StringView uid;
    };
    constexpr DepMap k_deps[] = {
        {"minecraft"_L1, "net.minecraft"_L1},
        {"forge"_L1, "net.minecraftforge"_L1},
        {"neoforge"_L1, "net.neoforged"_L1},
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
    profile->saveNow();
    inst.saveNow();

    InstanceName inst_name;
    inst_name.setName(name);
    if (!list->commitStagedInstance(staging, inst_name, group, false, {}))
    {
        InstanceStaging::destroyStagingPath(staging);
        return Unexpected(u"Failed to commit imported instance."_s);
    }
    return name;
}

Result<QString> importCurseForgeArchive(Runtime& rt, const QString& archive,
                                        const QString& override_name,
                                        const QString& group,
                                        bool allow_blocked, bool fetch_cf_key)
{
    PTRY(ensureFlameKey(rt, fetch_cf_key));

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
    const QString name = override_name.isEmpty() ? pack.name : override_name;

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
    if (!blocked.isEmpty() && !allow_blocked)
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
    const QString game_root = FS::pathCombine(staging, u".minecraft"_s);
    if (!FS::ensureFolderPathExists(game_root))
    {
        InstanceStaging::destroyStagingPath(staging);
        return Unexpected(u"Failed to create staged .minecraft folder."_s);
    }

    NetJob dl_job(u"CurseForgeImport"_s, rt.network());
    for (const Flame::File& f : std::as_const(pack.files))
    {
        if (!f.resolved || f.url.isEmpty() || !FS::isSafeFileName(f.fileName))
        {
            continue;
        }
        const auto target = FS::resolvePathInside(
            game_root, FS::pathCombine(f.targetFolder, f.fileName));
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

    if (!pack.overrides.isEmpty() && FS::isSafeRelativePath(pack.overrides))
    {
        const QString ov_tmp = FS::pathCombine(staging, u".extract-overrides"_s);
        if (const auto res =
                MMCZip::extractDirToStaging(archive, pack.overrides, ov_tmp);
            res && QDir(ov_tmp).exists())
        {
            FS::mergeFolders(game_root, ov_tmp);
            FS::deletePath(ov_tmp);
        }
    }

    auto inst_settings = std::make_shared<SettingsObject>(
        FS::pathCombine(staging, u"instance.cfg"_s));
    MinecraftInstance inst(rt.settings(), inst_settings, staging);
    inst.setName(name);
    auto* profile = inst.getPackProfile();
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
            profile->setComponentVersion(u"net.neoforged"_s,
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
    profile->saveNow();
    inst.saveNow();

    InstanceName inst_name;
    inst_name.setName(name);
    if (!list->commitStagedInstance(staging, inst_name, group, false, {}))
    {
        InstanceStaging::destroyStagingPath(staging);
        return Unexpected(u"Failed to commit imported instance."_s);
    }
    return name;
}

Result<QString> importMultiMCArchive(Runtime& rt, const QString& archive,
                                     const QString& override_name,
                                     const QString& group)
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

    auto inst_settings = std::make_shared<SettingsObject>(
        FS::pathCombine(root, u"instance.cfg"_s));
    MinecraftInstance inst(rt.settings(), inst_settings, root);
    const QString name = override_name.isEmpty()
                             ? (inst.name().isEmpty()
                                    ? QFileInfo(archive).completeBaseName()
                                    : inst.name())
                             : override_name;
    inst.setName(name);
    inst.saveNow();

    InstanceName inst_name;
    inst_name.setName(name);
    const bool committed =
        list->commitStagedInstance(root, inst_name, group, false, {});
    if (root != staging)
    {
        InstanceStaging::destroyStagingPath(staging);
    }
    if (!committed)
    {
        InstanceStaging::destroyStagingPath(root);
        return Unexpected(u"Failed to commit imported instance."_s);
    }
    return name;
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
        const auto res = resolveModrinthPack(rt, QStringView(source).sliced(colon + 1));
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
            (spec.url.scheme() != "https"_L1 && spec.url.scheme() != "http"_L1))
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

    if (rt.json())
    {
        QJsonObject obj;
        obj[u"fetched"_s] = dest;
        obj[u"url"_s] = spec.url.toString();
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
    QString name;
    QString group;
    bool allow_blocked = false;
    bool fetch_cf_key = false;

    for (qsizetype i = 0; i < args.size(); ++i)
    {
        const QString& arg = args.at(i);
        if ((arg == "-n"_L1 || arg == "--name"_L1) && i + 1 < args.size())
        {
            name = args.at(++i);
        }
        else if ((arg == "-g"_L1 || arg == "--group"_L1) && i + 1 < args.size())
        {
            group = args.at(++i);
        }
        else if (arg == "--allow-blocked"_L1)
        {
            allow_blocked = true;
        }
        else if (arg == "--fetch-cf-key"_L1)
        {
            fetch_cf_key = true;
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
        return rt.fail(u"Usage: polymc import <archive> [--name <name>]"_s, 2);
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

    Result<QString> imported = Unexpected(QString());
    if (const auto mr_index =
            MMCZip::readFile(abs_archive, u"modrinth.index.json"_s))
    {
        imported = importModrinthArchive(rt, abs_archive, *mr_index, name, group);
    }
    else if (MMCZip::readFile(abs_archive, u"manifest.json"_s).has_value())
    {
        imported = importCurseForgeArchive(rt, abs_archive, name, group,
                                           allow_blocked, fetch_cf_key);
    }
    else
    {
        imported = importMultiMCArchive(rt, abs_archive, name, group);
    }

    if (!imported)
    {
        return rt.fail(imported.error());
    }

    if (rt.json())
    {
        QJsonObject obj;
        obj[u"imported"_s] = imported.value();
        rt.printJson(obj);
    }
    else
    {
        rt.printLine(u"Imported instance '%1'"_s.arg(imported.value()));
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
    const QString tmp_archive = FS::pathCombine(tmp_dir.path(), u"pack.zip"_s);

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
    import_args.append(import_flags);
    return dispatch(rt, import_args);
}

}  // namespace Cli
