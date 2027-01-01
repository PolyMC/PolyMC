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

#include "cli/ContentCommands.h"

#include "Application.h"
#include "BuildConfig.h"
#include "FileSystem.h"
#include "InstanceList.h"
#include "ModDownloadTask.h"
#include "QObjectPtr.h"
#include "Version.h"
#include "cli/Command.h"
#include "cli/InstanceLookup.h"
#include "cli/Output.h"
#include "cli/Registry.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/WorldList.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/Resource.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "minecraft/mod/ResourcePack.h"
#include "modplatform/ContentTasks.h"
#include "modplatform/ContentUtils.h"
#include "modplatform/ModAPI.h"
#include "modplatform/ModIndex.h"
#include "modplatform/ModTypes.h"
#include "modplatform/flame/FlameAPI.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "modplatform/packwiz/Packwiz.h"
#include "tasks/ConcurrentTask.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QLatin1StringView>
#include <QPointer>
#include <QSet>
#include <QTimer>

#include <array>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace ContentDetail
{

struct ContentKindSpec
{
    QLatin1StringView m_group;
    QLatin1StringView m_singular;
    QLatin1StringView m_plural;
    QLatin1StringView m_group_description;
    ResourceFolderModel::Kind m_folder_kind;
    ModPlatform::ResourceType m_platform_type;
    bool m_supports_updates;
    bool m_requires_world;
    bool m_supports_loaders;
    bool m_supports_deps;
    bool m_allow_add_while_running;
};

constexpr std::array<ContentKindSpec, 5> k_content_specs = {{
    {"mod"_L1, "mod"_L1, "mods"_L1, "Manage instance mods"_L1,
     ResourceFolderModel::Kind::Mod, ModPlatform::Mod, true, false, true, true,
     false},
    {"resourcepack"_L1, "resource pack"_L1, "resource packs"_L1,
     "Manage instance resource packs"_L1,
     ResourceFolderModel::Kind::ResourcePack, ModPlatform::ResourcePack, true,
     false, false, false, true},
    {"texturepack"_L1, "texture pack"_L1, "texture packs"_L1,
     "Manage legacy instance texture packs"_L1,
     ResourceFolderModel::Kind::TexturePack, ModPlatform::ResourcePack, false,
     false, false, false, true},
    {"shaderpack"_L1, "shader pack"_L1, "shader packs"_L1,
     "Manage instance shader packs"_L1, ResourceFolderModel::Kind::ShaderPack,
     ModPlatform::ShaderPack, true, false, false, false, true},
    {"datapack"_L1, "data pack"_L1, "data packs"_L1,
     "Manage world data packs"_L1, ResourceFolderModel::Kind::DataPack,
     ModPlatform::DataPack, true, true, false, false, true},
}};

InstancePtr resolveContentInstance(const Context& context,
                                   InstanceList* override_list,
                                   QStringView raw_query, ExitCode& error_code)
{
    const InstanceList* list =
        override_list ? override_list
                      : (context.m_app ? context.m_app->instances() : nullptr);
    const InstancePtr instance = Cli::resolveInstanceOrWriteError(
        list, raw_query, *context.m_output, error_code);
    if (!instance)
    {
        return nullptr;
    }
    if (!instance->isValid())
    {
        error_code = ExitCode::GeneralFailure;
        context.m_output->writeError(
            error_code,
            u"Instance '%1' is invalid and cannot be used."_s.arg(
                instance->id()));
        return nullptr;
    }
    if (auto* profile = instance->getPackProfile())
    {
        (void)profile->ensureLoaded();
    }
    return instance;
}

bool isAsciiUnsignedInt(QStringView text) noexcept
{
    if (text.isEmpty())
    {
        return false;
    }
    for (const QChar ch : text)
    {
        if (ch < u'0' || ch > u'9')
        {
            return false;
        }
    }
    return true;
}

bool hasFlameSupport(const Application* app) noexcept
{
    return app && (app->capabilities() & Application::SupportsFlame);
}

int maxConcurrentDownloads(const Application* app)
{
    if (app && app->settings())
    {
        const int configured =
            app->settings()->get(u"NumberOfConcurrentDownloads"_s).toInt();
        if (configured > 0)
        {
            return configured;
        }
    }
    return 6;
}

bool isModMetadataEnabled(const Application* app)
{
    if (app && app->settings())
    {
        return !app->settings()->get(u"ModMetadataDisabled"_s).toBool();
    }
    return true;
}

QString providerName(ModPlatform::Provider provider)
{
    return provider == ModPlatform::Provider::FLAME ? u"curseforge"_s
                                                    : u"modrinth"_s;
}

QString sourceDisplayName(const Modrinth::Source& source)
{
    return source.isOfficial() ? u"Modrinth"_s : source.displayName();
}

QString resourceProviderName(const Application* app, const Resource& resource)
{
    const auto meta = resource.metadata();
    if (!meta)
    {
        return {};
    }
    if (app)
    {
        return resource.provider();
    }
    if (meta->provider == ModPlatform::Provider::FLAME)
    {
        return u"CurseForge"_s;
    }
    if (meta->api_url.isEmpty())
    {
        return u"Modrinth"_s;
    }
    Modrinth::Source fallback;
    fallback.api_url = meta->api_url;
    return fallback.displayName();
}

std::optional<Modrinth::Source> resolveModrinthSource(
    const Application* app, const QString& raw_query, Output& output,
    ExitCode& error_code)
{
    const QString query = raw_query.trimmed();
    if (query.isEmpty())
    {
        return app ? Modrinth::officialSource() : Modrinth::Source{};
    }

    const QList<Modrinth::Source> sources =
        app ? Modrinth::allSources()
            : QList<Modrinth::Source>{Modrinth::Source{}};
    const QString normalized_url = Modrinth::normalizeApiUrl(query);
    const QString official_url =
        Modrinth::normalizeApiUrl(BuildConfig.MODRINTH_PROD_URL);

    QList<Modrinth::Source> exact_matches;
    for (const auto& source : sources)
    {
        if (source.isOfficial() &&
            (query.compare("official"_L1, Qt::CaseInsensitive) == 0 ||
             query.compare("modrinth"_L1, Qt::CaseInsensitive) == 0 ||
             (!official_url.isEmpty() &&
              normalized_url.compare(official_url, Qt::CaseInsensitive) == 0)))
        {
            exact_matches.append(source);
            continue;
        }
        if (!source.api_url.isEmpty() &&
            Modrinth::normalizeApiUrl(source.api_url) == normalized_url)
        {
            exact_matches.append(source);
            continue;
        }
        if (source.key().compare(query, Qt::CaseInsensitive) == 0)
        {
            exact_matches.append(source);
        }
    }
    if (exact_matches.size() == 1)
    {
        return exact_matches.front();
    }

    QList<Modrinth::Source> name_matches;
    for (const auto& source : sources)
    {
        if (source.displayName().compare(query, Qt::CaseInsensitive) == 0 ||
            (!source.name.isEmpty() &&
             source.name.compare(query, Qt::CaseInsensitive) == 0))
        {
            name_matches.append(source);
        }
    }
    if (name_matches.size() == 1)
    {
        return name_matches.front();
    }

    const auto& ambiguous =
        exact_matches.size() > 1 ? exact_matches : name_matches;
    if (ambiguous.size() > 1)
    {
        QJsonArray arr;
        QStringList labels;
        for (const auto& src : ambiguous)
        {
            QJsonObject item;
            item.insert(u"name"_s, sourceDisplayName(src));
            item.insert(u"key"_s, src.key());
            item.insert(u"apiUrl"_s, src.api_url);
            arr.append(item);
            labels.append(sourceDisplayName(src));
        }
        QJsonObject details;
        details.insert(u"matches"_s, arr);
        error_code = ExitCode::UsageError;
        output.writeError(
            error_code,
            u"Modrinth source '%1' is ambiguous (%2). Specify its API URL."_s
                .arg(query, labels.join(u", "_s)),
            details);
        return std::nullopt;
    }

    error_code = ExitCode::NotFound;
    output.writeError(error_code,
                      u"Modrinth source '%1' not found."_s.arg(query));
    return std::nullopt;
}

struct ParsedProviderSource
{
    ModPlatform::Provider m_provider = ModPlatform::Provider::MODRINTH;
    Modrinth::Source m_source;
};

[[nodiscard]] std::optional<ParsedProviderSource> parseProviderAndSource(
    const Context& context, const QString& provider_opt,
    const QString& source_opt, ExitCode& error_code)
{
    ParsedProviderSource result;
    if (context.m_args.hasOption(provider_opt))
    {
        const QString raw = context.m_args.optionValue(provider_opt);
        const auto parsed = ModPlatform::parseProvider(raw);
        if (!parsed)
        {
            error_code = ExitCode::UsageError;
            context.m_output->writeError(
                error_code,
                u"Unknown '--%1' value '%2'. Expected 'modrinth' or "
                "'curseforge'."_s.arg(provider_opt, raw));
            return std::nullopt;
        }
        result.m_provider = *parsed;
    }

    if (result.m_provider == ModPlatform::Provider::FLAME &&
        context.m_args.hasOption(source_opt))
    {
        error_code = ExitCode::UsageError;
        context.m_output->writeError(
            error_code,
            u"Option '--%1' can only be used with Modrinth."_s.arg(source_opt));
        return std::nullopt;
    }

    if (result.m_provider == ModPlatform::Provider::MODRINTH)
    {
        const auto src = resolveModrinthSource(
            context.m_app, context.m_args.optionValue(source_opt),
            *context.m_output, error_code);
        if (!src)
        {
            return std::nullopt;
        }
        result.m_source = *src;
    }

    return result;
}

ModPlatform::ModLoaderTypes filterLoadersForProvider(
    ModPlatform::ModLoaderTypes loaders, ModPlatform::Provider provider,
    const Modrinth::Source& source)
{
    if (provider == ModPlatform::Provider::FLAME)
    {
        const FlameAPI api;
        return ModPlatform::filterSupportedLoaders(loaders, api);
    }
    const ModrinthAPI api(source);
    return ModPlatform::filterSupportedLoaders(loaders, api);
}

std::optional<ModPlatform::ModLoaderTypes> parseLoadersOption(
    const QStringList& values, ModPlatform::Provider provider,
    const Modrinth::Source& source, Output& output, ExitCode& error_code)
{
    ModPlatform::ModLoaderTypes result = ModPlatform::Unspecified;
    for (const QString& raw : values)
    {
        const QString trimmed = raw.trimmed();
        const auto parsed = ModPlatform::parseModLoader(trimmed);
        if (!parsed)
        {
            error_code = ExitCode::UsageError;
            output.writeError(
                error_code,
                u"Unknown mod loader '%1'. Valid loaders: fabric, forge, "
                "neoforge, quilt, liteloader, babric, bta-babric, "
                "legacy-fabric, ornithe, rift."_s.arg(trimmed));
            return std::nullopt;
        }
        if (filterLoadersForProvider(*parsed, provider, source) ==
            ModPlatform::Unspecified)
        {
            error_code = ExitCode::UsageError;
            output.writeError(
                error_code,
                u"Provider '%1' does not support mod loader '%2'."_s.arg(
                    providerName(provider), trimmed));
            return std::nullopt;
        }
        result |= *parsed;
    }
    return result;
}

std::optional<ModPlatform::ReleaseTypes> parseChannelsOption(
    const QStringList& values, Output& output, ExitCode& error_code)
{
    ModPlatform::ReleaseTypes result;
    for (const QString& raw : values)
    {
        const QString trimmed = raw.trimmed();
        const auto parsed = ModPlatform::releaseTypeFromString(trimmed);
        if (parsed == ModPlatform::ReleaseType::Unknown)
        {
            error_code = ExitCode::UsageError;
            output.writeError(
                error_code,
                u"Invalid '--channel' value '%1'. Expected 'release', 'beta', "
                "or 'alpha'."_s.arg(trimmed));
            return std::nullopt;
        }
        result |= parsed;
    }
    return result;
}

std::optional<QString> parseSortOption(ModPlatform::Provider provider,
                                       const QString& raw, Output& output,
                                       ExitCode& error_code)
{
    const QString lower = raw.trimmed().toLower();
    if (provider == ModPlatform::Provider::MODRINTH)
    {
        constexpr std::array<QLatin1StringView, 5> k_modrinth_sorts = {
            "relevance"_L1, "downloads"_L1, "follows"_L1, "newest"_L1,
            "updated"_L1};
        if (lower.isEmpty())
        {
            return u"relevance"_s;
        }
        for (const auto key : k_modrinth_sorts)
        {
            if (lower == key)
            {
                return lower;
            }
        }
        error_code = ExitCode::UsageError;
        output.writeError(
            error_code,
            u"Invalid '--sort' value '%1' for Modrinth. Valid values: "
            "relevance, downloads, follows, newest, updated."_s.arg(raw));
        return std::nullopt;
    }

    constexpr std::array<std::pair<QLatin1StringView, QLatin1StringView>, 14>
        k_flame_sorts = {{
            {""_L1, "Featured"_L1},
            {"featured"_L1, "Featured"_L1},
            {"popularity"_L1, "Popularity"_L1},
            {"last-updated"_L1, "LastUpdated"_L1},
            {"lastupdated"_L1, "LastUpdated"_L1},
            {"updated"_L1, "LastUpdated"_L1},
            {"name"_L1, "Name"_L1},
            {"author"_L1, "Author"_L1},
            {"downloads"_L1, "TotalDownloads"_L1},
            {"total-downloads"_L1, "TotalDownloads"_L1},
            {"totaldownloads"_L1, "TotalDownloads"_L1},
            {"category"_L1, "Category"_L1},
            {"game-version"_L1, "GameVersion"_L1},
            {"gameversion"_L1, "GameVersion"_L1},
        }};
    for (const auto& [alias, canonical] : k_flame_sorts)
    {
        if (lower == alias)
        {
            return QString(canonical);
        }
    }

    error_code = ExitCode::UsageError;
    output.writeError(
        error_code,
        u"Invalid '--sort' value '%1' for CurseForge. Valid values: featured, "
        "popularity, last-updated, name, author, downloads, category, "
        "game-version."_s.arg(raw));
    return std::nullopt;
}

struct ResolvedFolder
{
    QString m_path;
    QString m_world_folder;
    bool m_indexed = false;
};

std::optional<ResolvedFolder> resolveContentFolder(const ContentKindSpec& spec,
                                                   const Application* app,
                                                   MinecraftInstance* instance,
                                                   const ParsedCommandArgs& args,
                                                   Output& output,
                                                   ExitCode& error_code)
{
    if (!instance || !instance->isValid())
    {
        error_code = ExitCode::GeneralFailure;
        output.writeError(
            error_code,
            u"Instance is invalid and has no valid content folder."_s);
        return std::nullopt;
    }

    ResolvedFolder out;
    switch (spec.m_folder_kind)
    {
        case ResourceFolderModel::Kind::Mod:
            out.m_path = instance->modsRoot();
            out.m_indexed = isModMetadataEnabled(app);
            break;
        case ResourceFolderModel::Kind::ResourcePack:
            out.m_path = instance->resourcePacksDir();
            out.m_indexed = true;
            break;
        case ResourceFolderModel::Kind::TexturePack:
            out.m_path = instance->texturePacksDir();
            out.m_indexed = false;
            break;
        case ResourceFolderModel::Kind::ShaderPack:
            out.m_path = instance->shaderPacksDir();
            out.m_indexed = true;
            break;
        case ResourceFolderModel::Kind::DataPack:
        {
            const QString world_query = args.optionValue(u"world"_s).trimmed();
            if (world_query.isEmpty())
            {
                error_code = ExitCode::UsageError;
                output.writeError(
                    error_code,
                    u"Option '--world <world>' is required for data packs "
                    "(data packs are stored per world)."_s);
                return std::nullopt;
            }
            const QString raw_world_dir = instance->worldDir();
            if (raw_world_dir.isEmpty())
            {
                error_code = ExitCode::GeneralFailure;
                output.writeError(
                    error_code,
                    u"Instance '%1' does not have a valid saves directory."_s
                        .arg(instance->id()));
                return std::nullopt;
            }
            const auto worlds_res = WorldList::scanDirectory(raw_world_dir);
            if (!worlds_res)
            {
                error_code = ExitCode::GeneralFailure;
                output.writeError(error_code, worlds_res.error());
                return std::nullopt;
            }
            const auto found =
                ModPlatform::findWorld(worlds_res.value(), world_query);
            if (!found.world)
            {
                if (found.error_kind == ModPlatform::LookupError::Ambiguous)
                {
                    error_code = ExitCode::UsageError;
                    output.writeError(
                        error_code, found.error,
                        QJsonObject{{u"matches"_s,
                                     QJsonArray::fromStringList(found.matches)}});
                }
                else
                {
                    error_code = ExitCode::NotFound;
                    output.writeError(error_code, found.error);
                }
                return std::nullopt;
            }
            out.m_world_folder = found.world->folderName();
            out.m_path = FS::pathCombine(
                found.world->container().absoluteFilePath(), u"datapacks"_s);
            out.m_indexed = true;
            break;
        }
        case ResourceFolderModel::Kind::Generic:
            error_code = ExitCode::GeneralFailure;
            output.writeError(error_code,
                              u"Unsupported content folder kind."_s);
            return std::nullopt;
    }

    if (out.m_path.isEmpty())
    {
        error_code = ExitCode::GeneralFailure;
        output.writeError(
            error_code,
            u"Instance '%1' does not have a valid %2 directory."_s.arg(
                instance->id(), QString(spec.m_singular)));
        return std::nullopt;
    }
    return out;
}

QString resolveUserPath(const QString& original_cwd, const QString& raw_path)
{
    if (QDir::isAbsolutePath(raw_path))
    {
        return QDir::cleanPath(raw_path);
    }
    const QDir base(original_cwd.isEmpty() ? QDir::currentPath()
                                           : original_cwd);
    return QDir::cleanPath(base.absoluteFilePath(raw_path));
}

bool looksLikeLocalPath(const QString& raw)
{
    const QStringView trimmed = QStringView(raw).trimmed();
    if (trimmed.startsWith("https://"_L1, Qt::CaseInsensitive) ||
        trimmed.startsWith("http://"_L1, Qt::CaseInsensitive))
    {
        return false;
    }
    if (trimmed.contains(u'/') || trimmed.contains(u'\\'))
    {
        return true;
    }
    const QString lower = trimmed.toString().toLower();
    return lower.endsWith(".jar"_L1) || lower.endsWith(".zip"_L1) ||
           lower.endsWith(".litemod"_L1) ||
           lower.endsWith(".jar.disabled"_L1) ||
           lower.endsWith(".zip.disabled"_L1);
}

QString resourceTypeString(ResourceType type)
{
    switch (type)
    {
        case ResourceType::ZIPFILE:
            return u"zip"_s;
        case ResourceType::SINGLEFILE:
            return u"file"_s;
        case ResourceType::FOLDER:
            return u"folder"_s;
        case ResourceType::LITEMOD:
            return u"litemod"_s;
        case ResourceType::UNKNOWN:
            break;
    }
    return u"unknown"_s;
}

QJsonObject resourceToJson(const Application* app, const Resource& resource,
                           ResourceFolderModel::Kind kind)
{
    QJsonObject obj;
    obj.insert(u"filename"_s, resource.fileinfo().fileName());
    obj.insert(u"name"_s, resource.name());
    obj.insert(u"enabled"_s, resource.enabled());
    obj.insert(u"type"_s, resourceTypeString(resource.type()));
    obj.insert(u"path"_s, resource.fileinfo().absoluteFilePath());

    if (kind == ResourceFolderModel::Kind::Mod)
    {
        if (const auto* mod = qobject_cast<const Mod*>(&resource))
        {
            if (!mod->version().isEmpty())
            {
                obj.insert(u"version"_s, mod->version());
            }
            if (!mod->details().mod_id.isEmpty())
            {
                obj.insert(u"modId"_s, mod->details().mod_id);
            }
            const QStringList authors = mod->authors();
            if (!authors.isEmpty())
            {
                obj.insert(u"authors"_s, QJsonArray::fromStringList(authors));
            }
        }
    }
    else if (kind == ResourceFolderModel::Kind::ResourcePack ||
             kind == ResourceFolderModel::Kind::DataPack ||
             kind == ResourceFolderModel::Kind::TexturePack)
    {
        if (const auto* pack = qobject_cast<const ResourcePack*>(&resource))
        {
            if (pack->packFormat() > 0)
            {
                obj.insert(u"packFormat"_s, pack->packFormat());
                obj.insert(u"packFormatText"_s, pack->toString());
            }
        }
    }

    const auto meta = resource.metadata();
    obj.insert(u"indexed"_s, static_cast<bool>(meta));
    if (meta)
    {
        obj.insert(u"provider"_s, providerName(meta->provider));
        obj.insert(u"source"_s, resourceProviderName(app, resource));
        obj.insert(u"projectId"_s, meta->project_id.toString());
        obj.insert(u"fileId"_s, meta->file_id.toString());
        obj.insert(u"slug"_s, meta->slug);
        obj.insert(u"updateLocked"_s, meta->do_updates == "false"_L1);
    }

    return obj;
}

QJsonObject packToJson(const ModPlatform::IndexedPack& pack)
{
    QJsonArray authors;
    for (const auto& author : pack.authors)
    {
        if (!author.name.isEmpty())
        {
            authors.append(author.name);
        }
    }
    QJsonObject obj{
        {u"id"_s, pack.addonId.toString()},
        {u"slug"_s, pack.slug},
        {u"name"_s, pack.name},
        {u"description"_s, pack.description},
        {u"provider"_s, providerName(pack.provider)},
        {u"authors"_s, authors},
    };
    if (!pack.websiteUrl.isEmpty())
    {
        obj.insert(u"websiteUrl"_s, pack.websiteUrl);
    }
    return obj;
}

QJsonArray unresolvedToJsonArray(
    const QList<ResolveDependenciesTask::Unresolved>& items)
{
    QJsonArray arr;
    for (const auto& item : items)
    {
        QJsonObject obj{
            {u"name"_s, item.name},
            {u"requiredBy"_s, item.required_by},
            {u"reason"_s, item.reason},
        };
        if (!item.url.isEmpty())
        {
            obj.insert(u"url"_s, item.url);
        }
        arr.append(obj);
    }
    return arr;
}

OptionSpec worldOption()
{
    return {u"world"_s, u'w', u"world"_s,
            u"World folder name or unique display name (required)"_s, false};
}

QString singleLineText(const QString& text, qsizetype max_len = 80)
{
    QString clean = text.simplified();
    if (clean.size() > max_len && max_len > 3)
    {
        clean.truncate(max_len - 3);
        clean.append("..."_L1);
    }
    return clean;
}

QString formatDownloadFailureReason(const Task* task)
{
    if (!task)
    {
        return u"Download task failed."_s;
    }
    const QString reason = task->failReason().trimmed();
    return reason.isEmpty() ? u"Download task failed."_s : reason;
}

bool validateDownloadTarget(const ResourceFolderModel& model,
                            const ModDownloadTask& task, QString& error_out,
                            QJsonObject& details_out)
{
    const QString filename = task.getFilename();
    const auto target_res =
        ModDownloadTask::resolveTargetPath(model.dir(), filename);
    if (!target_res)
    {
        error_out = target_res.error();
        details_out = {{u"filename"_s, filename}, {u"reason"_s, error_out}};
        return false;
    }

    if (model.isIndexed())
    {
        const QString& slug = task.getPack().slug;
        if (!slug.isEmpty())
        {
            const QString index_name =
                slug.endsWith(".pw.toml"_L1, Qt::CaseInsensitive)
                    ? slug
                    : slug + u".pw.toml"_s;
            const QDir index_dir = model.indexDir();
            const QString index_path = index_dir.absoluteFilePath(index_name);
            bool index_ok =
                FS::isSafeFileName(index_name) &&
                FS::isPathInside(index_dir.absolutePath(), index_path, false);
            if (index_ok && index_dir.exists())
            {
                index_ok = static_cast<bool>(
                    Packwiz::getRealIndexName(index_dir, index_name, false));
            }
            if (!index_ok)
            {
                error_out = u"Invalid metadata file name: %1"_s.arg(slug);
                details_out = {
                    {u"slug"_s, slug},
                    {u"filename"_s, filename},
                    {u"reason"_s, error_out},
                };
                return false;
            }
        }
    }
    return true;
}

}  // namespace ContentDetail

