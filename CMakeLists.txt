cmake_minimum_required(VERSION 3.25)

project(Launcher LANGUAGES CXX)

string(COMPARE EQUAL "${CMAKE_SOURCE_DIR}" "${CMAKE_BINARY_DIR}" IS_IN_SOURCE_BUILD)
if(IS_IN_SOURCE_BUILD)
    message(FATAL_ERROR "You are building the Launcher in-source. Please separate the build tree from the source tree.")
endif()

##################################### Set CMake options #####################################
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOGEN_ORIGIN_DEPENDS OFF)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(BUILD_TESTING "Build the testing tree." ON)
option(ENABLE_UNITY_BUILD "Compile the launcher library in unity batches" OFF)

######## Set compiler flags ########
set(CMAKE_CXX_STANDARD_REQUIRED TRUE)
set(CMAKE_CXX_STANDARD 20)

set(CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake/")

# arch detection
include(DetectArchitecture)

# CCache support
include(UseCcache)

# Output all executables and shared libs in the main build folder, not in subfolders.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
if(UNIX)
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
endif()
set(CMAKE_JAVA_TARGET_OUTPUT_DIR ${PROJECT_BINARY_DIR}/jars)

include(GenerateExportHeader)

# Cross-compiler LTO, PGO, sanitizers, hardening, and warning options
include(CompilerOptions)

include(CTest)

if(BUILD_TESTING)
    enable_testing()
endif()

##################################### Set Application options #####################################

######## Set URLs ########
set(Launcher_NEWS_RSS_URL "https://polymc.org/feed/feed.xml" CACHE STRING "URL to fetch PolyMC's news RSS feed from.")
set(Launcher_NEWS_OPEN_URL "https://polymc.org/news" CACHE STRING "URL that gets opened when the user clicks 'More News'")
set(Launcher_HELP_URL "https://polymc.org/wiki/help-pages/%1" CACHE STRING "URL (with arg %1 to be substituted with page-id) that gets opened when the user requests help")

######## Set version numbers ########
set(Launcher_VERSION_MAJOR 9)
set(Launcher_VERSION_MINOR 0)

set(Launcher_VERSION_NAME "${Launcher_VERSION_MAJOR}.${Launcher_VERSION_MINOR}")
set(Launcher_VERSION_NAME4 "${Launcher_VERSION_MAJOR}.${Launcher_VERSION_MINOR}.0.0")
set(Launcher_VERSION_NAME4_COMMA "${Launcher_VERSION_MAJOR},${Launcher_VERSION_MINOR},0,0")

# Legacy
option(Launcher_LEGACY_BUILD "Mark this build as a special 'legacy' build for older operating systems." OFF)

# The metadata server
set(Launcher_META_URL "https://meta.polymc.org/v1/" CACHE STRING "URL to fetch Launcher's meta files from.")

# Imgur API Client ID
set(Launcher_IMGUR_CLIENT_ID "5b97b0713fba4a3" CACHE STRING "Client ID you can get from Imgur when you register an application")

# Bug tracker URL
set(Launcher_BUG_TRACKER_URL "https://github.com/PolyMC/PolyMC/issues" CACHE STRING "URL for the bug tracker.")

# Translations Platform URL
set(Launcher_TRANSLATIONS_URL "https://hosted.weblate.org/projects/polymc/polymc/" CACHE STRING "URL for the translations platform.")

# Discord URL
set(Launcher_DISCORD_URL "https://discord.gg/Z52pwxWCHP" CACHE STRING "URL for the Discord guild.")

# Subreddit URL
set(Launcher_SUBREDDIT_URL "https://www.reddit.com/r/PolyMCLauncher/" CACHE STRING "URL for the subreddit.")

# Builds
set(Launcher_FORCE_BUNDLED_LIBS OFF CACHE BOOL "Prevent using system libraries, if they are available as submodules")
set(Launcher_QT_VERSION_MAJOR "6" CACHE STRING "Major Qt version to build against")

# Native libraries
if(UNIX AND APPLE)
    set(Launcher_GLFW_LIBRARY_NAME "libglfw.dylib" CACHE STRING "Name of native GLFW library")
    set(Launcher_OPENAL_LIBRARY_NAME "libopenal.dylib" CACHE STRING "Name of native OpenAL library")
    set(Launcher_SDL_LIBRARY_NAME "libSDL3.dylib" CACHE STRING "Name of native SDL library")
elseif(UNIX)
    set(Launcher_GLFW_LIBRARY_NAME "libglfw.so" CACHE STRING "Name of native GLFW library")
    set(Launcher_OPENAL_LIBRARY_NAME "libopenal.so" CACHE STRING "Name of native OpenAL library")
    set(Launcher_SDL_LIBRARY_NAME "libSDL3.so" CACHE STRING "Name of native SDL library")
elseif(WIN32)
    set(Launcher_GLFW_LIBRARY_NAME "glfw.dll" CACHE STRING "Name of native GLFW library")
    set(Launcher_OPENAL_LIBRARY_NAME "OpenAL.dll" CACHE STRING "Name of native OpenAL library")
    set(Launcher_SDL_LIBRARY_NAME "SDL3.dll" CACHE STRING "Name of native SDL library")
endif()

# API Keys
# NOTE: These API keys are here for convenience. If you rebrand this software or intend to break the terms of service
# of these platforms, please change these API keys beforehand.
# Be aware that if you were to use these API keys for malicious purposes they might get revoked, which might cause
# breakage to thousands of users.
# If you don't plan to use these features of this software, you can just remove these values.

# By using this key in your builds you accept the terms of use laid down in
# https://docs.microsoft.com/en-us/legal/microsoft-identity-platform/terms-of-use
set(Launcher_MSA_CLIENT_ID "6b329578-bfec-42a3-b503-303ab3f2ac96" CACHE STRING "Client ID you can get from Microsoft Identity Platform when you register an application")

set(Launcher_CURSEFORGE_API_KEY "" CACHE STRING "API key for the CurseForge platform")
set(Launcher_CURSEFORGE_API_KEY_API_URL "https://cf.polymc.org/api" CACHE STRING "URL to fetch the Curseforge API key from.")

# Enable artificial DRM beyond what is forced by Mojang
set(Launcher_STRICT_DRM OFF CACHE BOOL "Enables artificial DRM, beyond what is done by Mojang, that prevents you from using offline mode or custom yggdrasil without having a valid Minecraft account added first. This shouldn't need to be enabled unless you're distributing the software on some repo that would require you to enable it.")

#### Check the current Git commit and branch
include(GetGitRevisionDescription)
git_get_exact_tag(Launcher_GIT_TAG)
get_git_head_revision(Launcher_GIT_REFSPEC Launcher_GIT_COMMIT)

message(STATUS "Git commit: ${Launcher_GIT_COMMIT}")
message(STATUS "Git tag: ${Launcher_GIT_TAG}")
message(STATUS "Git refspec: ${Launcher_GIT_REFSPEC}")

string(TIMESTAMP TODAY "%Y-%m-%d")
set(Launcher_BUILD_TIMESTAMP "${TODAY}")

############################ Macro Definitions #############################

if (Launcher_STRICT_DRM)
    message("Strict DRM is enabled.")
    set(Launcher_APP_BINARY_DEFS ${Launcher_APP_BINARY_DEFS} LAUNCHER_STRICT_DRM)
endif()

################################ 3rd Party Libs ################################

set(valid_qt_versions 6)
if (NOT Launcher_QT_VERSION_MAJOR IN_LIST valid_qt_versions)
    message(FATAL_ERROR "Qt version ${Launcher_QT_VERSION_MAJOR} is not supported")
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets
    Concurrent Network Test)

