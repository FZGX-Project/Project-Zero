# 0.10.0: importing GameCube / Dolphin saves (.gci files of the US game) onto the memory card in Slot A
# (docs/INPUT_AND_SAVES.md). Included by tests/CMakeLists.txt after v091_diag.cmake, so its quick tests are appended to
# fzgx_quick_tests here; the labels (full, quick) are given by the deferred call at the end of tests/CMakeLists.txt.
#
# save_import (a few seconds, quick): tests/app/test_save_import.cpp: console saves of every kind made by the test's own
#   writer (tests/app/save_import_console.h: the console's byte order from the console's offsets, the garage through the
#   game's replay writer) convert into exactly the port's files; the game data's console bytes and converted values;
#   the destination card's serial number and the stick calibration rule; checksums that read the same in both byte
#   orders; files of the wrong length for their kind; seeded mutations with the input and output right before a page
#   that cannot be read or written; refusals; the game's check (2 console, 1 converted, 0 damaged); the walk's
#   placement on card folders, its questions and exit codes. No game data needed.
# save_import_layout (about 10 s, quick): tools/test/check_save_import_layout.py: the converter's field tables
#   (`save_import_tool table`) against clang's console layout of the game data (its progress laid over it), a custom
#   machine and a ghost (its frames laid over its stream): every 2, 4 or 8-byte scalar of every union member, nothing
#   else; then its self-test (a table without one line of each structure fails and names the field).
# save_import_tool (not a test): makes console saves, exports the port's saves to the console's format, imports with
#   scripted answers and checks card folders (for the other import tests and the checks outside ctest).
if(TARGET fzgx_game)
  set(fzgx_import_sources ${PROJECT_SOURCE_DIR}/src/app/save_import.c ${PROJECT_SOURCE_DIR}/src/app/save_import_walk.cpp
                          ${PROJECT_SOURCE_DIR}/src/app/save_check.c
                          ${CMAKE_CURRENT_SOURCE_DIR}/app/save_import_console.cpp)
  foreach(fzgx_import_target test_save_import save_import_tool)
    add_executable(${fzgx_import_target} ${CMAKE_CURRENT_SOURCE_DIR}/app/${fzgx_import_target}.cpp
                                         ${fzgx_import_sources})
    target_include_directories(${fzgx_import_target} PRIVATE ${PROJECT_SOURCE_DIR}/src/app
                                                             ${CMAKE_CURRENT_SOURCE_DIR}/app)
    target_link_libraries(${fzgx_import_target} PRIVATE fzgx_game fzgx_port)
  endforeach()
  add_test(NAME save_import COMMAND test_save_import)
  set_tests_properties(save_import PROPERTIES TIMEOUT 120)
  list(APPEND fzgx_quick_tests save_import)
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_FOUND)
    add_test(NAME save_import_layout
             COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/test/check_save_import_layout.py
                     $<TARGET_FILE:save_import_tool>)
    set_tests_properties(save_import_layout PROPERTIES ENVIRONMENT "FZGX_CLANG=${CMAKE_C_COMPILER}" TIMEOUT 120)
    list(APPEND fzgx_quick_tests save_import_layout)
  endif()
endif()
# app_import_saves (about 3 s, quick, no game data, no graphics): tests/app/check_import_saves.cmake: the program's own
#   import ("--import-save", repeatable) on a desktop of its own (box_probe): the question when a save of the card is
#   replaced ([Import] [Cancel]), the result box ([OK] [Saves Folder]), both titled "Project Zero - import saves
#   (experimental)"; the card's game data and the ghost after it, the replaced game data as the newest backup, exit code
#   1 (a text file refused); Cancel (Escape) changes nothing (exit code 3); refused in a headless run (exit code 2).
# scenario_import_game_data (about 10-30 s, full, needs FZGX_DATA): tests/app/check_import_game_data.cmake: a game data
#   the game saved, written in the console's format by the test tool (another serial number) and imported onto a new
#   card, is loaded by the game at its start (the attract demo reached without input) with the progress of the
#   game's own file in every logged frame (the new card's serial number, the encryption, a real start of the game).
if(TARGET fzgx AND TARGET save_import_tool)
  if(WIN32 AND TARGET box_probe)
    add_test(NAME app_import_saves
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPROBE=$<TARGET_FILE:box_probe>
                     -DTOOL=$<TARGET_FILE:save_import_tool> -DOUT=${CMAKE_CURRENT_BINARY_DIR}/app_import_saves
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_import_saves.cmake)
    set_tests_properties(app_import_saves PROPERTIES TIMEOUT 120)
    list(APPEND fzgx_quick_tests app_import_saves)
  endif()
  if(Python3_FOUND)
    add_test(NAME scenario_import_game_data
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DTOOL=$<TARGET_FILE:save_import_tool>
                     -DPYTHON=${Python3_EXECUTABLE} -DSRC=${PROJECT_SOURCE_DIR}
                     -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_import_game_data
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_import_game_data.cmake)
    set_tests_properties(scenario_import_game_data PROPERTIES SKIP_REGULAR_EXPRESSION "import skipped" TIMEOUT 400)
  endif()
endif()
