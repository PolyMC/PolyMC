# SPDX-License-Identifier: GPL-3.0-only
#
# Verifies that the CLI options printed by `polymc --help` match the OPTIONS
# section of program_info/polymc.6.scd in both directions (short and long).

cmake_minimum_required(VERSION 3.25)

if(SKIP_REASON)
    message(STATUS "CLI_DOCS_SYNC_SKIP: ${SKIP_REASON}")
    return()
endif()

if(NOT POLYMC_EXECUTABLE OR NOT EXISTS "${POLYMC_EXECUTABLE}")
    message(FATAL_ERROR "Launcher executable not found: '${POLYMC_EXECUTABLE}'")
endif()
if(NOT MAN_PAGE OR NOT EXISTS "${MAN_PAGE}")
    message(FATAL_ERROR "Man page not found: '${MAN_PAGE}'")
endif()
if(NOT TEMP_DIR)
    message(FATAL_ERROR "TEMP_DIR must be set so the launcher never touches user data")
endif()

# Options injected automatically by Qt's QCommandLineParser::addHelpOption():
#   -?          Windows-only help alias (not accepted on Unix)
#   --help-all  Generic Qt options dump (not a PolyMC-defined CLI option)
# Excluded so the man page documents PolyMC's own options consistently across
# platforms and survives a parser refactor off QCommandLineParser.
set(QT_IMPLICIT_OPTIONS "-?" "--help-all")

function(_split_lines raw_text out_var)
    string(REPLACE "\r\n" "\n" _norm "${raw_text}")
    string(REPLACE "\r" "\n" _norm "${_norm}")
    string(REPLACE "\\" "__CLI_DOCS_BS__" _norm "${_norm}")
    string(REPLACE ";" "__CLI_DOCS_SC__" _norm "${_norm}")
    string(REPLACE "\n" ";" _lines "${_norm}")
    set(${out_var} "${_lines}" PARENT_SCOPE)
endfunction()

