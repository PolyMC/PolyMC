project(tests)

set(TEST_SOURCES
    FileSystem_test.cpp
    GZip_test.cpp
    LogModel_test.cpp
    ArchiveExtractor_test.cpp
    GradleSpecifier_test.cpp
    PackageManifest_test.cpp
    MojangVersionFormat_test.cpp
    Library_test.cpp
    ResourceFolderModel_test.cpp
    InstanceContentClassifier_test.cpp
    ResourcePackParse_test.cpp
    TexturePackParse_test.cpp
    DataPackParse_test.cpp
    ShaderPackParse_test.cpp
    MetaComponentParse_test.cpp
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
    ModpackExport_test.cpp
    InstanceStaging_test.cpp
    IconList_test.cpp
)

if(Launcher_ENABLE_IROH)
    list(APPEND TEST_SOURCES
        Iroh_test.cpp
        InstancePack_test.cpp
        ModpackShare_test.cpp
    )
endif()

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

if(Launcher_ENABLE_IROH)
    # iroh's accept call has no timeout of its own
    set_tests_properties(Iroh PROPERTIES TIMEOUT 60)
endif()
