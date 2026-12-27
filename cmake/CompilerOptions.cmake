# Cross-compiler build optimization, hardening, sanitizer, and warning options.
# Supports MSVC (cl.exe), Clang-CL (clang-cl + lld-link), Clang/AppleClang (GNU frontend), and GCC.

include_guard(GLOBAL)
include(CheckLinkerFlag)

###############################################################################
# Compiler & Frontend Classification
###############################################################################

set(LAUNCHER_IS_MSVC_FRONTEND FALSE)
if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC" OR CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set(LAUNCHER_IS_MSVC_FRONTEND TRUE)
endif()

set(LAUNCHER_IS_MSVC FALSE)
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set(LAUNCHER_IS_MSVC TRUE)
endif()

set(LAUNCHER_IS_CLANG_CL FALSE)
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND LAUNCHER_IS_MSVC_FRONTEND)
    set(LAUNCHER_IS_CLANG_CL TRUE)
endif()

set(LAUNCHER_IS_CLANG_GNU FALSE)
if((CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang") AND NOT LAUNCHER_IS_MSVC_FRONTEND)
    set(LAUNCHER_IS_CLANG_GNU TRUE)
endif()

set(LAUNCHER_IS_MSVC_LINKER FALSE)
if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC" OR CMAKE_CXX_COMPILER_LINKER_FRONTEND_VARIANT STREQUAL "MSVC")
    set(LAUNCHER_IS_MSVC_LINKER TRUE)
endif()

set(LAUNCHER_IS_CLANG_MSVC_GNU FALSE)
if(LAUNCHER_IS_CLANG_GNU AND LAUNCHER_IS_MSVC_LINKER)
    set(LAUNCHER_IS_CLANG_MSVC_GNU TRUE)
endif()

set(LAUNCHER_IS_GCC FALSE)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set(LAUNCHER_IS_GCC TRUE)
endif()

# Generator expression matching optimized build configurations
set(_launcher_opt_cfg "$<CONFIG:Release,RelWithDebInfo,MinSizeRel>")

get_property(_launcher_is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)

function(_launcher_warn_if_non_opt_single_config _feature_label)
    if(NOT _launcher_is_multi_config)
        if(NOT CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo|MinSizeRel)$")
            message(WARNING "${_feature_label} applies only to Release, RelWithDebInfo, and MinSizeRel builds (current CMAKE_BUILD_TYPE='${CMAKE_BUILD_TYPE}').")
        endif()
    endif()
endfunction()

function(_launcher_find_clang_rt_dir _out_dir _out_arch)
    execute_process(
        COMMAND "${CMAKE_CXX_COMPILER}" -print-resource-dir
        OUTPUT_VARIABLE _res_dir
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE _res_code
    )
    if(NOT _res_code EQUAL 0 OR NOT _res_dir)
        message(FATAL_ERROR "Failed to query Clang resource directory from '${CMAKE_CXX_COMPILER}'.")
    endif()
    file(TO_CMAKE_PATH "${_res_dir}/lib/windows" _rt_dir)
    if(NOT EXISTS "${_rt_dir}")
        message(FATAL_ERROR "Clang Windows runtime library directory not found at '${_rt_dir}'.")
    endif()

    set(_arch "")
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _proc_lower)
    if(_proc_lower MATCHES "^(arm64|aarch64)$")
        set(_arch "aarch64")
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(_arch "x86_64")
    else()
        set(_arch "i386")
    endif()

    set(${_out_dir} "${_rt_dir}" PARENT_SCOPE)
    set(${_out_arch} "${_arch}" PARENT_SCOPE)
endfunction()

###############################################################################
# User Options
###############################################################################

option(ENABLE_LTO "Legacy alias for Launcher_LTO=AUTO" OFF)
set(Launcher_LTO "OFF" CACHE STRING "Link-Time Optimization mode: OFF, AUTO, THIN, FULL")
set_property(CACHE Launcher_LTO PROPERTY STRINGS OFF AUTO THIN FULL)
option(Launcher_LTO_CACHE "Enable ThinLTO incremental cache when supported" ON)

set(Launcher_PGO "OFF" CACHE STRING "Profile-Guided Optimization mode: OFF, GENERATE, USE")
set_property(CACHE Launcher_PGO PROPERTY STRINGS OFF GENERATE USE)
set(Launcher_PGO_DIR "${CMAKE_BINARY_DIR}/pgo-profiles" CACHE PATH "Directory for PGO raw profile output (GENERATE) or GCC .gcda profiles (USE)")
set(Launcher_PGO_PROFILE "" CACHE FILEPATH "Merged PGO profile file for USE mode (.profdata for Clang/clang-cl, .pgd for MSVC)")

option(Launcher_ENABLE_ASAN "Enable AddressSanitizer" OFF)
option(Launcher_ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer" OFF)
option(Launcher_ENABLE_TSAN "Enable ThreadSanitizer" OFF)
option(Launcher_UBSAN_TRAP "Trap (abort) instead of printing diagnostics on UBSan violations" OFF)
option(Launcher_ASAN_DISABLE_STL_ANNOTATIONS "Disable MSVC STL container annotations under Windows ASan (recommended when linking non-ASan Qt DLLs)" ON)

option(Launcher_ENABLE_HARDENING "Enable security hardening and dead-stripping compiler flags" ON)
option(Launcher_WARNING_AS_ERROR "Treat compiler warnings in launcher targets as errors" OFF)

###############################################################################
# Option Normalization & Validation
###############################################################################

set(_launcher_valid_lto_modes OFF AUTO THIN FULL)
string(TOUPPER "${Launcher_LTO}" _launcher_lto_mode)
if(_launcher_lto_mode STREQUAL "OFF" AND ENABLE_LTO)
    set(_launcher_lto_mode "AUTO")
endif()
if(NOT _launcher_lto_mode IN_LIST _launcher_valid_lto_modes)
    message(FATAL_ERROR "Invalid Launcher_LTO='${Launcher_LTO}'. Expected one of: OFF, AUTO, THIN, FULL.")
endif()

set(_launcher_valid_pgo_modes OFF GENERATE USE)
string(TOUPPER "${Launcher_PGO}" _launcher_pgo_mode)
if(NOT _launcher_pgo_mode IN_LIST _launcher_valid_pgo_modes)
    message(FATAL_ERROR "Invalid Launcher_PGO='${Launcher_PGO}'. Expected one of: OFF, GENERATE, USE.")
endif()

set(_launcher_any_sanitizer FALSE)
if(Launcher_ENABLE_ASAN OR Launcher_ENABLE_UBSAN OR Launcher_ENABLE_TSAN)
    set(_launcher_any_sanitizer TRUE)
endif()

if(Launcher_ENABLE_ASAN AND Launcher_ENABLE_TSAN)
    message(FATAL_ERROR "Launcher_ENABLE_ASAN and Launcher_ENABLE_TSAN are mutually exclusive.")
endif()

if(Launcher_ENABLE_ASAN AND CMAKE_SYSTEM_NAME STREQUAL "OpenBSD")
    message(FATAL_ERROR "AddressSanitizer (Launcher_ENABLE_ASAN) is not supported on OpenBSD.")
endif()

if(Launcher_ENABLE_TSAN AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "OpenBSD"))
    message(FATAL_ERROR "ThreadSanitizer (Launcher_ENABLE_TSAN) is not supported on ${CMAKE_SYSTEM_NAME}.")
endif()

if(Launcher_ENABLE_UBSAN AND LAUNCHER_IS_MSVC)
    message(FATAL_ERROR "UndefinedBehaviorSanitizer (Launcher_ENABLE_UBSAN) is not supported by MSVC cl.exe; use clang-cl, Clang, or GCC.")
endif()

if(NOT _launcher_pgo_mode STREQUAL "OFF" AND _launcher_any_sanitizer)
    message(FATAL_ERROR "Launcher_PGO=${_launcher_pgo_mode} cannot be combined with sanitizers.")
endif()

###############################################################################
# Base Language Compliance, Stack Size, and Hardening
###############################################################################

if(LAUNCHER_IS_MSVC_FRONTEND)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/permissive->)
endif()

