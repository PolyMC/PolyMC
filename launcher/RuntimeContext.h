// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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

#pragma once

#include <QSet>
#include <QString>
#include "settings/SettingsObject.h"

struct RuntimeContext
{
    QString javaArchitecture;
    QString javaRealArchitecture;
    QString javaPath;
    QString system;

    QString mappedJavaRealArchitecture() const noexcept
    {
        if (javaRealArchitecture == QLatin1StringView("amd64"))
        {
            return QStringLiteral("x86_64");
        }
        if (javaRealArchitecture == QLatin1StringView("i386") ||
            javaRealArchitecture == QLatin1StringView("i686"))
        {
            return QStringLiteral("x86");
        }
        if (javaRealArchitecture == QLatin1StringView("aarch64"))
        {
            return QStringLiteral("arm64");
        }
        if (javaRealArchitecture == QLatin1StringView("arm") ||
            javaRealArchitecture == QLatin1StringView("armhf"))
        {
            return QStringLiteral("arm32");
        }
        return javaRealArchitecture;
    }

    void updateFromInstanceSettings(SettingsObjectPtr settings)
    {
        javaArchitecture =
            settings->get(QStringLiteral("JavaArchitecture")).toString();
        javaRealArchitecture =
            settings->get(QStringLiteral("JavaRealArchitecture")).toString();
        javaPath = settings->get(QStringLiteral("JavaPath")).toString();
        system = currentSystem();
    }

    QString getClassifier() const
    {
        return system + QStringLiteral("-") + mappedJavaRealArchitecture();
    }

    // "Legacy" refers to the fact that Mojang assumed that these are the only
    // two architectures
    bool isLegacyArch() const noexcept
    {
        const QString architecture = mappedJavaRealArchitecture();
        return architecture == QLatin1StringView("x86_64") ||
               architecture == QLatin1StringView("x86");
    }

    bool classifierMatches(const QString& target) const
    {
        // try to match precise classifier "[os]-[arch]"
        if (target == getClassifier())
        {
            return true;
        }
        // try to match imprecise classifier on legacy architectures "[os]"
        return isLegacyArch() && target == system;
    }

    static QString currentSystem() noexcept
    {
#if defined(Q_OS_LINUX)
        return QStringLiteral("linux");
#elif defined(Q_OS_MACOS)
        return QStringLiteral("osx");
#elif defined(Q_OS_WINDOWS)
        return QStringLiteral("windows");
#elif defined(Q_OS_FREEBSD)
        return QStringLiteral("freebsd");
#elif defined(Q_OS_OPENBSD)
        return QStringLiteral("openbsd");
#elif defined(Q_OS_NETBSD)
        return QStringLiteral("netbsd");
#elif defined(Q_OS_SOLARIS)
        return QStringLiteral("solaris");
#elif defined(Q_OS_AIX)
        return QStringLiteral("aix");
#elif defined(Q_OS_ANDROID)
        return QStringLiteral("android");
#elif defined(Q_OS_UNIX)
        return QStringLiteral("unix");
#else
        return QStringLiteral("unknown");
#endif
    }
};