set(QT_LIBS_DIR ${QT6_INSTALL_PREFIX}/${QT6_INSTALL_LIBS})
set(QT_BINS_DIR ${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS})

option(Launcher_LIBARCHIVE_STATIC "Define LIBARCHIVE_STATIC when linking static libarchive on Windows" OFF)

set(_launcher_use_bundled_zlib OFF)
if(NOT Launcher_FORCE_BUNDLED_LIBS)
    find_package(ZLIB QUIET)
endif()
if(NOT ZLIB_FOUND)
    set(_launcher_use_bundled_zlib ON)
endif()

set(_launcher_use_bundled_libarchive OFF)
if(NOT Launcher_FORCE_BUNDLED_LIBS)
    set(_launcher_allow_system_libarchive ON)
    # Multi-arch macOS builds cannot link a single-arch Homebrew libarchive
    if(APPLE)
        list(LENGTH CMAKE_OSX_ARCHITECTURES _osx_arch_count)
        if(_osx_arch_count GREATER 1)
            set(_launcher_allow_system_libarchive OFF)
        endif()
    endif()

    if(_launcher_allow_system_libarchive)
        find_package(LibArchive QUIET)
        if(NOT LibArchive_FOUND)
            find_package(PkgConfig QUIET)
            if(PkgConfig_FOUND)
                pkg_check_modules(libarchive QUIET IMPORTED_TARGET libarchive)
            endif()
        endif()
        if(APPLE AND NOT LibArchive_FOUND AND NOT TARGET PkgConfig::libarchive)
            # Homebrew installs libarchive keg-only on macOS
            set(_saved_prefix_path "${CMAKE_PREFIX_PATH}")
            list(APPEND CMAKE_PREFIX_PATH "/opt/homebrew/opt/libarchive" "/usr/local/opt/libarchive")
            find_package(LibArchive QUIET)
            set(CMAKE_PREFIX_PATH "${_saved_prefix_path}")
        endif()
    endif()
