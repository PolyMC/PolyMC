add_library(polymc_cli_lib STATIC
    CliRuntime.cpp
    Dispatch.cpp
    InstanceCommands.cpp
    AccountCommands.cpp
    PackCommands.cpp
    LaunchCommand.cpp
)
set_target_properties(polymc_cli_lib PROPERTIES
    COMPILE_WARNING_AS_ERROR ${Launcher_WARNING_AS_ERROR}
    UNITY_BUILD ${ENABLE_UNITY_BUILD}
)
target_include_directories(polymc_cli_lib PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(polymc_cli_lib PUBLIC
    Launcher_core
    LocalPeer
)
target_compile_definitions(polymc_cli_lib PRIVATE
    LAUNCHER_GUI_BINARY_NAME="${Launcher_GUI_BINARY_NAME}"
)

add_executable(polymc_cli main.cpp)
set_target_properties(polymc_cli PROPERTIES
    OUTPUT_NAME "${Launcher_CLI_BINARY_NAME}"
    COMPILE_WARNING_AS_ERROR ${Launcher_WARNING_AS_ERROR}
)
target_link_libraries(polymc_cli PRIVATE polymc_cli_lib)
if(DEFINED Launcher_BINARY_RPATH)
    set_target_properties(polymc_cli PROPERTIES INSTALL_RPATH "${Launcher_BINARY_RPATH}")
endif()

install(TARGETS polymc_cli
    RUNTIME DESTINATION "${BINARY_DEST_DIR}" COMPONENT Runtime
)
