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

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QTextStream>

#include <string>
#include <string_view>

#include <toml++/toml.h>
#include "FileSystem.h"
#include "modplatform/ModIndex.h"
#include "modplatform/modrinth/ModrinthSource.h"

using namespace Qt::StringLiterals;

namespace Packwiz
{

QString getRealIndexName(const QDir& dir, const QString& filename, bool match)
{
    if (!FS::isSafeFileName(filename))
    {
        qCWarning(lcModPlatform)
            << "Refusing unsafe Packwiz index filename:" << filename;
        return {};
    }
    const QFile index_file(dir.absoluteFilePath(filename));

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
            qCCritical(lcModPlatform)
                << "Could not find a match for a valid metadata file!";
            qCCritical(lcModPlatform) << "File: " << filename;
            return {};
        }
    }

    return real_filename;
}

namespace
{

ModPlatform::ProviderCapabilities g_provider_caps;

QString indexFileName(const QString& slug)
{
    if (slug.endsWith(u".pw.toml"_s))
    {
        return slug;
    }
    return u"%1.pw.toml"_s.arg(slug);
}

// Values are written as TOML basic strings, so escape what would end them
// early or break the line
QString escape(QString value)
{
    value.replace(u'\\', u"\\\\"_s);
    value.replace(u'"', u"\\\""_s);
    value.replace(u'\n', u"\\n"_s);
    value.replace(u'\r', u"\\r"_s);
    value.replace(u'\t', u"\\t"_s);
    return value;
}

void addToStream(QTextStream& stream, const QString& key, const QString& value)
{
    stream << u"%1 = \"%2\"\n"_s.arg(key, escape(value));
}

// Helper functions for extracting data from the TOML file
QString stringEntry(const toml::table& table, const std::string& key)
{
    const auto node = table[key];
    if (!node)
    {
        qCCritical(lcModPlatform)
            << QString::fromStdString("Failed to read str property '" + key +
                                      "' in mod metadata.");
        return {};
    }

    return QString::fromStdString(node.value_or(""));
}

int intEntry(const toml::table& table, const std::string& key)
{
    const auto node = table[key];
    if (!node)
    {
        qCCritical(lcModPlatform)
            << QString::fromStdString("Failed to read int property '" + key +
                                      "' in mod metadata.");
        return {};
    }

    return node.value_or(0);
}

}  // namespace

V1::Mod V1::createModFormat(const QDir& /*dir*/,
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

    return mod;
}

V1::Mod V1::createModFormat(const QDir& dir, const ::Mod& /*mod*/,
                            const QString& slug)
{
    // Try getting metadata if it exists
    Mod metadata{getIndexForMod(dir, slug)};
    if (metadata.isValid())
    {
        return metadata;
    }

    qCWarning(lcModPlatform)
        << u"Tried to create mod metadata with a Mod without metadata!"_s;

    return {};
}

void V1::updateModIndex(const QDir& dir, const Mod& mod)
{
    if (!mod.isValid())
    {
        qCCritical(lcModPlatform)
            << u"Tried to update metadata of an invalid mod!"_s;
        return;
    }

    // Ensure the corresponding mod's info exists, and create it if not

    const QString normalized_filename = indexFileName(mod.slug);
    if (!FS::isSafeFileName(normalized_filename))
    {
        qCCritical(lcModPlatform)
            << "Refusing to write unsafe Packwiz index filename:"
            << normalized_filename;
        return;
    }
    const QString real_filename = getRealIndexName(dir, normalized_filename);
    const QString target_path = dir.absoluteFilePath(normalized_filename);

    // A bare file name would be relative to the working directory, not the
    // index folder
    if (real_filename != normalized_filename)
    {
        QFile old_file(dir.absoluteFilePath(real_filename));
        if (old_file.exists() && !old_file.rename(target_path))
        {
            qCWarning(lcModPlatform)
                << "Could not rename metadata file" << real_filename << "to"
                << normalized_filename << ":" << old_file.errorString();
        }
    }

    // Put TOML data into the file
    QString content;
    QTextStream out_stream(&content);

    addToStream(out_stream, u"name"_s, mod.name);
    addToStream(out_stream, u"filename"_s, mod.filename);
    addToStream(out_stream, u"side"_s, mod.side);

    out_stream << u"\n[download]\n"_s;
    addToStream(out_stream, u"mode"_s, mod.mode);
    addToStream(out_stream, u"url"_s, mod.url.toString());
    addToStream(out_stream, u"hash-format"_s, mod.hash_format);
    addToStream(out_stream, u"hash"_s, mod.hash);

    out_stream << u"\n[update]\n"_s;
    out_stream << u"[update.%1]\n"_s.arg(g_provider_caps.name(mod.provider));
    switch (mod.provider)
    {
        case (ModPlatform::Provider::FLAME):
            out_stream << u"file-id = %1\n"_s.arg(
                QString::number(mod.file_id.toLongLong()));
            out_stream << u"project-id = %1\n"_s.arg(
                QString::number(mod.project_id.toLongLong()));
            break;
        case (ModPlatform::Provider::MODRINTH):
            addToStream(out_stream, u"mod-id"_s, mod.mod_id().toString());
            addToStream(out_stream, u"version"_s, mod.version().toString());
            // Only written for Modrinth-compatible sources, so official
            // Modrinth metadata stays as it was
            if (!mod.api_url.isEmpty())
            {
                addToStream(out_stream, u"api-url"_s, mod.api_url);
            }
            break;
    }
    out_stream << u"\n[update.do_updates]\n"_s;
    addToStream(out_stream, u"do_updates"_s, mod.do_updates);

    out_stream.flush();
    if (!FS::writeFile(target_path, content.toUtf8()))
    {
        qCCritical(lcModPlatform)
            << u"Could not save file %1"_s.arg(normalized_filename);
    }
}

