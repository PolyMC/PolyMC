// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (C) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "MinecraftLaunchBuilder.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHostAddress>
#include <QRegularExpression>
#include <QStandardPaths>

#include <algorithm>
#include <utility>

#include "Application.h"
#include "Commandline.h"
#include "FileSystem.h"
#include "LibraryUtils.h"
#include "Version.h"
#include "icons/IconList.h"
#include "java/JavaUtils.h"
#include "java/JavaVersion.h"
#include "launch/LaunchTask.h"
#include "launch/steps/CheckJava.h"
#include "launch/steps/LaunchCommandStep.h"
#include "launch/steps/LookupServerAddress.h"
#include "launch/steps/SyncLaunchStep.h"
#include "launch/steps/Update.h"
#include "minecraft/AssetsUtils.h"
#include "minecraft/LaunchProfile.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/MinecraftUpdate.h"
#include "minecraft/PackProfile.h"
#include "minecraft/auth/AuthSession.h"
#include "minecraft/launch/AutoJava.h"
#include "minecraft/launch/ConfigureYggdrasilAgent.h"
#include "minecraft/launch/LaunchGameStep.h"
#include "minecraft/launch/MinecraftLaunchSteps.h"
#include "minecraft/launch/MinecraftServerTarget.h"
#include "minecraft/launch/PrintInstanceInfo.h"
#include "minecraft/launch/ScanModFolders.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "net/HttpMetaCache.h"

using namespace Qt::StringLiterals;

namespace
{

QMap<QString, QString> makeProfileVarMapping(const MinecraftInstance& instance,
                                             const LaunchProfile& profile)
{
    QMap<QString, QString> result;

    result[u"profile_name"_s] = instance.name();
    result[u"version_name"_s] = profile.getMinecraftVersion();
    result[u"version_type"_s] = profile.getMinecraftVersionType();

    const QString absolute_root_dir = QDir(instance.gameRoot()).absolutePath();
    result[u"game_directory"_s] = absolute_root_dir;
    const QString absolute_assets_dir = QDir(u"assets/"_s).absolutePath();
    const auto assets = profile.getMinecraftAssets();
    if (assets)
    {
        result[u"game_assets"_s] =
            AssetsUtils::getAssetsDir(assets->id, instance.resourcesDir())
                .absolutePath();
        result[u"assets_index_name"_s] = assets->id;
    }

    // 1.7.3+ assets tokens
    result[u"assets_root"_s] = absolute_assets_dir;

    result[u"library_directory"_s] =
        APPLICATION->metacache()->getBasePath(u"libraries"_s);

#ifdef Q_OS_WIN
    result[u"classpath_separator"_s] = u";"_s;
#else
    result[u"classpath_separator"_s] = u":"_s;
#endif

    return result;
}

QString replaceTokensIn(QStringView text, const QMap<QString, QString>& with)
{
    QString result;
    static const QRegularExpression token_regexp(
        u"\\$\\{(.+)\\}"_s, QRegularExpression::InvertedGreedinessOption);
    QRegularExpressionMatchIterator match_it =
        token_regexp.globalMatchView(text);
    qsizetype last_captured_end = 0;
    while (match_it.hasNext())
    {
        const QRegularExpressionMatch match = match_it.next();
        result.append(text.sliced(last_captured_end,
                                  match.capturedStart() - last_captured_end));
        const QString key = match.captured(1);
        const auto it = with.constFind(key);
        if (it != with.cend())
        {
            result.append(*it);
        }
        last_captured_end = match.capturedEnd();
    }
    result.append(text.sliced(last_captured_end));
    return result;
}

void printLibFile(QStringList& out, const QString& path)
{
    const QFileInfo info(path);
    if (info.exists())
    {
        out << u"  "_s + path;
    }
    else
    {
        out << u"  "_s + path + u" (missing)"_s;
    }
}

bool modFileNameLess(const Mod* first, const Mod* second)
{
    const QString first_name = first->fileinfo().completeBaseName();
    const QString second_name = second->fileinfo().completeBaseName();
    return first_name.localeAwareCompare(second_name) < 0;
}

void printModList(QStringList& out, const QString& label,
                  ResourceFolderModel* model)
{
    if (model && model->size())
    {
        out << u"%1:"_s.arg(label);
        auto mod_list = model->allMods();
        std::sort(mod_list.begin(), mod_list.end(), modFileNameLess);
        for (const auto* mod : std::as_const(mod_list))
        {
            if (mod->type() == ResourceType::FOLDER)
            {
                out << QStringLiteral("  [🖿] ") +
                           mod->fileinfo().completeBaseName() + u" (folder)"_s;
                continue;
            }

            if (mod->enabled())
            {
                out << QStringLiteral("  [✔] ") +
                           mod->fileinfo().completeBaseName();
            }
            else
            {
                out << QStringLiteral("  [✘] ") +
                           mod->fileinfo().completeBaseName() +
                           u" (disabled)"_s;
            }
        }
        out << u""_s;
    }
}

void addToFilter(QMap<QString, QString>& filter, const QString& key,
                 const QString& value)
{
    if (!QStringView(key).trimmed().isEmpty())
    {
        filter[key] = value;
    }
}

QMap<QString, QString> createCensorFilterFromSession(AuthSessionPtr session)
{
    if (!session)
    {
        return {};
    }
    QMap<QString, QString> filter;
    if (session->session != "-"_L1)
    {
        addToFilter(filter, session->session, u"<SESSION ID>"_s);
    }
    if (session->access_token != "offline"_L1)
    {
        addToFilter(filter, session->access_token, u"<ACCESS TOKEN>"_s);
    }
    if (session->client_token.size())
    {
        addToFilter(filter, session->client_token, u"<CLIENT TOKEN>"_s);
    }
    addToFilter(filter, session->uuid, u"<PROFILE ID>"_s);
    return filter;
}

#ifdef Q_OS_LINUX
void appendExistingLibrary(QStringList& preload, const QString& dir,
                           const QString& filename)
{
    const QString full_path = FS::pathCombine(dir, filename);
    if (QFileInfo::exists(full_path))
    {
        preload << full_path;
    }
}
#endif

}  // namespace