endif()

if(NOT LibArchive_FOUND AND NOT TARGET PkgConfig::libarchive)
    set(_launcher_use_bundled_libarchive ON)
endif()

if(WIN32)
    add_compile_definitions(NOMINMAX)
endif()

if(NOT Launcher_FORCE_BUNDLED_LIBS)
    # Find toml++
    find_package(tomlplusplus 3.2.0 QUIET)
endif()

####################################### Program Info #######################################

set(Launcher_APP_BINARY_NAME "polymc" CACHE STRING "Name of the Launcher binary")
add_subdirectory(program_info)

####################################### Install layout #######################################

if(NOT (UNIX AND APPLE))
    # Install "portable.txt" if selected component is "portable"
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/${Launcher_Portable_File}" DESTINATION "." COMPONENT portable EXCLUDE_FROM_ALL)
endif()

if(UNIX AND APPLE)
    set(BINARY_DEST_DIR "${Launcher_Name}.app/Contents/MacOS")
    set(LIBRARY_DEST_DIR "${Launcher_Name}.app/Contents/MacOS")
    set(FRAMEWORK_DEST_DIR "${Launcher_Name}.app/Contents/Frameworks")
    set(JARS_DEST_DIR "${Launcher_Name}.app/Contents/Resources/jars")
    set(PROP_DEST_DIR "${Launcher_Name}.app/Contents/Resources")

    # Mac bundle settings
    set(MACOSX_BUNDLE_BUNDLE_NAME "${Launcher_Name}")
    set(MACOSX_BUNDLE_INFO_STRING "${Launcher_Name}: A custom launcher for Minecraft that allows you to easily manage multiple installations of Minecraft at once.")
    set(MACOSX_BUNDLE_GUI_IDENTIFIER "org.polymc.${Launcher_Name}")
    set(MACOSX_BUNDLE_BUNDLE_VERSION "${Launcher_VERSION_NAME}")
    set(MACOSX_BUNDLE_SHORT_VERSION_STRING "${Launcher_VERSION_NAME}")
    set(MACOSX_BUNDLE_LONG_VERSION_STRING "${Launcher_VERSION_NAME}")
    set(MACOSX_BUNDLE_ICON_FILE ${Launcher_Name})
    set(MACOSX_BUNDLE_COPYRIGHT "Copyright 2021-2026 ${Launcher_Copyright}")
    set(MACOSX_SPARKLE_UPDATE_PUBLIC_KEY "idALcUIazingvKSSsEa9U7coDVxZVx/ORpOEE/QtJfg=")
    set(MACOSX_SPARKLE_UPDATE_FEED_URL "https://polymc.org/feed/appcast.xml")

    set(MACOSX_SPARKLE_DOWNLOAD_URL "https://github.com/sparkle-project/Sparkle/releases/download/2.9.6/Sparkle-2.9.6.tar.xz" CACHE STRING "URL to Sparkle release archive")
    set(MACOSX_SPARKLE_SHA256 "52bf9e88cdd972fc0c81501377a880e90d47031bd8ca5462488f843e2609e192" CACHE STRING "SHA256 checksum for Sparkle release archive")
    set(MACOSX_SPARKLE_DIR "${CMAKE_BINARY_DIR}/frameworks/Sparkle")

    # install as bundle
    set(INSTALL_BUNDLE "full")

