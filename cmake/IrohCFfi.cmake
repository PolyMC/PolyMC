# Builds the official iroh C bindings (libraries/iroh-c-ffi) with cargo and
# exposes them as the imported target iroh::c_ffi.

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # The static library needs a different set of system libraries per platform.
    message(FATAL_ERROR "Launcher_ENABLE_IROH is only supported on Linux for now.")
endif()

set(IROH_C_FFI_DIR "${PROJECT_SOURCE_DIR}/libraries/iroh-c-ffi")
if(NOT EXISTS "${IROH_C_FFI_DIR}/Cargo.toml")
    message(FATAL_ERROR "libraries/iroh-c-ffi is missing. Run: git submodule update --init libraries/iroh-c-ffi")
endif()

find_program(CARGO_EXECUTABLE cargo REQUIRED)
find_package(Threads REQUIRED)

set(IROH_C_FFI_TARGET_DIR "${PROJECT_BINARY_DIR}/iroh-c-ffi")
set(IROH_C_FFI_LIBRARY "${IROH_C_FFI_TARGET_DIR}/release/${CMAKE_STATIC_LIBRARY_PREFIX}iroh_c_ffi${CMAKE_STATIC_LIBRARY_SUFFIX}")

# Always runs, cargo itself decides whether anything needs rebuilding.
add_custom_target(iroh_c_ffi_build
    COMMAND "${CARGO_EXECUTABLE}" build --release --locked --lib --target-dir "${IROH_C_FFI_TARGET_DIR}"
    WORKING_DIRECTORY "${IROH_C_FFI_DIR}"
    BYPRODUCTS "${IROH_C_FFI_LIBRARY}"
    COMMENT "Building iroh-c-ffi with cargo"
    USES_TERMINAL
    VERBATIM
)

add_library(iroh::c_ffi STATIC IMPORTED GLOBAL)
set_target_properties(iroh::c_ffi PROPERTIES
    IMPORTED_LOCATION "${IROH_C_FFI_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${IROH_C_FFI_DIR}"
    INTERFACE_LINK_LIBRARIES "Threads::Threads;${CMAKE_DL_LIBS};m"
)
add_dependencies(iroh::c_ffi iroh_c_ffi_build)