void V1::deleteModIndex(const QDir& dir, const QString& slug)
{
    const QString normalized_filename = indexFileName(slug);
    const QString real_filename = getRealIndexName(dir, normalized_filename);
    if (real_filename.isEmpty())
    {
        return;
    }

    QFile index_file(dir.absoluteFilePath(real_filename));

    if (!index_file.exists())
    {
        qCWarning(lcModPlatform)
            << u"Tried to delete non-existent mod metadata for %1!"_s.arg(slug);
        return;
    }

    if (!index_file.remove())
    {
        qCWarning(lcModPlatform)
            << u"Failed to remove metadata for mod %1!"_s.arg(slug);
    }
}

void V1::deleteModIndex(const QDir& dir, const QVariant& id)
{
    if (id.isNull())
    {
        return;
    }

    const auto index_files =
        dir.entryList({u"*.pw.toml"_s}, QDir::Filter::Files);
    for (const auto& file_name : index_files)
    {
        const auto mod = getIndexForMod(dir, file_name);

        if (mod.isValid() && mod.mod_id() == id)
        {
            // Index files are named after the slug, not the display name, so
            // use the file we found
            deleteModIndex(dir, file_name);
            break;
        }
    }
}

V1::Mod V1::getIndexForMod(const QDir& dir, const QString& slug)
{
    Mod mod;

    const QString normalized_filename = indexFileName(slug);
    const QString real_filename =
        getRealIndexName(dir, normalized_filename, true);
    if (real_filename.isEmpty())
    {
        return {};
    }

    const QString file_path = dir.absoluteFilePath(real_filename);
    QFile index_file(file_path);
    if (!index_file.open(QIODevice::ReadOnly))
    {
        qCWarning(lcModPlatform)
            << u"Could not open file %1!"_s.arg(normalized_filename);
        qCWarning(lcModPlatform) << "Reason: " << index_file.errorString();
        return {};
    }
    const QByteArray raw_data = index_file.readAll();
    const std::string_view toml_view(raw_data.constData(),
                                     static_cast<size_t>(raw_data.size()));
    const std::string source_path = file_path.toStdString();

    toml::table table;
#if TOML_EXCEPTIONS
    try
    {
        table = toml::parse(toml_view, source_path);
    }
    catch (const toml::parse_error& error)
    {
        qCWarning(lcModPlatform)
            << u"Could not open file %1!"_s.arg(normalized_filename);
        qCWarning(lcModPlatform)
            << "Reason: " << QString::fromUtf8(error.what());
        return {};
    }
#else
    toml::parse_result table_parse_result = toml::parse(toml_view, source_path);
    if (!table_parse_result)
    {
        qCWarning(lcModPlatform)
            << u"Could not open file %1!"_s.arg(normalized_filename);
        const std::string error_description(
            table_parse_result.error().description());
        qCWarning(lcModPlatform)
            << "Reason: " << QString::fromUtf8(error_description.c_str());
        return {};
    }
    table = std::move(table_parse_result).table();
#endif

    // index_file.close();

    mod.slug = slug;
    if (mod.slug.endsWith(u".pw.toml"_s))
    {
        mod.slug.chop(8);
    }

    // Basic info
    mod.name = stringEntry(table, "name");
    mod.filename = stringEntry(table, "filename");
    mod.side = stringEntry(table, "side");

    {  // [download] info
        const auto* download_table = table["download"].as_table();
        if (!download_table)
        {
            qCCritical(lcModPlatform)
                << u"No [download] section found on mod metadata!"_s;
            return {};
        }

        mod.mode = stringEntry(*download_table, "mode");
        mod.url = QUrl(stringEntry(*download_table, "url"));
        mod.hash_format = stringEntry(*download_table, "hash-format");
        mod.hash = stringEntry(*download_table, "hash");
    }

    {  // [update] info
        using Provider = ModPlatform::Provider;

        const auto update_table = table["update"];
        if (!update_table || !update_table.is_table())
        {
            qCCritical(lcModPlatform)
                << u"No [update] section found on mod metadata!"_s;
            return {};
        }

        if (const auto* do_updates_table =
                update_table["do_updates"].as_table())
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

        if (const auto* flame_table =
                update_table[g_provider_caps.name(Provider::FLAME)].as_table())
        {
            mod.provider = Provider::FLAME;
            mod.file_id = intEntry(*flame_table, "file-id");
            mod.project_id = intEntry(*flame_table, "project-id");
        }
        else if (const auto* modrinth_table =
                     update_table[g_provider_caps.name(Provider::MODRINTH)]
                         .as_table())
        {
            mod.provider = Provider::MODRINTH;
            mod.mod_id() = stringEntry(*modrinth_table, "mod-id");
            mod.version() = stringEntry(*modrinth_table, "version");
            // Optional, missing means official Modrinth
            mod.api_url = Modrinth::normalizeApiUrl(QString::fromStdString(
                (*modrinth_table)["api-url"].value_or("")));
        }
        else
        {
            qCCritical(lcModPlatform) << u"No mod provider on mod metadata!"_s;
            return {};
        }
    }

    return mod;
}

V1::Mod V1::getIndexForMod(const QDir& dir, const QVariant& id)
{
    if (id.isNull())
    {
        return {};
    }

    const auto index_files =
        dir.entryList({u"*.pw.toml"_s}, QDir::Filter::Files);
    for (const auto& file_name : index_files)
    {
        auto mod = getIndexForMod(dir, file_name);

        if (mod.isValid() && mod.mod_id() == id)
        {
            return mod;
        }
    }

    return {};
}

}  // namespace Packwiz
