# SPDX-License-Identifier: GPL-3.0-or-later
# Fails the configure step when core/default_preset.h no longer matches the first factory preset
# (PRESETS_NATIVE[0] in ui/presets_native.js), so a new instance always starts on the panel's own A-11.
#   cmake -DPRESETS=<presets_native.js> -DHEADER=<default_preset.h> -P check_default_preset.cmake
file(READ "${PRESETS}" presets)
string(FIND "${presets}" "const PRESETS_NATIVE=[" start)
if(start LESS 0)
    message(FATAL_ERROR "check_default_preset: PRESETS_NATIVE not found in ${PRESETS}")
endif()
math(EXPR start "${start} + 21")
string(SUBSTRING "${presets}" ${start} -1 rest)
string(FIND "${rest}" "];" stop)
math(EXPR stop "${stop} + 1")
string(SUBSTRING "${rest}" 0 ${stop} bank)
string(JSON first GET "${bank}" 0)
file(READ "${HEADER}" header)
if(NOT header MATCHES "R\"json\\((.*)\\)json\"")
    message(FATAL_ERROR "check_default_preset: no R\"json(...)json\" literal in ${HEADER}")
endif()
string(JSON same EQUAL "${first}" "${CMAKE_MATCH_1}")
if(NOT same)
    message(FATAL_ERROR "check_default_preset: ${HEADER} differs from PRESETS_NATIVE[0]; regenerate it from ${PRESETS}")
endif()