elseif(UNIX)
    set(BINARY_DEST_DIR "bin")
    set(LIBRARY_DEST_DIR "lib${LIB_SUFFIX}")
    set(JARS_DEST_DIR "share/jars")
    set(PROP_DEST_DIR "share/polymc")
    set(LAUNCHER_DESKTOP_DEST_DIR "share/applications" CACHE STRING "Path to the desktop file directory")
    set(LAUNCHER_METAINFO_DEST_DIR "share/metainfo" CACHE STRING "Path to the metainfo directory")
    set(LAUNCHER_ICON_DEST_DIR "share/icons/hicolor/scalable/apps" CACHE STRING "Path to the scalable icon directory")
    set(LAUNCHER_MAN_DEST_DIR "share/man/man6" CACHE STRING "Path to the man page directory")

    # install as bundle with no dependencies included
    set(INSTALL_BUNDLE "nodeps")

    # Set RPATH
    SET(Launcher_BINARY_RPATH "$ORIGIN/")

    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${Launcher_Desktop} DESTINATION ${LAUNCHER_DESKTOP_DEST_DIR})
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${Launcher_MetaInfo} DESTINATION ${LAUNCHER_METAINFO_DEST_DIR})
    install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/${Launcher_SVG} DESTINATION ${LAUNCHER_ICON_DEST_DIR})

    if(Launcher_ManPage)
        install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${Launcher_ManPage} DESTINATION ${LAUNCHER_MAN_DEST_DIR})
    endif()

    # Install basic runner script if component "portable" is selected
    configure_file(launcher/Launcher.in "${CMAKE_CURRENT_BINARY_DIR}/LauncherScript" @ONLY)
    install(PROGRAMS "${CMAKE_CURRENT_BINARY_DIR}/LauncherScript" DESTINATION "." RENAME ${Launcher_Name} COMPONENT portable EXCLUDE_FROM_ALL)

elseif(WIN32)
    set(BINARY_DEST_DIR ".")
    set(LIBRARY_DEST_DIR ".")
    set(PROP_DEST_DIR ".")
    set(JARS_DEST_DIR "jars")

    # install as bundle
    set(INSTALL_BUNDLE "full")
else()
    message(FATAL_ERROR "Platform not supported")
endif()

################################ Included Libs ################################

set(CMAKE_AUTOMOC OFF)
add_subdirectory(libraries/md4c) # markdown parser
add_subdirectory(libraries/gamemode)
add_subdirectory(libraries/murmur2) # Hash for usage with the CurseForge API

if(_launcher_use_bundled_zlib)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libraries/zlib/CMakeLists.txt")
        message(FATAL_ERROR "System zlib was not found and bundled libraries/zlib submodule is missing. Run: git submodule update --init --recursive")
    endif()
    message(STATUS "Using bundled zlib")
    block()
        set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
        set(ZLIB_BUILD_SHARED OFF)
        set(ZLIB_BUILD_STATIC ON)
        set(ZLIB_BUILD_TESTING OFF)
        set(ZLIB_INSTALL OFF)
        add_subdirectory(libraries/zlib EXCLUDE_FROM_ALL)
    endblock()

    set_target_properties(zlibstatic PROPERTIES
        SYSTEM ON
        POSITION_INDEPENDENT_CODE ON
    )
    if(NOT TARGET ZLIB::ZLIB)
        add_library(ZLIB::ZLIB ALIAS zlibstatic)
    endif()

    file(WRITE "${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/zlib-config.cmake"
        "set(ZLIB_FOUND TRUE)\n"
        "set(ZLIB_VERSION \"1.4.0\")\n"
        "set(ZLIB_INCLUDE_DIR \"${CMAKE_CURRENT_SOURCE_DIR}/libraries/zlib\" \"${CMAKE_CURRENT_BINARY_DIR}/libraries/zlib\")\n"
        "set(ZLIB_INCLUDE_DIRS \"\${ZLIB_INCLUDE_DIR}\")\n"
        "set(ZLIB_LIBRARIES ZLIB::ZLIB)\n"
    )
    file(WRITE "${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/zlib-config-version.cmake"
        "set(PACKAGE_VERSION \"1.4.0\")\n"
        "set(PACKAGE_VERSION_COMPATIBLE TRUE)\n"
        "set(PACKAGE_VERSION_EXACT FALSE)\n"
    )
else()
    file(REMOVE
        "${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/zlib-config.cmake"
        "${CMAKE_FIND_PACKAGE_REDIRECTS_DIR}/zlib-config-version.cmake"
    )
    message(STATUS "Using system zlib")
