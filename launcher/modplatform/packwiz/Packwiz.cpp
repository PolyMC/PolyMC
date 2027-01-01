// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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

#include "Packwiz.h"
#include "Logging.h"

#include <QByteArray>
#include <QDebug>
#include <QDir>
#include <QFile>

#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

#include <toml++/toml.h>
#include "FileSystem.h"
#include "modplatform/ModIndex.h"
#include "modplatform/modrinth/ModrinthSource.h"

using namespace Qt::StringLiterals;

namespace Packwiz
{

Result<QString> getRealIndexName(const QDir& dir, const QString& filename,
                                 bool match)
{
    if (!FS::isSafeFileName(filename))
    {
        return Unexpected(
            u"Refusing unsafe Packwiz index filename: "_s + filename);
    }
    const QString candidate_path = dir.absoluteFilePath(filename);
    if (!FS::isPathInside(dir.absolutePath(), candidate_path, false))
    {
        return Unexpected(
            u"Refusing Packwiz index path outside index folder: "_s + filename);
    }
    const QFile index_file(candidate_path);

    QString real_filename = filename;
    if (!index_file.exists())
    {
        // Tries to get similar entries
        const auto files = dir.entryList(QDir::Filter::Files);
        for (const auto& file_name : files)
        {
            if (!QString::compare(filename, file_name, Qt::CaseInsensitive))
            {
                real_filename = file_name;
                break;
            }
        }

        if (match &&
            !QString::compare(filename, real_filename, Qt::CaseSensitive))
        {
            return Unexpected(
                u"Could not find metadata file: "_s + filename);
        }

        if (real_filename != filename)
        {
            if (!FS::isSafeFileName(real_filename))
            {
                return Unexpected(
                    u"Refusing unsafe Packwiz index filename: "_s +
                    real_filename);
            }
            const QString matched_path = dir.absoluteFilePath(real_filename);
            if (!FS::isPathInside(dir.absolutePath(), matched_path, false))
            {
                return Unexpected(
                    u"Refusing Packwiz index path outside index folder: "_s +
                    real_filename);
            }
        }
    }

    return real_filename;
}

namespace
{

QString indexFileName(const QString& slug)
{
    if (slug.endsWith(".pw.toml"_L1, Qt::CaseInsensitive))
    {
        return slug;
    }
    return u"%1.pw.toml"_s.arg(slug);
}

QString fromUtf8(std::string_view value)
{
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

void insertString(toml::table& table, std::string_view key,
                  const QString& value)
{
    const QByteArray utf8 = value.toUtf8();
    table.insert(
        key, std::string(utf8.constData(), static_cast<size_t>(utf8.size())));
}

QString stringEntry(const toml::table& table, std::string_view key)
{
    if (const auto value = table[key].value<std::string_view>())
    {
        return fromUtf8(*value);
    }
    qCCritical(lcModPlatform)
        << "Failed to read str property" << fromUtf8(key) << "in mod metadata.";
    return {};
}

QVariant int64Entry(const toml::table& table, std::string_view key)
{
    if (const auto value = table[key].value<int64_t>())
    {
        return QVariant::fromValue<qint64>(*value);
    }
    qCCritical(lcModPlatform)
        << "Failed to read int property" << fromUtf8(key) << "in mod metadata.";
    return {};
}

}  // namespace

Result<V1::Mod> V1::createModFormat(const QDir& /*dir*/,
                                    const ModPlatform::IndexedPack& pack,
                                    const ModPlatform::IndexedVersion& version)
{
    Mod mod;

    mod.slug = pack.slug;
    mod.name = pack.name;
    mod.filename = version.fileName;

    if (pack.provider == ModPlatform::Provider::FLAME)
    {
        mod.mode = u"metadata:curseforge"_s;
    }
    else
    {
        mod.mode = u"url"_s;
        mod.url = QUrl(version.downloadUrl);
    }

    mod.hash_format = version.hash_type;
    mod.hash = version.hash;

    mod.provider = pack.provider;
    mod.file_id = version.fileId;
    mod.project_id = pack.addonId;
    if (pack.provider == ModPlatform::Provider::MODRINTH)
    {
        mod.api_url = pack.apiUrl;
    }

    mod.do_updates = u"true"_s;

    if (mod.slug.isEmpty())
    {
        return Unexpected(u"Mod metadata is missing a slug."_s);
    }
    if (mod.project_id.isNull())
    {
        return Unexpected(
            u"Mod metadata for %1 is missing a project ID."_s.arg(mod.slug));
    }
    return mod;
}

Result<> V1::updateModIndex(const QDir& dir, const Mod& mod)
{
    if (!mod.isValid())
    {
        return Unexpected(u"Tried to update metadata of an invalid mod."_s);
    }

    const QString normalized_filename = indexFileName(mod.slug);
    PTRY_VAR(const QString real_filename,
             getRealIndexName(dir, normalized_filename));
    const QString target_path = dir.absoluteFilePath(normalized_filename);

    // A bare file name would be relative to the working directory, not the
    // index folder
    if (real_filename != normalized_filename)
    {
        QFile old_file(dir.absoluteFilePath(real_filename));
        if (old_file.exists() && !old_file.rename(target_path))
        {
            return Unexpected(
                u"Could not rename metadata file %1 to %2: %3"_s.arg(
                    real_filename, normalized_filename,
                    old_file.errorString()));
        }
    }
    if (!FS::isPathInside(dir.absolutePath(), target_path, false))
    {
        return Unexpected(
            u"Refusing Packwiz index path outside index folder: "_s +
            normalized_filename);
    }

    toml::table root;
    insertString(root, "name", mod.name);
    insertString(root, "filename", mod.filename);
    insertString(root, "side", mod.side);

    toml::table download;
    insertString(download, "mode", mod.mode);
    insertString(download, "url", mod.url.toString());
    insertString(download, "hash-format", mod.hash_format);
    insertString(download, "hash", mod.hash);
    root.insert("download", std::move(download));

    toml::table provider;
    switch (mod.provider)
    {
        case ModPlatform::Provider::FLAME:
        {
            const int64_t file_id = mod.file_id.toLongLong();
            const int64_t project_id = mod.project_id.toLongLong();
            provider.insert("file-id", file_id);
            provider.insert("project-id", project_id);
            break;
        }
        case ModPlatform::Provider::MODRINTH:
            insertString(provider, "mod-id", mod.mod_id().toString());
            insertString(provider, "version", mod.version().toString());
            // Only written for Modrinth-compatible sources, so official
            // Modrinth metadata stays as it was
            if (!mod.api_url.isEmpty())
            {
                insertString(provider, "api-url", mod.api_url);
            }
            break;
    }

    toml::table do_updates;
    insertString(do_updates, "do_updates", mod.do_updates);

    toml::table update;
    update.insert(ModPlatform::ProviderCapabilities::name(mod.provider),
                  std::move(provider));
    update.insert("do_updates", std::move(do_updates));
    root.insert("update", std::move(update));

    std::ostringstream out;
    out << toml::toml_formatter{root} << '\n';
    const std::string serialized = std::move(out).str();
    const QByteArray payload = QByteArray::fromRawData(
        serialized.data(), static_cast<qsizetype>(serialized.size()));
    if (auto res = FS::write(target_path, payload); !res)
    {
        return Unexpected(u"Could not save %1: %2"_s.arg(normalized_filename,
                                                         res.error()));
    }
    return {};
}

Result<> V1::deleteModIndex(const QDir& dir, const QString& slug)
{
    const QString normalized_filename = indexFileName(slug);
    PTRY_VAR(const QString real_filename,
             getRealIndexName(dir, normalized_filename));

    QFile index_file(dir.absoluteFilePath(real_filename));
    if (!index_file.exists())
    {
        return {};
    }

    if (!index_file.remove())
    {
        return Unexpected(u"Failed to remove metadata for mod %1: %2"_s.arg(
            slug, index_file.errorString()));
    }
    return {};
}

Result<V1::Mod> V1::getIndexForMod(const QDir& dir, const QString& slug)
{
    const QString normalized_filename = indexFileName(slug);
    PTRY_VAR(const QString real_filename,
             getRealIndexName(dir, normalized_filename, true));

    const QString file_path = dir.absoluteFilePath(real_filename);
    const auto raw_res = FS::read(file_path);
    if (!raw_res)
    {
        return Unexpected(u"Could not read %1: %2"_s.arg(normalized_filename,
                                                         raw_res.error()));
    }
    const QByteArray& raw_data = raw_res.value();
    const std::string_view toml_view(raw_data.constData(),
                                     static_cast<size_t>(raw_data.size()));
    const QByteArray path_utf8 = file_path.toUtf8();
    const std::string_view source_path(path_utf8.constData(),
                                       static_cast<size_t>(path_utf8.size()));

    toml::parse_result parsed = toml::parse(toml_view, source_path);
    if (!parsed)
    {
        return Unexpected(u"Could not parse %1: %2"_s.arg(
            normalized_filename, fromUtf8(parsed.error().description())));
    }
    const toml::table table = std::move(parsed).table();

    Mod mod;
    mod.slug = slug;
    if (mod.slug.endsWith(".pw.toml"_L1, Qt::CaseInsensitive))
    {
        mod.slug.chop(8);
    }

    // Basic info
    mod.name = stringEntry(table, "name");
    mod.filename = stringEntry(table, "filename");
    mod.side = stringEntry(table, "side");

    const auto* download_table = table["download"].as_table();
    if (!download_table)
    {
        return Unexpected(
            u"No [download] section found in %1."_s.arg(normalized_filename));
    }
    mod.mode = stringEntry(*download_table, "mode");
    mod.url = QUrl(stringEntry(*download_table, "url"));
    mod.hash_format = stringEntry(*download_table, "hash-format");
    mod.hash = stringEntry(*download_table, "hash");

    using Provider = ModPlatform::Provider;
    const auto* update_table = table["update"].as_table();
    if (!update_table)
    {
        return Unexpected(
            u"No [update] section found in %1."_s.arg(normalized_filename));
    }

    if (const auto* do_updates_table =
            update_table->get_as<toml::table>("do_updates"))
    {
        mod.do_updates = stringEntry(*do_updates_table, "do_updates");
    }
    // Prism Launcher writes its own key instead, keep the mods it locked
    // from updating locked here too
    else if (table["x-prismlauncher-lock-update"].value_or(false))
    {
        mod.do_updates = u"false"_s;
    }
    else
    {
        qCDebug(lcModPlatform)
            << u"No [do_updates] section found in mod metadata!"_s;
    }

    if (const auto* flame_table = update_table->get_as<toml::table>(
            ModPlatform::ProviderCapabilities::name(Provider::FLAME)))
    {
        mod.provider = Provider::FLAME;
        mod.file_id = int64Entry(*flame_table, "file-id");
        mod.project_id = int64Entry(*flame_table, "project-id");
    }
    else if (const auto* modrinth_table = update_table->get_as<toml::table>(
                 ModPlatform::ProviderCapabilities::name(Provider::MODRINTH)))
    {
        mod.provider = Provider::MODRINTH;
        mod.mod_id() = stringEntry(*modrinth_table, "mod-id");
        mod.version() = stringEntry(*modrinth_table, "version");
        // Optional, missing means official Modrinth
        if (const auto* api_url = modrinth_table->get_as<std::string>("api-url"))
        {
            mod.api_url = Modrinth::normalizeApiUrl(fromUtf8(api_url->get()));
        }
    }
    else
    {
        return Unexpected(
            u"No mod provider section found in %1."_s.arg(normalized_filename));
    }

    if (!mod.isValid())
    {
        return Unexpected(
            u"Invalid mod metadata in %1."_s.arg(normalized_filename));
    }
    return mod;
}

std::optional<V1::Mod> V1::getIndexForMod(const QDir& dir, const QVariant& id)
{
    if (id.isNull())
    {
        return std::nullopt;
    }

    const auto index_files =
        dir.entryList({u"*.pw.toml"_s}, QDir::Filter::Files);
    for (const auto& file_name : index_files)
    {
        auto mod_res = getIndexForMod(dir, file_name);
        if (mod_res && mod_res.value().mod_id() == id)
        {
            return std::move(mod_res).value();
        }
    }

    return std::nullopt;
}

}  // namespace Packwiz