class ContentFolderCommand : public Command
{
    Q_OBJECT

public:
    ContentFolderCommand(const ContentDetail::ContentKindSpec& spec,
                         InstanceList* instances, QObject* parent = nullptr)
        : Command(parent), m_spec(spec), m_instances(instances)
    {
    }

    QString group() const override
    {
        return QString(m_spec.m_group);
    }

protected:
    [[nodiscard]] virtual bool skipIfFolderMissing() const noexcept
    {
        return false;
    }
    [[nodiscard]] virtual bool readOnlyModel() const noexcept
    {
        return !changesData();
    }
    [[nodiscard]] virtual bool allowWhileRunning() const noexcept
    {
        return !changesData();
    }
    [[nodiscard]] virtual bool validateBeforeLoadFolder()
    {
        return true;
    }
    virtual void onFolderMissing()
    {
    }
    virtual void onModelReady() = 0;

    void fail(const Context& context, ExitCode code, const QString& message,
              const QJsonObject& details = {})
    {
        context.m_output->writeError(code, message, details);
        finish(code);
    }

    void fail(ExitCode code, const QString& message,
              const QJsonObject& details = {})
    {
        m_context.m_output->writeError(code, message, details);
        finishWithCleanup(code);
    }

    [[nodiscard]] QJsonObject baseResult() const
    {
        QJsonObject obj{
            {u"instance"_s, m_instance ? m_instance->id() : QString()},
            {u"kind"_s, QString(m_spec.m_group)},
        };
        if (!m_world_folder.isEmpty())
        {
            obj.insert(u"world"_s, m_world_folder);
        }
        return obj;
    }

