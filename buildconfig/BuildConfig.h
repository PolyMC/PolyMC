// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (C) 2022 Lenny McLennington <lenny@sneed.church>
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

#pragma once
#include <QString>
#include <QStringList>

/**
 * \brief The Config class holds all the build-time information passed from the
 * build system.
 */
class Config
{
public:
    Config();
    QString LAUNCHER_NAME;
    QString LAUNCHER_DISPLAYNAME;
    QString LAUNCHER_COPYRIGHT;
    QString LAUNCHER_DOMAIN;
    QString LAUNCHER_CONFIGFILE;
    QString LAUNCHER_GIT;
    QString LAUNCHER_DESKTOPFILENAME;

    /// The major version number.
    int VERSION_MAJOR;
    /// The minor version number.
    int VERSION_MINOR;

    /**
     * The version channel
     * This is used by the updater to determine what channel the current version
     * came from.
     */
    QString VERSION_CHANNEL;

    bool UPDATER_ENABLED = false;

    /// The target system identifier.
    QString BUILD_PLATFORM;

    /// The target architecture, or architectures.
    QStringList BUILD_ARCHITECTURE;

    /// Whether or not this is a "legacy" build, targeting older operating
    /// systems.
    bool LEGACY_BUILD;

    /// A string containing the build timestamp
    QString BUILD_DATE;

    /// The public key used to sign releases for the Sparkle updater appcast
    QString MAC_SPARKLE_PUB_KEY;

    /// URL for the Sparkle updater's appcast
    QString MAC_SPARKLE_APPCAST_URL;

    /// User-Agent to use.
    QString USER_AGENT;

    /// User-Agent to use for uncached requests.
    QString USER_AGENT_UNCACHED;

    /// The git commit hash of this build
    QString GIT_COMMIT;

    /// The git tag of this build
    QString GIT_TAG;

    /// The git refspec of this build
    QString GIT_REFSPEC;

    /**
     * This is used to fetch the news RSS feed.
     * It defaults in CMakeLists.txt to "https://multimc.org/rss.xml"
     */
    QString NEWS_RSS_URL;

    /**
     * URL that gets opened when the user clicks "More News"
     */
    QString NEWS_OPEN_URL;

    /**
     * URL (with arg %1 to be substituted with page-id) that gets opened when
     * the user requests help
     */
    QString HELP_URL;

    /**
     * Client ID you can get from Imgur when you register an application
     */
    QString IMGUR_CLIENT_ID;

    /**
     * Client ID you can get from Microsoft Identity Platform when you register
     * an application
     */
    QString MSA_CLIENT_ID;

    /**
     * Client API key for CurseForge
     */
    QString FLAME_API_KEY;

    /**
     * URL to fetch the Client API key for CurseForge from
     */
    QString FLAME_API_KEY_API_URL;

    /**
     * Metadata repository URL prefix
     */
    QString META_URL;

    QString BUG_TRACKER_URL;
    QString TRANSLATIONS_URL;
    QString DISCORD_URL;
    QString SUBREDDIT_URL;

    QString RESOURCE_BASE =
        QStringLiteral("https://resources.download.minecraft.net/");
    QString LIBRARY_BASE = QStringLiteral("https://libraries.minecraft.net/");
    QString AUTH_BASE = QStringLiteral("https://authserver.mojang.com/");
    QString IMGUR_BASE_URL = QStringLiteral("https://api.imgur.com/3/");
    QString FMLLIBS_BASE_URL =
        QStringLiteral("https://files.polymc.org/fmllibs/");
    QString TRANSLATIONS_BASE_URL = QStringLiteral("https://i18n.polymc.org/");

    QString FTB_API_BASE_URL =
        QStringLiteral("https://api.feed-the-beast.com/v1/modpacks/public");

    QString LEGACY_FTB_CDN_BASE_URL =
        QStringLiteral("https://dist.creeper.host/FTB2/");

    QString ATL_DOWNLOAD_SERVER_URL =
        QStringLiteral("https://download.nodecdn.net/containers/atl/");
    QString ATL_API_BASE_URL = QStringLiteral("https://api.atlauncher.com/v1/");

    QString TECHNIC_API_BASE_URL =
        QStringLiteral("https://api.technicpack.net/");
    /**
     * The build that is reported to the Technic API.
     */
    QString TECHNIC_API_BUILD = QStringLiteral("multimc");

    QString MODRINTH_STAGING_URL =
        QStringLiteral("https://staging-api.modrinth.com/v2");
    QString MODRINTH_PROD_URL = QStringLiteral("https://api.modrinth.com/v2");

    QString GLFW_LIBRARY_NAME;
    QString OPENAL_LIBRARY_NAME;
    QString SDL_LIBRARY_NAME;

    QString versionString() const;
    /**
     * \brief Converts the Version to a string.
     * \return The version number in string format (major.minor.revision.build).
     */
    QString printableVersionString() const;
};

extern const Config BuildConfig;
