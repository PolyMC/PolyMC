#include "LocalModParseTask.h"
#include "Logging.h"

#include <toml++/toml.h>
#include <QByteArray>
#include <QDebug>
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

ModDetails getInfoFromArray(const QJsonArray& array)
{
    if (!array.at(0).isObject())
    {
        return {};
    }
    ModDetails details;
    const QJsonObject first_object = array.at(0).toObject();
    details.mod_id = first_object.value(u"modid"_s).toString();
    const QString name = first_object.value(u"name"_s).toString();
    // NOTE: ignore stupid example mods copies where the author didn't even
    // bother to change the name
    if (name != "Example Mod"_L1)
    {
        details.name = name;
    }
    details.version = first_object.value(u"version"_s).toString();
    QString home_url = first_object.value(u"url"_s).toString().trimmed();
    if (!home_url.isEmpty() && !home_url.startsWith(u"http://"_s) &&
        !home_url.startsWith(u"https://"_s) &&
        !home_url.startsWith(u"ftp://"_s))
    {
        // fix up url.
        home_url.prepend(u"http://"_s);
    }
    details.homeurl = home_url;
    details.description = first_object.value(u"description"_s).toString();
    QJsonArray authors = first_object.value(u"authorList"_s).toArray();
    if (authors.size() == 0)
    {
        // FIXME: what is the format of this? is there any?
        authors = first_object.value(u"authors"_s).toArray();
    }

    for (const auto author : std::as_const(authors))
    {
        details.authors.append(author.toString());
    }
    return details;
}

// NEW format
// https://github.com/MinecraftForge/FML/wiki/FML-mod-information-file/6f62b37cea040daf350dc253eae6326dd9c822c3

// OLD format:
// https://github.com/MinecraftForge/FML/wiki/FML-mod-information-file/5bf6a2d05145ec79387acc0d45c958642fb049fc
ModDetails ReadMCModInfo(const QByteArray& contents)
{
    QJsonParseError json_error;
    const QJsonDocument json_document =
        QJsonDocument::fromJson(contents, &json_error);
    // this is the very old format that had just the array
    if (json_document.isArray())
    {
        return getInfoFromArray(json_document.array());
    }
    else if (json_document.isObject())
    {
        const QJsonObject root_object = json_document.object();
        auto version_value = root_object.value(u"modinfoversion"_s);
        if (version_value.isUndefined())
        {
            version_value = root_object.value(u"modListVersion"_s);
        }

        int version = Json::ensureInteger(version_value, -1);

        // Some mods set the number with "", so it's a String instead
        if (version < 0)
        {
            version = Json::ensureString(version_value, u""_s).toInt();
        }

        if (version != 2)
        {
            qCCritical(lcModParse) << "BAD stuff happened to mod json:";
            qCCritical(lcModParse) << contents;
            return {};
        }
        auto mod_list_value = root_object.value(u"modlist"_s);
        if (mod_list_value.isUndefined())
        {
            mod_list_value = root_object.value(u"modList"_s);
        }
        if (mod_list_value.isArray())
        {
            return getInfoFromArray(mod_list_value.toArray());
        }
    }
    return {};
}

// https://github.com/MinecraftForge/Documentation/blob/5ab4ba6cf9abc0ac4c0abd96ad187461aefd72af/docs/gettingstarted/structuring.md
ModDetails ReadMCModTOML(QByteArrayView contents)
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

    // array defined by [[mods]]
    const auto* mods_array = toml_data["mods"].as_array();
    if (!mods_array)
    {
        qCWarning(lcModParse)
            << "Corrupted mods.toml? Couldn't find [[mods]] array!";
        return {};
    }

    // we only really care about the first element, since multiple mods in one
    // file is not supported by us at the moment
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

    // mandatory properties - always in [[mods]]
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

    // optional properties - can be in the root table or [[mods]]
    QString authors = u""_s;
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

    QString home_url = u""_s;
    if (const auto* home_url_value = toml_data["displayURL"].as_string())
    {
        home_url = QString::fromStdString(home_url_value->get());
    }
    else if (const auto* mod_home_url_value =
                 (*mod_table)["displayURL"].as_string())
    {
        home_url = QString::fromStdString(mod_home_url_value->get());
    }
    // fix up url.
    if (!home_url.isEmpty() && !home_url.startsWith("http://"_L1) &&
        !home_url.startsWith("https://"_L1) &&
        !home_url.startsWith("ftp://"_L1))
    {
        home_url.prepend(u"http://"_s);
    }
    details.homeurl = home_url;

    return details;
}

