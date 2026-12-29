project(tests)

set(TEST_SOURCES
    Result_test.cpp
    FileSystem_test.cpp
    GZip_test.cpp
    LogModel_test.cpp
    MinecraftLogParser_test.cpp
    ArchiveExtractor_test.cpp
    GradleSpecifier_test.cpp
    MojangVersionFormat_test.cpp
    Library_test.cpp
    ResourceFolderModel_test.cpp
    InstanceContentClassifier_test.cpp
    ResourcePackParse_test.cpp
    TexturePackParse_test.cpp
    DataPackParse_test.cpp
    MetaComponentParse_test.cpp
    MetaCacheStore_test.cpp
    ParseUtils_test.cpp
    Task_test.cpp
    INIFile_test.cpp
    JavaVersion_test.cpp
    Packwiz_test.cpp
    Index_test.cpp
    Version_test.cpp
    Commandline_test.cpp
    ModPlatform_test.cpp
    Theme_test.cpp
    AssetColorSampler_test.cpp
    Accessibility_test.cpp
)

set(TEST_NAMES "")
foreach(src IN LISTS TEST_SOURCES)
    cmake_path(GET src STEM func_name)
    set_source_files_properties(${src} PROPERTIES COMPILE_DEFINITIONS "main=${func_name}")
    list(APPEND TEST_NAMES "${func_name}")
endforeach()

create_test_sourcelist(DRIVER_SOURCES LauncherTests.cpp ${TEST_SOURCES})
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set_source_files_properties(
        "${CMAKE_CURRENT_BINARY_DIR}/LauncherTests.cpp"
        PROPERTIES COMPILE_OPTIONS "-Wno-useless-cast"
    )
endif()
add_executable(LauncherTests ${DRIVER_SOURCES})
target_link_libraries(LauncherTests PRIVATE Launcher_logic Qt6::Test)
set_target_properties(LauncherTests PROPERTIES
    WIN32_EXECUTABLE FALSE
    MACOSX_BUNDLE FALSE
)
target_compile_definitions(LauncherTests PRIVATE QT_FORCE_ASSERTS)

foreach(test_name IN LISTS TEST_NAMES)
    string(REPLACE "_test" "" display_name "${test_name}")
    add_test(NAME "${display_name}" COMMAND LauncherTests "${test_name}")
endforeach()

set(_cli_docs_skip_reason "")
if(CMAKE_CROSSCOMPILING AND NOT CMAKE_CROSSCOMPILING_EMULATOR)
    set(_cli_docs_skip_reason "cross-compiling without CMAKE_CROSSCOMPILING_EMULATOR")
elseif(APPLE AND CMAKE_OSX_ARCHITECTURES)
    if(NOT CMAKE_HOST_SYSTEM_PROCESSOR IN_LIST CMAKE_OSX_ARCHITECTURES)
        set(_cli_docs_skip_reason
            "target macOS architectures (${CMAKE_OSX_ARCHITECTURES}) do not include host (${CMAKE_HOST_SYSTEM_PROCESSOR})")
    endif()
endif()

add_test(
    NAME CliDocsSync
    COMMAND "${CMAKE_COMMAND}"
        "-DPOLYMC_EXECUTABLE=$<TARGET_FILE:${Launcher_Name}>"
        "-DMAN_PAGE=${Launcher_SOURCE_DIR}/program_info/polymc.6.scd"
        "-DTEMP_DIR=${CMAKE_CURRENT_BINARY_DIR}/cli_docs_sync_tmp"
        "-DEMULATOR=${CMAKE_CROSSCOMPILING_EMULATOR}"
        "-DSKIP_REASON=${_cli_docs_skip_reason}"
        "-DTARGET_WIN32=$<BOOL:${WIN32}>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/CheckCliDocsSync.cmake"
)
set_tests_properties(CliDocsSync PROPERTIES
    SKIP_REGULAR_EXPRESSION "CLI_DOCS_SYNC_SKIP:"
)
