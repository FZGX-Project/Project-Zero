# 0.9.1: the program's message boxes, their buttons as wide as their texts. Included by tests/CMakeLists.txt after
# v090_docs.cmake, so its quick tests are appended to fzgx_quick_tests here; the labels (full, quick) are given by the
# deferred call at the end of tests/CMakeLists.txt.
#
# app_manifest (under a second): ProjectZero.exe has exactly one application manifest (resource type 24, id 1) that
#   asks for Common Controls 6 and declares nothing else (tests/app/check_manifest.cmake, llvm-readobj from the
#   toolchain). With it SDL's message boxes are Windows task dialogs, whose buttons are as wide as their texts.
# app_message_box_buttons (about 2 s, no game data, no graphics): "--restore-saves" on an empty save folder deep in
#   folders with long names shows its message box on a desktop of its own (tests/app/box_probe.c): a task dialog,
#   buttons [OK] [Saves Folder], each at least as wide as its text, the backups folder in the box's text as
#   "save\backups" (from the save folder's own name on) and in full in the program's output, answered by the helper
#   (tests/app/check_message_box.cmake).
# box_probe_selftest (about 8 s, no game data, no graphics): the helper itself (tests/app/check_box_probe.cmake): an
#   option without its value or a 33rd --press gives its usage text and exit code 64, and a box that stays open after
#   its answer (tests/app/box_probe_stubborn.c) is counted once and gives exit code 72 within seconds.
# The words and paths of the damaged-save notices themselves are tested in the card test (tests/port/test_card.cpp:
#   card::notice::box_path and box_text).
if(TARGET fzgx AND WIN32)
  get_filename_component(fzgx_boxes_tool_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
  find_program(FZGX_LLVM_READOBJ llvm-readobj HINTS "${fzgx_boxes_tool_dir}")
  add_test(NAME app_manifest
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DREADOBJ=${FZGX_LLVM_READOBJ}
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_manifest.cmake)
  set_tests_properties(app_manifest PROPERTIES TIMEOUT 60)
  list(APPEND fzgx_quick_tests app_manifest)
  add_executable(box_probe ${CMAKE_CURRENT_SOURCE_DIR}/app/box_probe.c)
  target_compile_definitions(box_probe PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)  # (GetDpiForWindow)
  target_link_libraries(box_probe PRIVATE shell32 uuid)  # (uuid: IID_IAccessible; oleacc.dll is loaded at run time)
  add_test(NAME app_message_box_buttons
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPROBE=$<TARGET_FILE:box_probe>
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/app_message_box_buttons
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_message_box.cmake)
  set_tests_properties(app_message_box_buttons PROPERTIES TIMEOUT 120)
  list(APPEND fzgx_quick_tests app_message_box_buttons)
  add_executable(box_probe_stubborn ${CMAKE_CURRENT_SOURCE_DIR}/app/box_probe_stubborn.c)
  add_test(NAME box_probe_selftest
           COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:box_probe> -DSTUBBORN=$<TARGET_FILE:box_probe_stubborn>
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_box_probe.cmake)
  set_tests_properties(box_probe_selftest PROPERTIES TIMEOUT 120)
  list(APPEND fzgx_quick_tests box_probe_selftest)
endif()
