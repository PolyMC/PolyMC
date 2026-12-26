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

#include <QtGlobal>

#include "FileSystem.h"
#include "Logging.h"

#if defined(__GLIBC__) || defined(__FreeBSD__)
#include <dlfcn.h>
#include <limits.h>
#endif

namespace LibraryUtils
{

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
#else
    Q_UNUSED(name)
    return {};
#endif
}

}  // namespace LibraryUtils