    void writeDownloadStatusLists(const QStringList& installed_names,
                                  const QStringList& failed_names) const
    {
        if (m_context.m_output->isJson())
        {
            return;
        }
        if (!installed_names.isEmpty())
        {
            m_context.m_output->writeStatus(
                u"Installed before failure: %1"_s.arg(
                    installed_names.join(u", "_s)));
        }
        if (!failed_names.isEmpty())
        {
            m_context.m_output->writeStatus(
                u"Failed: %1"_s.arg(failed_names.join(u", "_s)));
        }
    }

    [[nodiscard]] bool validateDownloads(
        const std::vector<unique_qobject_ptr<ModDownloadTask>>& downloads)
    {
        for (const auto& dl : downloads)
        {
            QString err;
            QJsonObject details;
            if (!ContentDetail::validateDownloadTarget(*m_model, *dl, err,
                                                       details))
            {
                fail(ExitCode::GeneralFailure, err, details);
                return false;
            }
        }
        return true;
    }

    bool beginLoadFolder(const Context& context)
    {
        m_context = context;
        m_instance.reset();
        m_folder_path.clear();
        m_world_folder.clear();
        m_loading_dispatched = false;

        ExitCode error_code = ExitCode::Success;
        m_instance = ContentDetail::resolveContentInstance(
            context, m_instances, context.m_args.m_positional.value(0),
            error_code);
        if (!m_instance)
        {
            finish(error_code);
            return false;
        }

        const auto folder = ContentDetail::resolveContentFolder(
            m_spec, context.m_app, m_instance.get(), context.m_args,
            *context.m_output, error_code);
        if (!folder)
        {
            finish(error_code);
            return false;
        }

        m_folder_path = folder->m_path;
        m_world_folder = folder->m_world_folder;
        m_folder_indexed = folder->m_indexed;

        if (m_instance->isRunning() && !allowWhileRunning())
        {
            fail(ExitCode::AlreadyRunning,
                 u"Cannot %1 %2 while instance '%3' is running."_s.arg(
                     action(), QString(m_spec.m_plural), m_instance->id()));
            return false;
        }

        if (!validateBeforeLoadFolder())
        {
            return false;
        }

        if (skipIfFolderMissing() && !QDir(m_folder_path).exists())
        {
            onFolderMissing();
            return false;
        }

        const bool read_only = readOnlyModel() ||
                               (m_instance && m_instance->settings() &&
                                m_instance->settings()->isReadOnly());
        m_model = std::make_unique<ResourceFolderModel>(
            QDir(m_folder_path), m_spec.m_folder_kind, m_folder_indexed,
            nullptr, read_only);
        if (m_spec.m_allow_add_while_running)
        {
            m_model->enableAdding(true);
        }
        m_model->disableInteraction(m_instance->isRunning());

        connect(m_model.get(), &ResourceFolderModel::updateFinished, this,
                &ContentFolderCommand::onModelUpdateFinished);
        connect(m_model.get(), &ResourceFolderModel::parseFinished, this,
                &ContentFolderCommand::onModelParseFinished);
        m_model->update();
        return true;
    }

    [[nodiscard]] std::optional<QList<int>> resolveItems(
        const QStringList& queries)
    {
        QList<int> rows;
        QSet<int> seen_rows;
        for (const QString& query : queries)
        {
            const auto found = ModPlatform::findResource(*m_model, query);
            if (!found.resource)
            {
                if (found.error_kind == ModPlatform::LookupError::Ambiguous)
                {
                    fail(ExitCode::UsageError, found.error,
                         QJsonObject{{u"matches"_s,
                                      QJsonArray::fromStringList(found.matches)}});
                }
                else
                {
                    fail(ExitCode::NotFound, found.error);
                }
                return std::nullopt;
            }
            if (!seen_rows.contains(found.row))
            {
                seen_rows.insert(found.row);
                rows.append(found.row);
            }
        }
        return rows;
    }

    void finishWithCleanup(ExitCode code)
    {
        if (m_model)
        {
            m_model->disconnect(this);
            m_model.reset();
        }
        finish(code);
    }

    const ContentDetail::ContentKindSpec& m_spec;
    InstanceList* m_instances = nullptr;
    Context m_context;
    InstancePtr m_instance;
    QString m_folder_path;
    QString m_world_folder;
    bool m_folder_indexed = false;
    std::unique_ptr<ResourceFolderModel> m_model;

private Q_SLOTS:
    void onModelUpdateFinished()
    {
        if (!m_model || m_loading_dispatched)
        {
            return;
        }
        disconnect(m_model.get(), &ResourceFolderModel::updateFinished, this,
                   &ContentFolderCommand::onModelUpdateFinished);
        for (const auto& resource : m_model->all())
        {
            m_model->resolveResource(resource.get());
        }
        if (!m_model->hasActiveTasks())
        {
            scheduleModelReady();
        }
    }

    void onModelParseFinished()
    {
        if (!m_model || m_loading_dispatched)
        {
            return;
        }
        if (!m_model->hasActiveTasks())
        {
            scheduleModelReady();
        }
    }

    void invokeModelReady()
    {
        onModelReady();
    }

private:
    void scheduleModelReady()
    {
        if (m_loading_dispatched)
        {
            return;
        }
        m_loading_dispatched = true;
        if (m_model)
        {
            m_model->disconnect(this);
        }
        QTimer::singleShot(0, this, &ContentFolderCommand::invokeModelReady);
    }

    bool m_loading_dispatched = false;
};

class ContentListCommand final : public ContentFolderCommand
{
    Q_OBJECT

public:
    ContentListCommand(const ContentDetail::ContentKindSpec& spec,
                       InstanceList* instances, QObject* parent = nullptr)
        : ContentFolderCommand(spec, instances, parent)
    {
    }

    QString action() const override
    {
        return u"list"_s;
    }

    QString summary() const override
    {
        return u"List installed %1"_s.arg(QString(m_spec.m_plural));
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"instance"_s, u"Instance ID or name"_s, true, false},
        };
    }

    QList<OptionSpec> options() const override
    {
        QList<OptionSpec> opts;
        if (m_spec.m_requires_world)
        {
            opts.append(ContentDetail::worldOption());
        }
        opts.append(
            {u"enabled"_s, QChar(), QString(), u"Show only enabled items"_s,
             false});
        opts.append({u"disabled"_s, QChar(), QString(),
                     u"Show only disabled items"_s, false});
        return opts;
    }

    bool changesData() const noexcept override
    {
        return false;
    }

    void start(const Context& context) override
    {
        if (context.m_args.hasOption(u"enabled"_s) &&
            context.m_args.hasOption(u"disabled"_s))
        {
            return fail(
                context, ExitCode::UsageError,
                u"Options '--enabled' and '--disabled' cannot be combined."_s);
        }

        beginLoadFolder(context);
    }

protected:
    bool skipIfFolderMissing() const noexcept override
    {
        return true;
    }

    void onFolderMissing() override
    {
        emitItems({});
        finishWithCleanup(ExitCode::Success);
    }

    void onModelReady() override
    {
        const bool only_enabled = m_context.m_args.hasOption(u"enabled"_s);
        const bool only_disabled = m_context.m_args.hasOption(u"disabled"_s);

        QList<const Resource*> items;
        if (m_model)
        {
            items.reserve(static_cast<qsizetype>(m_model->size()));
            for (const auto& res : m_model->all())
            {
                if (res->status() == ModStatus::NotInstalled)
                {
                    continue;
                }
                if (only_enabled && !res->enabled())
                {
                    continue;
                }
                if (only_disabled && res->enabled())
                {
                    continue;
                }
                items.append(res.get());
            }
        }

        emitItems(items);
        finishWithCleanup(ExitCode::Success);
    }

