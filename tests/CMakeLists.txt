add_executable(test_logic test_logic.c)
target_link_libraries(test_logic PRIVATE ls_logic)
ls_warnings(test_logic)
add_test(NAME logic COMMAND test_logic)

# The island drawn by CUI's software renderer with the product's own embedded
# resources (Vazirmatn, the Hugeicons subset), on every platform.
add_executable(test_ui test_ui.c)
target_link_libraries(test_ui PRIVATE ls_ui)
ls_warnings(test_ui)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/ui-previews)
add_test(NAME ui COMMAND test_ui ${PROJECT_SOURCE_DIR}/resources ${CMAKE_BINARY_DIR}/ui-previews)

add_executable(test_correct test_correct.c)
target_link_libraries(test_correct PRIVATE ls_correct)
ls_warnings(test_correct)
add_test(NAME correct COMMAND test_correct ${PROJECT_SOURCE_DIR}/data/lexicon.bin)

if(WIN32)
    # Native integration: real windows, real keyboard layouts, separate process.
    add_executable(test_native test_native.c)
    target_link_libraries(test_native PRIVATE ls_win)
    ls_warnings(test_native)
    if(NOT MSVC)
        target_link_options(test_native PRIVATE -municode)
    endif()
    file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/native-evidence)
    add_test(NAME native COMMAND test_native $<TARGET_FILE:LangSwitch> ${CMAKE_BINARY_DIR}/native-evidence ${PROJECT_SOURCE_DIR}/data/lexicon.bin)
    set_tests_properties(native PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)

    # Browser compatibility: the real LangSwitch.exe with the installed Chrome
    # and Edge and the local fixtures in tests/fixtures (no network, no account).
    add_executable(test_browser test_browser.c)
    target_link_libraries(test_browser PRIVATE ls_win)
    ls_warnings(test_browser)
    if(NOT MSVC)
        target_link_options(test_browser PRIVATE -municode)
    endif()
    add_test(NAME browser COMMAND test_browser $<TARGET_FILE:LangSwitch> ${PROJECT_SOURCE_DIR}/tests/fixtures ${CMAKE_BINARY_DIR}/native-evidence)
    set_tests_properties(browser PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1200)

    # Desktop compatibility: the same cases against real Qt 6 (PySide6), Windows
    # Forms and WPF controls in their own processes (tests/fixtures/qt_editors.py,
    # tests/fixtures/dotnet_editors.ps1). A toolkit that is not installed is NOT RUN.
    add_test(NAME desktop COMMAND test_browser $<TARGET_FILE:LangSwitch> ${PROJECT_SOURCE_DIR}/tests/fixtures ${CMAKE_BINARY_DIR}/native-evidence desktop)
    set_tests_properties(desktop PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1500)

    # Firefox (Gecko), when installed: the browser cases in a fresh profile.
    add_test(NAME firefox COMMAND test_browser $<TARGET_FILE:LangSwitch> ${PROJECT_SOURCE_DIR}/tests/fixtures ${CMAKE_BINARY_DIR}/native-evidence firefox)
    set_tests_properties(firefox PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1500)

    # Electron (CSL_ELECTRON = electron.exe), when installed: the browser cases in an Electron window.
    add_test(NAME electron COMMAND test_browser $<TARGET_FILE:LangSwitch> ${PROJECT_SOURCE_DIR}/tests/fixtures ${CMAKE_BINARY_DIR}/native-evidence electron)
    set_tests_properties(electron PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1500)

    # Real applications, installed unmodified (CSL_TELEGRAM = Telegram.exe of the official portable
    # build, CSL_VSCODE = Code.exe of the official archive; Notepad from Windows): Telegram Desktop is
    # signed in to a Telegram test-environment account by tests/fixtures/telegram_login.ps1.
    add_test(NAME application COMMAND test_browser $<TARGET_FILE:LangSwitch> ${PROJECT_SOURCE_DIR}/tests/fixtures ${CMAKE_BINARY_DIR}/native-evidence application)
    set_tests_properties(application PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1200)
endif()

if(WIN32)
    # Build-time data tool (see tools/keymap_dump.c); run as a test so its
    # output (the verified layout tables) is in the CI log.
    add_executable(keymap_dump ${PROJECT_SOURCE_DIR}/tools/keymap_dump.c)
    ls_warnings(keymap_dump)
    if(NOT MSVC)
        target_link_options(keymap_dump PRIVATE -municode)
    endif()
    add_test(NAME keymap_dump COMMAND keymap_dump 00000409 00000809 00000429 00050429)
endif()

# Independent accuracy evaluation (tools/eval_accuracy.c): a measurement, not
# a pass/fail gate. Reports land in the build directory and the CI evidence.
add_executable(eval_accuracy ${PROJECT_SOURCE_DIR}/tools/eval_accuracy.c)
target_link_libraries(eval_accuracy PRIVATE ls_correct)
if(NOT MSVC)
    target_link_libraries(eval_accuracy PRIVATE m)
endif()
ls_warnings(eval_accuracy)
add_test(NAME accuracy_dev COMMAND eval_accuracy ${PROJECT_SOURCE_DIR}/data/lexicon.bin ${PROJECT_SOURCE_DIR}/data/eval dev ${CMAKE_BINARY_DIR}/accuracy-dev.md)
add_test(NAME accuracy_test COMMAND eval_accuracy ${PROJECT_SOURCE_DIR}/data/lexicon.bin ${PROJECT_SOURCE_DIR}/data/eval test ${CMAKE_BINARY_DIR}/accuracy-test.md)