namespace MinecraftLaunchBuilder
{

QStringList extraArguments(MinecraftInstance& instance)
{
    auto list = Commandline::splitArgs(
        instance.settings()->get(u"JvmArgs"_s).toString());
    if (instance.hasJarMods())
    {
        list.append({u"-Dfml.ignoreInvalidMinecraftCertificates=true"_s,
                     u"-Dfml.ignorePatchDiscrepancies=true"_s});
    }
    const auto profile = instance.getPackProfile()->getProfile();
    const auto& additional_args = profile->getAddnJvmArguments();
    if (!additional_args.isEmpty())
    {
        const QMap<QString, QString> token_mapping =
            makeProfileVarMapping(instance, *profile);
        for (const QString& item : additional_args)
        {
            list.append(replaceTokensIn(item, token_mapping));
        }
    }
    const auto& agents = profile->getAgents();
    for (const auto& agent : agents)
    {
        QStringList jar;
        QStringList temp1;
        QStringList temp2;
        QStringList temp3;
        agent->library()->getApplicableFiles(instance.runtimeContext(), jar,
                                             temp1, temp2, temp3,
                                             instance.getLocalLibraryPath());
        if (jar.isEmpty())
        {
            continue;
        }
        list.append(
            u"-javaagent:"_s + jar[0] +
            (agent->argument().isEmpty() ? QString()
                                         : QString(u"="_s + agent->argument())));
    }

    {
        struct NativeLibSpec
        {
            QStringView use_key;
            QStringView custom_key;
            QStringView prop_prefix;
            QString detected;
        };
        const auto inst_settings = instance.settings();
        const NativeLibSpec native_libs[] = {
            {u"UseNativeOpenAL", u"CustomOpenALPath",
             u"-Dorg.lwjgl.openal.libname=", APPLICATION->detectedOpenALPath()},
            {u"UseNativeGLFW", u"CustomGLFWPath", u"-Dorg.lwjgl.glfw.libname=",
             APPLICATION->detectedGLFWPath()},
            {u"UseNativeSDL", u"CustomSDLPath", u"-Dorg.lwjgl.sdl.libname=",
             APPLICATION->detectedSDLPath()},
        };
        for (const auto& lib : native_libs)
        {
            if (!inst_settings->get(lib.use_key.toString()).toBool())
            {
                continue;
            }
            QString path =
                inst_settings->get(lib.custom_key.toString()).toString().trimmed();
            if (path.isEmpty())
            {
                path = lib.detected;
            }
            if (!path.isEmpty())
            {
                const QFileInfo info(path);
                if (info.exists())
                {
                    list.append(lib.prop_prefix.toString() +
                                info.absoluteFilePath());
                }
            }
        }
    }

    return list;
}

QStringList javaArguments(MinecraftInstance& instance,
                          const QString& yggdrasilagent)
{
    QStringList args;

    if (!yggdrasilagent.isNull())
    {
        args.append(u"-javaagent:%1"_s.arg(yggdrasilagent));
    }

    // custom args go first. we want to override them if we have our own here.
    args.append(extraArguments(instance));

    // OSX dock icon and name
#ifdef Q_OS_MACOS
    args << u"-Xdock:icon=icon.png"_s;
    args << u"-Xdock:name=\"%1\""_s.arg(instance.windowTitle());
    if (instance.traits().contains(u"FirstThreadOnMacOS"_s))
    {
        args << u"-XstartOnFirstThread"_s;
    }
#endif

    // HACK: Stupid hack for Intel drivers. See:
    // https://mojang.atlassian.net/browse/MCL-767
#ifdef Q_OS_WIN32
    args << u"-XX:HeapDumpPath=MojangTricksIntelDriversForPerformance_javaw.exe_"
            "minecraft.exe.heapdump"_s;
#endif

    // LWJGL2 reads `LWJGL_DISABLE_XRANDR` to disable xrandr and fall back to
    // xf86videomode. Disable it when xrandr is unavailable (e.g. Wayland).
#ifdef Q_OS_LINUX
    if (instance.getPackProfile()->getComponent(u"org.lwjgl"_s) != nullptr &&
        QStandardPaths::findExecutable(u"xrandr"_s).isEmpty())
    {
        args << u"-DLWJGL_DISABLE_XRANDR=true"_s;
    }
#endif

    const auto inst_settings = instance.settings();
    const int min_memory = inst_settings->get(u"MinMemAlloc"_s).toInt();
    const int max_memory = inst_settings->get(u"MaxMemAlloc"_s).toInt();
    if (min_memory < max_memory)
    {
        args << u"-Xms%1m"_s.arg(min_memory);
        args << u"-Xmx%1m"_s.arg(max_memory);
    }
    else
    {
        args << u"-Xms%1m"_s.arg(max_memory);
        args << u"-Xmx%1m"_s.arg(min_memory);
    }

    // No PermGen in newer java.
    const JavaVersion java_version = instance.getJavaVersion();
    if (java_version.requiresPermGen())
    {
        const auto permgen = inst_settings->get(u"PermGen"_s).toInt();
        if (permgen != 64)
        {
            args << u"-XX:PermSize=%1m"_s.arg(permgen);
        }
    }

    args << u"-Duser.language=en"_s;

    // Modern Java 8 runtimes don't support SHA1, which breaks some old modpacks
    // forge also requires ignoreInvalidMinecraftCertificates on older versions,
    // especially e.g. for liteloader
    if (java_version.requiresSecBypass() &&
        inst_settings->get(u"IgnoreJavaSecWarn"_s).toBool())
    {
        const QString properties_path =
            APPLICATION->getPropertiesPath(u"legacy-jar-security.properties"_s);
        args << QStringLiteral("-Djava.security.properties=%1")
                    .arg(properties_path);
        args << u"-Dfml.ignoreInvalidMinecraftCertificates=true"_s;
    }

    return args;
}

QMap<QString, QString> variables(MinecraftInstance& instance)
{
    QMap<QString, QString> out;
    out.insert(u"INST_NAME"_s, instance.name());
    out.insert(u"INST_ID"_s, instance.id());
    out.insert(u"INST_DIR"_s, QDir(instance.instanceRoot()).absolutePath());
    out.insert(u"INST_MC_DIR"_s, QDir(instance.gameRoot()).absolutePath());
    out.insert(u"INST_JAVA"_s, instance.javaPath());
    out.insert(u"INST_JAVA_ARGS"_s, instance.javaArguments().join(u' '));
#ifdef Q_OS_MACOS
    // Pass through Steam overlay library on macOS when launched via Steam
    const QString steam_dyld_insert_libraries =
        qEnvironmentVariable("STEAM_DYLD_INSERT_LIBRARIES");
    if (!steam_dyld_insert_libraries.isEmpty())
    {
        out.insert(u"DYLD_INSERT_LIBRARIES"_s, steam_dyld_insert_libraries);
    }
#endif
    return out;
}

QProcessEnvironment createEnvironment(MinecraftInstance& instance)
{
    QProcessEnvironment env = CleanEnviroment();
    const auto vars = variables(instance);
    for (auto it = vars.cbegin(); it != vars.cend(); ++it)
    {
        env.insert(it.key(), it.value());
    }
    return env;
}

QProcessEnvironment createLaunchEnvironment(MinecraftInstance& instance)
{
    QProcessEnvironment env = createEnvironment(instance);

#ifdef Q_OS_LINUX
    if (instance.settings()->get(u"EnableMangoHud"_s).toBool() &&
        APPLICATION->capabilities() & Application::SupportsMangoHud)
    {
        QStringList preload_list;
        const QString existing_preload = env.value(u"LD_PRELOAD"_s);
        if (!existing_preload.isEmpty())
        {
            preload_list = existing_preload.split(u':', Qt::SkipEmptyParts);
        }

        const QString mangohud_lib = LibraryUtils::findMangoHud();
        if (!mangohud_lib.isEmpty())
        {
            const QString lib_dir = QFileInfo(mangohud_lib).absolutePath();
            appendExistingLibrary(preload_list, lib_dir,
                                  u"libMangoHud_dlsym.so"_s);
            appendExistingLibrary(preload_list, lib_dir,
                                  u"libMangoHud_opengl.so"_s);
            appendExistingLibrary(preload_list, lib_dir,
                                  u"libMangoHud_shim.so"_s);
            preload_list << mangohud_lib;
        }
        else if (!APPLICATION->chosenmango().isEmpty())
        {
            preload_list << APPLICATION->chosenmango();
        }

        env.insert(u"LD_PRELOAD"_s, preload_list.join(u':'));
        env.insert(u"MANGOHUD"_s, u"1"_s);
    }

    if (instance.settings()->get(u"UseDiscreteGpu"_s).toBool())
    {
        // Open Source Drivers
        env.insert(u"DRI_PRIME"_s, u"1"_s);
        // Proprietary Nvidia Drivers
        env.insert(u"__NV_PRIME_RENDER_OFFLOAD"_s, u"1"_s);
        env.insert(u"__VK_LAYER_NV_optimus"_s, u"NVIDIA_only"_s);
        env.insert(u"__GLX_VENDOR_LIBRARY_NAME"_s, u"nvidia"_s);
    }

    if (instance.settings()->get(u"UseZink"_s).toBool())
    {
        env.insert(u"__GLX_VENDOR_LIBRARY_NAME"_s, u"mesa"_s);
        env.insert(u"MESA_LOADER_DRIVER_OVERRIDE"_s, u"zink"_s);
        env.insert(u"GALLIUM_DRIVER"_s, u"zink"_s);
        env.insert(u"LIBGL_KOPPER_DRI2"_s, u"1"_s);
    }
#endif

    return env;
}

QStringList processMinecraftArgs(const MinecraftInstance& instance,
                                 AuthSessionPtr session,
                                 MinecraftServerTargetPtr target)
{
    const auto profile = instance.getPackProfile()->getProfile();
    QString args_pattern = profile->getMinecraftArguments();
    for (const auto& tweaker : profile->getTweakers())
    {
        args_pattern += u" --tweakClass "_s + tweaker;
    }

    if (target && !target->address.isEmpty())
    {
        if (instance.supportsQuickPlay())
        {
            QString host = target->address;
            if (host.contains(u':'))
            {
                host = u'[' + host + u']';
            }
            args_pattern += u" --quickPlayMultiplayer "_s + host + u':' +
                            QString::number(target->port);
        }
        else
        {
            args_pattern += u" --server "_s + target->address;
            args_pattern += u" --port "_s + QString::number(target->port);
        }
    }

    QMap<QString, QString> token_mapping =
        makeProfileVarMapping(instance, *profile);
    if (session)
    {
        token_mapping[u"auth_session"_s] = session->session;
        token_mapping[u"auth_access_token"_s] = session->access_token;
        token_mapping[u"auth_player_name"_s] = session->player_name;
        token_mapping[u"auth_uuid"_s] = session->uuid;
        token_mapping[u"user_properties"_s] = session->serializeUserProperties();
        token_mapping[u"user_type"_s] = session->user_type;
        if (session->demo)
        {
            args_pattern += u" --demo"_s;
        }
    }

    QStringList parts;
    for (const QStringView part :
         QStringView(args_pattern).tokenize(u' ', Qt::SkipEmptyParts))
    {
        parts.append(replaceTokensIn(part, token_mapping));
    }
    return parts;
}

namespace
{
void appendLaunchScriptLine(QString& script, QLatin1StringView key,
                            QStringView value)
{
    QString sanitized;
    sanitized.reserve(value.size());
    for (const QChar ch : value)
    {
        if (ch == u'\r' || ch == u'\n' || ch.isNull())
        {
            sanitized.append(u' ');
        }
        else
        {
            sanitized.append(ch);
        }
    }
    script += key + u' ' + sanitized + u'\n';
}
}  // namespace

QString createLaunchScript(MinecraftInstance& instance, AuthSessionPtr session,
                           MinecraftServerTargetPtr target)
{
    QString launch_script;

    const auto profile = instance.getPackProfile()->getProfile();

    const QString main_class = instance.getMainClass();
    if (!main_class.isEmpty())
    {
        appendLaunchScriptLine(launch_script, "mainClass"_L1, main_class);
    }
    const QString applet_class = profile->getAppletClass();
    if (!applet_class.isEmpty())
    {
        appendLaunchScriptLine(launch_script, "appletClass"_L1, applet_class);
    }

    const bool quick_play = instance.supportsQuickPlay();
    if (!quick_play && target && !target->address.isEmpty())
    {
        appendLaunchScriptLine(launch_script, "serverAddress"_L1,
                               target->address);
        appendLaunchScriptLine(launch_script, "serverPort"_L1,
                               QString::number(target->port));
    }

    // generic minecraft params
    for (const auto& param : processMinecraftArgs(
             instance, session, quick_play ? target : nullptr))
    {
        appendLaunchScriptLine(launch_script, "param"_L1, param);
    }

    // window size, title and state, legacy
    {
        const auto inst_settings = instance.settings();
        QString window_params;
        if (inst_settings->get(u"LaunchMaximized"_s).toBool())
        {
            window_params = u"max"_s;
        }
        else
        {
            window_params =
                u"%1x%2"_s
                    .arg(inst_settings->get(u"MinecraftWinWidth"_s).toInt())
                    .arg(inst_settings->get(u"MinecraftWinHeight"_s).toInt());
        }
        appendLaunchScriptLine(launch_script, "windowTitle"_L1,
                               instance.windowTitle());
        appendLaunchScriptLine(launch_script, "windowParams"_L1, window_params);
    }

    // legacy auth
    if (session)
    {
        appendLaunchScriptLine(launch_script, "userName"_L1,
                               session->player_name);
        appendLaunchScriptLine(launch_script, "sessionId"_L1, session->session);
    }

    // libraries and class path.
    {
        QStringList jars;
        QStringList native_jars;
        profile->getLibraryFiles(instance.runtimeContext(), jars, native_jars,
                                 instance.getLocalLibraryPath(),
                                 instance.binRoot());
        for (const auto& file : std::as_const(jars))
        {
            appendLaunchScriptLine(launch_script, "cp"_L1, file);
        }
        for (const auto& file : std::as_const(native_jars))
        {
            appendLaunchScriptLine(launch_script, "ext"_L1, file);
        }
        appendLaunchScriptLine(launch_script, "natives"_L1,
                               instance.getNativePath());
    }

    for (const auto& trait : profile->getTraits())
    {
        appendLaunchScriptLine(launch_script, "traits"_L1, trait);
    }
    launch_script += u"launcher onesix\n"_s;
    return launch_script;
}

QStringList verboseDescription(MinecraftInstance& instance,
                               MinecraftServerTargetPtr target)
{
    QStringList out;
    out << u"Main Class:"_s << u"  "_s + instance.getMainClass() << u""_s;
    out << u"Native path:"_s << u"  "_s + instance.getNativePath() << u""_s;

    const auto profile = instance.getPackProfile()->getProfile();

    const auto all_traits = instance.traits();
    if (all_traits.size())
    {
        out << u"Traits:"_s;
        for (const auto& trait : all_traits)
        {
            out << u"traits "_s + trait;
        }
        out << u""_s;
    }

    const auto inst_settings = instance.settings();
    const bool native_openal =
        inst_settings->get(u"UseNativeOpenAL"_s).toBool();
    const bool native_glfw = inst_settings->get(u"UseNativeGLFW"_s).toBool();
    const bool native_sdl = inst_settings->get(u"UseNativeSDL"_s).toBool();
    if (native_openal || native_glfw || native_sdl)
    {
        if (native_openal)
        {
            out << u"Using system OpenAL."_s;
        }
        if (native_glfw)
        {
            out << u"Using system GLFW."_s;
        }
        if (native_sdl)
        {
            out << u"Using system SDL."_s;
        }
        out << u""_s;
    }

    // libraries and class path.
    {
        out << u"Libraries:"_s;
        QStringList jars;
        QStringList native_jars;
        profile->getLibraryFiles(instance.runtimeContext(), jars, native_jars,
                                 instance.getLocalLibraryPath(),
                                 instance.binRoot());
        for (const auto& file : std::as_const(jars))
        {
            printLibFile(out, file);
        }
        out << u""_s;
        out << u"Native libraries:"_s;
        for (const auto& file : std::as_const(native_jars))
        {
            printLibFile(out, file);
        }
        out << u""_s;
    }

    printModList(out, u"Mods"_s, instance.loaderModList());
    printModList(out, u"Core Mods"_s, instance.coreModList());

    const auto& jar_mods = profile->getJarMods();
    if (jar_mods.size())
    {
        out << u"Jar Mods:"_s;
        for (const auto& jar_mod : jar_mods)
        {
            const QString display_name =
                jar_mod->displayName(instance.runtimeContext());
            const QString real_name =
                jar_mod->filename(instance.runtimeContext());
            if (display_name != real_name)
            {
                out << u"  "_s + display_name + u" ("_s + real_name + u")"_s;
            }
            else
            {
                out << u"  "_s + real_name;
            }
        }
        out << u""_s;
    }

    const auto params = processMinecraftArgs(instance, nullptr, target);
    out << u"Params:"_s;
    out << u"  "_s + params.join(u' ');
    out << u""_s;

    if (inst_settings->get(u"LaunchMaximized"_s).toBool())
    {
        out << u"Window size: max (if available)"_s;
    }
    else
    {
        const auto width = inst_settings->get(u"MinecraftWinWidth"_s).toInt();
        const auto height = inst_settings->get(u"MinecraftWinHeight"_s).toInt();
        out << u"Window size: "_s + QString::number(width) + u" x "_s +
                   QString::number(height);
    }
    out << u""_s;
    return out;
}

unique_qobject_ptr<LaunchTask> buildLaunchTask(
    MinecraftInstance& instance, AuthSessionPtr session,
    MinecraftServerTargetPtr target, QString& yggdrasilagent)
{
    instance.updateRuntimeContext();
    // a runtime picked for a previous launch may not fit anymore, AutoJava
    // decides again
    instance.setRuntimeJavaPath(QString());

    auto process = LaunchTask::create(instance.shared_from_this());
    auto* process_ptr = process.get();

    if (auto* app = qobject_cast<Application*>(QCoreApplication::instance());
        app && app->icons())
    {
        app->icons()->saveIcon(
            instance.iconKey(),
            FS::pathCombine(instance.gameRoot(), u"icon.png"_s), "PNG");
    }

    // print a header
    process->appendStep(makeUniqueQObjectPtr<SyncLaunchStep>(
        process_ptr,
        QString(u"Minecraft folder is:\n"_s + instance.gameRoot() + u"\n\n"_s),
        MessageLevel::Launcher));

    const auto inst_settings = instance.settings();

    // check launch method
    const QStringList valid_methods = {u"LauncherPart"_s, u"DirectJava"_s};
    QString method = inst_settings->get(u"MCLaunchMethod"_s).toString();
    if (!valid_methods.contains(method))
    {
        process->appendStep(makeUniqueQObjectPtr<SyncLaunchStep>(
            process_ptr,
            QString(u"Selected launch method \""_s + method +
                    u"\" is not valid.\n"_s),
            MessageLevel::Fatal));
        return process;
    }

    // create the .minecraft folder and server-resource-packs (workaround for
    // Minecraft bug MCL-3732)
    process->appendStep(makeUniqueQObjectPtr<SyncLaunchStep>(
        process_ptr, &MinecraftLaunchSteps::createGameFolders));

    if (!target && inst_settings->get(u"JoinServerOnLaunch"_s).toBool())
    {
        const QString full_address =
            inst_settings->get(u"JoinServerOnLaunchAddress"_s).toString();
        target.reset(new MinecraftServerTarget(
            MinecraftServerTarget::parse(full_address)));
    }

    // run pre-launch command if that's needed
    if (!instance.getPreLaunchCommand().isEmpty())
    {
        auto step = makeUniqueQObjectPtr<LaunchCommandStep>(
            process_ptr, LaunchCommandStep::Phase::Pre);
        step->setWorkingDirectory(instance.gameRoot());
        process->appendStep(std::move(step));
    }

    yggdrasilagent = QString();
    if (session && !session->authlib_injector_base_url.isNull())
    {
        const Version instance_version{
            instance.getPackProfile()->getComponentVersion(u"net.minecraft"_s)};
        const auto agent_kind =
            (inst_settings->get(u"UseLoki"_s).toBool() ||
             instance_version.isPreAuthlib())
                ? ConfigureYggdrasilAgent::Kind::Loki
                : ConfigureYggdrasilAgent::Kind::AuthlibInjector;
        process->appendStep(makeUniqueQObjectPtr<ConfigureYggdrasilAgent>(
            process_ptr, agent_kind, session->authlib_injector_base_url,
            &yggdrasilagent));
    }

    // Claim the account only for online non-demo sessions so offline/demo
    // launches don't mark an online profile as in use.
    const bool online =
        session && session->status != AuthSession::PlayableOffline;
    if (online && !session->demo)
    {
        process->setSessionAccountToClaim(session);
        process->appendStep(makeUniqueQObjectPtr<SyncLaunchStep>(
            process_ptr, &MinecraftLaunchSteps::claimAccount,
            &MinecraftLaunchSteps::releaseAccount));
    }

    // Online and demo launches refresh component metadata online (falling back
    // to local cache on network error). Offline launches check cached metadata
    // first and fall back to online only if metadata/dependencies are missing.
    const auto component_mode =
        (online || (session && session->demo))
            ? MinecraftUpdate::ComponentMode::Online
            : MinecraftUpdate::ComponentMode::OfflineWithOnlineFallback;
    process->appendStep(makeUniqueQObjectPtr<Update>(
        process_ptr,
        Task::Ptr(new MinecraftUpdate(
            &instance, MinecraftUpdate::Part::Components, component_mode))));

    if (target && !target->address.isEmpty() && target->port == 25565 &&
        !QHostAddress().setAddress(target->address))
    {
        auto step = makeUniqueQObjectPtr<LookupServerAddress>(process_ptr);
        step->setLookupAddress(target->address);
        step->setOutputAddressPtr(target);
        process->appendStep(std::move(step));
    }

    // pick or download a fitting Java, then check it. Both need the resolved
    // components from the update.
    process->appendStep(makeUniqueQObjectPtr<AutoJava>(process_ptr));
    process->appendStep(makeUniqueQObjectPtr<CheckJava>(process_ptr));

    // Download missing libraries, natives, FML libs, and assets even for
    // offline and demo launches. Cached eternal libraries and intact local
    // assets are skipped without network requests.
    process->appendStep(makeUniqueQObjectPtr<Update>(
        process_ptr, Task::Ptr(new MinecraftUpdate(
                         &instance, MinecraftUpdate::Part::Files))));

    // if there are any jar mods
    process->appendStep(makeUniqueQObjectPtr<SyncLaunchStep>(
        process_ptr, &MinecraftLaunchSteps::modMinecraftJar,
        &MinecraftLaunchSteps::finalizeModMinecraftJar));

    // Scan mods folders for mods
    process->appendStep(makeUniqueQObjectPtr<ScanModFolders>(process_ptr));

    // print some instance info here...
    process->appendStep(
        makeUniqueQObjectPtr<PrintInstanceInfo>(process_ptr, target));

    // extract native jars if needed
    process->appendStep(makeUniqueQObjectPtr<SyncLaunchStep>(
        process_ptr, &MinecraftLaunchSteps::extractNatives,
        &MinecraftLaunchSteps::finalizeExtractNatives));

    // reconstruct assets if needed
    process->appendStep(makeUniqueQObjectPtr<SyncLaunchStep>(
        process_ptr, &MinecraftLaunchSteps::reconstructAssets));

    // verify that minimum Java requirements are met
    process->appendStep(makeUniqueQObjectPtr<SyncLaunchStep>(
        process_ptr, &MinecraftLaunchSteps::verifyJavaInstall));

    // actually launch the game
    method = inst_settings->get(u"MCLaunchMethod"_s).toString();
    if (method == "LauncherPart"_L1 || method == "DirectJava"_L1)
    {
        const auto mode = method == "LauncherPart"_L1
                              ? LaunchGameStep::Mode::LauncherPart
                              : LaunchGameStep::Mode::DirectJava;
        auto step = makeUniqueQObjectPtr<LaunchGameStep>(process_ptr, mode);
        step->setWorkingDirectory(instance.gameRoot());
        step->setAuthSession(session);
        step->setServerToJoin(target);
        process->appendStep(std::move(step));
    }

    // run post-exit command if that's needed
    if (!instance.getPostExitCommand().isEmpty())
    {
        auto step = makeUniqueQObjectPtr<LaunchCommandStep>(
            process_ptr, LaunchCommandStep::Phase::Post);
        step->setWorkingDirectory(instance.gameRoot());
        process->appendStep(std::move(step));
    }
    process->setCensorFilter(createCensorFilterFromSession(session));
    if (inst_settings->get(u"QuitAfterGameStop"_s).toBool())
    {
        process->appendStep(makeUniqueQObjectPtr<SyncLaunchStep>(
            process_ptr, &MinecraftLaunchSteps::quitAfterGameStop));
    }
    return process;
}

}  // namespace MinecraftLaunchBuilder