private:
    void emitItems(const QList<const Resource*>& items)
    {
        if (m_context.m_output->isJson())
        {
            QJsonArray arr;
            for (const Resource* res : items)
            {
                arr.append(ContentDetail::resourceToJson(
                    m_context.m_app, *res, m_spec.m_folder_kind));
            }
            QJsonObject root = baseResult();
            root.insert(u"directory"_s, QDir(m_folder_path).absolutePath());
            root.insert(u"items"_s, arr);
            m_context.m_output->writeJson(root);
            return;
        }

        if (items.isEmpty())
        {
            m_context.m_output->writeLine(
                u"No %1 found."_s.arg(QString(m_spec.m_plural)));
            return;
        }

        for (const Resource* res : items)
        {
            const QString state =
                res->enabled() ? u"enabled"_s : u"disabled"_s;
            const QString source =
                res->metadata()
                    ? ContentDetail::resourceProviderName(m_context.m_app, *res)
                    : u"local"_s;
            const QString version = res->version().isEmpty()
                                        ? u"-"_s
                                        : res->version();
            m_context.m_output->writeLine(
                u"%1\t%2\t%3\t%4\t%5"_s.arg(state, res->fileinfo().fileName(),
                                            res->name(), version, source));
        }
    }
};

class ContentSearchCommand final : public Command
{
    Q_OBJECT

public:
    ContentSearchCommand(const ContentDetail::ContentKindSpec& spec,
                         InstanceList* instances, QObject* parent = nullptr)
        : Command(parent), m_spec(spec), m_instances(instances)
    {
    }

    QString group() const override
    {
        return QString(m_spec.m_group);
    }

    QString action() const override
    {
        return u"search"_s;
    }

    QString summary() const override
    {
        return u"Search online %1 on Modrinth or CurseForge"_s.arg(
            QString(m_spec.m_plural));
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"query"_s, u"Search query text"_s, false, false},
        };
    }

    QList<OptionSpec> options() const override
    {
        QList<OptionSpec> opts = {
            {u"provider"_s, u'p', u"provider"_s,
             u"Platform: modrinth (default) or curseforge"_s, false},
            {u"source"_s, QChar(), u"source"_s,
             u"Custom Modrinth-compatible source (name, key, or API URL)"_s,
             false},
            {u"instance"_s, u'i', u"instance"_s,
             u"Use Minecraft version (and loaders for mods) from an instance "
             "(ID or name)"_s,
             false},
            {u"mc-version"_s, u'm', u"version"_s,
             u"Filter by Minecraft version"_s, false},
        };
        if (m_spec.m_supports_loaders)
        {
            opts.append({u"loader"_s, u'l', u"loader"_s,
                         u"Filter by mod loader (repeatable)"_s, true});
        }
        opts.append(
            {u"sort"_s, QChar(), u"field"_s, u"Sort field"_s, false});
        opts.append({u"offset"_s, QChar(), u"n"_s,
                     u"Pagination offset (default 0)"_s, false});
        opts.append({u"limit"_s, QChar(), u"n"_s,
                     u"Maximum results to print (1-25, default 25)"_s, false});
        opts.append({u"open-source"_s, QChar(), QString(),
                     u"Filter to open-source projects (Modrinth only)"_s,
                     false});
        return opts;
    }

    bool changesData() const noexcept override
    {
        return false;
    }

    void start(const Context& context) override
    {
        m_context = context;

        ExitCode error_code = ExitCode::Success;
        const auto provider_src = ContentDetail::parseProviderAndSource(
            context, u"provider"_s, u"source"_s, error_code);
        if (!provider_src)
        {
            finish(error_code);
            return;
        }
        m_provider = provider_src->m_provider;
        m_source = provider_src->m_source;

        if (m_provider == ModPlatform::Provider::FLAME &&
            context.m_args.hasOption(u"open-source"_s))
        {
            return fail(
                ExitCode::UsageError,
                u"Option '--open-source' is only supported on Modrinth."_s);
        }

        int offset = 0;
        if (context.m_args.hasOption(u"offset"_s))
        {
            const QString raw = context.m_args.optionValue(u"offset"_s);
            bool ok = ContentDetail::isAsciiUnsignedInt(raw);
            if (ok)
            {
                offset = raw.toInt(&ok, 10);
            }
            if (!ok || offset < 0)
            {
                return fail(
                    ExitCode::UsageError,
                    u"Invalid '--offset' value '%1'. Expected a non-negative "
                    "integer."_s.arg(raw));
            }
        }

        m_limit = 25;
        if (context.m_args.hasOption(u"limit"_s))
        {
            const QString raw = context.m_args.optionValue(u"limit"_s);
            bool ok = ContentDetail::isAsciiUnsignedInt(raw);
            if (ok)
            {
                m_limit = raw.toInt(&ok, 10);
            }
            if (!ok || m_limit < 1 || m_limit > 25)
            {
                return fail(
                    ExitCode::UsageError,
                    u"Invalid '--limit' value '%1'. Expected an integer "
                    "between 1 and 25."_s.arg(raw));
            }
        }

        const auto sorting = ContentDetail::parseSortOption(
            m_provider, context.m_args.optionValue(u"sort"_s),
            *context.m_output, error_code);
        if (!sorting)
        {
            finish(error_code);
            return;
        }

        QString mc_version =
            context.m_args.optionValue(u"mc-version"_s).trimmed();
        ModPlatform::ModLoaderTypes loaders = ModPlatform::Unspecified;

        if (context.m_args.hasOption(u"instance"_s))
        {
            const InstancePtr instance = ContentDetail::resolveContentInstance(
                context, m_instances, context.m_args.optionValue(u"instance"_s),
                error_code);
            if (!instance)
            {
                finish(error_code);
                return;
            }
            if (mc_version.isEmpty())
            {
                mc_version = ModPlatform::instanceMcVersion(instance.get());
            }
            if (m_spec.m_supports_loaders &&
                !context.m_args.hasOption(u"loader"_s))
            {
                loaders = ContentDetail::filterLoadersForProvider(
                    ModPlatform::instanceModLoaders(instance.get()), m_provider,
                    m_source);
            }
        }

        if (m_spec.m_supports_loaders && context.m_args.hasOption(u"loader"_s))
        {
            const auto parsed_loaders = ContentDetail::parseLoadersOption(
                context.m_args.optionValues(u"loader"_s), m_provider, m_source,
                *context.m_output, error_code);
            if (!parsed_loaders)
            {
                finish(error_code);
                return;
            }
            loaders = *parsed_loaders;
        }

        if (m_provider == ModPlatform::Provider::FLAME &&
            !ContentDetail::hasFlameSupport(context.m_app))
        {
            return fail(ExitCode::AuthFailure,
                        u"CurseForge API key is not configured."_s);
        }

        m_query = context.m_args.m_positional.value(0).trimmed();
        m_offset = offset;

        ModAPI::SearchArgs args;
        args.offset = offset;
        args.search = m_query;
        args.sorting = *sorting;
        args.type = m_spec.m_platform_type;
        args.loaders = loaders;
        args.open_source = context.m_args.hasOption(u"open-source"_s);
        if (!mc_version.isEmpty())
        {
            args.versions.emplace_back(mc_version);
        }

        m_task = makeUniqueQObjectPtr<ContentSearchTask>(
            m_provider, m_source, std::move(args));
        connect(m_task.get(), &Task::finished, this,
                &ContentSearchCommand::onSearchFinished);
        m_task->start();
    }

private Q_SLOTS:
    void onSearchFinished()
    {
        auto task = std::move(m_task);
        if (!task || !task->wasSuccessful())
        {
            const ExitCode code =
                (task && task->isNetworkError()) ? ExitCode::NetworkFailure
                                                 : ExitCode::GeneralFailure;
            const QString msg =
                task && !task->failReason().isEmpty()
                    ? task->failReason()
                    : u"Search failed."_s;
            m_context.m_output->writeError(code, msg);
            finish(code);
            return;
        }

        const auto& all_results = task->results();
        const qsizetype limit = m_limit;
        const qsizetype count = qMin(all_results.size(), limit);

        if (m_context.m_output->isJson())
        {
            QJsonArray arr;
            for (qsizetype i = 0; i < count; ++i)
            {
                arr.append(ContentDetail::packToJson(all_results.at(i)));
            }
            QJsonObject root{
                {u"provider"_s, ContentDetail::providerName(m_provider)},
                {u"kind"_s, QString(m_spec.m_group)},
                {u"query"_s, m_query},
                {u"offset"_s, m_offset},
                {u"results"_s, arr},
            };
            if (m_provider == ModPlatform::Provider::MODRINTH)
            {
                root.insert(u"source"_s,
                            ContentDetail::sourceDisplayName(m_source));
            }
            m_context.m_output->writeJson(root);
        }
        else if (count == 0)
        {
            m_context.m_output->writeLine(u"No results found."_s);
        }
        else
        {
            for (qsizetype i = 0; i < count; ++i)
            {
                const auto& pack = all_results.at(i);
                const QString slug =
                    pack.slug.isEmpty() ? u"-"_s : pack.slug;
                m_context.m_output->writeLine(
                    u"%1\t%2\t%3\t%4"_s.arg(
                        pack.addonId.toString(), slug, pack.name,
                        ContentDetail::singleLineText(pack.description)));
            }
        }

        finish(ExitCode::Success);
    }

private:
    void fail(ExitCode code, const QString& message)
    {
        m_context.m_output->writeError(code, message);
        finish(code);
    }

    const ContentDetail::ContentKindSpec& m_spec;
    InstanceList* m_instances = nullptr;
    Context m_context;
    ModPlatform::Provider m_provider = ModPlatform::Provider::MODRINTH;
    Modrinth::Source m_source;
    QString m_query;
    int m_offset = 0;
    int m_limit = 25;
    unique_qobject_ptr<ContentSearchTask> m_task;
};

class ContentAddCommand final : public ContentFolderCommand
{
    Q_OBJECT

public:
    ContentAddCommand(const ContentDetail::ContentKindSpec& spec,
                      InstanceList* instances, QObject* parent = nullptr)
        : ContentFolderCommand(spec, instances, parent)
    {
    }

    QString action() const override
    {
        return u"add"_s;
    }

