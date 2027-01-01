cmake_minimum_required(VERSION 3.15)
project(LocalPeer)

find_package(Qt6 COMPONENTS Core Network REQUIRED)

set(SINGLE_SOURCES
    src/LocalPeer.cpp
    include/LocalPeer.h)

add_library(LocalPeer STATIC ${SINGLE_SOURCES})
target_compile_definitions(LocalPeer PRIVATE QT_NO_KEYWORDS)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(LocalPeer PRIVATE _GNU_SOURCE)
endif()
target_include_directories(LocalPeer PUBLIC include)

if(WIN32)
    list(APPEND LocalPeer_LIBS advapi32)
endif()

target_link_libraries(LocalPeer Qt6::Core Qt6::Network ${LocalPeer_LIBS})
