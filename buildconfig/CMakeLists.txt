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

configure_file("${CMAKE_CURRENT_SOURCE_DIR}/BuildConfig.cpp.in" "${CMAKE_CURRENT_BINARY_DIR}/BuildConfig.cpp" @ONLY)

add_library(BuildConfig STATIC
    BuildConfig.h
    "${CMAKE_CURRENT_BINARY_DIR}/BuildConfig.cpp"
)
target_link_libraries(BuildConfig PUBLIC Qt6::Core)
target_include_directories(BuildConfig PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
