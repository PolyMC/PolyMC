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

void Technic::TechnicPackProcessor::run(SettingsObjectPtr globalSettings,
                                        const QString& instName,
                                        const QString& instIcon,
                                        const QString& stagingPath,
                                        const QString& minecraftVersion,
                                        const bool /*isSolder*/)
{
    QString minecraftPath = FS::pathCombine(stagingPath, u".minecraft"_s);
    QString configPath = FS::pathCombine(stagingPath, u"instance.cfg"_s);
    auto instanceSettings = std::make_shared<INISettingsObject>(configPath);
    MinecraftInstance instance(globalSettings, instanceSettings, stagingPath);

    instance.setName(instName);

    if (instIcon != "default"_L1)
    {
        instance.setIconKey(instIcon);
    }

    auto components = instance.getPackProfile();
    components->buildingFromScratch();

    QByteArray data;

    QString modpackJar = FS::pathCombine(minecraftPath, u"bin"_s, u"modpack.jar"_s);
    QString versionJson = FS::pathCombine(minecraftPath, u"bin"_s, u"version.json"_s);
    QString fmlMinecraftVersion;
    QuaZip zipFile(modpackJar);
    QString error_message;
    bool processed = false;
    do
    {
        if (QFile::exists(modpackJar))
        {
            if (!zipFile.open(QuaZip::mdUnzip))
            {
                error_message = tr("Unable to open \"bin/modpack.jar\" file!");
                break;
            }
            QuaZipDir zipFileRoot(&zipFile, u"/"_s);
            if (!zipFileRoot.exists(u"/version.json"_s))
            {
                if (minecraftVersion.isEmpty())
                {
                    error_message =
                        tr("Could not find \"version.json\" inside "
                           "\"bin/modpack.jar\", but Minecraft version is "
                           "unknown");
                    break;
                }
                components->setComponentVersion(u"net.minecraft"_s,
                                                minecraftVersion, true);
                components->installJarMods({modpackJar});

                // Forge for 1.4.7 and for 1.5.2 require extra libraries.
                // Figure out the forge version and add it as a component
                // (the code still comes from the jar mod installed above)
                if (zipFileRoot.exists(u"/forgeversion.properties"_s))
                {
                    zipFile.setCurrentFile(u"forgeversion.properties"_s,
                                           QuaZip::csSensitive);
                    QuaZipFile file(&zipFile);
                    if (!file.open(QIODevice::ReadOnly))
                    {
                        // Really shouldn't happen, but error handling shall not
                        // be forgotten
                        error_message =
                            tr("Unable to open \"forgeversion.properties\"");
                        break;
                    }
                    QByteArray forgeVersionData = file.readAll();
                    file.close();
                    INIFile iniFile;
                    iniFile.loadFile(forgeVersionData);
                    QString major, minor, revision, build;
                    major = iniFile[u"forge.major.number"_s].toString();
                    minor = iniFile[u"forge.minor.number"_s].toString();
                    revision = iniFile[u"forge.revision.number"_s].toString();
                    build = iniFile[u"forge.build.number"_s].toString();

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
            if (zipFileRoot.exists(u"/fmlversion.properties"_s))
            {
                zipFile.setCurrentFile(u"fmlversion.properties"_s);
                QuaZipFile file(&zipFile);
                if (!file.open(QIODevice::ReadOnly))
                {
                    error_message =
                        tr("Unable to open \"fmlversion.properties\"!");
                    break;
                }
                QByteArray fmlVersionData = file.readAll();
                file.close();
                INIFile iniFile;
                iniFile.loadFile(fmlVersionData);
                // If not present, this evaluates to a null string
                fmlMinecraftVersion = iniFile[u"fmlbuild.mcversion"_s].toString();
            }
            zipFile.setCurrentFile(u"version.json"_s, QuaZip::csSensitive);
            QuaZipFile file(&zipFile);
            if (!file.open(QIODevice::ReadOnly))
            {
                error_message = tr("Unable to open \"version.json\"!");
                break;
            }
            data = file.readAll();
            file.close();
        }
        else if (QFile::exists(versionJson))
        {
            QFile file(versionJson);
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
            QJsonDocument doc = Json::requireDocument(data);
            QJsonObject root = Json::requireObject(doc, u"version.json"_s);
            QString jsonMinecraftVersion =
                Json::ensureString(root, "inheritsFrom");
            if (jsonMinecraftVersion.isEmpty())
            {
                if (fmlMinecraftVersion.isEmpty())
                {
                    error_message = tr(
                        "Could not understand \"version.json\":\ninheritsFrom "
                        "is missing");
                    break;
                }
                jsonMinecraftVersion = fmlMinecraftVersion;
            }
            components->setComponentVersion(u"net.minecraft"_s,
                                            jsonMinecraftVersion, true);
            for (auto library : Json::ensureArray(root, "libraries", {}))
            {
                if (!library.isObject())
                {
                    continue;
                }

                auto libraryObject = Json::ensureObject(library);
                auto libraryName = Json::ensureString(libraryObject, "name");

                if (libraryName.startsWith(u"net.minecraftforge:forge:"_s) &&
                    libraryName.contains(u'-'))
                {
                    QString libraryVersion = libraryName.section(u':', 2);
                    if (!libraryVersion.startsWith(u"1.7.10-"_s))
                    {
                        components->setComponentVersion(
                            u"net.minecraftforge"_s, libraryName.section(u'-', 1));
                    }
                    else
                    {
                        // 1.7.10 versions sometimes look
                        // like 1.7.10-10.13.4.1614-1.7.10, this filters out
                        // the 10.13.4.1614 part
                        components->setComponentVersion(
                            u"net.minecraftforge"_s,
                            libraryName.section(u'-', 1, 1));
                    }
                }
                else
                {
                    // <Technic library name prefix> -> <our component name>
                    static const std::array<
                        std::pair<QLatin1String, QLatin1String>, 3>
                        loaderMap{{
                            {QLatin1String(
                                 "net.minecraftforge:minecraftforge:"),
                             QLatin1String("net.minecraftforge")},
                            {QLatin1String("net.fabricmc:fabric-loader:"),
                             QLatin1String("net.fabricmc.fabric-loader")},
                            {QLatin1String("org.quiltmc:quilt-loader:"),
                             QLatin1String("org.quiltmc.quilt-loader")},
                        }};
                    for (const auto& [prefix, component] : loaderMap)
                    {
                        if (libraryName.startsWith(prefix))
                        {
                            components->setComponentVersion(
                                component, libraryName.section(u':', 2));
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
    } while (0);

    zipFile.close();

    if (!processed)
    {
        Q_EMIT failed(error_message);
        return;
    }

    components->saveNow();
    Q_EMIT succeeded();
}

#include "moc_TechnicPackProcessor.cpp"