if(Launcher_ENABLE_HARDENING)
    if(LAUNCHER_IS_MSVC_FRONTEND)
        add_compile_options(
            /GS
            $<${_launcher_opt_cfg}:/Gw>
            $<${_launcher_opt_cfg}:/Gy>
        )
        # MSVC cl.exe disallows /guard:cf with /fsanitize=address
        if(NOT Launcher_ENABLE_ASAN)
            add_compile_options(/guard:cf)
            add_link_options(/guard:cf)
        endif()
    else()
        add_compile_options(
            -fstack-protector-strong
            -ftrivial-auto-var-init=pattern
        )
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            if(NOT CMAKE_CXX_FLAGS MATCHES "_FORTIFY_SOURCE")
                add_compile_options($<${_launcher_opt_cfg}:-D_FORTIFY_SOURCE=2>)
            endif()
        elseif(WIN32)
            add_compile_options(
                $<${_launcher_opt_cfg}:-ffunction-sections>
                $<${_launcher_opt_cfg}:-fdata-sections>
            )
        endif()
    endif()
endif()

# Increase stack size to 8 MiB on Windows in non-Debug builds
if(WIN32)
    if(LAUNCHER_IS_MSVC_LINKER)
        add_link_options($<$<NOT:$<CONFIG:Debug>>:LINKER:/STACK:8388608>)
    else()
        add_link_options($<$<NOT:$<CONFIG:Debug>>:-Wl,--stack,8388608>)
    endif()
