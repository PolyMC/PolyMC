set(CMAKE_AUTOMOC OFF)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

######## Git revision metadata ########
set(Launcher_GIT_COMMIT "")
set(Launcher_GIT_TAG "")
set(Launcher_GIT_REFSPEC "")

find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" rev-parse --git-path HEAD
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        RESULT_VARIABLE _git_res
        OUTPUT_VARIABLE _git_head
        ERROR_QUIET
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if(_git_res EQUAL 0 AND _git_head)
        cmake_path(ABSOLUTE_PATH _git_head BASE_DIRECTORY "${PROJECT_SOURCE_DIR}" NORMALIZE)
        if(EXISTS "${_git_head}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_git_head}")
        endif()

        execute_process(
            COMMAND "${GIT_EXECUTABLE}" rev-parse HEAD
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
            OUTPUT_VARIABLE Launcher_GIT_COMMIT
            ERROR_QUIET
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" symbolic-ref HEAD
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
            OUTPUT_VARIABLE Launcher_GIT_REFSPEC
            ERROR_QUIET
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" describe --tags --exact-match HEAD
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
            OUTPUT_VARIABLE Launcher_GIT_TAG
            ERROR_QUIET
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        if(Launcher_GIT_REFSPEC)
            execute_process(
                COMMAND "${GIT_EXECUTABLE}" rev-parse --git-path "${Launcher_GIT_REFSPEC}"
                WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
                OUTPUT_VARIABLE _git_ref
                ERROR_QUIET
                OUTPUT_STRIP_TRAILING_WHITESPACE
            )
            if(_git_ref)
                cmake_path(ABSOLUTE_PATH _git_ref BASE_DIRECTORY "${PROJECT_SOURCE_DIR}" NORMALIZE)
                if(EXISTS "${_git_ref}")
                    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_git_ref}")
                endif()
            endif()
        endif()
    endif()
endif()

message(STATUS "Git commit: ${Launcher_GIT_COMMIT}")
message(STATUS "Git tag: ${Launcher_GIT_TAG}")
message(STATUS "Git refspec: ${Launcher_GIT_REFSPEC}")

set(Launcher_VERSION_STRING "${Launcher_VERSION_MAJOR}.${Launcher_VERSION_MINOR}")

# Assume that builds outside of Git repos are "stable"
if(Launcher_GIT_COMMIT STREQUAL "" AND Launcher_GIT_REFSPEC STREQUAL "")
    set(Launcher_GIT_REFSPEC "refs/heads/stable")
    set(Launcher_GIT_TAG "${Launcher_VERSION_STRING}")
endif()

if(Launcher_GIT_REFSPEC MATCHES "^refs/heads/(.*)$")
    set(Launcher_VERSION_CHANNEL "${CMAKE_MATCH_1}")
elseif(NOT Launcher_GIT_COMMIT STREQUAL "")
    string(SUBSTRING "${Launcher_GIT_COMMIT}" 0 8 Launcher_VERSION_CHANNEL)
else()
    set(Launcher_VERSION_CHANNEL "unknown")
endif()

if(NOT Launcher_VERSION_CHANNEL STREQUAL "stable" AND NOT Launcher_GIT_TAG STREQUAL "${Launcher_VERSION_STRING}")
    set(Launcher_PRINTABLE_VERSION_STRING "${Launcher_VERSION_STRING}-${Launcher_VERSION_CHANNEL}")
else()
    set(Launcher_PRINTABLE_VERSION_STRING "${Launcher_VERSION_STRING}")
endif()

if(APPLE AND CMAKE_OSX_ARCHITECTURES)
    string(REPLACE ";" "," Launcher_BUILD_ARCHITECTURE "${CMAKE_OSX_ARCHITECTURES}")
else()
    set(Launcher_BUILD_ARCHITECTURE "${CMAKE_SYSTEM_PROCESSOR}")
endif()

if(APPLE AND MACOSX_SPARKLE_UPDATE_PUBLIC_KEY AND MACOSX_SPARKLE_UPDATE_FEED_URL)
    set(Launcher_UPDATER_ENABLED_BOOL "true")
else()
    set(Launcher_UPDATER_ENABLED_BOOL "false")
endif()

if(Launcher_LEGACY_BUILD)
    set(Launcher_LEGACY_BUILD_BOOL "true")
else()
    set(Launcher_LEGACY_BUILD_BOOL "false")
endif()

configure_file("${CMAKE_CURRENT_SOURCE_DIR}/BuildConfig.cpp.in" "${CMAKE_CURRENT_BINARY_DIR}/BuildConfig.cpp" @ONLY)

add_library(BuildConfig STATIC
    BuildConfig.h
    "${CMAKE_CURRENT_BINARY_DIR}/BuildConfig.cpp"
)
target_compile_features(BuildConfig PUBLIC cxx_std_20)
if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
    target_compile_options(BuildConfig PRIVATE /utf-8)
endif()
set_target_properties(BuildConfig PROPERTIES
    COMPILE_WARNING_AS_ERROR ${Launcher_WARNING_AS_ERROR}
)
target_include_directories(BuildConfig PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