endif()

if(_launcher_use_bundled_libarchive)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/libraries/libarchive/CMakeLists.txt")
        message(FATAL_ERROR "System libarchive was not found and bundled libraries/libarchive submodule is missing. Run: git submodule update --init --recursive")
    endif()
    message(STATUS "Using bundled libarchive")
    if(WIN32 AND _launcher_use_bundled_zlib)
        set(ZLIB_WINAPI FALSE CACHE INTERNAL "")
        set(ZLIB_WINAPI_WITH_LIB "ZLIB::ZLIB" CACHE INTERNAL "")
        set(ZLIB_DLL FALSE CACHE INTERNAL "")
        set(ZLIB_DLL_WITH_LIB "ZLIB::ZLIB" CACHE INTERNAL "")
        set(WITHOUT_ZLIB_DLL TRUE CACHE INTERNAL "")
        set(WITHOUT_ZLIB_DLL_WITH_LIB "ZLIB::ZLIB" CACHE INTERNAL "")
    endif()
    block()
        set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
        set(BUILD_SHARED_LIBS OFF)
        set(ENABLE_INSTALL OFF)
        set(ENABLE_TEST OFF)
        set(ENABLE_TAR OFF)
        set(ENABLE_CPIO OFF)
        set(ENABLE_CAT OFF)
        set(ENABLE_UNZIP OFF)
        set(ENABLE_WERROR OFF)
        set(ENABLE_ZLIB ON)
        set(ENABLE_ICONV ON)
        set(ENABLE_BZip2 OFF)
        set(ENABLE_LZMA OFF)
        set(ENABLE_ZSTD OFF)
        set(ENABLE_LZ4 OFF)
        set(ENABLE_LZO OFF)
        set(ENABLE_LIBB2 OFF)
        set(ENABLE_LIBXML2 OFF)
        set(ENABLE_BSDXML OFF)
        set(ENABLE_EXPAT OFF)
        set(ENABLE_WIN32_XMLLITE OFF)
        set(ENABLE_OPENSSL OFF)
        set(ENABLE_MBEDTLS OFF)
        set(ENABLE_NETTLE OFF)
        set(ENABLE_MD OFF)
        set(ENABLE_CNG OFF)
        set(POSIX_REGEX_LIB "LIBC")
        set(ENABLE_PCREPOSIX OFF)
        set(ENABLE_PCRE2POSIX OFF)
        set(ENABLE_ACL OFF)
        set(ENABLE_XATTR OFF)

        if(APPLE)
            list(APPEND CMAKE_IGNORE_PREFIX_PATH "/opt/homebrew" "/usr/local" "/opt/local")
        endif()

        add_subdirectory(libraries/libarchive EXCLUDE_FROM_ALL)
    endblock()

    set_target_properties(archive_static PROPERTIES SYSTEM ON)
    if(WIN32)
        set_property(TARGET archive_static APPEND PROPERTY INTERFACE_COMPILE_DEFINITIONS LIBARCHIVE_STATIC)
    endif()
else()
    message(STATUS "Using system libarchive")
endif()

set(CMAKE_AUTOMOC ON)

if(NOT tomlplusplus_FOUND)
    message(STATUS "Using bundled tomlplusplus")
    add_subdirectory(libraries/tomlplusplus) # toml parser
else()
    message(STATUS "Using system tomlplusplus")
endif()

if(LAUNCHER_IS_MSVC_FRONTEND)
    add_compile_options(
        /W4
    )
elseif(LAUNCHER_IS_CLANG_GNU)
    add_compile_options(
        -Wall
        -Wpedantic
        -Wextra
    )
else()
    add_compile_options(
        -Wall
        -Wpedantic
        -Wextra
        -Wcast-align=strict
        $<$<COMPILE_LANGUAGE:CXX>:-Wuseless-cast>
    )
endif()

add_subdirectory(libraries/launcher) # java based launcher part for Minecraft
add_subdirectory(libraries/javacheck) # java compatibility checker
add_subdirectory(libraries/rainbow) # Qt extension for colors
add_subdirectory(libraries/LocalPeer) # fork of a library from Qt solutions

############################### Built Artifacts ###############################

add_subdirectory(buildconfig)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
# NOTE: this must always be last to appease the CMake deity of quirky install command evaluation order.
add_subdirectory(launcher)
