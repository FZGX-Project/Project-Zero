# 0.9.1: a sound device chosen by its name in the settings follows being unplugged and plugged in again. Included by
# tests/CMakeLists.txt after v091_boxes.cmake, so its quick tests are appended to fzgx_quick_tests here; the labels
# (full, quick) are given by the deferred call at the end of tests/CMakeLists.txt.
#
# audio (quick, tests/audio/test_audio.cpp): also the choice of the device check_output_device makes (pure: kept while
#   connected under the chosen name, the last of two devices of one name, not a device whose opening just failed, a
#   name Windows changed is another device) and the check doing nothing without a sound card stream (headless).
# audio_device_switch (quick, about 2 s, no game data, no graphics; tests/audio/CMakeLists.txt): on SDL's silent dummy
#   driver (the program asks for it, the test's environment too), a test list of the connected devices and SDL device
#   events pushed as Windows sends them: a device chosen by its name missing at the start and plugged in, unplugged
#   with two events at once, another device coming, plugged in while the sound is paused, a device of that name that
#   does not open, the system's default.
# app_audio_device_follow (full, about 1-2 minutes, FZGX_DATA, the GPU; tests/app/check_audio_device.cmake): a race in a
#   window that is never shown, on the dummy driver, whose device is chosen by its name; the device "unplugged" and
#   "plugged in" again by the input script ("!audio-device=gone" / "back"), the in-game menu's Audio page after each:
#   its line, the session log's lines, and the game state and the sound written out identical to the same race without
#   the device's moves.
# app_launcher_audio_notice (quick, a few seconds, the GPU; tests/app/check_launcher_audio_notice.cmake): the launcher
#   in a window that is never shown, on the dummy driver, a device chosen by a name that is not connected: the Audio
#   page's line says the default device plays instead, and there is none after the connected device or the system's
#   default is chosen (tests/app/launcher_audio_notice.txt).
list(APPEND fzgx_quick_tests audio_device_switch)
if(TARGET fzgx AND WIN32)
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_FOUND)  # (tools/test/state_log.py compares the state logs)
    add_test(NAME app_audio_device_follow
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPYTHON=${Python3_EXECUTABLE}
                     -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/app_audio_device_follow
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_audio_device.cmake)
    set_tests_properties(app_audio_device_follow PROPERTIES TIMEOUT 900 ENVIRONMENT "SDL_AUDIO_DRIVER=dummy"
                                                            SKIP_REGULAR_EXPRESSION "audio device test skipped")
  endif()
  add_test(NAME app_launcher_audio_notice
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                   -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/app/launcher_audio_notice.txt
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/app_launcher_audio_notice
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_launcher_audio_notice.cmake)
  set_tests_properties(app_launcher_audio_notice PROPERTIES TIMEOUT 120 ENVIRONMENT "SDL_AUDIO_DRIVER=dummy")
  list(APPEND fzgx_quick_tests app_launcher_audio_notice)
endif()
