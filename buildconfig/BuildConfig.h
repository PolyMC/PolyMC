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

#include <string_view>

/**
 * \brief Holds all build-time configuration constants passed from CMake.
 */
struct Config
{
    std::string_view LAUNCHER_NAME;
    std::string_view LAUNCHER_DISPLAYNAME;
    std::string_view LAUNCHER_COPYRIGHT;
    std::string_view LAUNCHER_DOMAIN;
    std::string_view LAUNCHER_CONFIGFILE;
    std::string_view LAUNCHER_GIT;
    std::string_view LAUNCHER_DESKTOPFILENAME;

    /// The major version number.
    int VERSION_MAJOR = 0;
    /// The minor version number.
    int VERSION_MINOR = 0;

    std::string_view VERSION_STRING;
    std::string_view PRINTABLE_VERSION_STRING;

    /**
     * The version channel.
     * Used by the updater to determine what channel the current version came
     * from.
     */
    std::string_view VERSION_CHANNEL;

    bool UPDATER_ENABLED = false;

    /// The target system identifier.
    std::string_view BUILD_PLATFORM;

    /// Comma-separated target architecture(s).
    std::string_view BUILD_ARCHITECTURE;

    /// Whether or not this is a "legacy" build targeting older OS versions.
    bool LEGACY_BUILD = false;

    /// Build timestamp string.
    std::string_view BUILD_DATE;

    /// Public key used to sign releases for the Sparkle updater appcast.
    std::string_view MAC_SPARKLE_PUB_KEY;

    /// URL for the Sparkle updater's appcast.
    std::string_view MAC_SPARKLE_APPCAST_URL;

    /// User-Agent to use.
    std::string_view USER_AGENT;

    /// User-Agent to use for uncached requests.
    std::string_view USER_AGENT_UNCACHED;

    /// The git commit hash of this build.
    std::string_view GIT_COMMIT;

    /// The git tag of this build.
    std::string_view GIT_TAG;

    /// The git refspec of this build.
    std::string_view GIT_REFSPEC;

    std::string_view NEWS_RSS_URL;
    std::string_view NEWS_OPEN_URL;
    std::string_view HELP_URL;
    std::string_view IMGUR_CLIENT_ID;
    std::string_view MSA_CLIENT_ID;
    std::string_view FLAME_API_KEY;
    std::string_view FLAME_API_KEY_API_URL;
    std::string_view META_URL;

    std::string_view BUG_TRACKER_URL;
    std::string_view TRANSLATIONS_URL;
    std::string_view DISCORD_URL;
    std::string_view SUBREDDIT_URL;

    std::string_view RESOURCE_BASE = "https://resources.download.minecraft.net/";
    std::string_view LIBRARY_BASE = "https://libraries.minecraft.net/";
    std::string_view IMGUR_BASE_URL = "https://api.imgur.com/3/";
    std::string_view FMLLIBS_BASE_URL = "https://files.polymc.org/fmllibs/";
    std::string_view TRANSLATIONS_BASE_URL = "https://i18n.polymc.org/";

    std::string_view FTB_API_BASE_URL =
        "https://api.feed-the-beast.com/v1/modpacks/public";

    std::string_view LEGACY_FTB_CDN_BASE_URL =
        "https://dist.creeper.host/FTB2/";

    std::string_view ATL_DOWNLOAD_SERVER_URL =
        "https://download.nodecdn.net/containers/atl/";
    std::string_view ATL_API_BASE_URL = "https://api.atlauncher.com/v1/";

    std::string_view TECHNIC_API_BASE_URL = "https://api.technicpack.net/";
    std::string_view TECHNIC_API_BUILD = "multimc";

    std::string_view MODRINTH_PROD_URL = "https://api.modrinth.com/v2";

    std::string_view GLFW_LIBRARY_NAME;
    std::string_view OPENAL_LIBRARY_NAME;
    std::string_view SDL_LIBRARY_NAME;

    [[nodiscard]] constexpr std::string_view versionString() const noexcept
    {
        return VERSION_STRING;
    }

    [[nodiscard]] constexpr std::string_view printableVersionString()
        const noexcept
    {
        return PRINTABLE_VERSION_STRING;
    }
};

extern const Config BuildConfig;
