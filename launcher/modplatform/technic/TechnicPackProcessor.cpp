/* Copyright 2020-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "TechnicPackProcessor.h"

#include <FileSystem.h>
#include <Json.h>
#include <minecraft/MinecraftInstance.h>
#include <minecraft/PackProfile.h>
#include <quazip/quazip.h>
#include <quazip/quazipdir.h>
#include <quazip/quazipfile.h>
#include <settings/INIFile.h>
#include <settings/INISettingsObject.h>

#include <QByteArray>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

#include <array>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

void Technic::TechnicPackProcessor::run(SettingsObjectPtr global,
                                        const QString& name,
                                        const QString& icon,
                                        const QString& staging,
                                        const QString& version,
                                        bool /*solder*/)
{
    const QString minecraft_path = FS::pathCombine(staging, u".minecraft"_s);
    const QString config_path = FS::pathCombine(staging, u"instance.cfg"_s);
    const auto instance_settings =
        std::make_shared<INISettingsObject>(config_path);
    MinecraftInstance instance(std::move(global), instance_settings, staging);

    instance.setName(name);

    if (icon != "default"_L1)
    {
        instance.setIconKey(icon);
    }

    auto components = instance.getPackProfile();
    components->buildingFromScratch();

    const QString modpack_jar =
        FS::pathCombine(minecraft_path, u"bin"_s, u"modpack.jar"_s);
    const QString version_json =
        FS::pathCombine(minecraft_path, u"bin"_s, u"version.json"_s);
    QuaZip zip_file(modpack_jar);
    QString error_message;
    bool processed = false;
    do
    {
        QByteArray data;
        QString fml_minecraft_version;

        if (QFile::exists(modpack_jar))
        {
            if (!zip_file.open(QuaZip::mdUnzip))
            {
                error_message = tr("Unable to open \"bin/modpack.jar\" file!");
                break;
            }
            const QuaZipDir zip_file_root(&zip_file, u"/"_s);
            if (!zip_file_root.exists(u"/version.json"_s))
            {
                if (version.isEmpty())
                {
                    error_message =
                        tr("Could not find \"version.json\" inside "
                           "\"bin/modpack.jar\", but Minecraft version is "
                           "unknown");
                    break;
                }
                components->setComponentVersion(u"net.minecraft"_s, version,
                                                true);
                components->installJarMods({modpack_jar});

                // Forge for 1.4.7 and for 1.5.2 require extra libraries.
                // Figure out the forge version and add it as a component
                // (the code still comes from the jar mod installed above)
                if (zip_file_root.exists(u"/forgeversion.properties"_s))
                {
                    zip_file.setCurrentFile(u"forgeversion.properties"_s,
                                            QuaZip::csSensitive);
                    QuaZipFile file(&zip_file);
                    if (!file.open(QIODevice::ReadOnly))
                    {
                        // Really shouldn't happen, but error handling shall not
                        // be forgotten
                        error_message =
                            tr("Unable to open \"forgeversion.properties\"");
                        break;
                    }
                    const QByteArray forge_version_data = file.readAll();
                    file.close();
                    INIFile ini_file;
                    ini_file.loadFile(forge_version_data);
                    const QString major =
                        ini_file[u"forge.major.number"_s].toString();
                    const QString minor =
                        ini_file[u"forge.minor.number"_s].toString();
                    const QString revision =
                        ini_file[u"forge.revision.number"_s].toString();
                    const QString build =
                        ini_file[u"forge.build.number"_s].toString();

                    if (major.isEmpty() || minor.isEmpty() ||
                        revision.isEmpty() || build.isEmpty())
                    {
                        error_message =
                            tr("Invalid \"forgeversion.properties\"!");
                        break;
                    }

                    components->setComponentVersion(
                        u"net.minecraftforge"_s,
                        major + u'.' + minor + u'.' + revision + u'.' + build);
                }

                processed = true;
                break;
            }
            if (zip_file_root.exists(u"/fmlversion.properties"_s))
            {
                zip_file.setCurrentFile(u"fmlversion.properties"_s);
                QuaZipFile file(&zip_file);
                if (!file.open(QIODevice::ReadOnly))
                {
                    error_message =
                        tr("Unable to open \"fmlversion.properties\"!");
                    break;
                }
                const QByteArray fml_version_data = file.readAll();
                file.close();
                INIFile ini_file;
                ini_file.loadFile(fml_version_data);
                // If not present, this evaluates to a null string
                fml_minecraft_version =
                    ini_file[u"fmlbuild.mcversion"_s].toString();
            }
            zip_file.setCurrentFile(u"version.json"_s, QuaZip::csSensitive);
            QuaZipFile file(&zip_file);
            if (!file.open(QIODevice::ReadOnly))
            {
                error_message = tr("Unable to open \"version.json\"!");
                break;
            }
            data = file.readAll();
            file.close();
        }
        else if (QFile::exists(version_json))
        {
            QFile file(version_json);
            if (!file.open(QIODevice::ReadOnly))
            {
                error_message = tr("Unable to open \"version.json\"!");
                break;
            }
            data = file.readAll();
            file.close();
        }
        else
        {
            // This is the "Vanilla" modpack, excluded by the search code
            error_message = tr("Unable to find a \"version.json\"!");
            break;
        }

        try
        {
            const QJsonDocument doc = Json::requireDocument(data);
            const QJsonObject root =
                Json::requireObject(doc, u"version.json"_s);
            QString json_minecraft_version =
                Json::ensureString(root, "inheritsFrom");
            if (json_minecraft_version.isEmpty())
            {
                if (fml_minecraft_version.isEmpty())
                {
                    error_message = tr(
                        "Could not understand \"version.json\":\ninheritsFrom "
                        "is missing");
                    break;
                }
                json_minecraft_version = fml_minecraft_version;
            }
            components->setComponentVersion(u"net.minecraft"_s,
                                            json_minecraft_version, true);
            const auto libraries = Json::ensureArray(root, "libraries", {});
            for (const auto library : libraries)
            {
                if (!library.isObject())
                {
                    continue;
                }

                const QJsonObject library_object = Json::ensureObject(library);
                const QString library_name =
                    Json::ensureString(library_object, "name");

                if (library_name.startsWith(u"net.minecraftforge:forge:"_s) &&
                    library_name.contains(u'-'))
                {
                    const QString library_version =
                        library_name.section(u':', 2);
                    if (!library_version.startsWith(u"1.7.10-"_s))
                    {
                        components->setComponentVersion(
                            u"net.minecraftforge"_s,
                            library_name.section(u'-', 1));
                    }
                    else
                    {
                        // 1.7.10 versions sometimes look
                        // like 1.7.10-10.13.4.1614-1.7.10, this filters out
                        // the 10.13.4.1614 part
                        components->setComponentVersion(
                            u"net.minecraftforge"_s,
                            library_name.section(u'-', 1, 1));
                    }
                }
                else
                {
                    // <Technic library name prefix> -> <our component name>
                    static const std::array<
                        std::pair<QLatin1String, QLatin1String>, 3>
                        loader_map{{
                            {QLatin1String(
                                 "net.minecraftforge:minecraftforge:"),
                             QLatin1String("net.minecraftforge")},
                            {QLatin1String("net.fabricmc:fabric-loader:"),
                             QLatin1String("net.fabricmc.fabric-loader")},
                            {QLatin1String("org.quiltmc:quilt-loader:"),
                             QLatin1String("org.quiltmc.quilt-loader")},
                        }};
                    for (const auto& [prefix, component] : loader_map)
                    {
                        if (library_name.startsWith(prefix))
                        {
                            components->setComponentVersion(
                                component, library_name.section(u':', 2));
                            break;
                        }
                    }
                }
            }
        }
        catch (const JSONValidationError& e)
        {
            error_message =
                tr("Could not understand \"version.json\":\n") + e.cause();
            break;
        }

        processed = true;
    } while (false);

    zip_file.close();

    if (!processed)
    {
        Q_EMIT failed(error_message);
        return;
    }

    components->saveNow();
    Q_EMIT succeeded();
}

#include "moc_TechnicPackProcessor.cpp"