// https://fabricmc.net/wiki/documentation:fabric_mod_json
ModDetails ReadFabricModInfo(const QByteArray& contents)
{
    QJsonParseError json_error;
    const QJsonDocument json_document =
        QJsonDocument::fromJson(contents, &json_error);
    const QJsonObject object = json_document.object();
    const int schema_version = object.contains(u"schemaVersion"_s)
                                   ? object.value(u"schemaVersion"_s).toInt(0)
                                   : 0;

    ModDetails details;

    details.mod_id = object.value(u"id"_s).toString();
    details.version = object.value(u"version"_s).toString();

    details.name = object.contains(u"name"_s)
                       ? object.value(u"name"_s).toString()
                       : details.mod_id;
    details.description = object.value(u"description"_s).toString();

    if (schema_version >= 1)
    {
        const QJsonArray authors = object.value(u"authors"_s).toArray();
        for (const auto author : authors)
        {
            if (author.isObject())
            {
                details.authors.append(
                    author.toObject().value(u"name"_s).toString());
            }
            else
            {
                details.authors.append(author.toString());
            }
        }

        if (object.contains(u"contact"_s))
        {
            const QJsonObject contact = object.value(u"contact"_s).toObject();

            if (contact.contains(u"homepage"_s))
            {
                details.homeurl = contact.value(u"homepage"_s).toString();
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
    auto object_res = Json::requireObject(json_document, u"quilt.mod.json"_s);
    if (!object_res)
    {
        return Unexpected(std::move(object_res).error());
    }
    const QJsonObject object = std::move(object_res).value();
    const int schema_version =
        Json::ensureInteger(object.value(u"schema_version"_s), 0);

    ModDetails details;

    // https://github.com/QuiltMC/rfcs/blob/be6ba280d785395fefa90a43db48e5bfc1d15eb4/specification/0002-quilt.mod.json.md
    if (schema_version == 1)
    {
        auto mod_info_res = Json::requireObject(
            object.value(u"quilt_loader"_s), u"Quilt mod info"_s);
        if (!mod_info_res)
        {
            return Unexpected(std::move(mod_info_res).error());
        }
        const QJsonObject mod_info = std::move(mod_info_res).value();

        auto mod_id =
            Json::requireString(mod_info.value(u"id"_s), u"Mod ID"_s);
        if (!mod_id)
        {
            return Unexpected(std::move(mod_id).error());
        }
        details.mod_id = std::move(mod_id).value();

        auto version = Json::requireString(mod_info.value(u"version"_s),
                                           u"Mod version"_s);
        if (!version)
        {
            return Unexpected(std::move(version).error());
        }
        details.version = std::move(version).value();

        const QJsonObject mod_metadata =
            Json::ensureObject(mod_info.value(u"metadata"_s));

        details.name = Json::ensureString(mod_metadata.value(u"name"_s),
                                          details.mod_id);
        details.description =
            Json::ensureString(mod_metadata.value(u"description"_s));

        const QJsonObject mod_contributors =
            Json::ensureObject(mod_metadata.value(u"contributors"_s));

        // We don't really care about the role of a contributor here
        details.authors += mod_contributors.keys();

        const QJsonObject mod_contact =
            Json::ensureObject(mod_metadata.value(u"contact"_s));

        if (mod_contact.contains(u"homepage"_s))
        {
            auto homepage =
                Json::requireString(mod_contact.value(u"homepage"_s));
            if (!homepage)
            {
                return Unexpected(std::move(homepage).error());
            }
            details.homeurl = std::move(homepage).value();
        }
    }
    return details;
}

// https://github.com/QuiltMC/rfcs/blob/master/specification/0002-quilt.mod.json.md
ModDetails ReadQuiltModInfo(const QByteArray& contents)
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

ModDetails ReadForgeInfo(const QByteArray& contents)
{
    ModDetails details;
    // Read the data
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

ModDetails ReadLiteModInfo(const QByteArray& contents)
{
    ModDetails details;
    QJsonParseError json_error;
    const QJsonDocument json_document =
        QJsonDocument::fromJson(contents, &json_error);
    const QJsonObject object = json_document.object();
    if (object.contains(u"name"_s))
    {
        details.mod_id = details.name = object.value(u"name"_s).toString();
    }
    if (object.contains(u"version"_s))
    {
        details.version = object.value(u"version"_s).toString(u""_s);
    }
    else
    {
        details.version = object.value(u"revision"_s).toString(u""_s);
    }
    details.mcversion = object.value(u"mcversion"_s).toString();
    const QString author = object.value(u"author"_s).toString();
    if (!author.isEmpty())
    {
        details.authors.append(author);
    }
    details.description = object.value(u"description"_s).toString();
    details.homeurl = object.value(u"url"_s).toString();
    return details;
}

std::optional<QByteArray> takeFile(QHash<QByteArray, QByteArray>& files,
                                   const QByteArray& name)
{
    auto it = files.find(name);
    if (it == files.end())
    {
        return std::nullopt;
    }
    return std::move(it.value());
}

}  // namespace

LocalModParseTask::LocalModParseTask(int token, ResourceType type,
                                     const QFileInfo& file)
    : Task(nullptr), m_token(token), m_type(type), m_modFile(file)
{
}

void LocalModParseTask::processAsZip()
{
    auto files_res = MMCZip::readFiles(
        m_modFile.filePath(),
        {"META-INF/neoforge.mods.toml", "META-INF/mods.toml",
         "META-INF/MANIFEST.MF", "mcmod.info", "quilt.mod.json",
         "fabric.mod.json", "forgeversion.properties"});
    if (!files_res)
    {
        return;
    }
    auto files = std::move(files_res).value();

    auto mods_toml = takeFile(files, "META-INF/neoforge.mods.toml");
    if (!mods_toml)
    {
        mods_toml = takeFile(files, "META-INF/mods.toml");
    }

    if (mods_toml)
    {
        m_result.details = ReadMCModTOML(*mods_toml);

        // to replace ${file.jarVersion} with the actual version, as needed
        if (m_result.details.version == "${file.jarVersion}"_L1)
        {
            if (const auto manifest = takeFile(files, "META-INF/MANIFEST.MF"))
            {
                // quick and dirty line-by-line parser
                constexpr QByteArrayView prefix("Implementation-Version: ");
                QByteArrayView remaining(*manifest);
                QString manifest_version;
                while (!remaining.isEmpty())
                {
                    const qsizetype newline = remaining.indexOf('\n');
                    const QByteArrayView line =
                        newline < 0 ? remaining : remaining.first(newline);
                    remaining =
                        newline < 0 ? QByteArrayView()
                                    : remaining.sliced(newline + 1);
                    if (line.startsWith(prefix))
                    {
                        manifest_version = QString::fromUtf8(
                            line.sliced(prefix.size()).trimmed());
                        break;
                    }
                }

                // some mods use ${projectversion} in their build.gradle,
                // causing this mess to show up in MANIFEST.MF also keep with
                // forge's behavior of setting the version to "NONE" if none is
                // found
                if (manifest_version.contains(
                        "task ':jar' property 'archiveVersion'"_L1) ||
                    manifest_version.isEmpty())
                {
                    manifest_version = u"NONE"_s;
                }

                m_result.details.version = manifest_version;
            }
        }
    }
    else if (const auto mcmod_info = takeFile(files, "mcmod.info"))
    {
        m_result.details = ReadMCModInfo(*mcmod_info);
    }
    else if (const auto quilt_mod_json = takeFile(files, "quilt.mod.json"))
    {
        m_result.details = ReadQuiltModInfo(*quilt_mod_json);
    }
    else if (const auto fabric_mod_json = takeFile(files, "fabric.mod.json"))
    {
        m_result.details = ReadFabricModInfo(*fabric_mod_json);
    }
    else if (const auto forge_version =
                 takeFile(files, "forgeversion.properties"))
    {
        m_result.details = ReadForgeInfo(*forge_version);
    }
}

void LocalModParseTask::processAsFolder()
{
    const QFileInfo mcmod_info(
        FS::pathCombine(m_modFile.filePath(), u"mcmod.info"_s));
    if (mcmod_info.isFile())
    {
        QFile mcmod(mcmod_info.filePath());
        if (!mcmod.open(QIODevice::ReadOnly))
        {
            return;
        }
        const QByteArray data = mcmod.readAll();
        if (data.isEmpty())
        {
            return;
        }
        m_result.details = ReadMCModInfo(data);
    }
}

void LocalModParseTask::processAsLitemod()
{
    if (const auto litemod_json =
            MMCZip::readFile(m_modFile.filePath(), u"litemod.json"_s))
    {
        m_result.details = ReadLiteModInfo(*litemod_json);
    }
}

bool LocalModParseTask::abort()
{
    m_aborted.store(true);
    return true;
}

void LocalModParseTask::executeTask()
{
    if (m_aborted)
    {
        emitAborted();
        return;
    }

    switch (m_type)
    {
        case ResourceType::ZIPFILE:
            processAsZip();
            break;
        case ResourceType::FOLDER:
            processAsFolder();
            break;
        case ResourceType::LITEMOD:
            processAsLitemod();
            break;
        default:
            break;
    }

    if (m_aborted)
    {
        emitAborted();
    }
    else
    {
        emitSucceeded();
    }
}

#include "moc_LocalModParseTask.cpp"
