#include "LocalModParseTask.h"
#include "Logging.h"

#include <quazip/quazip.h>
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

ModDetails getInfoFromArray(QJsonArray arr)
{
    if (!arr.at(0).isObject())
    {
        return {};
    }
    ModDetails details;
    auto firstObj = arr.at(0).toObject();
    details.mod_id = firstObj.value(u"modid"_s).toString();
    auto name = firstObj.value(u"name"_s).toString();
    // NOTE: ignore stupid example mods copies where the author didn't even
    // bother to change the name
    if (name != "Example Mod"_L1)
    {
        details.name = name;
    }
    details.version = firstObj.value(u"version"_s).toString();
    auto homeurl = firstObj.value(u"url"_s).toString().trimmed();
    if (!homeurl.isEmpty())
    {
        // fix up url.
        if (!homeurl.startsWith(u"http://"_s) && !homeurl.startsWith(u"https://"_s) &&
            !homeurl.startsWith(u"ftp://"_s))
        {
            homeurl.prepend(u"http://"_s);
        }
    }
    details.homeurl = homeurl;
    details.description = firstObj.value(u"description"_s).toString();
    QJsonArray authors = firstObj.value(u"authorList"_s).toArray();
    if (authors.size() == 0)
    {
        // FIXME: what is the format of this? is there any?
        authors = firstObj.value(u"authors"_s).toArray();
    }

    for (auto author : std::as_const(authors))
    {
        details.authors.append(author.toString());
    }
    return details;
}

// NEW format
// https://github.com/MinecraftForge/FML/wiki/FML-mod-information-file/6f62b37cea040daf350dc253eae6326dd9c822c3

// OLD format:
// https://github.com/MinecraftForge/FML/wiki/FML-mod-information-file/5bf6a2d05145ec79387acc0d45c958642fb049fc
ModDetails ReadMCModInfo(QByteArray contents)
{
    QJsonParseError jsonError;
    QJsonDocument jsonDoc = QJsonDocument::fromJson(contents, &jsonError);
    // this is the very old format that had just the array
    if (jsonDoc.isArray())
    {
        return getInfoFromArray(jsonDoc.array());
    }
    else if (jsonDoc.isObject())
    {
        auto val = jsonDoc.object().value(u"modinfoversion"_s);
        if (val.isUndefined())
        {
            val = jsonDoc.object().value(u"modListVersion"_s);
        }

        int version = Json::ensureInteger(val, -1);

        // Some mods set the number with "", so it's a String instead
        if (version < 0)
        {
            version = Json::ensureString(val, u""_s).toInt();
        }

        if (version != 2)
        {
            qCCritical(lcModParse) << "BAD stuff happened to mod json:";
            qCCritical(lcModParse) << contents;
            return {};
        }
        auto arrVal = jsonDoc.object().value(u"modlist"_s);
        if (arrVal.isUndefined())
        {
            arrVal = jsonDoc.object().value(u"modList"_s);
        }
        if (arrVal.isArray())
        {
            return getInfoFromArray(arrVal.toArray());
        }
    }
    return {};
}

