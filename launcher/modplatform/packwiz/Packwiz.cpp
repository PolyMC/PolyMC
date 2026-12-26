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

namespace Packwiz
{

QString getRealIndexName(QDir& index_dir, QString normalized_fname,
                         bool should_find_match)
{
    if (!FS::isSafeFileName(normalized_fname))
    {
        qCWarning(lcModPlatform) << "Refusing unsafe Packwiz index filename:"
                   << normalized_fname;
        return {};
    }
    QFile index_file(index_dir.absoluteFilePath(normalized_fname));

    QString real_fname = normalized_fname;
    if (!index_file.exists())
    {
        // Tries to get similar entries
        for (auto& file_name : index_dir.entryList(QDir::Filter::Files))
        {
            if (!QString::compare(normalized_fname, file_name,
                                  Qt::CaseInsensitive))
            {
                real_fname = file_name;
                break;
            }
        }

        if (should_find_match &&
            !QString::compare(normalized_fname, real_fname, Qt::CaseSensitive))
        {
            qCCritical(lcModPlatform) << "Could not find a match for a valid metadata file!";
            qCCritical(lcModPlatform) << "File: " << normalized_fname;
            return {};
        }
    }

    return real_fname;
}

// Helpers
static inline QString indexFileName(QString const& mod_slug)
{
    if (mod_slug.endsWith(".pw.toml"))
    {
        return mod_slug;
    }
    return QString("%1.pw.toml").arg(mod_slug);
}

static ModPlatform::ProviderCapabilities PackwizProviderCaps;

namespace
{

// Values are written as TOML basic strings, so escape what would end them
// early or break the line
QString escape(QString value)
{
    value.replace('\\', "\\\\");
    value.replace('"', "\\\"");
    value.replace('\n', "\\n");
    value.replace('\r', "\\r");
    value.replace('\t', "\\t");
    return value;
}

void addToStream(QTextStream& stream, QString&& key, QString value)
{
    stream << QString("%1 = \"%2\"\n").arg(key, escape(value));
}

// Helper functions for extracting data from the TOML file
QString stringEntry(const toml::table& table, const std::string& entry_name)
{
    auto node = table[entry_name];
    if (!node)
    {
        qCCritical(lcModPlatform) << QString::fromStdString("Failed to read str property '" +
                                              entry_name +
                                              "' in mod metadata.");
        return {};
    }

    return QString::fromStdString(node.value_or(""));
}

int intEntry(const toml::table& table, const std::string& entry_name)
{
    auto node = table[entry_name];
    if (!node)
    {
        qCCritical(lcModPlatform) << QString::fromStdString("Failed to read int property '" +
                                              entry_name +
                                              "' in mod metadata.");
        return {};
    }

    return node.value_or(0);
}

}  // namespace

V1::Mod V1::createModFormat(QDir& /*index_dir*/,
                            ModPlatform::IndexedPack& mod_pack,
                            ModPlatform::IndexedVersion& mod_version)
{
    Mod mod;

    mod.slug = mod_pack.slug;
    mod.name = mod_pack.name;
    mod.filename = mod_version.fileName;

    if (mod_pack.provider == ModPlatform::Provider::FLAME)
    {
        mod.mode = "metadata:curseforge";
    }
    else
    {
        mod.mode = "url";
        mod.url = QUrl(mod_version.downloadUrl);
    }

    mod.hash_format = mod_version.hash_type;
    mod.hash = mod_version.hash;

    mod.provider = mod_pack.provider;
    mod.file_id = mod_version.fileId;
    mod.project_id = mod_pack.addonId;
    if (mod_pack.provider == ModPlatform::Provider::MODRINTH)
    {
        mod.api_url = mod_pack.apiUrl;
    }

    mod.do_updates = "true";

    return mod;
}

V1::Mod V1::createModFormat(QDir& index_dir, ::Mod& /*internal_mod*/,
                            QString slug)
{
    // Try getting metadata if it exists
    Mod mod{getIndexForMod(index_dir, slug)};
    if (mod.isValid())
    {
        return mod;
    }

    qCWarning(lcModPlatform) << QString(
        "Tried to create mod metadata with a Mod without metadata!");

    return {};
}

void V1::updateModIndex(QDir& index_dir, Mod& mod)
{
    if (!mod.isValid())
    {
        qCCritical(lcModPlatform) << QString("Tried to update metadata of an invalid mod!");
        return;
    }

    // Ensure the corresponding mod's info exists, and create it if not

    auto normalized_fname = indexFileName(mod.slug);
    if (!FS::isSafeFileName(normalized_fname))
    {
        qCCritical(lcModPlatform) << "Refusing to write unsafe Packwiz index filename:"
                    << normalized_fname;
        return;
    }
    auto real_fname = getRealIndexName(index_dir, normalized_fname);
    auto target_path = index_dir.absoluteFilePath(normalized_fname);

    // A bare file name would be relative to the working directory, not the
    // index folder
    if (real_fname != normalized_fname)
    {
        QFile old_file(index_dir.absoluteFilePath(real_fname));
        if (old_file.exists() && !old_file.rename(target_path))
        {
            qCWarning(lcModPlatform) << "Could not rename metadata file" << real_fname << "to"
                       << normalized_fname << ":" << old_file.errorString();
        }
    }

    // Put TOML data into the file
    QString content;
    QTextStream in_stream(&content);

    {
        addToStream(in_stream, "name", mod.name);
        addToStream(in_stream, "filename", mod.filename);
        addToStream(in_stream, "side", mod.side);

        in_stream << QString("\n[download]\n");
        addToStream(in_stream, "mode", mod.mode);
        addToStream(in_stream, "url", mod.url.toString());
        addToStream(in_stream, "hash-format", mod.hash_format);
        addToStream(in_stream, "hash", mod.hash);

        in_stream << QString("\n[update]\n");
        in_stream << QString("[update.%1]\n")
                         .arg(PackwizProviderCaps.name(mod.provider));
        switch (mod.provider)
        {
            case (ModPlatform::Provider::FLAME):
                in_stream << QString("file-id = %1\n")
                                 .arg(
                                     QString::number(mod.file_id.toLongLong()));
                in_stream << QString("project-id = %1\n")
                                 .arg(QString::number(
                                     mod.project_id.toLongLong()));
                break;
            case (ModPlatform::Provider::MODRINTH):
                addToStream(in_stream, "mod-id", mod.mod_id().toString());
                addToStream(in_stream, "version", mod.version().toString());
                // Only written for Modrinth-compatible sources, so official
                // Modrinth metadata stays as it was
                if (!mod.api_url.isEmpty())
                {
                    addToStream(in_stream, "api-url", mod.api_url);
                }
                break;
        }
        in_stream << QString("\n[update.do_updates]\n");
        addToStream(in_stream, "do_updates", mod.do_updates);
    }

    in_stream.flush();
    if (!FS::writeFile(target_path, content.toUtf8()))
    {
        qCCritical(lcModPlatform) << QString("Could not save file %1").arg(normalized_fname);
    }
}

void V1::deleteModIndex(QDir& index_dir, QString& mod_slug)
{
    auto normalized_fname = indexFileName(mod_slug);
    auto real_fname = getRealIndexName(index_dir, normalized_fname);
    if (real_fname.isEmpty())
    {
        return;
    }

    QFile index_file(index_dir.absoluteFilePath(real_fname));

    if (!index_file.exists())
    {
        qCWarning(lcModPlatform) << QString(
                          "Tried to delete non-existent mod metadata for %1!")
                          .arg(mod_slug);
        return;
    }

    if (!index_file.remove())
    {
        qCWarning(lcModPlatform)
            << QString("Failed to remove metadata for mod %1!").arg(mod_slug);
    }
}

void V1::deleteModIndex(QDir& index_dir, QVariant& mod_id)
{
    if (mod_id.isNull())
    {
        return;
    }

    for (auto& file_name :
         index_dir.entryList({"*.pw.toml"}, QDir::Filter::Files))
    {
        auto mod = getIndexForMod(index_dir, file_name);

        if (mod.isValid() && mod.mod_id() == mod_id)
        {
            // Index files are named after the slug, not the display name, so
            // use the file we found
            deleteModIndex(index_dir, file_name);
            break;
        }
    }
}

V1::Mod V1::getIndexForMod(QDir& index_dir, QString slug)
{
    Mod mod;

    auto normalized_fname = indexFileName(slug);
    auto real_fname = getRealIndexName(index_dir, normalized_fname, true);
    if (real_fname.isEmpty())
    {
        return {};
    }

    QString file_path = index_dir.absoluteFilePath(real_fname);
    QFile index_file(file_path);
    if (!index_file.open(QIODevice::ReadOnly))
    {
        qCWarning(lcModPlatform) << QString("Could not open file %1!").arg(normalized_fname);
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
    catch (const toml::parse_error& err)
    {
        qCWarning(lcModPlatform) << QString("Could not open file %1!").arg(normalized_fname);
        qCWarning(lcModPlatform) << "Reason: " << QString(err.what());
        return {};
    }
#else
    toml::parse_result table_parse_result = toml::parse(toml_view, source_path);
    if (!table_parse_result)
    {
        qCWarning(lcModPlatform) << QString("Could not open file %1!").arg(normalized_fname);
        std::string errorDescription(table_parse_result.error().description());
        qCWarning(lcModPlatform) << "Reason: " << QString(errorDescription.c_str());
        return {};
    }
    table = std::move(table_parse_result).table();
#endif

    // index_file.close();

    if (slug.endsWith(".pw.toml"))
    {
        slug.chop(8);
    }
    mod.slug = slug;

    {  // Basic info
        mod.name = stringEntry(table, "name");
        mod.filename = stringEntry(table, "filename");
        mod.side = stringEntry(table, "side");
    }

    {  // [download] info
        auto download_table = table["download"].as_table();
        if (!download_table)
        {
            qCCritical(lcModPlatform) << QString(
                "No [download] section found on mod metadata!");
            return {};
        }

        mod.mode = stringEntry(*download_table, "mode");
        mod.url = QUrl(stringEntry(*download_table, "url"));
        mod.hash_format = stringEntry(*download_table, "hash-format");
        mod.hash = stringEntry(*download_table, "hash");
    }

    {  // [update] info
        using Provider = ModPlatform::Provider;

        auto update_table = table["update"];
        if (!update_table || !update_table.is_table())
        {
            qCCritical(lcModPlatform) << QString(
                "No [update] section found on mod metadata!");
            return {};
        }

        auto do_updates_table = update_table["do_updates"].as_table();
        if (do_updates_table)
        {
            mod.do_updates = stringEntry(*do_updates_table, "do_updates");
        }
        // Prism Launcher writes its own key instead, keep the mods it locked
        // from updating locked here too
        else if (table["x-prismlauncher-lock-update"].value_or(false))
        {
            mod.do_updates = "false";
        }
        else
        {
            qCDebug(lcModPlatform) << QString(
                "No [do_updates] section found in mod metadata!");
        }

        toml::table* mod_provider_table = nullptr;
        if ((mod_provider_table =
                 update_table[PackwizProviderCaps.name(Provider::FLAME)]
                     .as_table()))
        {
            mod.provider = Provider::FLAME;
            mod.file_id = intEntry(*mod_provider_table, "file-id");
            mod.project_id = intEntry(*mod_provider_table, "project-id");
        }
        else if ((mod_provider_table =
                      update_table[PackwizProviderCaps.name(Provider::MODRINTH)]
                          .as_table()))
        {
            mod.provider = Provider::MODRINTH;
            mod.mod_id() = stringEntry(*mod_provider_table, "mod-id");
            mod.version() = stringEntry(*mod_provider_table, "version");
            // Optional, missing means official Modrinth
            mod.api_url = Modrinth::normalizeApiUrl(QString::fromStdString(
                (*mod_provider_table)["api-url"].value_or("")));
        }
        else
        {
            qCCritical(lcModPlatform) << QString("No mod provider on mod metadata!");
            return {};
        }
    }

    return mod;
}

V1::Mod V1::getIndexForMod(QDir& index_dir, QVariant& mod_id)
{
    if (mod_id.isNull())
    {
        return {};
    }

    for (auto& file_name :
         index_dir.entryList({"*.pw.toml"}, QDir::Filter::Files))
    {
        auto mod = getIndexForMod(index_dir, file_name);

        if (mod.isValid() && mod.mod_id() == mod_id)
        {
            return mod;
        }
    }

    return {};
}

}  // namespace Packwiz
