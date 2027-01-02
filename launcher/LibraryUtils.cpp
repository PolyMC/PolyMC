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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Prism Launcher - Minecraft Launcher
 *      Copyright (C) 2022 Jan Drögehoff <sentrycraft123@gmail.com>
 */

#include "LibraryUtils.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QStringList>
#include <QSysInfo>
#include <QtGlobal>

#include "BuildConfig.h"
#include "FileSystem.h"
#include "Json.h"
#include "Logging.h"

#if defined(__GLIBC__) || defined(__FreeBSD__) || defined(Q_OS_LINUX)
#include <dlfcn.h>
#endif
#if defined(__GLIBC__) || defined(__FreeBSD__)
#include <limits.h>
#endif
#ifdef Q_OS_LINUX
#include "gamemode_client.h"
#endif

using namespace Qt::StringLiterals;

namespace LibraryUtils
{

NativeLibraries detectNativeLibraries()
{
    NativeLibraries libs;
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    libs.glfw = find(QString::fromUtf8(BuildConfig.GLFW_LIBRARY_NAME));
    libs.openal = find(QString::fromUtf8(BuildConfig.OPENAL_LIBRARY_NAME));
    libs.sdl = find(QString::fromUtf8(BuildConfig.SDL_LIBRARY_NAME));
    qCDebug(lcLauncher) << "Detected native libraries:" << libs.glfw
                        << libs.openal << libs.sdl;
#endif
    return libs;
}

bool isGameModeAvailable()
{
#ifdef Q_OS_LINUX
    return gamemode_query_status() >= 0;
#else
    return false;
#endif
}

QString detectMangoHud()
{
#ifdef Q_OS_LINUX
    const QString mangohud_lib = findMangoHud();
    if (!mangohud_lib.isEmpty())
    {
        return mangohud_lib;
    }

    static const QStringList k_mangohud_dlls = {u"libMangoHud_shim.so"_s,
                                                u"libMangoHud_dlsym.so"_s};
    for (const QString& dll : k_mangohud_dlls)
    {
        const QByteArray dll_bytes = dll.toLocal8Bit();
        void* dummy = dlopen(dll_bytes.constData(), RTLD_LAZY);
        if (dummy != nullptr)
        {
            dlclose(dummy);
            return dll;
        }
    }
#endif
    return {};
}

QString findMangoHud()
{
    // Search Vulkan implicit layer manifests in standard Vulkan loader order:
    // $VK_LAYER_PATH, $XDG_DATA_DIRS, $XDG_DATA_HOME, /etc,
    // $XDG_CONFIG_DIRS, $XDG_CONFIG_HOME
    QStringList vk_layer_dirs;
    const QString home = QDir::homePath();

    const QString vk_layer_path = qEnvironmentVariable("VK_LAYER_PATH");
    if (!vk_layer_path.isEmpty())
    {
        vk_layer_dirs << vk_layer_path.split(u':', Qt::SkipEmptyParts);
    }

    const QStringList xdg_data_dirs =
        qEnvironmentVariable("XDG_DATA_DIRS", u"/usr/local/share/:/usr/share/"_s)
            .split(u':', Qt::SkipEmptyParts);
    for (const QString& dir : xdg_data_dirs)
    {
        vk_layer_dirs << FS::pathCombine(dir, u"vulkan"_s, u"implicit_layer.d"_s);
    }

    QString xdg_data_home = qEnvironmentVariable("XDG_DATA_HOME");
    if (xdg_data_home.isEmpty())
    {
        xdg_data_home = FS::pathCombine(home, u".local"_s, u"share"_s);
    }
    vk_layer_dirs << FS::pathCombine(xdg_data_home, u"vulkan"_s,
                                     u"implicit_layer.d"_s);

    vk_layer_dirs << FS::pathCombine(u"/etc"_s, u"vulkan"_s,
                                     u"implicit_layer.d"_s);

    const QStringList xdg_config_dirs =
        qEnvironmentVariable("XDG_CONFIG_DIRS", u"/etc/xdg"_s)
            .split(u':', Qt::SkipEmptyParts);
    for (const QString& dir : xdg_config_dirs)
    {
        vk_layer_dirs << FS::pathCombine(dir, u"vulkan"_s, u"implicit_layer.d"_s);
    }

    QString xdg_config_home = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (xdg_config_home.isEmpty())
    {
        xdg_config_home = FS::pathCombine(home, u".config"_s);
    }
    vk_layer_dirs << FS::pathCombine(xdg_config_home, u"vulkan"_s,
                                     u"implicit_layer.d"_s);

    QString current_arch = QSysInfo::currentCpuArchitecture();
    if (current_arch == "arm64"_L1)
    {
        current_arch = u"aarch64"_s;
    }
    const QStringList manifest_names = {
        u"MangoHud.%1.json"_s.arg(current_arch), u"MangoHud.json"_s};

    for (const QString& vk_layer : vk_layer_dirs)
    {
        QString file_path;
        for (const QString& manifest_name : manifest_names)
        {
            const QString candidate = FS::pathCombine(vk_layer, manifest_name);
            if (QFile::exists(candidate))
            {
                file_path = candidate;
                break;
            }
        }
        if (file_path.isEmpty())
        {
            continue;
        }

        const auto doc = Json::requireDocument(file_path, vk_layer);
        if (!doc)
        {
            continue;
        }
        const auto conf_obj = Json::requireObject(doc.value(), vk_layer);
        if (!conf_obj)
        {
            continue;
        }
        const QJsonObject layer = conf_obj.value().value("layer"_L1).toObject();
        const QString library_name = layer.value("library_path"_L1).toString();
        if (library_name.isEmpty())
        {
            continue;
        }
        if (QFileInfo(library_name).isAbsolute())
        {
            return library_name;
        }

#if defined(__GLIBC__) || defined(__FreeBSD__)
        const QString library_path = find(library_name);
        if (!library_path.isEmpty())
        {
            return library_path;
        }
#else
        return library_name;
#endif
    }

    return {};
}

QString find(const QString& name)
{
#if defined(__GLIBC__) || defined(__FreeBSD__)
    const QByteArray library_bytes = name.toLocal8Bit();
    const char* library = library_bytes.constData();

    void* handle = dlopen(library, RTLD_LAZY);
    if (!handle)
    {
        qCDebug(lcLauncher) << "dlopen() failed for" << name << ":"
                            << dlerror();
        return {};
    }

    char origin[PATH_MAX];
    if (dlinfo(handle, RTLD_DI_ORIGIN, origin) == -1)
    {
        qCDebug(lcLauncher) << "dlinfo() failed for" << name << ":"
                            << dlerror();
        dlclose(handle);
        return {};
    }

    const QString full_path =
        FS::pathCombine(QString::fromLocal8Bit(origin), name);
    dlclose(handle);
    return full_path;
#elif defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    QStringList search_dirs;
    const QString ld_library_path = qEnvironmentVariable("LD_LIBRARY_PATH");
    if (!ld_library_path.isEmpty())
    {
        search_dirs << ld_library_path.split(u':', Qt::SkipEmptyParts);
    }
    search_dirs << u"/usr/local/lib"_s << u"/usr/lib64"_s << u"/usr/lib"_s
                << u"/lib64"_s << u"/lib"_s << u"/usr/X11R6/lib"_s;
    for (const QString& dir : search_dirs)
    {
        const QString candidate = FS::pathCombine(dir, name);
        if (QFile::exists(candidate))
        {
            return candidate;
        }
    }
    return {};
#else
    Q_UNUSED(name)
    return {};
#endif
}

}  // namespace LibraryUtils
