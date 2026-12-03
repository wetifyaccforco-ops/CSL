# Applies LangSwitch's one-line change to the pinned CUI source (idempotent).
# The same change is kept as a reviewable diff in third_party/patches/.
# Usage: cmake -DCUI_DIR=<cui source> -P PatchCUI.cmake
set(_file "${CUI_DIR}/src/render/cui_render_sw.c")
file(READ "${_file}" _src)
set(_old "uint8_t c4[4] = { cc.r, cc.g, cc.b, 255 };")
set(_new "uint8_t c4[4] = { cc.r, cc.g, cc.b, cc.a };   /* LangSwitch: keep the clear alpha for per-pixel transparent windows */")
string(FIND "${_src}" "${_new}" _done)
if(_done GREATER -1)
    return()
endif()
string(FIND "${_src}" "${_old}" _at)
if(_at EQUAL -1)
    message(FATAL_ERROR "PatchCUI: the expected line was not found in ${_file}; the pinned CUI commit changed")
endif()
string(REPLACE "${_old}" "${_new}" _src "${_src}")
file(WRITE "${_file}" "${_src}")
message(STATUS "PatchCUI: software renderer keeps the clear color's alpha")