    QString summary() const override
    {
        return u"Install %1 from Modrinth, CurseForge, or local files"_s.arg(
            QString(m_spec.m_plural));
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"instance"_s, u"Instance ID or name"_s, true, false},
            {u"target"_s,
             u"Project ID/slug (remote) or local file/directory path"_s, true,
             true},
        };
    }

    QList<OptionSpec> options() const override
    {
        QList<OptionSpec> opts;
        if (m_spec.m_requires_world)
        {
            opts.append(ContentDetail::worldOption());
        }
        opts.append({u"file"_s, u'f', QString(),
                     u"Treat targets as local files or directories"_s, false});
        opts.append({u"provider"_s, u'p', u"provider"_s,
                     u"Remote platform: modrinth (default) or curseforge"_s,
                     false});
        opts.append(
            {u"source"_s, QChar(), u"source"_s,
             u"Custom Modrinth-compatible source (name, key, or API URL)"_s,
             false});
        opts.append({u"version"_s, u'V', u"version"_s,
                     u"Specific remote version ID, number, or file ID (single "
                     "target only)"_s,
                     false});
        opts.append({u"mc-version"_s, u'm', u"version"_s,
                     u"Override instance Minecraft version for matching"_s,
                     false});
        if (m_spec.m_supports_loaders)
        {
            opts.append({u"loader"_s, u'l', u"loader"_s,
                         u"Override instance mod loader (repeatable)"_s, true});
            opts.append({u"allow-no-loader"_s, QChar(), QString(),
                         u"Allow installing mods on an instance with no "
                         "detected mod loader"_s,
                         false});
        }
        opts.append({u"channel"_s, QChar(), u"channel"_s,
                     u"Allowed release channel: release, beta, alpha "
                     "(repeatable)"_s,
                     true});
        if (m_spec.m_supports_deps)
        {
            opts.append({u"no-deps"_s, QChar(), QString(),
                         u"Skip automatic required dependency resolution"_s,
                         false});
        }
        return opts;
    }

    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Context& context) override
    {
        m_targets = context.m_args.m_positional.mid(1);
        for (const QString& target : m_targets)
        {
            if (target.trimmed().isEmpty())
            {
                return fail(context, ExitCode::UsageError,
                            u"Target must not be empty."_s);
            }
        }

        const bool explicit_file = context.m_args.hasOption(u"file"_s);
        const bool has_remote_opts =
            context.m_args.hasOption(u"provider"_s) ||
            context.m_args.hasOption(u"source"_s) ||
            context.m_args.hasOption(u"version"_s) ||
            context.m_args.hasOption(u"mc-version"_s) ||
            context.m_args.hasOption(u"loader"_s) ||
            context.m_args.hasOption(u"channel"_s) ||
            context.m_args.hasOption(u"no-deps"_s) ||
            context.m_args.hasOption(u"allow-no-loader"_s);

        if (explicit_file && has_remote_opts)
        {
            return fail(
                context, ExitCode::UsageError,
                u"Option '--file' cannot be combined with remote platform "
                "options."_s);
        }

        m_local_mode = explicit_file;
        if (!explicit_file && !has_remote_opts)
        {
            qsizetype local_count = 0;
            for (const QString& target : m_targets)
            {
                if (ContentDetail::looksLikeLocalPath(target))
                {
                    ++local_count;
                }
            }
            if (local_count > 0 && local_count < m_targets.size())
            {
                return fail(
                    context, ExitCode::UsageError,
                    u"Cannot mix local files and remote projects in one "
                    "command. Pass '--file' or '--provider'."_s);
            }
            m_local_mode = (local_count == m_targets.size());
        }

        if (!m_local_mode && !validateRemoteOptions(context))
        {
            return;
        }

        beginLoadFolder(context);
    }

protected:
    bool allowWhileRunning() const noexcept override
    {
        return m_spec.m_allow_add_while_running;
    }

    bool validateBeforeLoadFolder() override
    {
        if (m_local_mode)
        {
            m_validated_local_files.clear();
            m_validated_local_files.reserve(m_targets.size());
            const QDir target_dir(m_folder_path);
            for (const QString& raw : m_targets)
            {
                const QString resolved = ContentDetail::resolveUserPath(
                    m_context.m_original_cwd, raw);
                const QFileInfo info(resolved);
                if (!info.exists())
                {
                    fail(ExitCode::NotFound,
                         u"Local file not found: %1"_s.arg(raw));
                    return false;
                }
                if (!info.isReadable())
                {
                    fail(ExitCode::GeneralFailure,
                         u"Local file is not readable: %1"_s.arg(raw));
                    return false;
                }
                Resource check(info);
                if (!check.valid())
                {
                    fail(ExitCode::UsageError,
                         u"Not a valid resource file or directory: %1"_s.arg(
                             raw));
                    return false;
                }
                if (const auto target_res = ModDownloadTask::resolveTargetPath(
                        target_dir, info.fileName());
                    !target_res)
                {
                    fail(ExitCode::UsageError, target_res.error());
                    return false;
                }
                m_validated_local_files.append(info);
            }
            return true;
        }

        m_mc_version = m_context.m_args.optionValue(u"mc-version"_s).trimmed();
        if (m_mc_version.isEmpty())
        {
            m_mc_version = ModPlatform::instanceMcVersion(m_instance.get());
        }

        m_effective_loaders = ModPlatform::Unspecified;
        if (m_spec.m_supports_loaders)
        {
            if (m_context.m_args.hasOption(u"loader"_s))
            {
                m_effective_loaders = m_explicit_loaders;
            }
            else
            {
                m_effective_loaders =
                    ModPlatform::instanceModLoaders(m_instance.get());
                if (m_effective_loaders == ModPlatform::Unspecified &&
                    !m_context.m_args.hasOption(u"allow-no-loader"_s))
                {
                    fail(ExitCode::UserActionNeeded,
                         u"No recognized mod loader detected on instance '%1'. "
                         "Pass '--loader <loader>' or '--allow-no-loader' to "
                         "continue."_s.arg(m_instance->id()));
                    return false;
                }
            }
        }

        if (m_provider == ModPlatform::Provider::FLAME &&
            !ContentDetail::hasFlameSupport(m_context.m_app))
        {
            fail(ExitCode::AuthFailure,
                 u"CurseForge API key is not configured."_s);
            return false;
        }

        return true;
    }

    void onModelReady() override
    {
        if (m_local_mode)
        {
            installLocalTargets();
            return;
        }

        startRemoteResolution();
    }

private Q_SLOTS:
    void onResolveFinished()
    {
        auto task = std::move(m_resolve_task);
        if (!task || !task->wasSuccessful())
        {
            ExitCode code = ExitCode::GeneralFailure;
            QJsonObject details;
            if (task)
            {
                details.insert(u"target"_s, m_current_target);
                if (task->isBlocked())
                {
                    code = ExitCode::UserActionNeeded;
                    if (!task->blockedRecoveryUrl().isEmpty())
                    {
                        details.insert(u"recoveryUrl"_s,
                                       task->blockedRecoveryUrl());
                    }
                }
                else if (task->isAmbiguous())
                {
                    code = ExitCode::UsageError;
                }
                else if (task->isNotFound())
                {
                    code = ExitCode::NotFound;
                }
                else if (task->isNetworkError())
                {
                    code = ExitCode::NetworkFailure;
                }
            }
            return fail(
                code,
                task && !task->failReason().isEmpty()
                    ? task->failReason()
                    : u"Failed to resolve '%1'."_s.arg(m_current_target),
                details);
        }

        queueDownload(task->pack(), task->version(), false, {});
        for (const auto& dep : task->resolvedDependencies())
        {
            queueDownload(dep.pack, dep.version, true, dep.required_by);
        }

        for (const auto& unresolved : task->unresolvedDependencies())
        {
            m_unresolved_deps.append(unresolved);
        }

        resolveNextTarget();
    }

    void onDownloadsFinished()
    {
        auto job = std::move(m_download_job);

        QJsonArray installed;
        QJsonArray failed;
        QStringList installed_names;
        QStringList failed_names;
        for (const auto& rec : m_resolved_items)
        {
            if (rec.m_task && rec.m_task->wasSuccessful())
            {
                installed.append(resolvedRecordToJson(rec));
                installed_names.append(rec.m_version.fileName);
            }
            else
            {
                QJsonObject fail_obj = resolvedRecordToJson(rec);
                fail_obj.insert(
                    u"reason"_s,
                    ContentDetail::formatDownloadFailureReason(
                        rec.m_task ? rec.m_task.data() : job.get()));
                failed.append(fail_obj);
                failed_names.append(rec.m_version.fileName);
            }
        }

        if (!job || !job->wasSuccessful() || !failed.isEmpty())
        {
            QJsonObject details = baseResult();
            details.insert(u"installed"_s, installed);
            details.insert(u"failed"_s, failed);
            if (!m_unresolved_deps.isEmpty())
            {
                details.insert(
                    u"unresolvedDependencies"_s,
                    ContentDetail::unresolvedToJsonArray(m_unresolved_deps));
            }
            writeDownloadStatusLists(installed_names, failed_names);
            return fail(ExitCode::NetworkFailure,
                        ContentDetail::formatDownloadFailureReason(job.get()),
                        details);
        }

        for (const auto& unresolved : m_unresolved_deps)
        {
            QString note = u"Unresolved dependency '%1' (required by %2): %3"_s
                               .arg(unresolved.name, unresolved.required_by,
                                    unresolved.reason);
            if (!unresolved.url.isEmpty())
            {
                note += u" (%1)"_s.arg(unresolved.url);
            }
            m_context.m_output->writeStatus(note);
        }

        if (m_context.m_output->isJson())
        {
            QJsonObject root = baseResult();
            root.insert(u"installed"_s, installed);
            root.insert(u"unresolvedDependencies"_s,
                        ContentDetail::unresolvedToJsonArray(m_unresolved_deps));
            m_context.m_output->writeJson(root);
        }
        else
        {
            for (const auto& rec : m_resolved_items)
            {
                const QString suffix =
                    rec.m_is_dependency
                        ? u" (dependency of %1)"_s.arg(rec.m_required_by)
                        : QString();
                m_context.m_output->writeLine(
                    u"Installed %1 -> %2%3"_s.arg(
                        rec.m_pack.name, rec.m_version.fileName, suffix));
            }
        }

        finishWithCleanup(ExitCode::Success);
    }

