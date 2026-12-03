cmake_minimum_required(VERSION 3.20)

project(LangSwitch
    VERSION 0.1.0
    DESCRIPTION "Native Windows keyboard language switcher"
    LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# Static C runtime: the executable needs no Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(LS_BUILD_TESTS "Build the tests" ON)
option(LS_ANALYZE "MSVC: run /analyze on LangSwitch's own sources" OFF)

# ---------------------------------------------------------------------------
# CUI, pinned to the v1.5.0 release commit (immutable SHA, verified on fetch).
# Set LS_CUI_SOURCE_DIR to use a local checkout of the same commit instead.
# ---------------------------------------------------------------------------
set(LS_CUI_REPOSITORY "https://github.com/yappologistic/CUI.git")
set(LS_CUI_COMMIT "f9597a30d3bba4f7ef3e0f918e31c28bdcd4d2a3")   # tag v1.5.0
# For an offline build, point FETCHCONTENT_SOURCE_DIR_CUI at a checkout of that commit.

set(CUI_WITH_APP OFF CACHE BOOL "" FORCE)        # LangSwitch hosts its own Win32 window
set(CUI_DEFAULT_FONTS OFF CACHE BOOL "" FORCE)   # Segoe UI comes from Windows
set(CUI_TEXT_SHAPING ON CACHE BOOL "" FORCE)     # Persian (Arabic-script) shaping and bidi for suggestions
set(CUI_STB_IMAGE OFF CACHE BOOL "" FORCE)       # no images
set(CUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CUI_BUILD_SHARED OFF CACHE BOOL "" FORCE)

include(FetchContent)
FetchContent_Declare(cui
    GIT_REPOSITORY ${LS_CUI_REPOSITORY}
    GIT_TAG ${LS_CUI_COMMIT})
FetchContent_MakeAvailable(cui)

# Verify that the checkout is exactly the pinned commit.
find_package(Git REQUIRED)
execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse HEAD
    WORKING_DIRECTORY "${cui_SOURCE_DIR}" OUTPUT_VARIABLE _cui_head OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT _cui_head STREQUAL LS_CUI_COMMIT)
    message(FATAL_ERROR "CUI checkout is '${_cui_head}', expected ${LS_CUI_COMMIT}")
endif()
message(STATUS "CUI pinned at ${_cui_head} (v1.5.0)")

# LangSwitch's one-line change to CUI (sources are compiled after configure).
execute_process(COMMAND ${CMAKE_COMMAND} -DCUI_DIR=${cui_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/PatchCUI.cmake
    RESULT_VARIABLE _patch_rc)
if(NOT _patch_rc EQUAL 0)
    message(FATAL_ERROR "Patching CUI failed")
endif()

# ---------------------------------------------------------------------------
# Warnings for LangSwitch's own code (CUI keeps its own settings).
# ---------------------------------------------------------------------------
function(ls_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX /utf-8 /wd4204)   # 4204: C99 non-constant aggregate initializers
        if(LS_ANALYZE)
            target_compile_options(${target} PRIVATE /analyze)
        endif()
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Werror -Wno-missing-field-initializers)
    endif()
endfunction()

# Platform-independent logic and the CUI capsule: unit tested everywhere.
add_library(ls_logic STATIC src/logic.c src/settings.c)
target_include_directories(ls_logic PUBLIC include)
if(NOT MSVC)
    target_link_libraries(ls_logic PUBLIC m)
endif()
ls_warnings(ls_logic)

# The English/Persian correction engine: pure C, unit tested everywhere.
add_library(ls_correct STATIC src/keymap.c src/lexicon.c src/correct.c)
target_include_directories(ls_correct PUBLIC include)
ls_warnings(ls_correct)

add_library(ls_ui STATIC src/ui.c src/settings_ui.c)
target_link_libraries(ls_ui PUBLIC ls_logic cui)
ls_warnings(ls_ui)

if(WIN32)
    enable_language(RC)
    add_library(ls_win STATIC src/keyboard.c src/window.c src/appearance.c src/tray.c src/editor.c src/uia.c src/ia2.c src/fixer.c src/prefs.c src/settings_win.c)
    target_include_directories(ls_win PUBLIC include)
    target_link_libraries(ls_win PUBLIC ls_ui ls_correct user32 gdi32 shell32 shcore advapi32 comctl32 ole32 oleaut32 dwmapi psapi wtsapi32)
    target_compile_definitions(ls_win PUBLIC UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    ls_warnings(ls_win)

    add_executable(LangSwitch WIN32 src/main.c resources/langswitch.rc)
    target_link_libraries(LangSwitch PRIVATE ls_win)
    ls_warnings(LangSwitch)
    # Version and build identifier for the About page (the CI commit, else the local checkout's).
    set(LS_VERSION "0.5.0")
    if(DEFINED ENV{GITHUB_SHA})
        string(SUBSTRING "$ENV{GITHUB_SHA}" 0 7 LS_COMMIT)
    else()
        execute_process(COMMAND git rev-parse --short=7 HEAD WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
                        OUTPUT_VARIABLE LS_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(NOT LS_COMMIT)
            set(LS_COMMIT "local")
        endif()
    endif()
    target_compile_definitions(LangSwitch PRIVATE LS_VERSION="${LS_VERSION}" LS_COMMIT="${LS_COMMIT}")
    if(MINGW OR CMAKE_C_COMPILER_ID STREQUAL "Clang" AND NOT MSVC)
        target_link_options(LangSwitch PRIVATE -municode)
    endif()
    if(MSVC)
        target_link_options(LangSwitch PRIVATE $<$<NOT:$<CONFIG:Debug>>:/OPT:REF /OPT:ICF> /MANIFEST:NO)
    endif()
endif()

if(LS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
