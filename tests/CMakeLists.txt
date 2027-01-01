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
    InstanceGroups_test.cpp
    InstanceOperations_test.cpp
    ResourcePackParse_test.cpp
    TexturePackParse_test.cpp
    DataPackParse_test.cpp
    MetaComponentParse_test.cpp
    MetaCacheStore_test.cpp
    ParseUtils_test.cpp
    Task_test.cpp
    INIFile_test.cpp
    JavaVersion_test.cpp
    LaunchController_test.cpp
    MinecraftServerTarget_test.cpp
    Packwiz_test.cpp
    ModDownloadTask_test.cpp
    Index_test.cpp
    Version_test.cpp
    Commandline_test.cpp
    Cli_test.cpp
    CliApp_test.cpp
    LaunchCli_test.cpp
    CliInstance_test.cpp
    ModPlatform_test.cpp
    ModDownloadHash_test.cpp
    ModpackInstall_test.cpp
    Theme_test.cpp
    AssetColorSampler_test.cpp
    Accessibility_test.cpp
    NBT_test.cpp
    ServersFile_test.cpp
    LocalPeer_test.cpp
    ServersPage_test.cpp
    Account_test.cpp
    AccountCli_test.cpp
    ContentUtils_test.cpp
    CliContent_test.cpp
    CliContentApp_test.cpp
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

# Skipped on Windows: the WIN32 AttachConsole/freopen_s path redirects stdout
# away from pipes, so --help output cannot be captured in CI there.
if(NOT WIN32 AND NOT CMAKE_CROSSCOMPILING)
    add_test(
        NAME CliDocsSync
        COMMAND "${CMAKE_COMMAND}"
            "-DPOLYMC_EXECUTABLE=$<TARGET_FILE:${Launcher_Name}>"
            "-DMAN_PAGE=${Launcher_SOURCE_DIR}/program_info/polymc.6.scd"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/CheckCliDocsSync.cmake"
    )
endif()
