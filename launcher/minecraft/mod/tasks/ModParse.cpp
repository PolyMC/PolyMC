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

#include "ModParse.h"
#include "Logging.h"

#include <toml++/toml.h>
#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <optional>
#include <utility>

#include "FileSystem.h"
#include "Json.h"
#include "MMCZip.h"
#include "settings/INIFile.h"

using namespace Qt::StringLiterals;

namespace
{

QString normalizeHomeUrl(QString url)
{
    url = url.trimmed();
    if (!url.isEmpty() && !url.startsWith("http://"_L1) &&
        !url.startsWith("https://"_L1) && !url.startsWith("ftp://"_L1))
    {
        url.prepend(u"http://"_s);
    }
    return url;
}

ModDetails getInfoFromArray(const QJsonArray& array)
{
    if (!array.at(0).isObject())
    {
        return {};
    }
    ModDetails details;
    const QJsonObject first_object = array.at(0).toObject();
    details.mod_id = first_object.value("modid"_L1).toString();
    const QString name = first_object.value("name"_L1).toString();
    // Ignore example mod copies where the author didn't change the name
    if (name != "Example Mod"_L1)
    {
        details.name = name;
    }
    details.version = first_object.value("version"_L1).toString();
    details.homeurl = normalizeHomeUrl(first_object.value("url"_L1).toString());
    details.description = first_object.value("description"_L1).toString();
    QJsonArray authors = first_object.value("authorList"_L1).toArray();
    if (authors.isEmpty())
    {
        authors = first_object.value("authors"_L1).toArray();
    }

    for (const auto author : std::as_const(authors))
    {
        details.authors.append(author.toString());
    }
    return details;
}

ModDetails readMCModInfo(const QByteArray& contents)
{
    QJsonParseError json_error;
    const QJsonDocument json_document =
        QJsonDocument::fromJson(contents, &json_error);
    if (json_document.isArray())
    {
        return getInfoFromArray(json_document.array());
    }
    if (json_document.isObject())
    {
        const QJsonObject root_object = json_document.object();
        auto version_value = root_object.value("modinfoversion"_L1);
        if (version_value.isUndefined())
        {
            version_value = root_object.value("modListVersion"_L1);
        }

        int version = Json::ensureInteger(version_value, -1);
        if (version < 0)
        {
            version = Json::ensureString(version_value).toInt();
        }

        if (version != 2)
        {
            qCCritical(lcModParse) << "BAD stuff happened to mod json:";
            qCCritical(lcModParse) << contents;
            return {};
        }
        auto mod_list_value = root_object.value("modlist"_L1);
        if (mod_list_value.isUndefined())
        {
            mod_list_value = root_object.value("modList"_L1);
        }
        if (mod_list_value.isArray())
        {
            return getInfoFromArray(mod_list_value.toArray());
        }
    }
    return {};
}

ModDetails readMCModTOML(QByteArrayView contents)
{
    ModDetails details;

    const std::string_view toml_view(contents.data(),
                                     static_cast<size_t>(contents.size()));
    toml::parse_result parse_result = toml::parse(toml_view);
    if (!parse_result)
    {
        return {};
    }
    const toml::table toml_data = std::move(parse_result).table();

    const auto* mods_array = toml_data["mods"].as_array();
    if (!mods_array)
    {
        qCWarning(lcModParse)
            << "Corrupted mods.toml? Couldn't find [[mods]] array!";
        return {};
    }

    const auto* first_mod_entry = mods_array->get(0);
    if (!first_mod_entry)
    {
        qCWarning(lcModParse)
            << "Corrupted mods.toml? [[mods]] didn't have an element at "
               "index 0!";
        return {};
    }
    const auto* mod_table = first_mod_entry->as_table();
    if (!mod_table)
    {
        qCWarning(lcModParse)
            << "Corrupted mods.toml? [[mods]] was not a table!";
        return {};
    }

    if (const auto* mod_id_value = (*mod_table)["modId"].as_string())
    {
        details.mod_id = QString::fromStdString(mod_id_value->get());
    }
    if (const auto* version_value = (*mod_table)["version"].as_string())
    {
        details.version = QString::fromStdString(version_value->get());
    }
    if (const auto* display_name_value =
            (*mod_table)["displayName"].as_string())
    {
        details.name = QString::fromStdString(display_name_value->get());
    }
    if (const auto* description_value =
            (*mod_table)["description"].as_string())
    {
        details.description = QString::fromStdString(description_value->get());
    }

    QString authors;
    if (const auto* authors_value = toml_data["authors"].as_string())
    {
        authors = QString::fromStdString(authors_value->get());
    }
    else if (const auto* mod_authors_value =
                 (*mod_table)["authors"].as_string())
    {
        authors = QString::fromStdString(mod_authors_value->get());
    }
    if (!authors.isEmpty())
    {
        details.authors.append(authors);
    }

    QString home_url;
    if (const auto* home_url_value = toml_data["displayURL"].as_string())
    {
        home_url = QString::fromStdString(home_url_value->get());
    }
    else if (const auto* mod_home_url_value =
                 (*mod_table)["displayURL"].as_string())
    {
        home_url = QString::fromStdString(mod_home_url_value->get());
    }
    details.homeurl = normalizeHomeUrl(std::move(home_url));

    return details;
}

ModDetails readFabricModInfo(const QByteArray& contents)
{
    QJsonParseError json_error;
    const QJsonDocument json_document =
        QJsonDocument::fromJson(contents, &json_error);
    const QJsonObject object = json_document.object();
    const int schema_version = object.contains("schemaVersion"_L1)
                                   ? object.value("schemaVersion"_L1).toInt(0)
                                   : 0;

    ModDetails details;
    details.mod_id = object.value("id"_L1).toString();
    details.version = object.value("version"_L1).toString();
    details.name = object.contains("name"_L1)
                       ? object.value("name"_L1).toString()
                       : details.mod_id;
    details.description = object.value("description"_L1).toString();

    if (schema_version >= 1)
    {
        const QJsonArray authors = object.value("authors"_L1).toArray();
        for (const auto author : authors)
        {
            if (author.isObject())
            {
                details.authors.append(
                    author.toObject().value("name"_L1).toString());
            }
            else
            {
                details.authors.append(author.toString());
            }
        }

        if (object.contains("contact"_L1))
        {
            const QJsonObject contact = object.value("contact"_L1).toObject();
            if (contact.contains("homepage"_L1))
            {
                details.homeurl = contact.value("homepage"_L1).toString();
            }
        }
    }
    return details;
}

[[nodiscard]] Result<ModDetails> parseQuiltModInfo(const QByteArray& contents)
{
    QJsonParseError json_error;
    const QJsonDocument json_document =
        QJsonDocument::fromJson(contents, &json_error);
    auto object_res = Json::requireObject(json_document, "quilt.mod.json"_L1);
    if (!object_res)
    {
        return Unexpected(std::move(object_res).error());
    }
    const QJsonObject object = std::move(object_res).value();
    const int schema_version =
        Json::ensureInteger(object.value("schema_version"_L1), 0);

    ModDetails details;
    if (schema_version == 1)
    {
        auto mod_info_res = Json::requireObject(
            object.value("quilt_loader"_L1), "Quilt mod info"_L1);
        if (!mod_info_res)
        {
            return Unexpected(std::move(mod_info_res).error());
        }
        const QJsonObject mod_info = std::move(mod_info_res).value();

        auto mod_id =
            Json::requireString(mod_info.value("id"_L1), "Mod ID"_L1);
        if (!mod_id)
        {
            return Unexpected(std::move(mod_id).error());
        }
        details.mod_id = std::move(mod_id).value();

        auto version = Json::requireString(mod_info.value("version"_L1),
                                           "Mod version"_L1);
        if (!version)
        {
            return Unexpected(std::move(version).error());
        }
        details.version = std::move(version).value();

        const QJsonObject mod_metadata =
            Json::ensureObject(mod_info.value("metadata"_L1));

        details.name = Json::ensureString(mod_metadata.value("name"_L1),
                                          details.mod_id);
        details.description =
            Json::ensureString(mod_metadata.value("description"_L1));

        const QJsonObject mod_contributors =
            Json::ensureObject(mod_metadata.value("contributors"_L1));
        details.authors += mod_contributors.keys();

        const QJsonObject mod_contact =
            Json::ensureObject(mod_metadata.value("contact"_L1));
        if (mod_contact.contains("homepage"_L1))
        {
            auto homepage =
                Json::requireString(mod_contact.value("homepage"_L1));
            if (!homepage)
            {
                return Unexpected(std::move(homepage).error());
            }
            details.homeurl = std::move(homepage).value();
        }
    }
    return details;
}

ModDetails readQuiltModInfo(const QByteArray& contents)
{
    auto details = parseQuiltModInfo(contents);
    if (!details)
    {
        qCWarning(lcModParse)
            << "Failed to read quilt.mod.json:" << details.error();
        return {};
    }
    return std::move(details).value();
}

ModDetails readForgeInfo(const QByteArray& contents)
{
    ModDetails details;
    details.name = u"Minecraft Forge"_s;
    details.mod_id = u"Forge"_s;
    details.homeurl = u"http://www.minecraftforge.net/forum/"_s;
    INIFile ini;
    if (!ini.loadFile(contents))
    {
        return details;
    }

    const QString major = ini.get(u"forge.major.number"_s, u"0"_s).toString();
    const QString minor = ini.get(u"forge.minor.number"_s, u"0"_s).toString();
    const QString revision =
        ini.get(u"forge.revision.number"_s, u"0"_s).toString();
    const QString build = ini.get(u"forge.build.number"_s, u"0"_s).toString();

    details.version =
        major + u"."_s + minor + u"."_s + revision + u"."_s + build;
    return details;
}

ModDetails readLiteModInfo(const QByteArray& contents)
{
    ModDetails details;
    QJsonParseError json_error;
    const QJsonDocument json_document =
        QJsonDocument::fromJson(contents, &json_error);
    const QJsonObject object = json_document.object();
    if (object.contains("name"_L1))
    {
        details.mod_id = details.name = object.value("name"_L1).toString();
    }
    if (object.contains("version"_L1))
    {
        details.version = object.value("version"_L1).toString();
    }
    else
    {
        details.version = object.value("revision"_L1).toString();
    }
    details.mcversion = object.value("mcversion"_L1).toString();
    const QString author = object.value("author"_L1).toString();
    if (!author.isEmpty())
    {
        details.authors.append(author);
    }
    details.description = object.value("description"_L1).toString();
    details.homeurl = object.value("url"_L1).toString();
    return details;
}

std::optional<QByteArray> takeModFile(QHash<QByteArray, QByteArray>& files,
                                      const QByteArray& name)
{
    auto it = files.find(name);
    if (it == files.end())
    {
        return std::nullopt;
    }
    return std::move(it.value());
}

ModDetails parseModZip(const QFileInfo& file)
{
    auto files_res = MMCZip::readFiles(
        file.filePath(),
        {"META-INF/neoforge.mods.toml", "META-INF/mods.toml",
         "META-INF/MANIFEST.MF", "mcmod.info", "quilt.mod.json",
         "fabric.mod.json", "forgeversion.properties"});
    if (!files_res)
    {
        return {};
    }
    auto files = std::move(files_res).value();

    auto mods_toml = takeModFile(files, "META-INF/neoforge.mods.toml");
    if (!mods_toml)
    {
        mods_toml = takeModFile(files, "META-INF/mods.toml");
    }

    if (mods_toml)
    {
        ModDetails details = readMCModTOML(*mods_toml);
        if (details.version == "${file.jarVersion}"_L1)
        {
            if (const auto manifest =
                    takeModFile(files, "META-INF/MANIFEST.MF"))
            {
                constexpr QByteArrayView prefix("Implementation-Version: ");
                QByteArrayView remaining(*manifest);
                QString manifest_version;
                while (!remaining.isEmpty())
                {
                    const qsizetype newline = remaining.indexOf('\n');
                    const QByteArrayView line =
                        newline < 0 ? remaining : remaining.first(newline);
                    remaining = newline < 0 ? QByteArrayView()
                                            : remaining.sliced(newline + 1);
                    if (line.startsWith(prefix))
                    {
                        manifest_version = QString::fromUtf8(
                            line.sliced(prefix.size()).trimmed());
                        break;
                    }
                }

                if (manifest_version.contains(
                        "task ':jar' property 'archiveVersion'"_L1) ||
                    manifest_version.isEmpty())
                {
                    manifest_version = u"NONE"_s;
                }
                details.version = manifest_version;
            }
        }
        return details;
    }
    if (const auto mcmod_info = takeModFile(files, "mcmod.info"))
    {
        return readMCModInfo(*mcmod_info);
    }
    if (const auto quilt_mod_json = takeModFile(files, "quilt.mod.json"))
    {
        return readQuiltModInfo(*quilt_mod_json);
    }
    if (const auto fabric_mod_json = takeModFile(files, "fabric.mod.json"))
    {
        return readFabricModInfo(*fabric_mod_json);
    }
    if (const auto forge_version =
            takeModFile(files, "forgeversion.properties"))
    {
        return readForgeInfo(*forge_version);
    }
    return {};
}

ModDetails parseModFolder(const QFileInfo& file)
{
    const QFileInfo mcmod_info(
        FS::pathCombine(file.filePath(), u"mcmod.info"_s));
    if (!mcmod_info.isFile())
    {
        return {};
    }
    QFile mcmod(mcmod_info.filePath());
    if (!mcmod.open(QIODevice::ReadOnly))
    {
        return {};
    }
    const QByteArray data = mcmod.readAll();
    return data.isEmpty() ? ModDetails{} : readMCModInfo(data);
}

ModDetails parseLitemod(const QFileInfo& file)
{
    if (const auto litemod_json =
            MMCZip::readFile(file.filePath(), u"litemod.json"_s))
    {
        return readLiteModInfo(*litemod_json);
    }
    return {};
}

}  // namespace

namespace ModParse
{
ModDetails parse(ResourceType type, const QFileInfo& file)
{
    switch (type)
    {
        case ResourceType::ZIPFILE:
            return parseModZip(file);
        case ResourceType::FOLDER:
            return parseModFolder(file);
        case ResourceType::LITEMOD:
            return parseLitemod(file);
        default:
            return {};
    }
}
}  // namespace ModParse
