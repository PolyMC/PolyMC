set(CMAKE_AUTOMOC OFF)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

set(PMC_SOURCES "")

if(WIN32)
    list(APPEND PMC_SOURCES
        src/WinDarkmode.cpp
        src/WinFileSystem.cpp
        src/WinHandle.cpp
    )
endif()

function(pmc_configure_static_target target)
    target_include_directories(${target} PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    )
    target_compile_features(${target} PUBLIC cxx_std_20)
    set_target_properties(${target} PROPERTIES
        COMPILE_WARNING_AS_ERROR ${Launcher_WARNING_AS_ERROR}
        UNITY_BUILD ${ENABLE_UNITY_BUILD}
    )
    if(WIN32)
        target_compile_definitions(${target} PRIVATE
            UNICODE
            _UNICODE
            WIN32_LEAN_AND_MEAN
            NOMINMAX
            STRICT
        )
        if(NOT (MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC"))
            target_compile_options(${target} PRIVATE
                $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:-ffunction-sections>
                $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:-fdata-sections>
            )
        endif()
        target_link_libraries(${target} PUBLIC
            advapi32
            user32
        )
    endif()
endfunction()

if(PMC_SOURCES)
    add_library(pmc STATIC ${PMC_SOURCES})
    pmc_configure_static_target(pmc)

    if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
        add_library(pmc_static_rt STATIC ${PMC_SOURCES})
        pmc_configure_static_target(pmc_static_rt)
        set_target_properties(pmc_static_rt PROPERTIES
            MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
        )
    else()
        add_library(pmc_static_rt ALIAS pmc)
    endif()
else()
    add_library(pmc INTERFACE)
    target_include_directories(pmc INTERFACE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    )
    target_compile_features(pmc INTERFACE cxx_std_20)
    add_library(pmc_static_rt ALIAS pmc)
endif()
