# 0.9.1: the session log's lines: the settings the in-game menu changes, stretches in which the game ran slower than
# the console, the time the game was paused on purpose (the in-game menu, the window not in front, a message box) left
# out of the stall and slow-frame lines, how long the graphics took to start. Included by tests/CMakeLists.txt after
# v091_audio.cmake, so its quick tests are appended to fzgx_quick_tests here; the labels (full, quick) are given by the
# deferred call at the end of tests/CMakeLists.txt.
#
# app_diag_lines (about 15 s, real time in a hidden window: tests/app/check_diag_lines.cmake, tests/app/diag_lines.txt):
#   the game slowed to about 30 game frames a second for frames 220-380 (FZGX_TEST_STALL "25@220-380") gives exactly one
#   "frame rate: the game ran at ..." line; the in-game menu opened during the name entry's loading pause (FZGX_TEST_STALL
#   ":menu-in-loading") is left out of that pause's loading line ("| and N ms of a deliberate wait left out", the game
#   idle half of it or more, the retraces did not stop); the in-game menu at frame 500 gives no slow-frame line of the
#   menu's length. Skipped without FZGX_DATA and where the stall catcher is not available (not Windows).
if(TARGET fzgx)
  add_test(NAME app_diag_lines
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DOUT=${CMAKE_CURRENT_BINARY_DIR}/app_diag_lines
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_diag_lines.cmake)
  set_tests_properties(app_diag_lines PROPERTIES TIMEOUT 200 SKIP_REGULAR_EXPRESSION "diag lines test skipped")
  list(APPEND fzgx_quick_tests app_diag_lines)
endif()
