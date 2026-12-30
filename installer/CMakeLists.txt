if(NOT WIN32)
    return()
endif()

set(CMAKE_AUTOMOC OFF)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

enable_language(C)

######## Static Bundled zlib for Installer & Packager ########
set(_zlib_src_dir "${PROJECT_SOURCE_DIR}/libraries/zlib")
if(EXISTS "${_zlib_src_dir}/deflate.c")
    add_library(installer_zlib STATIC
        "${_zlib_src_dir}/adler32.c"
        "${_zlib_src_dir}/crc32.c"
        "${_zlib_src_dir}/deflate.c"
        "${_zlib_src_dir}/inffast.c"
        "${_zlib_src_dir}/inflate.c"
        "${_zlib_src_dir}/inftrees.c"
        "${_zlib_src_dir}/trees.c"
        "${_zlib_src_dir}/zutil.c"
    )
    target_include_directories(installer_zlib SYSTEM PUBLIC "${_zlib_src_dir}")
    if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
        set_target_properties(installer_zlib PROPERTIES
            MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
        )
    endif()
    if(MSVC)
        target_compile_options(installer_zlib PRIVATE
            /wd4100 /wd4127 /wd4131 /wd4244 /wd4245 /wd4267 /wd4996
        )
    else()
        target_compile_options(installer_zlib PRIVATE
            -w
            $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:-ffunction-sections>
            $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:-fdata-sections>
        )
    endif()
else()
    find_package(ZLIB REQUIRED)
    add_library(installer_zlib INTERFACE)
    target_link_libraries(installer_zlib INTERFACE ZLIB::ZLIB)
endif()

######## Generated Configuration & Win32 Resources ########
configure_file(
    common/include/Config.h.in
    "${CMAKE_CURRENT_BINARY_DIR}/common/include/Config.h"
    @ONLY
)

string(REGEX REPLACE "[^A-Za-z0-9._-]" "" _installer_manifest_id "${Launcher_Name}")
if("${_installer_manifest_id}" STREQUAL "")
    set(_installer_manifest_id "Launcher")
endif()
set(_installer_manifest_desc "${Launcher_Name}")
string(REPLACE "&" "&amp;" _installer_manifest_desc "${_installer_manifest_desc}")
string(REPLACE "<" "&lt;" _installer_manifest_desc "${_installer_manifest_desc}")
string(REPLACE ">" "&gt;" _installer_manifest_desc "${_installer_manifest_desc}")
string(REPLACE "\"" "&quot;" _installer_manifest_desc "${_installer_manifest_desc}")
string(REPLACE "'" "&apos;" _installer_manifest_desc "${_installer_manifest_desc}")

set(Installer_MANIFEST_NAME "${_installer_manifest_id}.Installer.1")
set(Installer_MANIFEST_DESC "${_installer_manifest_desc} Installer")
configure_file(
    common/res/app.manifest.in
    "${CMAKE_CURRENT_BINARY_DIR}/installer.manifest"
    @ONLY
)

set(Installer_MANIFEST_NAME "${_installer_manifest_id}.Uninstaller.1")
set(Installer_MANIFEST_DESC "${_installer_manifest_desc} Uninstaller")
configure_file(
    common/res/app.manifest.in
    "${CMAKE_CURRENT_BINARY_DIR}/uninstaller.manifest"
    @ONLY
)

