# SPDX-License-Identifier: GPL-3.0-only
# Fails when the options in `polymc --help` and the man page differ.
cmake_minimum_required(VERSION 3.25)

set(ENV{QT_QPA_PLATFORM} offscreen)
execute_process(COMMAND "${POLYMC_EXECUTABLE}" --help
    OUTPUT_VARIABLE help TIMEOUT 30 COMMAND_ERROR_IS_FATAL ANY)
# Qt adds --help-all itself.
string(REPLACE "\n  --help-all" "" help "${help}")

file(READ "${MAN_PAGE}" man)
string(REGEX REPLACE "^.*\n# OPTIONS" "" man "${man}")
string(REGEX REPLACE "\n# .*" "" man "${man}")

set(names "((-[A-Za-z0-9], )?--[a-z0-9-]+|-[A-Za-z0-9])")
string(REGEX MATCHALL "\n  ${names}" help "${help}")
string(REGEX MATCHALL "\n\\*${names}" man "${man}")
string(REPLACE "\n  " "" help "${help}")
string(REPLACE "\n*" "" man "${man}")
list(SORT help)
list(SORT man)
if(help STREQUAL "" OR NOT help STREQUAL man)
    message(FATAL_ERROR "Options differ.\n  --help:   ${help}\n  man page: ${man}")
endif()
