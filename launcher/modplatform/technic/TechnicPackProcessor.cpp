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
#include <MMCZip.h>
#include <minecraft/MinecraftInstance.h>
#include <minecraft/PackProfile.h>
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
    QString error_message;
    bool processed = false;
    do
    {
        QByteArray data;
        QString fml_minecraft_version;

        if (QFile::exists(modpack_jar))
        {
            auto jar_files_res = MMCZip::readFiles(
                modpack_jar,
                {"version.json", "forgeversion.properties",
                 "fmlversion.properties"});
            if (!jar_files_res)
            {
                error_message = tr("Unable to open \"bin/modpack.jar\" file!");
                break;
            }
            const auto& jar_files = jar_files_res.value();
            if (!jar_files.contains("version.json"))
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
                const auto forge_it = jar_files.constFind("forgeversion.properties");
                if (forge_it != jar_files.constEnd())
                {
                    INIFile ini_file;
                    ini_file.loadFile(forge_it.value());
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
            const auto fml_it = jar_files.constFind("fmlversion.properties");
            if (fml_it != jar_files.constEnd())
            {
                INIFile ini_file;
                ini_file.loadFile(fml_it.value());
                // If not present, this evaluates to a null string
                fml_minecraft_version =
                    ini_file[u"fmlbuild.mcversion"_s].toString();
            }
            data = jar_files.value("version.json");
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

        auto doc_res = Json::requireDocument(data);
        if (!doc_res)
        {
            error_message = tr("Could not understand \"version.json\":\n") +
                            doc_res.error();
            break;
        }
        auto root_res = Json::requireObject(doc_res.value(), u"version.json"_s);
        if (!root_res)
        {
            error_message = tr("Could not understand \"version.json\":\n") +
                            root_res.error();
            break;
        }
        const QJsonObject root = std::move(root_res).value();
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

            if (library_name.startsWith("net.minecraftforge:forge:"_L1) &&
                library_name.contains(u'-'))
            {
                const QStringView name_view(library_name);
                const qsizetype first_colon = name_view.indexOf(u':');
                const qsizetype second_colon =
                    first_colon >= 0 ? name_view.indexOf(u':', first_colon + 1)
                                     : -1;
                const QStringView library_version =
                    second_colon >= 0 ? name_view.sliced(second_colon + 1)
                                      : QStringView();
                const qsizetype first_dash = name_view.indexOf(u'-');
                if (!library_version.startsWith("1.7.10-"_L1))
                {
                    components->setComponentVersion(
                        u"net.minecraftforge"_s,
                        first_dash >= 0
                            ? name_view.sliced(first_dash + 1).toString()
                            : QString());
                }
                else
                {
                    // 1.7.10 versions sometimes look
                    // like 1.7.10-10.13.4.1614-1.7.10, this filters out
                    // the 10.13.4.1614 part
                    const qsizetype second_dash =
                        first_dash >= 0 ? name_view.indexOf(u'-', first_dash + 1)
                                        : -1;
                    const QStringView ver =
                        first_dash < 0
                            ? QStringView()
                            : (second_dash >= 0
                                   ? name_view.sliced(
                                         first_dash + 1,
                                         second_dash - first_dash - 1)
                                   : name_view.sliced(first_dash + 1));
                    components->setComponentVersion(u"net.minecraftforge"_s,
                                                    ver.toString());
                }
            }
            else
            {
                // <Technic library name prefix> -> <our component name>
                static constexpr std::array<
                    std::pair<QLatin1StringView, QLatin1StringView>, 3>
                    loader_map{{
                        {"net.minecraftforge:minecraftforge:"_L1,
                         "net.minecraftforge"_L1},
                        {"net.fabricmc:fabric-loader:"_L1,
                         "net.fabricmc.fabric-loader"_L1},
                        {"org.quiltmc:quilt-loader:"_L1,
                         "org.quiltmc.quilt-loader"_L1},
                    }};
                for (const auto& [prefix, component] : loader_map)
                {
                    if (library_name.startsWith(prefix))
                    {
                        const QStringView name_view(library_name);
                        const qsizetype first_colon = name_view.indexOf(u':');
                        const qsizetype second_colon =
                            first_colon >= 0
                                ? name_view.indexOf(u':', first_colon + 1)
                                : -1;
                        components->setComponentVersion(
                            component,
                            second_colon >= 0
                                ? name_view.sliced(second_colon + 1).toString()
                                : QString());
                        break;
                    }
                }
            }
        }

        processed = true;
    } while (false);

    if (!processed)
    {
        Q_EMIT failed(error_message);
        return;
    }

    components->saveNow();
    Q_EMIT succeeded();
}

#include "moc_TechnicPackProcessor.cpp"
