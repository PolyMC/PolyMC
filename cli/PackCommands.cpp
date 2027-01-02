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
#include "InstanceImportTask.h"
#include "InstanceList.h"
#include "InstancePromptHandler.h"
#include "Json.h"
#include "MMCZip.h"
#include "QObjectPtr.h"
#include "minecraft/MinecraftInstance.h"
#include "modplatform/flame/PackManifest.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "net/ChecksumValidator.h"
#include "net/FetchFlameAPIKey.h"
#include "net/NetJob.h"
#include "net/Request.h"
#include "settings/INIFile.h"
#include "settings/SettingsObject.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QUrl>

#include <memory>
#include <utility>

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

class CliPromptHandler final : public InstancePromptHandler
{
public:
    explicit CliPromptHandler(bool allowblocked)
        : m_allow_blocked(allowblocked)
    {
    }

    [[nodiscard]] bool confirmBlockedDownloads(
        const QString& /*title*/, const QString& /*summary*/,
        const QList<BlockedDownload>& items) override
    {
        m_blocked = items;
        return m_allow_blocked;
    }

    [[nodiscard]] const QList<BlockedDownload>& blocked() const noexcept
    {
        return m_blocked;
    }

private:
    bool m_allow_blocked = false;
    QList<BlockedDownload> m_blocked;
};

Result<QByteArray> httpGet(Runtime& rt, const QUrl& url)
{
    NetJob job(u"CliFetch"_s, rt.network());
    auto req = Net::Request::makeByteArray(url);
    auto* req_ptr = req.get();
    job.addNetAction(std::move(req));
    PTRY(rt.runTask(job));
    return req_ptr->response();
}

Result<> ensureFlameKey(Runtime& rt, bool allowfetch)
{
    if (!rt.getFlameAPIKey().isEmpty())
    {
        return {};
    }
    if (!allowfetch)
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
                                           bool fetchkey)
{
    PTRY(ensureFlameKey(rt, fetchkey));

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

QString guessArchivePackName(const QString& archive)
{
    if (const auto mr_bytes =
            MMCZip::readFile(archive, u"modrinth.index.json"_s))
    {
        if (const auto doc = Json::requireDocument(*mr_bytes))
        {
            if (const auto root = Json::requireObject(doc.value()))
            {
                const QString name = Json::ensureString(root.value(), "name");
                if (!name.isEmpty())
                {
                    return name;
                }
            }
        }
    }
    if (const auto cf_bytes = MMCZip::readFile(archive, u"manifest.json"_s))
    {
        if (const auto doc = Json::requireDocument(*cf_bytes))
        {
            if (const auto root = Json::requireObject(doc.value()))
            {
                const QString name = Json::ensureString(root.value(), "name");
                if (!name.isEmpty())
                {
                    return name;
                }
            }
        }
    }
    if (const auto cfg_bytes = MMCZip::readFile(archive, u"instance.cfg"_s))
    {
        INIFile ini;
        if (ini.loadFile(*cfg_bytes))
        {
            const QString name = ini.get(u"name"_s, QString()).toString();
            if (!name.isEmpty())
            {
                return name;
            }
        }
    }
    return QFileInfo(archive).completeBaseName();
}

int runFetchAndImport(Runtime& rt, const QString& source,
                      QStringList importflags, bool fetchkey)
{
    // Local archive: re-entrantly dispatch directly to `import`.
    if (QFileInfo::exists(source))
    {
        QStringList import_args = {u"import"_s, source};
        import_args.append(importflags);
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
    if (fetchkey)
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
    import_args.append(importflags);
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

    const bool is_curseforge =
        !MMCZip::readFile(abs_archive, u"modrinth.index.json"_s).has_value() &&
        MMCZip::readFile(abs_archive, u"manifest.json"_s).has_value();
    if (is_curseforge)
    {
        if (const auto key_res = ensureFlameKey(rt, opts.fetch_cf_key); !key_res)
        {
            return rt.fail(key_res.error());
        }
    }

    QString effective_name = opts.name;
    if (effective_name.isEmpty() && opts.existing)
    {
        effective_name = opts.existing->name();
    }
    if (effective_name.isEmpty())
    {
        effective_name = guessArchivePackName(abs_archive);
    }

    auto* list = rt.instances();
    QString effective_group = opts.group;
    if (effective_group.isEmpty() && opts.existing)
    {
        effective_group = list->getInstanceGroup(opts.existing->id());
    }

    auto prompts = std::make_shared<CliPromptHandler>(opts.allow_blocked);
    auto* import_task = new InstanceImportTask(
        QUrl::fromLocalFile(abs_archive), prompts, true);
    import_task->setName(effective_name);
    import_task->setIcon(u"default"_s);
    import_task->setGroup(effective_group);
    if (opts.existing)
    {
        import_task->setTargetInstanceId(opts.existing->id());
    }
    if (!opts.pack_id.isEmpty() || !opts.version_id.isEmpty())
    {
        import_task->setModrinthSource(Modrinth::officialSource(), opts.pack_id,
                                       opts.version_id);
        import_task->setFlamePack(opts.pack_id, opts.version_id);
    }

    const unique_qobject_ptr<Task> wrapped(list->wrapInstanceTask(import_task));
    if (const auto res = rt.runTask(*wrapped); !res)
    {
        if (!prompts->blocked().isEmpty())
        {
            QStringList blocked_lines;
            for (const BlockedDownload& item : prompts->blocked())
            {
                blocked_lines.append(item.url.isEmpty() ? item.name : item.url);
            }
            return rt.fail(
                u"Blocked CurseForge mods require manual download (pass --allow-blocked to skip):\n%1"_s
                    .arg(blocked_lines.join(u"\n"_s)));
        }
        return rt.fail(res.error());
    }

    if (opts.existing && !opts.name.isEmpty())
    {
        opts.existing->setName(opts.name);
        opts.existing->saveNow();
    }

    if (rt.json())
    {
        QJsonObject obj;
        if (opts.existing)
        {
            obj[u"updated"_s] = opts.existing->id();
            obj[u"name"_s] = effective_name;
        }
        else
        {
            obj[u"imported"_s] = effective_name;
        }
        rt.printJson(obj);
    }
    else if (opts.existing)
    {
        rt.printLine(u"Updated instance '%1'"_s.arg(effective_name));
    }
    else
    {
        rt.printLine(u"Imported instance '%1'"_s.arg(effective_name));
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