endif()

###############################################################################
# Link-Time Optimization (LTO)
###############################################################################

set(_launcher_msvc_gl_added FALSE)
set(_launcher_need_no_incremental FALSE)

if(NOT _launcher_lto_mode STREQUAL "OFF")
    _launcher_warn_if_non_opt_single_config("Launcher_LTO=${_launcher_lto_mode}")

    if(LAUNCHER_IS_CLANG_CL)
        if(CMAKE_LINKER)
            get_filename_component(_linker_name "${CMAKE_LINKER}" NAME_WE)
            if(NOT _linker_name MATCHES "lld-link")
                message(FATAL_ERROR "Launcher_LTO on clang-cl requires lld-link (found CMAKE_LINKER='${CMAKE_LINKER}').")
            endif()
        endif()

        if(_launcher_lto_mode STREQUAL "FULL")
            add_compile_options($<${_launcher_opt_cfg}:-flto=full>)
            message(STATUS "LTO: clang-cl Full LTO (-flto=full)")
        else()
            add_compile_options($<${_launcher_opt_cfg}:-flto=thin>)
            if(Launcher_LTO_CACHE)
                set(_lto_cache_dir "${CMAKE_BINARY_DIR}/lto-cache")
                add_link_options($<${_launcher_opt_cfg}:/lldltocache:${_lto_cache_dir}>)
                message(STATUS "LTO: clang-cl ThinLTO (-flto=thin, cache: ${_lto_cache_dir})")
            else()
                message(STATUS "LTO: clang-cl ThinLTO (-flto=thin)")
            endif()
        endif()
        set(_launcher_need_no_incremental TRUE)

    elseif(LAUNCHER_IS_MSVC)
        add_compile_options($<${_launcher_opt_cfg}:/GL>)
        set(_launcher_msvc_gl_added TRUE)
        set(CMAKE_STATIC_LINKER_FLAGS_RELEASE "${CMAKE_STATIC_LINKER_FLAGS_RELEASE} /LTCG")
        set(CMAKE_STATIC_LINKER_FLAGS_RELWITHDEBINFO "${CMAKE_STATIC_LINKER_FLAGS_RELWITHDEBINFO} /LTCG")
        set(CMAKE_STATIC_LINKER_FLAGS_MINSIZEREL "${CMAKE_STATIC_LINKER_FLAGS_MINSIZEREL} /LTCG")

        if(_launcher_pgo_mode STREQUAL "OFF")
            if(_launcher_lto_mode STREQUAL "THIN")
                add_link_options($<${_launcher_opt_cfg}:/LTCG:incremental>)
                message(STATUS "LTO: MSVC /GL + /LTCG:incremental")
            else()
                add_link_options($<${_launcher_opt_cfg}:/LTCG>)
                message(STATUS "LTO: MSVC /GL + /LTCG")
            endif()
        else()
            message(STATUS "LTO: MSVC /GL (LTCG mode managed by Launcher_PGO=${_launcher_pgo_mode})")
        endif()
        set(_launcher_need_no_incremental TRUE)

    elseif(LAUNCHER_IS_CLANG_GNU)
        if(_launcher_lto_mode STREQUAL "FULL")
            add_compile_options($<${_launcher_opt_cfg}:-flto=full>)
            add_link_options($<${_launcher_opt_cfg}:-flto=full>)
            message(STATUS "LTO: Clang Full LTO (-flto=full)")
        else()
            add_compile_options($<${_launcher_opt_cfg}:-flto=thin>)
            add_link_options($<${_launcher_opt_cfg}:-flto=thin>)
            if(Launcher_LTO_CACHE)
                set(_lto_cache_dir "${CMAKE_BINARY_DIR}/lto-cache")
                if(APPLE)
                    add_link_options($<${_launcher_opt_cfg}:-Wl,-cache_path_lto,${_lto_cache_dir}>)
                    message(STATUS "LTO: AppleClang ThinLTO (-flto=thin, cache: ${_lto_cache_dir})")
                elseif(LAUNCHER_IS_CLANG_MSVC_GNU)
                    add_link_options($<${_launcher_opt_cfg}:LINKER:/lldltocache:${_lto_cache_dir}>)
                    message(STATUS "LTO: Clang ThinLTO (-flto=thin, lld-link cache: ${_lto_cache_dir})")
                else()
                    check_linker_flag(CXX "-Wl,--thinlto-cache-dir=${_lto_cache_dir}" _launcher_has_lld_thinlto_cache)
                    if(_launcher_has_lld_thinlto_cache)
                        add_link_options($<${_launcher_opt_cfg}:-Wl,--thinlto-cache-dir=${_lto_cache_dir}>)
                        message(STATUS "LTO: Clang ThinLTO (-flto=thin, lld cache: ${_lto_cache_dir})")
                    else()
                        message(STATUS "LTO: Clang ThinLTO (-flto=thin)")
                    endif()
                endif()
            else()
                message(STATUS "LTO: Clang ThinLTO (-flto=thin)")
            endif()
        endif()
        if(LAUNCHER_IS_CLANG_MSVC_GNU)
            set(_launcher_need_no_incremental TRUE)
        endif()

    elseif(LAUNCHER_IS_GCC)
        if(_launcher_lto_mode STREQUAL "FULL")
            add_compile_options($<${_launcher_opt_cfg}:-flto=auto> $<${_launcher_opt_cfg}:-flto-partition=one>)
            add_link_options($<${_launcher_opt_cfg}:-flto=auto> $<${_launcher_opt_cfg}:-flto-partition=one>)
            message(STATUS "LTO: GCC Full LTO (-flto=auto -flto-partition=one)")
        else()
            if(_launcher_lto_mode STREQUAL "THIN")
                message(STATUS "LTO: GCC does not have ThinLTO; using parallel WHOPR LTO (-flto=auto)")
            else()
                message(STATUS "LTO: GCC WHOPR LTO (-flto=auto)")
            endif()
            add_compile_options($<${_launcher_opt_cfg}:-flto=auto>)
            add_link_options($<${_launcher_opt_cfg}:-flto=auto>)
        endif()
    else()
        include(CheckIPOSupported)
        check_ipo_supported(RESULT _ipo_ok OUTPUT _ipo_err)
        if(_ipo_ok)
            set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
            set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON)
            set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL ON)
            message(STATUS "LTO: generic CMake IPO enabled")
        else()
            message(FATAL_ERROR "Launcher_LTO=${_launcher_lto_mode} requested, but compiler does not support IPO: ${_ipo_err}")
        endif()
    endif()