private:
    struct ResolvedRecord
    {
        ModPlatform::IndexedPack m_pack;
        ModPlatform::IndexedVersion m_version;
        bool m_is_dependency = false;
        QString m_required_by;
        QPointer<Task> m_task;
    };

    void queueDownload(const ModPlatform::IndexedPack& pack,
                       const ModPlatform::IndexedVersion& version,
                       bool is_dependency, const QString& required_by)
    {
        const QString key = ModPlatform::projectDedupKey(pack);
        if (m_queued_keys.contains(key))
        {
            return;
        }
        m_queued_keys.insert(key);
        auto dl = makeUniqueQObjectPtr<ModDownloadTask>(pack, version,
                                                        m_model.get());
        m_resolved_items.append(
            {pack, version, is_dependency, required_by, dl.get()});
        m_download_tasks.push_back(std::move(dl));
    }

    static QJsonObject resolvedRecordToJson(const ResolvedRecord& rec)
    {
        QJsonObject item{
            {u"id"_s, rec.m_pack.addonId.toString()},
            {u"slug"_s, rec.m_pack.slug},
            {u"name"_s, rec.m_pack.name},
            {u"provider"_s, ContentDetail::providerName(rec.m_pack.provider)},
            {u"versionId"_s, rec.m_version.fileId.toString()},
            {u"version"_s, rec.m_version.version_number.isEmpty()
                               ? rec.m_version.version
                               : rec.m_version.version_number},
            {u"filename"_s, rec.m_version.fileName},
            {u"isDependency"_s, rec.m_is_dependency},
        };
        if (!rec.m_required_by.isEmpty())
        {
            item.insert(u"requiredBy"_s, rec.m_required_by);
        }
        return item;
    }

    bool validateRemoteOptions(const Context& context)
    {
        ExitCode error_code = ExitCode::Success;
        const auto provider_src = ContentDetail::parseProviderAndSource(
            context, u"provider"_s, u"source"_s, error_code);
        if (!provider_src)
        {
            finish(error_code);
            return false;
        }
        m_provider = provider_src->m_provider;
        m_source = provider_src->m_source;

        if (context.m_args.hasOption(u"version"_s) && m_targets.size() > 1)
        {
            fail(context, ExitCode::UsageError,
                 u"Option '--version' can only be used with a single target."_s);
            return false;
        }

        m_release_types = {};
        if (context.m_args.hasOption(u"channel"_s))
        {
            const auto parsed = ContentDetail::parseChannelsOption(
                context.m_args.optionValues(u"channel"_s), *context.m_output,
                error_code);
            if (!parsed)
            {
                finish(error_code);
                return false;
            }
            m_release_types = *parsed;
        }

        m_explicit_loaders = ModPlatform::Unspecified;
        if (m_spec.m_supports_loaders && context.m_args.hasOption(u"loader"_s))
        {
            const auto parsed = ContentDetail::parseLoadersOption(
                context.m_args.optionValues(u"loader"_s), m_provider, m_source,
                *context.m_output, error_code);
            if (!parsed)
            {
                finish(error_code);
                return false;
            }
            m_explicit_loaders = *parsed;
        }

        return true;
    }

    void installLocalTargets()
    {
        QJsonArray installed;
        QJsonArray failed;
        QStringList installed_names;
        QStringList failed_names;
        for (const QFileInfo& info : std::as_const(m_validated_local_files))
        {
            const QString src_path = info.absoluteFilePath();
            if (const auto install_res = m_model->installResource(src_path);
                !install_res)
            {
                const QString reason =
                    install_res.error().isEmpty()
                        ? u"Failed to install '%1' into '%2'."_s.arg(
                              info.fileName(), m_folder_path)
                        : u"Failed to install '%1' into '%2': %3"_s.arg(
                              info.fileName(), m_folder_path,
                              install_res.error());
                failed.append(QJsonObject{
                    {u"filename"_s, info.fileName()},
                    {u"sourcePath"_s, src_path},
                    {u"reason"_s, reason},
                });
                failed_names.append(info.fileName());
                continue;
            }
            const QString dest_path =
                m_model->dir().absoluteFilePath(info.fileName());
            installed.append(QJsonObject{
                {u"filename"_s, info.fileName()},
                {u"sourcePath"_s, src_path},
                {u"path"_s, dest_path},
                {u"provider"_s, u"local"_s},
            });
            installed_names.append(info.fileName());
        }

        if (!failed.isEmpty())
        {
            QJsonObject details = baseResult();
            details.insert(u"installed"_s, installed);
            details.insert(u"failed"_s, failed);
            writeDownloadStatusLists(installed_names, failed_names);
            return fail(ExitCode::GeneralFailure,
                        failed.at(0).toObject().value("reason"_L1).toString(),
                        details);
        }

        if (m_context.m_output->isJson())
        {
            QJsonObject root = baseResult();
            root.insert(u"installed"_s, installed);
            m_context.m_output->writeJson(root);
        }
        else
        {
            for (const QString& filename : installed_names)
            {
                m_context.m_output->writeLine(
                    u"Installed %1"_s.arg(filename));
            }
        }

        finishWithCleanup(ExitCode::Success);
    }

    void startRemoteResolution()
    {
        m_pending_targets = m_targets;
        m_resolved_items.clear();
        m_unresolved_deps.clear();
        m_queued_keys.clear();
        m_download_tasks.clear();
        resolveNextTarget();
    }

    void resolveNextTarget()
    {
        if (m_pending_targets.isEmpty())
        {
            startDownloads();
            return;
        }

        m_current_target = m_pending_targets.takeFirst();
        m_context.m_output->writeStatus(
            u"Resolving '%1'..."_s.arg(m_current_target));

        ContentResolveTask::Request req;
        req.provider = m_provider;
        req.source = m_source;
        req.type = m_spec.m_platform_type;
        req.identifier = m_current_target;
        req.version = m_context.m_args.optionValue(u"version"_s).trimmed();
        req.mc_version = m_mc_version;
        req.loaders = m_effective_loaders;
        req.release_types = m_release_types;
        req.resolve_dependencies =
            m_spec.m_supports_deps && !m_context.m_args.hasOption(u"no-deps"_s);

        m_resolve_task = makeUniqueQObjectPtr<ContentResolveTask>(
            std::move(req), m_instance.get(), m_model.get());
        connect(m_resolve_task.get(), &Task::finished, this,
                &ContentAddCommand::onResolveFinished);
        m_resolve_task->start();
    }

    void startDownloads()
    {
        if (m_download_tasks.empty())
        {
            finishWithCleanup(ExitCode::Success);
            return;
        }

        auto downloads = std::move(m_download_tasks);
        m_download_tasks.clear();
        if (!validateDownloads(downloads))
        {
            return;
        }

        m_context.m_output->writeStatus(
            u"Downloading %1 %2..."_s.arg(
                QString::number(downloads.size()),
                QString(downloads.size() == 1 ? m_spec.m_singular
                                              : m_spec.m_plural)));

        m_download_job = makeUniqueQObjectPtr<ConcurrentTask>(
            nullptr, u"ContentDownload"_s,
            ContentDetail::maxConcurrentDownloads(m_context.m_app));
        for (auto& dl : downloads)
        {
            m_download_job->addTask(std::move(dl));
        }

        connect(m_download_job.get(), &Task::finished, this,
                &ContentAddCommand::onDownloadsFinished);
        m_download_job->start();
    }

    QStringList m_targets;
    QList<QFileInfo> m_validated_local_files;
    bool m_local_mode = false;
    ModPlatform::Provider m_provider = ModPlatform::Provider::MODRINTH;
    Modrinth::Source m_source;
    ModPlatform::ModLoaderTypes m_explicit_loaders = ModPlatform::Unspecified;
    ModPlatform::ModLoaderTypes m_effective_loaders = ModPlatform::Unspecified;
    ModPlatform::ReleaseTypes m_release_types;
    QString m_mc_version;

    QStringList m_pending_targets;
    QString m_current_target;
    unique_qobject_ptr<ContentResolveTask> m_resolve_task;
    QSet<QString> m_queued_keys;
    QList<ResolvedRecord> m_resolved_items;
    QList<ResolveDependenciesTask::Unresolved> m_unresolved_deps;
    std::vector<unique_qobject_ptr<ModDownloadTask>> m_download_tasks;
    unique_qobject_ptr<ConcurrentTask> m_download_job;
};

class ContentUpdateCommand final : public ContentFolderCommand
{
    Q_OBJECT

public:
    ContentUpdateCommand(const ContentDetail::ContentKindSpec& spec,
                         InstanceList* instances, QObject* parent = nullptr)
        : ContentFolderCommand(spec, instances, parent)
    {
    }

    QString action() const override
    {
        return u"update"_s;
    }

    QString summary() const override
    {
        return u"Check for and install updates to %1"_s.arg(
            QString(m_spec.m_plural));
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"instance"_s, u"Instance ID or name"_s, true, false},
            {u"item"_s,
             u"Specific installed items to update (defaults to all)"_s, false,
             true},
        };
    }

    QList<OptionSpec> options() const override
    {
        QList<OptionSpec> opts;
        if (m_spec.m_requires_world)
        {
            opts.append(ContentDetail::worldOption());
        }
        opts.append(
            {u"dry-run"_s, QChar(), QString(),
             u"Check for updates without modifying files (cannot be combined "
             "with --metadata-provider or --metadata-source)"_s,
             false});
        opts.append({u"metadata-provider"_s, QChar(), u"provider"_s,
                     u"Provider (modrinth or curseforge) used to generate "
                     "metadata for unindexed items"_s,
                     false});
        opts.append({u"metadata-source"_s, QChar(), u"source"_s,
                     u"Custom Modrinth-compatible source for metadata "
                     "generation"_s,
                     false});
        opts.append({u"try-other-provider"_s, QChar(), QString(),
                     u"Fall back to the other provider if metadata generation "
                     "fails"_s,
                     false});
        opts.append({u"include-locked"_s, QChar(), QString(),
                     u"Include items whose update checks are disabled"_s,
                     false});
        if (m_spec.m_supports_deps)
        {
            opts.append({u"no-deps"_s, QChar(), QString(),
                         u"Skip resolving required dependencies for updates"_s,
                         false});
        }
        return opts;
    }

    bool changesData() const noexcept override
    {
        return true;
    }

    bool changesData(const ParsedCommandArgs& args) const noexcept override
    {
        return !args.hasOption(u"dry-run"_s);
    }

    void start(const Context& context) override
    {
        m_options = {};
        m_options.type = m_spec.m_platform_type;
        m_options.include_locked =
            context.m_args.hasOption(u"include-locked"_s);
        m_options.resolve_dependencies =
            m_spec.m_supports_deps && !context.m_args.hasOption(u"no-deps"_s);
        m_dry_run = context.m_args.hasOption(u"dry-run"_s);

        const bool has_meta_provider =
            context.m_args.hasOption(u"metadata-provider"_s);
        const bool has_meta_source =
            context.m_args.hasOption(u"metadata-source"_s);
        const bool try_other =
            context.m_args.hasOption(u"try-other-provider"_s);

        if (m_dry_run && (has_meta_provider || has_meta_source))
        {
            return fail(
                context, ExitCode::UsageError,
                u"Option '--dry-run' cannot be combined with "
                "'--metadata-provider' or '--metadata-source' (metadata "
                "generation writes index files)."_s);
        }

        if (try_other && !has_meta_provider)
        {
            return fail(
                context, ExitCode::UsageError,
                u"Option '--try-other-provider' requires "
                "'--metadata-provider'."_s);
        }

        if (has_meta_provider || has_meta_source)
        {
            ExitCode error_code = ExitCode::Success;
            const auto provider_src = ContentDetail::parseProviderAndSource(
                context, u"metadata-provider"_s, u"metadata-source"_s,
                error_code);
            if (!provider_src)
            {
                finish(error_code);
                return;
            }
            m_options.metadata_provider = provider_src->m_provider;
            m_options.metadata_source = provider_src->m_source;
        }

        if (m_options.metadata_provider &&
            *m_options.metadata_provider == ModPlatform::Provider::FLAME &&
            !ContentDetail::hasFlameSupport(context.m_app))
        {
            return fail(context, ExitCode::AuthFailure,
                        u"CurseForge API key is not configured."_s);
        }

        m_options.try_other_provider = try_other;
        m_options.skip_not_installed = true;
        m_requested_items = context.m_args.m_positional.mid(1);
        for (const QString& query : std::as_const(m_requested_items))
        {
            if (query.trimmed().isEmpty())
            {
                return fail(context, ExitCode::UsageError,
                            u"Item name must not be empty."_s);
            }
        }

        beginLoadFolder(context);
    }