function(_extract_option_tokens spec_str out_tokens)
    string(REPLACE "," ";" _parts "${spec_str}")
    set(_tokens)
    foreach(_part IN LISTS _parts)
        string(STRIP "${_part}" _part)
        if(_part MATCHES "^(--[A-Za-z0-9][A-Za-z0-9_-]*|-[A-Za-z0-9?])([ \t=]|$)")
            list(APPEND _tokens "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    set(${out_tokens} "${_tokens}" PARENT_SCOPE)
endfunction()

function(_record_option_group tokens names_var groups_var)
    if(NOT tokens)
        return()
    endif()
    list(REMOVE_DUPLICATES tokens)
    list(SORT tokens)
    set(_names ${${names_var}})
    set(_groups ${${groups_var}})
    list(APPEND _names ${tokens})
    list(JOIN tokens ", " _group_str)
    list(APPEND _groups "${_group_str}")
    set(${names_var} "${_names}" PARENT_SCOPE)
    set(${groups_var} "${_groups}" PARENT_SCOPE)
endfunction()

# Run headless in C locale and pass a throwaway data directory so --help
# never requires a display and can never touch the user's real data folder.
set(ENV{QT_QPA_PLATFORM} "offscreen")
set(ENV{QT_COMMAND_LINE_PARSER_NO_GUI_MESSAGE_BOXES} "1")
set(ENV{LC_ALL} "C")
set(ENV{LANG} "C")
unset(ENV{DISPLAY})
unset(ENV{WAYLAND_DISPLAY})

set(_cmd)
if(EMULATOR)
    list(APPEND _cmd ${EMULATOR})
endif()
list(APPEND _cmd "${POLYMC_EXECUTABLE}" -d "${TEMP_DIR}" --help)

execute_process(
    COMMAND ${_cmd}
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _help_out
    ERROR_VARIABLE _help_err
    TIMEOUT 30
)

if(EXISTS "${TEMP_DIR}")
    file(REMOVE_RECURSE "${TEMP_DIR}")
endif()

if(NOT _rc EQUAL 0)
    message(FATAL_ERROR
        "Failed to run '${POLYMC_EXECUTABLE} --help' (exit ${_rc}).\n"
        "stdout:\n${_help_out}\nstderr:\n${_help_err}")
endif()

string(STRIP "${_help_out}" _help_stripped)
if(TARGET_WIN32 AND _help_stripped STREQUAL "")
    # On Windows, polymc is a WIN32 GUI executable whose startup AttachConsole +
    # freopen_s("CON", ...) redirects stdout away from pipes when a parent
    # console exists. Skip rather than fail when stdout cannot be captured.
    message(STATUS
        "CLI_DOCS_SYNC_SKIP: Windows GUI executable produced no captured stdout for --help")
    return()
endif()

# Parse option specs from `polymc --help` under the Options: section.
set(_opt_token "(--[A-Za-z0-9][A-Za-z0-9_-]*|-[A-Za-z0-9?])")
set(_opt_val "([ \t]+<[^>]+>|=[A-Za-z0-9_<>-]+)?")
set(_help_opt_regex "^ ? ? ? (${_opt_token}${_opt_val}([ \t]*,[ \t]*${_opt_token}${_opt_val})*)([ \t]|=|$)")

_split_lines("${_help_out}" _help_lines)
set(_in_options FALSE)
set(_help_names)
set(_help_groups)

foreach(_line IN LISTS _help_lines)
    if(_line MATCHES "^([A-Za-z][A-Za-z0-9 &_-]* )?Options:[ \t]*$")
        set(_in_options TRUE)
        continue()
    elseif(_line MATCHES "^[^ \t]")
        set(_in_options FALSE)
        continue()
    endif()

    if(NOT _in_options)
        continue()
    endif()

    if(_line MATCHES "${_help_opt_regex}")
        _extract_option_tokens("${CMAKE_MATCH_1}" _tokens)
        set(_filtered)
        foreach(_tok IN LISTS _tokens)
            if(NOT _tok IN_LIST QT_IMPLICIT_OPTIONS)
                list(APPEND _filtered "${_tok}")
            endif()
        endforeach()
        _record_option_group("${_filtered}" _help_names _help_groups)
    endif()
endforeach()

# Parse option headers from the `# OPTIONS` section of polymc.6.scd.
file(READ "${MAN_PAGE}" _man_raw)
_split_lines("${_man_raw}" _man_lines)
set(_in_man_options FALSE)
set(_man_names)
set(_man_groups)
set(_man_val "([ \t]+<[^>]+>|[ \t]+_[^_]+_|=[A-Za-z0-9_<>-]+)?")
set(_man_opt_regex "^(${_opt_token}${_man_val}([ \t]*,[ \t]*${_opt_token}${_man_val})*)([ \t,=]|$)")

foreach(_line IN LISTS _man_lines)
    if(_line MATCHES "^#[ \t]+OPTIONS[ \t]*$")
        set(_in_man_options TRUE)
        continue()
    elseif(_line MATCHES "^#[ \t]+")
        set(_in_man_options FALSE)
        continue()
    endif()

    if(NOT _in_man_options)
        continue()
    endif()

    if(_line MATCHES "^\\*?-[A-Za-z0-9?-]")
        string(REPLACE "*" "" _clean_line "${_line}")
        if(_clean_line MATCHES "${_man_opt_regex}")
            _extract_option_tokens("${CMAKE_MATCH_1}" _tokens)
            _record_option_group("${_tokens}" _man_names _man_groups)
        endif()
    endif()
endforeach()

if(NOT _help_names)
    message(FATAL_ERROR
        "Parsed zero options from '${POLYMC_EXECUTABLE} --help'.\n"
        "Output was:\n${_help_out}")
endif()
if(NOT _man_names)
    message(FATAL_ERROR
        "Parsed zero options from '# OPTIONS' in '${MAN_PAGE}'.")
endif()

list(REMOVE_DUPLICATES _help_names)
list(SORT _help_names)
list(REMOVE_DUPLICATES _man_names)
list(SORT _man_names)

set(_only_in_help)
foreach(_opt IN LISTS _help_names)
    if(NOT _opt IN_LIST _man_names)
        list(APPEND _only_in_help "${_opt}")
    endif()
endforeach()

set(_only_in_man)
foreach(_opt IN LISTS _man_names)
    if(NOT _opt IN_LIST _help_names)
        list(APPEND _only_in_man "${_opt}")
    endif()
endforeach()

if(_only_in_help OR _only_in_man)
    set(_msg "CLI documentation drift between '${POLYMC_EXECUTABLE} --help' and '${MAN_PAGE}':")
    if(_only_in_help)
        list(JOIN _only_in_help ", " _missing_str)
        string(APPEND _msg "\n  Missing from man page: ${_missing_str}")
    endif()
    if(_only_in_man)
        list(JOIN _only_in_man ", " _extra_str)
        string(APPEND _msg "\n  Extra in man page (not in --help): ${_extra_str}")
    endif()
    message(FATAL_ERROR "${_msg}")
endif()

list(REMOVE_DUPLICATES _help_groups)
list(SORT _help_groups)
list(REMOVE_DUPLICATES _man_groups)
list(SORT _man_groups)

set(_groups_only_in_help)
foreach(_grp IN LISTS _help_groups)
    if(NOT _grp IN_LIST _man_groups)
        list(APPEND _groups_only_in_help "${_grp}")
    endif()
endforeach()

set(_groups_only_in_man)
foreach(_grp IN LISTS _man_groups)
    if(NOT _grp IN_LIST _help_groups)
        list(APPEND _groups_only_in_man "${_grp}")
    endif()
endforeach()

if(_groups_only_in_help OR _groups_only_in_man)
    list(JOIN _groups_only_in_help "; " _help_grp_str)
    list(JOIN _groups_only_in_man "; " _man_grp_str)
    message(FATAL_ERROR
        "CLI option alias grouping mismatch between '${POLYMC_EXECUTABLE} --help' and '${MAN_PAGE}':\n"
        "  Only in --help: ${_help_grp_str}\n"
        "  Only in man page: ${_man_grp_str}")
endif()

list(LENGTH _help_groups _option_count)
list(JOIN _help_groups "; " _summary)
message(STATUS "CLI docs in sync (${_option_count} options): ${_summary}")