// https://github.com/MinecraftForge/Documentation/blob/5ab4ba6cf9abc0ac4c0abd96ad187461aefd72af/docs/gettingstarted/structuring.md
ModDetails ReadMCModTOML(QByteArray contents)
{
    ModDetails details;

    toml::table tomlData;
#if TOML_EXCEPTIONS
    try
    {
        tomlData = toml::parse(contents.toStdString());
    }
    catch (const toml::parse_error&)
    {
        return {};
    }
#else
    toml::parse_result tomlParseResult = toml::parse(contents.toStdString());
    if (!tomlParseResult)
    {
        return {};
    }
    tomlData = std::move(tomlParseResult).table();
#endif

    // array defined by [[mods]]
    auto tomlModsArr = tomlData["mods"].as_array();
    if (!tomlModsArr)
    {
        qCWarning(lcModParse) << "Corrupted mods.toml? Couldn't find [[mods]] array!";
        return {};
    }

    // we only really care about the first element, since multiple mods in one
    // file is not supported by us at the moment
    auto tomlModsTable0 = tomlModsArr->get(0);
    if (!tomlModsTable0)
    {
        qCWarning(lcModParse) << "Corrupted mods.toml? [[mods]] didn't have an element at "
                      "index 0!";
        return {};
    }
    auto modsTable = tomlModsTable0->as_table();
    if (!modsTable)
    {
        qCWarning(lcModParse) << "Corrupted mods.toml? [[mods]] was not a table!";
        return {};
    }

    // mandatory properties - always in [[mods]]
    if (auto modIdDatum = (*modsTable)["modId"].as_string())
    {
        details.mod_id = QString::fromStdString(modIdDatum->get());
    }
    if (auto versionDatum = (*modsTable)["version"].as_string())
    {
        details.version = QString::fromStdString(versionDatum->get());
    }
    if (auto displayNameDatum = (*modsTable)["displayName"].as_string())
    {
        details.name = QString::fromStdString(displayNameDatum->get());
    }
    if (auto descriptionDatum = (*modsTable)["description"].as_string())
    {
        details.description = QString::fromStdString(descriptionDatum->get());
    }

    // optional properties - can be in the root table or [[mods]]
    QString authors = u""_s;
    if (auto authorsDatum = tomlData["authors"].as_string())
    {
        authors = QString::fromStdString(authorsDatum->get());
    }
    else if (auto modsAuthorsDatum = (*modsTable)["authors"].as_string())
    {
        authors = QString::fromStdString(modsAuthorsDatum->get());
    }
    if (!authors.isEmpty())
    {
        details.authors.append(authors);
    }

    QString homeurl = u""_s;
    if (auto homeurlDatum = tomlData["displayURL"].as_string())
    {
        homeurl = QString::fromStdString(homeurlDatum->get());
    }
    else if (auto modsHomeurlDatum = (*modsTable)["displayURL"].as_string())
    {
        homeurl = QString::fromStdString(modsHomeurlDatum->get());
    }
    // fix up url.
    if (!homeurl.isEmpty() && !homeurl.startsWith(u"http://"_s) &&
        !homeurl.startsWith(u"https://"_s) && !homeurl.startsWith(u"ftp://"_s))
    {
        homeurl.prepend(u"http://"_s);
    }
    details.homeurl = homeurl;

    return details;
}

// https://fabricmc.net/wiki/documentation:fabric_mod_json
ModDetails ReadFabricModInfo(QByteArray contents)
{
    QJsonParseError jsonError;
    QJsonDocument jsonDoc = QJsonDocument::fromJson(contents, &jsonError);
    auto object = jsonDoc.object();
    auto schemaVersion = object.contains(u"schemaVersion"_s)
                             ? object.value(u"schemaVersion"_s).toInt(0)
                             : 0;

    ModDetails details;

    details.mod_id = object.value(u"id"_s).toString();
    details.version = object.value(u"version"_s).toString();

    details.name = object.contains(u"name"_s) ? object.value(u"name"_s).toString()
                                           : details.mod_id;
    details.description = object.value(u"description"_s).toString();

    if (schemaVersion >= 1)
    {
        QJsonArray authors = object.value(u"authors"_s).toArray();
        for (auto author : std::as_const(authors))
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
            QJsonObject contact = object.value(u"contact"_s).toObject();

            if (contact.contains(u"homepage"_s))
            {
                details.homeurl = contact.value(u"homepage"_s).toString();
            }
        }
    }
    return details;
}

// https://github.com/QuiltMC/rfcs/blob/master/specification/0002-quilt.mod.json.md
ModDetails ReadQuiltModInfo(QByteArray contents)
{
    // This runs on a thread pool thread, an exception escaping from here would
    // terminate the launcher
    try
    {
        QJsonParseError jsonError;
        QJsonDocument jsonDoc = QJsonDocument::fromJson(contents, &jsonError);
        auto object = Json::requireObject(jsonDoc, u"quilt.mod.json"_s);
        auto schemaVersion =
            Json::ensureInteger(object.value(u"schema_version"_s), 0);

        ModDetails details;

        // https://github.com/QuiltMC/rfcs/blob/be6ba280d785395fefa90a43db48e5bfc1d15eb4/specification/0002-quilt.mod.json.md
        if (schemaVersion == 1)
        {
            auto modInfo = Json::requireObject(object.value(u"quilt_loader"_s),
                                               u"Quilt mod info"_s);

            details.mod_id = Json::requireString(modInfo.value(u"id"_s), u"Mod ID"_s);
            details.version =
                Json::requireString(modInfo.value(u"version"_s), u"Mod version"_s);

            auto modMetadata = Json::ensureObject(modInfo.value(u"metadata"_s));

            details.name =
                Json::ensureString(modMetadata.value(u"name"_s), details.mod_id);
            details.description =
                Json::ensureString(modMetadata.value(u"description"_s));

            auto modContributors =
                Json::ensureObject(modMetadata.value(u"contributors"_s));

            // We don't really care about the role of a contributor here
            details.authors += modContributors.keys();

            auto modContact = Json::ensureObject(modMetadata.value(u"contact"_s));

            if (modContact.contains(u"homepage"_s))
            {
                details.homeurl =
                    Json::requireString(modContact.value(u"homepage"_s));
            }
        }
        return details;
    }
    catch (const Json::JsonException& e)
    {
        qCWarning(lcModParse) << "Failed to read quilt.mod.json:" << e.cause();
        return {};
    }
}