if(NOT (MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC"))
    set(Installer_RC_MANIFEST "1 RT_MANIFEST \"installer.manifest\"")
else()
    set(Installer_RC_MANIFEST "")
endif()
set(Installer_RC_DESC "${Launcher_Name} Installer")
set(Installer_RC_BANNER "IDB_INSTALLER_BANNER    RCDATA                  \"banner.jpg\"")
configure_file(
    common/res/app.rc.in
    "${CMAKE_CURRENT_BINARY_DIR}/installer.rc"
    @ONLY
)

if(NOT (MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC"))
    set(Installer_RC_MANIFEST "1 RT_MANIFEST \"uninstaller.manifest\"")
else()
    set(Installer_RC_MANIFEST "")
endif()
set(Installer_RC_DESC "${Launcher_Name} Uninstaller")
set(Installer_RC_BANNER "")
configure_file(
    common/res/app.rc.in
    "${CMAKE_CURRENT_BINARY_DIR}/uninstaller.rc"
    @ONLY
)
configure_file(
    "${PROJECT_SOURCE_DIR}/${Launcher_Branding_ICO}"
    "${CMAKE_CURRENT_BINARY_DIR}/app.ico"
    COPYONLY
)
configure_file(
    common/res/banner.jpg
    "${CMAKE_CURRENT_BINARY_DIR}/banner.jpg"
    COPYONLY
)

set(_installer_rc "${CMAKE_CURRENT_BINARY_DIR}/installer.rc")
set(_uninstaller_rc "${CMAKE_CURRENT_BINARY_DIR}/uninstaller.rc")
set(_installer_manifest "${CMAKE_CURRENT_BINARY_DIR}/installer.manifest")
set(_uninstaller_manifest "${CMAKE_CURRENT_BINARY_DIR}/uninstaller.manifest")
set(_ico_file "${CMAKE_CURRENT_BINARY_DIR}/app.ico")
set(_banner_file "${CMAKE_CURRENT_BINARY_DIR}/banner.jpg")
set(_res_ids_h "${CMAKE_CURRENT_SOURCE_DIR}/common/include/ResourceIds.h")

include("${CMAKE_CURRENT_SOURCE_DIR}/Localization.cmake")
polymc_resolve_installer_i18n(_installer_i18n_defs _installer_i18n_files)

if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
    set(_installer_res_sources "${_installer_rc}" "${_installer_manifest}")
    set(_uninstaller_res_sources "${_uninstaller_rc}" "${_uninstaller_manifest}")
    set(_installer_rc_depends "${_ico_file}" "${_banner_file}" "${_res_ids_h}" ${_installer_i18n_files})
    set(_uninstaller_rc_depends "${_ico_file}" "${_res_ids_h}" ${_installer_i18n_files})
else()
    set(_installer_res_sources "${_installer_rc}")
    set(_uninstaller_res_sources "${_uninstaller_rc}")
    set(_installer_rc_depends "${_ico_file}" "${_banner_file}" "${_installer_manifest}" "${_res_ids_h}" ${_installer_i18n_files})
    set(_uninstaller_rc_depends "${_ico_file}" "${_uninstaller_manifest}" "${_res_ids_h}" ${_installer_i18n_files})
endif()

set_source_files_properties("${_installer_rc}" PROPERTIES
    OBJECT_DEPENDS "${_installer_rc_depends}"
    COMPILE_DEFINITIONS "${_installer_i18n_defs}"
)
set_source_files_properties("${_uninstaller_rc}" PROPERTIES
    OBJECT_DEPENDS "${_uninstaller_rc_depends}"
    COMPILE_DEFINITIONS "${_installer_i18n_defs}"
)

function(polymc_configure_installer_target target is_exe)
    set_target_properties(${target} PROPERTIES
        COMPILE_WARNING_AS_ERROR ${Launcher_WARNING_AS_ERROR}
        UNITY_BUILD ${ENABLE_UNITY_BUILD}
    )
    target_compile_definitions(${target} PRIVATE
        UNICODE
        _UNICODE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        STRICT
        __WRL_CLASSIC_COM__
        _WIN32_WINNT=0x0601
    )
    if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
        set_target_properties(${target} PROPERTIES
            MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
        )
        if(is_exe)
            target_link_options(${target} PRIVATE
                LINKER:/DEPENDENTLOADFLAG:0x800
                $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:LINKER:/OPT:REF>
                $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:LINKER:/OPT:ICF>
            )
        endif()
    else()
        target_compile_options(${target} PRIVATE
            $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:-ffunction-sections>
            $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:-fdata-sections>
        )
        if(is_exe)
            target_link_options(${target} PRIVATE
                -static
                -municode
                $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:-Wl,--gc-sections>
            )
        endif()
    endif()
endfunction()

######## Core Utilities Library (Shared by All Installer Binaries) ########
add_library(installer_util STATIC
    common/src/WinUtil.cpp
)
polymc_configure_installer_target(installer_util FALSE)
target_include_directories(installer_util PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/common/include"
    "${CMAKE_CURRENT_BINARY_DIR}/common/include"
)
target_link_libraries(installer_util PUBLIC
    pmc_static_rt
    advapi32
    ole32
    shell32
)

######## Common Installer / Uninstaller Library (No zlib / Archive) ########
add_library(installer_common STATIC
    common/src/DirectoryInspect.cpp
    common/src/Manifest.cpp
    common/src/ProcessUtil.cpp
    common/src/Registry.cpp
    common/src/UICommon.cpp
)
polymc_configure_installer_target(installer_common FALSE)
target_link_libraries(installer_common PUBLIC
    installer_util
    comctl32
    gdi32
    user32
    uuid
    windowscodecs
)

######## Archive Library (Installer Stub & Packager Only) ########
add_library(installer_archive STATIC
    common/src/Archive.cpp
)
polymc_configure_installer_target(installer_archive FALSE)
target_link_libraries(installer_archive PUBLIC
    installer_util
    installer_zlib
)

######## Installer Stub Executable ########
add_executable(polymc-installer-stub WIN32
    ins/src/InstallCLI.cpp
    ins/src/InstallEngine.cpp
    ins/src/InstallerWindow.cpp
    ins/src/main.cpp
    ${_installer_res_sources}
)
polymc_configure_installer_target(polymc-installer-stub TRUE)
target_include_directories(polymc-installer-stub PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/ins/include"
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(polymc-installer-stub PRIVATE
    installer_common
    installer_archive
    oleaut32
)

######## Uninstaller Executable ########
add_executable(polymc-uninstaller WIN32
    unins/src/UninstallCLI.cpp
    unins/src/UninstallEngine.cpp
    unins/src/UninstallerWindow.cpp
    unins/src/main.cpp
    ${_uninstaller_res_sources}
)
polymc_configure_installer_target(polymc-uninstaller TRUE)
target_include_directories(polymc-uninstaller PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/unins/include"
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(polymc-uninstaller PRIVATE installer_common)

######## Packager Executable ########
add_executable(polymc-pack
    pack/src/main.cpp
)
polymc_configure_installer_target(polymc-pack TRUE)
target_link_libraries(polymc-pack PRIVATE installer_archive)
