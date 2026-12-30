# Localization definitions for the Windows installer/uninstaller resources,
# modeled after ReactOS's sdk/cmake/localization.cmake.
#
# To add a new language:
#   1. Create installer/lang/<ll-CC>.rc with `LANGUAGE LANG_..., SUBLANG_...`
#      and a STRINGTABLE matching common/include/ResourceIds.h.
#   2. Add `#ifdef LANGUAGE_<LL_CC>` include in installer/lang/languages.rc.
#   3. Add the locale tag to _installer_supported_langs below.

set(Launcher_INSTALLER_LANG "all" CACHE STRING
    "Locale(s) to compile into the Windows installer resources ('all' or semicolon-separated tags like 'en-US')")

set(_installer_supported_langs
    en-US
)

function(polymc_resolve_installer_i18n out_defs out_files)
    set(_defs "")
    set(_files "${CMAKE_CURRENT_SOURCE_DIR}/lang/languages.rc")

    if(Launcher_INSTALLER_LANG STREQUAL "all")
        set(_selected "${_installer_supported_langs}")
    else()
        set(_selected "${Launcher_INSTALLER_LANG}")
    endif()

    foreach(_lang IN LISTS _selected)
        if(NOT _lang IN_LIST _installer_supported_langs)
            message(FATAL_ERROR
                "Unknown Launcher_INSTALLER_LANG entry '${_lang}'. "
                "Supported values: all, ${_installer_supported_langs}")
        endif()
        string(TOUPPER "${_lang}" _macro)
        string(REPLACE "-" "_" _macro "${_macro}")
        list(APPEND _defs "LANGUAGE_${_macro}")
        list(APPEND _files "${CMAKE_CURRENT_SOURCE_DIR}/lang/${_lang}.rc")
    endforeach()

    set(${out_defs} "${_defs}" PARENT_SCOPE)
    set(${out_files} "${_files}" PARENT_SCOPE)
endfunction()