endif()

###############################################################################
# Profile-Guided Optimization (PGO)
###############################################################################

if(NOT _launcher_pgo_mode STREQUAL "OFF")
    _launcher_warn_if_non_opt_single_config("Launcher_PGO=${_launcher_pgo_mode}")

    if(LAUNCHER_IS_CLANG_CL OR LAUNCHER_IS_CLANG_GNU)
        get_filename_component(_clang_bin_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
        find_program(LAUNCHER_LLVM_PROFDATA NAMES llvm-profdata HINTS "${_clang_bin_dir}")

        if(_launcher_pgo_mode STREQUAL "GENERATE")
            file(MAKE_DIRECTORY "${Launcher_PGO_DIR}")
            add_compile_options(
                $<${_launcher_opt_cfg}:-fprofile-generate=${Launcher_PGO_DIR}>
                $<${_launcher_opt_cfg}:-fprofile-update=atomic>
            )
            if(LAUNCHER_IS_CLANG_CL)
                _launcher_find_clang_rt_dir(_pgo_rt_dir _pgo_rt_arch)
                add_link_options($<${_launcher_opt_cfg}:/LIBPATH:${_pgo_rt_dir}>)
                set(_launcher_need_no_incremental TRUE)
            else()
                add_link_options($<${_launcher_opt_cfg}:-fprofile-generate=${Launcher_PGO_DIR}>)
            endif()

            set(_default_merged_profdata "${Launcher_PGO_DIR}/merged.profdata")
            if(LAUNCHER_LLVM_PROFDATA)
                add_custom_target(pgo-merge
                    COMMAND "${CMAKE_COMMAND}"
                        "-DPGO_TOOL_KIND=LLVM"
                        "-DPGO_TOOL=${LAUNCHER_LLVM_PROFDATA}"
                        "-DPGO_DIR=${Launcher_PGO_DIR}"
                        "-DOUTPUT=${_default_merged_profdata}"
                        -P "${CMAKE_CURRENT_LIST_DIR}/MergePgoProfiles.cmake"
                    COMMENT "Merging LLVM PGO raw profiles into ${_default_merged_profdata}"
                    VERBATIM
                )
            endif()
            message(STATUS "PGO: Clang GENERATE (profiles -> ${Launcher_PGO_DIR})")
        else()
            set(_pgo_profile_path "${Launcher_PGO_PROFILE}")
            if(NOT _pgo_profile_path)
                set(_pgo_profile_path "${Launcher_PGO_DIR}/merged.profdata")
            endif()
            if(NOT EXISTS "${_pgo_profile_path}")
                message(FATAL_ERROR "Launcher_PGO=USE requires an existing merged profile at '${_pgo_profile_path}'. Run a GENERATE build, exercise the launcher, and build target 'pgo-merge' (or run llvm-profdata merge) first.")
            endif()
            add_compile_options(
                $<${_launcher_opt_cfg}:-fprofile-use=${_pgo_profile_path}>
                $<${_launcher_opt_cfg}:-Wno-profile-instr-unprofiled>
                $<${_launcher_opt_cfg}:-Wno-profile-instr-out-of-date>
            )
            if(LAUNCHER_IS_CLANG_CL)
                set(_launcher_need_no_incremental TRUE)
            endif()
            message(STATUS "PGO: Clang USE (profile: ${_pgo_profile_path})")
        endif()

    elseif(LAUNCHER_IS_GCC)
        if(_launcher_pgo_mode STREQUAL "GENERATE")
            file(MAKE_DIRECTORY "${Launcher_PGO_DIR}")
            add_compile_options(
                $<${_launcher_opt_cfg}:-fprofile-generate=${Launcher_PGO_DIR}>
                $<${_launcher_opt_cfg}:-fprofile-update=atomic>
            )
            add_link_options($<${_launcher_opt_cfg}:-fprofile-generate=${Launcher_PGO_DIR}>)
            message(STATUS "PGO: GCC GENERATE (profiles -> ${Launcher_PGO_DIR})")
        else()
            if(NOT EXISTS "${Launcher_PGO_DIR}")
                message(FATAL_ERROR "Launcher_PGO=USE requires existing GCC profile directory '${Launcher_PGO_DIR}'.")
            endif()
            add_compile_options(
                $<${_launcher_opt_cfg}:-fprofile-use=${Launcher_PGO_DIR}>
                $<${_launcher_opt_cfg}:-fprofile-correction>
                $<${_launcher_opt_cfg}:-Wno-missing-profile>
            )
            add_link_options($<${_launcher_opt_cfg}:-fprofile-use=${Launcher_PGO_DIR}>)
            message(STATUS "PGO: GCC USE (dir: ${Launcher_PGO_DIR})")
        endif()

    elseif(LAUNCHER_IS_MSVC)
        if(NOT _launcher_msvc_gl_added)
            add_compile_options($<${_launcher_opt_cfg}:/GL>)
            set(CMAKE_STATIC_LINKER_FLAGS_RELEASE "${CMAKE_STATIC_LINKER_FLAGS_RELEASE} /LTCG")
            set(CMAKE_STATIC_LINKER_FLAGS_RELWITHDEBINFO "${CMAKE_STATIC_LINKER_FLAGS_RELWITHDEBINFO} /LTCG")
            set(CMAKE_STATIC_LINKER_FLAGS_MINSIZEREL "${CMAKE_STATIC_LINKER_FLAGS_MINSIZEREL} /LTCG")
        endif()
        set(_launcher_need_no_incremental TRUE)

        get_filename_component(_msvc_bin_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
        find_program(LAUNCHER_MSVC_PGOMGR NAMES pgomgr HINTS "${_msvc_bin_dir}")

        if(_launcher_pgo_mode STREQUAL "GENERATE")
            file(MAKE_DIRECTORY "${Launcher_PGO_DIR}")
            set(_default_pgd "${Launcher_PGO_DIR}/polymc.pgd")
            add_link_options(
                $<${_launcher_opt_cfg}:/LTCG>
                $<${_launcher_opt_cfg}:/GENPROFILE:PGD=${_default_pgd}>
            )
            if(LAUNCHER_MSVC_PGOMGR)
                add_custom_target(pgo-merge
                    COMMAND "${CMAKE_COMMAND}"
                        "-DPGO_TOOL_KIND=MSVC"
                        "-DPGO_TOOL=${LAUNCHER_MSVC_PGOMGR}"
                        "-DPGO_DIR=${Launcher_PGO_DIR}"
                        "-DRUNTIME_DIR=${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
                        "-DOUTPUT=${_default_pgd}"
                        -P "${CMAKE_CURRENT_LIST_DIR}/MergePgoProfiles.cmake"
                    COMMENT "Merging MSVC PGO .pgc files into ${_default_pgd}"
                    VERBATIM
                )
            endif()
            message(STATUS "PGO: MSVC GENERATE (PGD -> ${_default_pgd})")
        else()
            set(_pgo_pgd_path "${Launcher_PGO_PROFILE}")
            if(NOT _pgo_pgd_path)
                set(_pgo_pgd_path "${Launcher_PGO_DIR}/polymc.pgd")
            endif()
            if(NOT EXISTS "${_pgo_pgd_path}")
                message(FATAL_ERROR "Launcher_PGO=USE requires an existing MSVC .pgd database at '${_pgo_pgd_path}'.")
            endif()
            add_link_options(
                $<${_launcher_opt_cfg}:/LTCG>
                $<${_launcher_opt_cfg}:/USEPROFILE:PGD=${_pgo_pgd_path}>
            )
            message(STATUS "PGO: MSVC USE (PGD: ${_pgo_pgd_path})")
        endif()
    else()
        message(FATAL_ERROR "Launcher_PGO=${_launcher_pgo_mode} is not implemented for compiler '${CMAKE_CXX_COMPILER_ID}'.")
    endif()
endif()

###############################################################################
# Sanitizers (ASan, UBSan, TSan)
###############################################################################

if(_launcher_any_sanitizer)
    if(LAUNCHER_IS_MSVC_FRONTEND)
        # Preserve frame pointers for readable stack traces (clang-cl rejects -fno-omit-frame-pointer)
        add_compile_options(/Oy-)
    else()
        add_compile_options(-fno-omit-frame-pointer)
    endif()

    if(LAUNCHER_IS_MSVC)
        # Only ASan reaches here (UBSan and TSan were rejected above)
        string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
        string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
        add_compile_options(/fsanitize=address)
        if(Launcher_ASAN_DISABLE_STL_ANNOTATIONS)
            add_compile_definitions(_DISABLE_VECTOR_ANNOTATION _DISABLE_STRING_ANNOTATION)
        endif()
        add_link_options(/INCREMENTAL:NO)
        message(STATUS "Sanitizers: MSVC AddressSanitizer (/fsanitize=address)")

    elseif(LAUNCHER_IS_CLANG_CL)
        set(_san_items "")
        if(Launcher_ENABLE_ASAN)
            list(APPEND _san_items "address")
            string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
            string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
        endif()
        if(Launcher_ENABLE_UBSAN)
            list(APPEND _san_items "undefined")
        endif()
        string(JOIN "," _san_str ${_san_items})
        add_compile_options("-fsanitize=${_san_str}")

        if(Launcher_ENABLE_ASAN)
            _launcher_find_clang_rt_dir(_san_rt_dir _san_rt_arch)
            if(Launcher_ASAN_DISABLE_STL_ANNOTATIONS)
                add_compile_definitions(_DISABLE_VECTOR_ANNOTATION _DISABLE_STRING_ANNOTATION)
            endif()

            set(_asan_dyn_lib "${_san_rt_dir}/clang_rt.asan_dynamic-${_san_rt_arch}.lib")
            set(_asan_dyn_thunk "${_san_rt_dir}/clang_rt.asan_dynamic_runtime_thunk-${_san_rt_arch}.lib")
            set(_asan_dyn_dll "${_san_rt_dir}/clang_rt.asan_dynamic-${_san_rt_arch}.dll")

            if(NOT EXISTS "${_asan_dyn_lib}" OR NOT EXISTS "${_asan_dyn_thunk}" OR NOT EXISTS "${_asan_dyn_dll}")
                message(FATAL_ERROR "Clang Windows ASan dynamic runtime libraries not found in '${_san_rt_dir}'.")
            endif()

            add_link_options(
                "/LIBPATH:${_san_rt_dir}"
                "clang_rt.asan_dynamic-${_san_rt_arch}.lib"
                "/wholearchive:clang_rt.asan_dynamic_runtime_thunk-${_san_rt_arch}.lib"
                "/INCREMENTAL:NO"
            )
            # Stage runtime DLL alongside built binaries and tests
            if(CMAKE_RUNTIME_OUTPUT_DIRECTORY)
                configure_file("${_asan_dyn_dll}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/clang_rt.asan_dynamic-${_san_rt_arch}.dll" COPYONLY)
            endif()
        endif()

        if(Launcher_ENABLE_UBSAN)
            if(Launcher_UBSAN_TRAP)
                add_compile_options(-fsanitize-trap=undefined)
            elseif(NOT Launcher_ENABLE_ASAN)
                # LLVM compiler-rt builds ubsan_standalone*.lib with /MT only on Windows, which conflicts
                # with the dynamic /MD CRT required by Qt. Trap mode needs no standalone runtime library.
                add_compile_options(-fsanitize-trap=undefined)
                message(STATUS "UBSan: standalone Windows clang-cl (/MD) enables -fsanitize-trap=undefined (combine with -DLauncher_ENABLE_ASAN=ON for full diagnostic UBSan output)")
            endif()
        endif()

        message(STATUS "Sanitizers: clang-cl (-fsanitize=${_san_str})")

    else()
        # GNU frontend (Clang, AppleClang, GCC)
        set(_san_items "")
        if(Launcher_ENABLE_ASAN)
            list(APPEND _san_items "address")
        endif()
        if(Launcher_ENABLE_UBSAN)
            list(APPEND _san_items "undefined")
        endif()
        if(Launcher_ENABLE_TSAN)
            list(APPEND _san_items "thread")
        endif()
        string(JOIN "," _san_str ${_san_items})
        add_compile_options("-fsanitize=${_san_str}")
        if(LAUNCHER_IS_CLANG_MSVC_GNU)
            if(Launcher_ENABLE_ASAN)
                _launcher_find_clang_rt_dir(_san_rt_dir _san_rt_arch)
                if(Launcher_ASAN_DISABLE_STL_ANNOTATIONS)
                    add_compile_definitions(_DISABLE_VECTOR_ANNOTATION _DISABLE_STRING_ANNOTATION)
                endif()
                set(_asan_dyn_lib "${_san_rt_dir}/clang_rt.asan_dynamic-${_san_rt_arch}.lib")
                set(_asan_dyn_thunk "${_san_rt_dir}/clang_rt.asan_dynamic_runtime_thunk-${_san_rt_arch}.lib")
                set(_asan_dyn_dll "${_san_rt_dir}/clang_rt.asan_dynamic-${_san_rt_arch}.dll")
                if(NOT EXISTS "${_asan_dyn_lib}" OR NOT EXISTS "${_asan_dyn_thunk}" OR NOT EXISTS "${_asan_dyn_dll}")
                    message(FATAL_ERROR "Clang Windows ASan dynamic runtime libraries not found in '${_san_rt_dir}'.")
                endif()
                add_link_options(
                    "LINKER:/LIBPATH:${_san_rt_dir}"
                    "LINKER:${_asan_dyn_lib}"
                    "LINKER:/wholearchive:${_asan_dyn_thunk}"
                )
                set(_launcher_need_no_incremental TRUE)
                if(CMAKE_RUNTIME_OUTPUT_DIRECTORY)
                    configure_file("${_asan_dyn_dll}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/clang_rt.asan_dynamic-${_san_rt_arch}.dll" COPYONLY)
                endif()
            endif()
            if(Launcher_ENABLE_UBSAN)
                if(Launcher_UBSAN_TRAP OR NOT Launcher_ENABLE_ASAN)
                    add_compile_options(-fsanitize-trap=undefined)
                endif()
            endif()
        else()
            add_link_options("-fsanitize=${_san_str}")
            if(Launcher_ENABLE_UBSAN)
                if(Launcher_UBSAN_TRAP OR CMAKE_SYSTEM_NAME STREQUAL "OpenBSD")
                    add_compile_options(-fsanitize-trap=undefined)
                    add_link_options(-fsanitize-trap=undefined)
                    if(CMAKE_SYSTEM_NAME STREQUAL "OpenBSD" AND NOT Launcher_UBSAN_TRAP)
                        message(STATUS "UBSan: OpenBSD enables -fsanitize-trap=undefined (libclang_rt.ubsan_standalone is not shipped)")
                    endif()
                endif()
                if(CMAKE_SYSTEM_NAME STREQUAL "OpenBSD")
                    add_link_options(-Wl,--no-execute-only)
                endif()
            endif()
        endif()
        message(STATUS "Sanitizers: -fsanitize=${_san_str}")
    endif()
endif()

if(_launcher_need_no_incremental AND LAUNCHER_IS_MSVC_LINKER)
    add_link_options($<${_launcher_opt_cfg}:LINKER:/INCREMENTAL:NO>)
endif()

###############################################################################
# Target-Scoped Warning Helpers
###############################################################################

function(launcher_configure_target_warnings target_name)
    if(Launcher_WARNING_AS_ERROR)
        if(LAUNCHER_IS_MSVC_FRONTEND)
            target_compile_options(${target_name} PRIVATE /WX)
        else()
            target_compile_options(${target_name} PRIVATE -Werror)
        endif()
    endif()
endfunction()