ModDetails ReadForgeInfo(QByteArray contents)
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

    QString major = ini.get(u"forge.major.number"_s, u"0"_s).toString();
    QString minor = ini.get(u"forge.minor.number"_s, u"0"_s).toString();
    QString revision = ini.get(u"forge.revision.number"_s, u"0"_s).toString();
    QString build = ini.get(u"forge.build.number"_s, u"0"_s).toString();

    details.version = major + u"."_s + minor + u"."_s + revision + u"."_s + build;
    return details;
}

ModDetails ReadLiteModInfo(QByteArray contents)
{
    ModDetails details;
    QJsonParseError jsonError;
    QJsonDocument jsonDoc = QJsonDocument::fromJson(contents, &jsonError);
    auto object = jsonDoc.object();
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
    auto author = object.value(u"author"_s).toString();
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
                                     const QFileInfo& modFile)
    : Task(nullptr),
      m_token(token),
      m_type(type),
      m_modFile(modFile),
      m_result(new Result())
{
}

void LocalModParseTask::processAsZip()
{
    QuaZip zip(m_modFile.filePath());
    if (!zip.open(QuaZip::mdUnzip))
    {
        return;
    }

    auto files = MMCZip::readFiles(
        &zip, {"META-INF/neoforge.mods.toml", "META-INF/mods.toml",
               "META-INF/MANIFEST.MF", "mcmod.info", "quilt.mod.json",
               "fabric.mod.json", "forgeversion.properties"});

    auto modsToml = takeFile(files, "META-INF/neoforge.mods.toml");
    if (!modsToml)
    {
        modsToml = takeFile(files, "META-INF/mods.toml");
    }

    if (modsToml)
    {
        m_result->details = ReadMCModTOML(std::move(*modsToml));

        // to replace ${file.jarVersion} with the actual version, as needed
        if (m_result->details.version == "${file.jarVersion}"_L1)
        {
            if (auto manifest = takeFile(files, "META-INF/MANIFEST.MF"))
            {
                // quick and dirty line-by-line parser
                static constexpr char prefix[] = "Implementation-Version: ";
                auto manifestLines = manifest->split('\n');
                QString manifestVersion;
                for (const auto& line : std::as_const(manifestLines))
                {
                    if (line.startsWith(prefix))
                    {
                        manifestVersion =
                            QString::fromUtf8(line.mid(sizeof(prefix) - 1))
                                .trimmed();
                        break;
                    }
                }

                // some mods use ${projectversion} in their build.gradle,
                // causing this mess to show up in MANIFEST.MF also keep with
                // forge's behavior of setting the version to "NONE" if none is
                // found
                if (manifestVersion.contains(
                        u"task ':jar' property 'archiveVersion'"_s) ||
                    manifestVersion == ""_L1)
                {
                    manifestVersion = u"NONE"_s;
                }

                m_result->details.version = manifestVersion;
            }
        }
    }
    else if (auto mcmodInfo = takeFile(files, "mcmod.info"))
    {
        m_result->details = ReadMCModInfo(std::move(*mcmodInfo));
    }
    else if (auto quiltModJson = takeFile(files, "quilt.mod.json"))
    {
        m_result->details = ReadQuiltModInfo(std::move(*quiltModJson));
    }
    else if (auto fabricModJson = takeFile(files, "fabric.mod.json"))
    {
        m_result->details = ReadFabricModInfo(std::move(*fabricModJson));
    }
    else if (auto forgeVersion = takeFile(files, "forgeversion.properties"))
    {
        m_result->details = ReadForgeInfo(std::move(*forgeVersion));
    }

    zip.close();
}

void LocalModParseTask::processAsFolder()
{
    QFileInfo mcmod_info(FS::pathCombine(m_modFile.filePath(), u"mcmod.info"_s));
    if (mcmod_info.isFile())
    {
        QFile mcmod(mcmod_info.filePath());
        if (!mcmod.open(QIODevice::ReadOnly))
        {
            return;
        }
        auto data = mcmod.readAll();
        if (data.isEmpty())
        {
            return;
        }
        m_result->details = ReadMCModInfo(data);
    }
}

void LocalModParseTask::processAsLitemod()
{
    QuaZip zip(m_modFile.filePath());
    if (!zip.open(QuaZip::mdUnzip))
    {
        return;
    }

    if (auto litemodJson = MMCZip::readFile(&zip, u"litemod.json"_s))
    {
        m_result->details = ReadLiteModInfo(std::move(*litemodJson));
    }

    zip.close();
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