protected:
    bool skipIfFolderMissing() const noexcept override
    {
        return true;
    }

    bool readOnlyModel() const noexcept override
    {
        return m_dry_run;
    }

    bool allowWhileRunning() const noexcept override
    {
        return m_dry_run;
    }

    bool validateBeforeLoadFolder() override
    {
        if (!m_folder_indexed)
        {
            fail(ExitCode::GeneralFailure,
                 u"Mod metadata is disabled in settings "
                 "('ModMetadataDisabled=true'); cannot check for updates."_s);
            return false;
        }
        return true;
    }

    void onFolderMissing() override
    {
        if (!m_requested_items.isEmpty())
        {
            fail(ExitCode::NotFound,
                 u"Content '%1' was not found."_s.arg(
                     m_requested_items.first().trimmed()));
            return;
        }
        m_checked_count = 0;
        m_succeeded_check_count = 0;
        m_update_records.clear();
        m_failed_records.clear();
        m_skipped_locked.clear();
        m_unindexed.clear();
        m_unresolved_deps.clear();
        m_has_blocked = false;
        emitSummary(false);
        finishWithCleanup(ExitCode::Success);
    }

    void onModelReady() override
    {
        QList<Resource*> candidates;
        if (m_requested_items.isEmpty())
        {
            const auto all = m_model->allResources();
            for (Resource* res : all)
            {
                if (res && res->status() != ModStatus::NotInstalled)
                {
                    candidates.append(res);
                }
            }
        }
        else
        {
            const auto rows = resolveItems(m_requested_items);
            if (!rows)
            {
                return;
            }
            for (const int row : *rows)
            {
                candidates.append(m_model->at(row));
            }
        }

        if (candidates.isEmpty())
        {
            m_checked_count = 0;
            m_succeeded_check_count = 0;
            m_update_records.clear();
            m_failed_records.clear();
            m_skipped_locked.clear();
            m_unindexed.clear();
            m_unresolved_deps.clear();
            m_has_blocked = false;
            emitSummary(false);
            finishWithCleanup(ExitCode::Success);
            return;
        }

        for (const Resource* res : candidates)
        {
            if (!res || res->status() == ModStatus::NotInstalled)
            {
                continue;
            }
            const auto meta = res->metadata();
            if (!meta)
            {
                continue;
            }
            if (!m_options.include_locked && meta->hasDoUpdates() &&
                meta->do_updates == "false"_L1)
            {
                continue;
            }
            if (meta->provider == ModPlatform::Provider::FLAME &&
                !ContentDetail::hasFlameSupport(m_context.m_app))
            {
                return fail(
                    ExitCode::AuthFailure,
                    u"CurseForge API key is not configured (needed to check "
                    "updates for '%1')."_s.arg(res->name()));
            }
        }

        m_check_task = makeUniqueQObjectPtr<ContentUpdateCheckTask>(
            m_instance.get(), m_model.get(), std::move(candidates), m_options);
        connect(m_check_task.get(), &Task::finished, this,
                &ContentUpdateCommand::onCheckFinished);
        m_check_task->start();
    }

private Q_SLOTS:
    void onCheckFinished()
    {
        auto task = std::move(m_check_task);
        if (!task || !task->wasSuccessful())
        {
            const ExitCode code =
                (task && task->isNetworkError()) ? ExitCode::NetworkFailure
                                                 : ExitCode::GeneralFailure;
            return fail(code, task && !task->failReason().isEmpty()
                                  ? task->failReason()
                                  : u"Update check failed."_s);
        }

        m_checked_count = task->checkedCount();
        m_succeeded_check_count = task->succeededCheckCount();
        m_has_blocked = task->hasBlockedUpdates();
        m_unresolved_deps = task->unresolvedDependencies();
        m_skipped_locked.clear();
        for (const Resource* res : task->skippedLocked())
        {
            if (res)
            {
                m_skipped_locked.append(res->fileinfo().fileName());
            }
        }
        m_unindexed.clear();
        for (const Resource* res : task->unindexedResources())
        {
            if (res)
            {
                m_unindexed.append(res->fileinfo().fileName());
            }
        }

        m_failed_records.clear();
        for (const auto& fail_meta : task->failedMetadata())
        {
            m_failed_records.append(
                {fail_meta.resource ? fail_meta.resource->fileinfo().fileName()
                                    : QString(),
                 fail_meta.resource ? fail_meta.resource->name() : QString(),
                 fail_meta.reason, {}});
        }
        for (const auto& fail_check : task->failedChecks())
        {
            m_failed_records.append(
                {fail_check.resource ? fail_check.resource->fileinfo().fileName()
                                     : QString(),
                 fail_check.resource ? fail_check.resource->name() : QString(),
                 fail_check.reason, fail_check.recovery_url.toString()});
        }

        if (m_checked_count == 0 && !m_unindexed.isEmpty())
        {
            return fail(ExitCode::UserActionNeeded,
                        u"Unindexed %1 require '--metadata-provider "
                        "<modrinth|curseforge>' to check for updates."_s.arg(
                            QString(m_spec.m_plural)),
                        buildSummaryObject(false));
        }

        m_update_records.clear();
        std::vector<unique_qobject_ptr<ModDownloadTask>> downloads;
        for (auto& item : task->updatable())
        {
            UpdateRecord rec;
            rec.m_name = item.name;
            rec.m_old_version = item.old_version;
            rec.m_new_version = item.new_version;
            rec.m_provider = ContentDetail::providerName(item.provider);
            rec.m_source = item.source_name;
            rec.m_required_by = item.required_by;
            rec.m_is_dependency = !item.required_by.isEmpty();
            if (item.download)
            {
                rec.m_filename = item.download->getFilename();
                if (!m_dry_run)
                {
                    rec.m_task = item.download.get();
                    downloads.push_back(std::move(item.download));
                }
            }
            m_update_records.append(std::move(rec));
        }

        if (m_dry_run || downloads.empty())
        {
            if (!m_dry_run && m_has_blocked)
            {
                return fail(
                    ExitCode::UserActionNeeded,
                    u"Some %1 updates are blocked by their author on "
                    "CurseForge and must be downloaded manually."_s.arg(
                        QString(m_spec.m_singular)),
                    buildSummaryObject(false));
            }
            if (m_update_records.isEmpty() && m_succeeded_check_count == 0 &&
                !m_failed_records.isEmpty() && !m_has_blocked)
            {
                if (!m_context.m_output->isJson())
                {
                    writeFailedRecords();
                }
                return fail(ExitCode::GeneralFailure,
                            u"Could not check any %1 for updates."_s.arg(
                                QString(m_spec.m_plural)),
                            buildSummaryObject(false));
            }
            emitSummary(false);
            finishWithCleanup(ExitCode::Success);
            return;
        }

        if (!validateDownloads(downloads))
        {
            return;
        }

        m_context.m_output->writeStatus(
            u"Applying %1 update(s)..."_s.arg(
                QString::number(downloads.size())));

        m_download_job = makeUniqueQObjectPtr<ConcurrentTask>(
            nullptr, u"ContentUpdateDownload"_s,
            ContentDetail::maxConcurrentDownloads(m_context.m_app));
        for (auto& dl : downloads)
        {
            m_download_job->addTask(std::move(dl));
        }
        connect(m_download_job.get(), &Task::finished, this,
                &ContentUpdateCommand::onDownloadsFinished);
        m_download_job->start();
    }

    void onDownloadsFinished()
    {
        auto job = std::move(m_download_job);

        QJsonArray installed;
        QJsonArray failed_downloads;
        QStringList installed_names;
        QStringList failed_names;
        for (const auto& rec : m_update_records)
        {
            if (!rec.m_task)
            {
                continue;
            }
            if (rec.m_task->wasSuccessful())
            {
                installed.append(updateRecordToJson(rec));
                installed_names.append(rec.m_filename);
            }
            else
            {
                QJsonObject fail_obj = updateRecordToJson(rec);
                fail_obj.insert(
                    u"reason"_s,
                    ContentDetail::formatDownloadFailureReason(
                        rec.m_task.data()));
                failed_downloads.append(fail_obj);
                failed_names.append(rec.m_filename);
            }
        }

        if (!job || !job->wasSuccessful() || !failed_downloads.isEmpty())
        {
            QJsonObject details = buildSummaryObject(false);
            details.insert(u"installed"_s, installed);
            QJsonArray all_failed = details.value("failed"_L1).toArray();
            for (const QJsonValue& val : failed_downloads)
            {
                all_failed.append(val);
            }
            details.insert(u"failed"_s, all_failed);
            writeDownloadStatusLists(installed_names, failed_names);
            return fail(ExitCode::NetworkFailure,
                        ContentDetail::formatDownloadFailureReason(job.get()),
                        details);
        }

        if (m_has_blocked)
        {
            return fail(
                ExitCode::UserActionNeeded,
                u"Applied available updates, but some %1 updates are blocked "
                "by their author on CurseForge and must be downloaded "
                "manually."_s.arg(QString(m_spec.m_singular)),
                buildSummaryObject(true));
        }

        emitSummary(true);
        finishWithCleanup(ExitCode::Success);
    }

private:
    struct UpdateRecord
    {
        QString m_name;
        QString m_old_version;
        QString m_new_version;
        QString m_filename;
        QString m_provider;
        QString m_source;
        QString m_required_by;
        bool m_is_dependency = false;
        QPointer<Task> m_task;
    };

    static QJsonObject updateRecordToJson(const UpdateRecord& rec)
    {
        QJsonObject obj{
            {u"name"_s, rec.m_name},
            {u"oldVersion"_s, rec.m_old_version},
            {u"newVersion"_s, rec.m_new_version},
            {u"filename"_s, rec.m_filename},
            {u"provider"_s, rec.m_provider},
            {u"isDependency"_s, rec.m_is_dependency},
        };
        if (!rec.m_source.isEmpty())
        {
            obj.insert(u"source"_s, rec.m_source);
        }
        if (!rec.m_required_by.isEmpty())
        {
            obj.insert(u"requiredBy"_s, rec.m_required_by);
        }
        return obj;
    }

    struct FailureRecord
    {
        QString m_filename;
        QString m_name;
        QString m_reason;
        QString m_recovery_url;
    };

    QJsonObject buildSummaryObject(bool applied) const
    {
        QJsonArray updates_arr;
        for (const auto& rec : m_update_records)
        {
            updates_arr.append(updateRecordToJson(rec));
        }

        QJsonArray failed_arr;
        for (const auto& fail_rec : m_failed_records)
        {
            QJsonObject obj{
                {u"filename"_s, fail_rec.m_filename},
                {u"name"_s, fail_rec.m_name},
                {u"reason"_s, fail_rec.m_reason},
            };
            if (!fail_rec.m_recovery_url.isEmpty())
            {
                obj.insert(u"recoveryUrl"_s, fail_rec.m_recovery_url);
            }
            failed_arr.append(obj);
        }

        const qint64 checked_count = m_checked_count;
        QJsonObject root = baseResult();
        root.insert(u"dryRun"_s, m_dry_run);
        root.insert(u"applied"_s, applied);
        root.insert(u"checkedCount"_s, checked_count);
        root.insert(u"updates"_s, updates_arr);
        root.insert(u"failed"_s, failed_arr);
        root.insert(u"skippedLocked"_s,
                    QJsonArray::fromStringList(m_skipped_locked));
        root.insert(u"unindexed"_s, QJsonArray::fromStringList(m_unindexed));
        root.insert(u"unresolvedDependencies"_s,
                    ContentDetail::unresolvedToJsonArray(m_unresolved_deps));
        return root;
    }

    void emitSummary(bool applied)
    {
        if (m_context.m_output->isJson())
        {
            m_context.m_output->writeJson(buildSummaryObject(applied));
            return;
        }

        if (m_update_records.isEmpty())
        {
            if (m_succeeded_check_count > 0)
            {
                m_context.m_output->writeLine(
                    u"All checked %1 are up to date."_s.arg(
                        QString(m_spec.m_plural)));
            }
            else
            {
                m_context.m_output->writeLine(
                    u"No %1 were checked."_s.arg(QString(m_spec.m_plural)));
            }
        }
        else
        {
            const QString verb = applied ? u"Updated"_s : u"Update available"_s;
            for (const auto& rec : m_update_records)
            {
                if (rec.m_is_dependency)
                {
                    m_context.m_output->writeLine(
                        u"%1 dependency %2 (%3) for %4"_s.arg(
                            applied ? u"Installed"_s : u"Need"_s, rec.m_name,
                            rec.m_new_version, rec.m_required_by));
                }
                else
                {
                    m_context.m_output->writeLine(
                        u"%1: %2 (%3 -> %4)"_s.arg(verb, rec.m_name,
                                                   rec.m_old_version,
                                                   rec.m_new_version));
                }
            }
        }

        if (!m_unindexed.isEmpty())
        {
            m_context.m_output->writeStatus(
                u"Skipped %1 unindexed item(s) (pass --metadata-provider to "
                "generate metadata)."_s.arg(
                    QString::number(m_unindexed.size())));
        }
        if (!m_skipped_locked.isEmpty())
        {
            m_context.m_output->writeStatus(
                u"Skipped %1 update-locked item(s) (pass --include-locked to "
                "include)."_s.arg(QString::number(m_skipped_locked.size())));
        }
        for (const auto& unresolved : m_unresolved_deps)
        {
            QString note = u"Unresolved dependency '%1' (required by %2): %3"_s
                               .arg(unresolved.name, unresolved.required_by,
                                    unresolved.reason);
            if (!unresolved.url.isEmpty())
            {
                note += u" (%1)"_s.arg(unresolved.url);
            }
            m_context.m_output->writeStatus(note);
        }
        writeFailedRecords();
    }

    void writeFailedRecords() const
    {
        for (const auto& fail : m_failed_records)
        {
            QString note =
                u"Failed '%1': %2"_s.arg(fail.m_name, fail.m_reason);
            if (!fail.m_recovery_url.isEmpty())
            {
                note += u" (%1)"_s.arg(fail.m_recovery_url);
            }
            m_context.m_output->writeStatus(note);
        }
    }

    ContentUpdateCheckTask::Options m_options;
    bool m_dry_run = false;
    QStringList m_requested_items;
    unique_qobject_ptr<ContentUpdateCheckTask> m_check_task;
    unique_qobject_ptr<ConcurrentTask> m_download_job;

    qsizetype m_checked_count = 0;
    qsizetype m_succeeded_check_count = 0;
    bool m_has_blocked = false;
    QList<UpdateRecord> m_update_records;
    QList<FailureRecord> m_failed_records;
    QStringList m_skipped_locked;
    QStringList m_unindexed;
    QList<ResolveDependenciesTask::Unresolved> m_unresolved_deps;
};

