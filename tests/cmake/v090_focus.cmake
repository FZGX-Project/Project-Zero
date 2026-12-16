# 0.9.0: the setting "When the game window is not in front" (keep running, the default, or pause): with pause the game
# stops at a safe point while its window is not in front or minimized and goes on when the window is back in front.
# Included by tests/CMakeLists.txt after v090_package.cmake, so its quick tests are appended to fzgx_quick_tests here;
# the labels (full, quick) are given by the deferred call at the end of tests/CMakeLists.txt.
#
# app_settings_focus (under a second, quick): the setting's model (tests/app/test_settings_focus.cpp): [game]
#   when_not_in_front, keep_running by default, pause, round trip, names in any case, a bad value, an older file, live.
# app_launcher_focus (about 2 s, quick): the launcher's Game page headless (tests/app/check_focus.cmake launcher,
#   tests/app/launcher_focus.txt): the row's two choices clicked and saved in settings.ini.
# app_focus_pause (full tier, about 60 s, FZGX_DATA): a time attack race (tests/app/ingame_menu_race.txt) headless in
#   virtual time with the development command "!not-in-front=N" (the window counts as not in front for N checks; a
#   real window's focus is never seen by a test): with Pause set in the in-game menu the game stops (the same retrace
#   before and after) and goes on, with Keep running it runs on; the game state of every race frame and the sound stay
#   identical to a run without either; the in-game menu and the problem report key work after the pause; a window
#   nobody sees (the launcher's test mode) with Pause in settings.ini plays on (tests/app/check_focus.cmake pause).
if(TARGET fzgx)
  add_executable(test_settings_focus ${CMAKE_CURRENT_SOURCE_DIR}/app/test_settings_focus.cpp
                                     ${PROJECT_SOURCE_DIR}/src/app/settings.cpp)
  target_include_directories(test_settings_focus PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
  target_link_libraries(test_settings_focus PRIVATE fzgx_port)
  add_test(NAME app_settings_focus COMMAND test_settings_focus)
  set_tests_properties(app_settings_focus PROPERTIES TIMEOUT 60)
  add_test(NAME app_launcher_focus
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DMODE=launcher -DSRC=${PROJECT_SOURCE_DIR}
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/app_launcher_focus
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_focus.cmake)
  set_tests_properties(app_launcher_focus PROPERTIES TIMEOUT 120)
  list(APPEND fzgx_quick_tests app_settings_focus app_launcher_focus)
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_FOUND)
    add_test(NAME app_focus_pause
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DMODE=pause -DPYTHON=${Python3_EXECUTABLE}
                     -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/app_focus_pause
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_focus.cmake)
    set_tests_properties(app_focus_pause PROPERTIES TIMEOUT 600 SKIP_REGULAR_EXPRESSION "focus test skipped")
  endif()
endif()