class ContentToggleCommand final : public ContentFolderCommand
{
    Q_OBJECT

public:
    ContentToggleCommand(const ContentDetail::ContentKindSpec& spec,
                         bool enable_mode, InstanceList* instances,
                         QObject* parent = nullptr)
        : ContentFolderCommand(spec, instances, parent), m_enable(enable_mode)
    {
    }

    QString action() const override
    {
        return m_enable ? u"enable"_s : u"disable"_s;
    }

    QString summary() const override
    {
        return u"%1 one or more %2"_s.arg(
            m_enable ? u"Enable"_s : u"Disable"_s, QString(m_spec.m_plural));
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"instance"_s, u"Instance ID or name"_s, true, false},
            {u"item"_s, u"Filename, slug, project ID, mod ID, or display name"_s,
             true, true},
        };
    }

    QList<OptionSpec> options() const override
    {
        if (!m_spec.m_requires_world)
        {
            return {};
        }
        return {ContentDetail::worldOption()};
    }

    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Context& context) override
    {
        m_queries = context.m_args.m_positional.mid(1);
        for (const QString& query : m_queries)
        {
            if (query.trimmed().isEmpty())
            {
                return fail(context, ExitCode::UsageError,
                            u"Item name must not be empty."_s);
            }
        }

        beginLoadFolder(context);
    }

protected:
    bool skipIfFolderMissing() const noexcept override
    {
        return true;
    }

    void onFolderMissing() override
    {
        fail(ExitCode::NotFound,
             u"Content '%1' was not found."_s.arg(m_queries.first().trimmed()));
    }

    void onModelReady() override
    {
        const auto rows = resolveItems(m_queries);
        if (!rows)
        {
            return;
        }
        for (const int row : *rows)
        {
            const Resource* resource = m_model->at(row);
            if (resource->type() == ResourceType::FOLDER)
            {
                return fail(ExitCode::GeneralFailure,
                            u"Cannot %1 folder resource '%2'."_s.arg(
                                action(), resource->fileinfo().fileName()));
            }
        }

        const EnableAction op =
            m_enable ? EnableAction::ENABLE : EnableAction::DISABLE;
        QJsonArray results;
        QStringList plain_lines;
        QStringList changed_before_failure;

        for (const int row : *rows)
        {
            Resource* resource = m_model->at(row);
            const QString previous_filename = resource->fileinfo().fileName();
            const bool already_desired = (resource->enabled() == m_enable);
            bool changed = false;

            if (!already_desired)
            {
                const QModelIndexList idx_list = {m_model->index(row, 0)};
                if (!m_model->setResourceEnabled(idx_list, op))
                {
                    if (!m_context.m_output->isJson() &&
                        !changed_before_failure.isEmpty())
                    {
                        m_context.m_output->writeStatus(
                            u"Changed before failure: %1"_s.arg(
                                changed_before_failure.join(u", "_s)));
                    }
                    QJsonObject details = baseResult();
                    details.insert(u"action"_s, action());
                    details.insert(u"items"_s, results);
                    details.insert(u"failedItem"_s, previous_filename);
                    return fail(ExitCode::GeneralFailure,
                                u"Failed to %1 '%2'."_s.arg(action(),
                                                            previous_filename),
                                details);
                }
                changed = true;
                changed_before_failure.append(resource->fileinfo().fileName());
            }

            results.append(QJsonObject{
                {u"filename"_s, resource->fileinfo().fileName()},
                {u"previousFilename"_s, previous_filename},
                {u"name"_s, resource->name()},
                {u"enabled"_s, resource->enabled()},
                {u"changed"_s, changed},
            });

            plain_lines.append(
                changed
                    ? u"%1 %2"_s.arg(m_enable ? u"Enabled"_s : u"Disabled"_s,
                                     resource->fileinfo().fileName())
                    : u"Already %1: %2"_s.arg(
                          m_enable ? u"enabled"_s : u"disabled"_s,
                          resource->fileinfo().fileName()));
        }

        if (m_context.m_output->isJson())
        {
            QJsonObject root = baseResult();
            root.insert(u"action"_s, action());
            root.insert(u"items"_s, results);
            m_context.m_output->writeJson(root);
        }
        else
        {
            for (const QString& line : plain_lines)
            {
                m_context.m_output->writeLine(line);
            }
        }

        finishWithCleanup(ExitCode::Success);
    }

private:
    bool m_enable = true;
    QStringList m_queries;
};

class ContentRemoveCommand final : public ContentFolderCommand
{
    Q_OBJECT

public:
    ContentRemoveCommand(const ContentDetail::ContentKindSpec& spec,
                         InstanceList* instances, QObject* parent = nullptr)
        : ContentFolderCommand(spec, instances, parent)
    {
    }

    QString action() const override
    {
        return u"remove"_s;
    }

    QString summary() const override
    {
        return u"Remove one or more %1"_s.arg(QString(m_spec.m_plural));
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"instance"_s, u"Instance ID or name"_s, true, false},
            {u"item"_s, u"Filename, slug, project ID, mod ID, or display name"_s,
             true, true},
        };
    }

    QList<OptionSpec> options() const override
    {
        QList<OptionSpec> opts;
        if (m_spec.m_requires_world)
        {
            opts.append(ContentDetail::worldOption());
        }
        opts.append({u"yes"_s, u'y', QString(),
                     u"Confirm permanently removing the specified items"_s,
                     false});
        return opts;
    }

    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Context& context) override
    {
        m_queries = context.m_args.m_positional.mid(1);
        for (const QString& query : m_queries)
        {
            if (query.trimmed().isEmpty())
            {
                return fail(context, ExitCode::UsageError,
                            u"Item name must not be empty."_s);
            }
        }

        m_confirmed = context.m_args.hasOption(u"yes"_s);
        beginLoadFolder(context);
    }

protected:
    bool skipIfFolderMissing() const noexcept override
    {
        return true;
    }

    bool readOnlyModel() const noexcept override
    {
        return !m_confirmed;
    }

    void onFolderMissing() override
    {
        fail(ExitCode::NotFound,
             u"Content '%1' was not found."_s.arg(m_queries.first().trimmed()));
    }

    void onModelReady() override
    {
        const auto rows = resolveItems(m_queries);
        if (!rows)
        {
            return;
        }

        if (!m_confirmed)
        {
            QJsonArray matched_json;
            for (const int row : *rows)
            {
                const Resource* resource = m_model->at(row);
                matched_json.append(ContentDetail::resourceToJson(
                    m_context.m_app, *resource, m_spec.m_folder_kind));
            }
            QJsonObject details = baseResult();
            details.insert(u"items"_s, matched_json);
            return fail(ExitCode::UserActionNeeded,
                        u"Removing %1 requires '--yes' to confirm."_s.arg(
                            QString(m_spec.m_plural)),
                        details);
        }

        QModelIndexList indexes;
        QJsonArray removed_json;
        QStringList removed_files;

        for (const int row : *rows)
        {
            const Resource* resource = m_model->at(row);
            indexes.append(m_model->index(row, 0));
            removed_json.append(ContentDetail::resourceToJson(
                m_context.m_app, *resource, m_spec.m_folder_kind));
            removed_files.append(resource->fileinfo().fileName());
        }

        if (!m_model->deleteResources(indexes))
        {
            return fail(ExitCode::GeneralFailure,
                        u"Failed to remove selected %1."_s.arg(
                            QString(m_spec.m_plural)));
        }

        if (m_context.m_output->isJson())
        {
            QJsonObject root = baseResult();
            root.insert(u"removed"_s, removed_json);
            m_context.m_output->writeJson(root);
        }
        else
        {
            for (const QString& file : removed_files)
            {
                m_context.m_output->writeLine(u"Removed %1"_s.arg(file));
            }
        }

        finishWithCleanup(ExitCode::Success);
    }

private:
    QStringList m_queries;
    bool m_confirmed = false;
};

void registerContentCommands(Registry& registry, InstanceList* instances)
{
    for (const auto& spec : ContentDetail::k_content_specs)
    {
        registry.addGroup(QString(spec.m_group),
                          QString(spec.m_group_description));
        registry.add(std::make_unique<ContentListCommand>(spec, instances));
        registry.add(std::make_unique<ContentSearchCommand>(spec, instances));
        registry.add(std::make_unique<ContentAddCommand>(spec, instances));
        if (spec.m_supports_updates)
        {
            registry.add(
                std::make_unique<ContentUpdateCommand>(spec, instances));
        }
        registry.add(
            std::make_unique<ContentToggleCommand>(spec, true, instances));
        registry.add(
            std::make_unique<ContentToggleCommand>(spec, false, instances));
        registry.add(std::make_unique<ContentRemoveCommand>(spec, instances));
    }
}

}  // namespace Cli

#include "ContentCommands.moc"
