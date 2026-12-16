# 0.6.0, the staff roll's tests: the six race photos of the Master-class staff roll. game.c game_event_capture_store
# reads each race capture back from the GPU (GXPortCopyToMemory, include/dolphin/gx.h) before it sends it to ARAM,
# where the ending movie takes it from (movie.c). Included by tests/CMakeLists.txt after the test tiers' list, the
# 0.4.0 and 0.5.0 files and v060_render.cmake; the labels (full, quick) are given by the deferred call at the end of
# tests/CMakeLists.txt, which appends `full` to the labels a test already has (so a test labelled `long` here keeps it).
#
# The tests (full tier, they play the game; none of their scripts is one of
# tools/render/vk_guard.py's). tests/scenarios/check_captures.cmake runs each scenario headless in virtual time
# (FZGX_CAPTURE_DUMP set: each read-back also as a PNG) and checks it with tests/scenarios/check_captures.py
# (python -I): the count of the captures; every photo a picture (its standard deviation, and its smoothness: memory
# that was never written is noise); the photos different from each other; RACE: the photo is the race picture of the
# copy's frame, reduced to the console's grey 320 x 224 (of a picture widened for an ultrawide screen the middle 16:9
# part); CAP_SCREENS: the staff roll's CAP screens show the photos, each its own slot, in slot order. The development
# commands "!captures", "!wait-capture" and "!staff-roll" (src/app/dev_commands.c; docs/DIAGNOSTICS.md "Race
# captures") give the count, each ARAM slot's mean, standard deviation, SHA-256 and picture, and the staff roll.
# The photo thresholds of check_captures.py were set from the first runs with the read-back (the
# values measured are written next to them), and each ARAM slot is checked to hold exactly what its read-back wrote
# (the FZGX_CAPTURE_DUMP pictures in OUT/readback).
# - scenario_capture_store (tests/scenarios/capture_store.txt, Vulkan, about half a minute alone, a minute in the
#   suite): Grand Prix race 1 to the capture's store 65 frames after player 1's finish (frame 11097; frame dumps
#   11077.. to the end at 11102); the photo must fit the dump of the store frame itself, better than the three
#   before it (a stale copy fits an earlier one best).
# - scenario_capture_store_gl: the same with OpenGL (skipped without OpenGL 4.1).
# - scenario_capture_store_ultrawide: the same with the game's Wide Screen on (a "!wide-screen" line put in) and
#   widened to 21:9 (--aspect): the photo is the middle 16:9 part of the widened picture.
# - scenario_capture_staff_roll (tests/scenarios/capture_staff_roll.txt, about a minute): the same capture, then the
#   staff roll ("!staff-roll") without winning a Master-class cup: its CAP01 screen shows the photo (frame dumps every
#   50 frames of it). The short way to the CAP screens (there is no development command to start a
#   cup at its last race, and the count only grows within one cup, so a cup's six photos need the whole cup).
# - scenario_gp_ending_captures (tests/scenarios/gp_ending_captures.txt, 75577 frames, about 3 minutes alone on an
#   idle PC, 4-7 in the suite, plus about 70 s for the check; TIMEOUT 1200): a Master-class Ruby cup won, the ceremony
#   and the interview without skipping (its sixth photo comes after the reporter's comment on an answer), the
#   champion's ending movie and the staff roll: six photos on CAP01..CAP06 (frame dumps every 100 frames from 67500).
#   Labels `long` (0.7.0's long group) and `full`. unlock_gp_ending.txt stays as it was: its A pulses do not skip
#   the ending movie or the CAP screens (only START does), but they end the interview before its photo, so its staff
#   roll shows five.
if(TARGET fzgx AND Python3_FOUND)
  set(fzgx_capture_args -DEXE=$<TARGET_FILE:fzgx> -DPYTHON=${Python3_EXECUTABLE} -DSRC=${PROJECT_SOURCE_DIR})
  foreach(variant IN ITEMS vulkan opengl ultrawide)
    set(name scenario_capture_store)
    set(extra)
    if(variant STREQUAL "opengl")
      set(name scenario_capture_store_gl)
      set(extra -DRENDERER=opengl)
    elseif(variant STREQUAL "ultrawide")
      set(name scenario_capture_store_ultrawide)
      set(extra -DASPECT=21:9)
    endif()
    add_test(NAME ${name}
             COMMAND ${CMAKE_COMMAND} ${fzgx_capture_args} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${name}
                     -DSCRIPT=capture_store.txt -DFRAMES=13000 -DCOUNT=1 -DRACE=ON -DDUMP_FROM=11077 ${extra}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_captures.cmake)
    set_tests_properties(${name} PROPERTIES
                         SKIP_REGULAR_EXPRESSION "scenario skipped;no usable OpenGL 4.1 core context")
    fzgx_scenario_timeout(${name} 13000)
    fzgx_scenario_scripts_used(${name} capture_store.txt)
  endforeach()
  add_test(NAME scenario_capture_staff_roll
           COMMAND ${CMAKE_COMMAND} ${fzgx_capture_args} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_capture_staff_roll
                   -DSCRIPT=capture_staff_roll.txt -DFRAMES=14000 -DCOUNT=1 -DLABEL=staff-roll -DCAP_SCREENS=ON
                   -DDUMP_FROM=11300 -DDUMP_EVERY=50 -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_captures.cmake)
  set_tests_properties(scenario_capture_staff_roll PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
  fzgx_scenario_timeout(scenario_capture_staff_roll 14000)
  fzgx_scenario_scripts_used(scenario_capture_staff_roll capture_staff_roll.txt)
  add_test(NAME scenario_gp_ending_captures
           COMMAND ${CMAKE_COMMAND} ${fzgx_capture_args} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_gp_ending_captures
                   -DSCRIPT=gp_ending_captures.txt -DFRAMES=78000 -DCOUNT=6 -DCAP_SCREENS=ON -DDUMP_FROM=67500
                   -DDUMP_EVERY=100 -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_captures.cmake)
  set_tests_properties(scenario_gp_ending_captures PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped" TIMEOUT 1200
                                                              LABELS long)
  fzgx_scenario_scripts_used(scenario_gp_ending_captures gp_ending_captures.txt)
endif()

# scenario_check_captures_selftest (quick, CPU only, a few seconds): check_captures.py --self-test
# on made-up frame dumps in the build folder (a moving grey pattern, no game material): the --race check passes the
# photo of the store frame and fails a photo of an earlier frame (a stale copy) and a run without the store frame's
# dump. Before the fix the check took the best of the frames F-3..F, so a photo up to 3 frames stale passed.
if(Python3_FOUND)
  add_test(NAME scenario_check_captures_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_captures.py
                   --self-test ${CMAKE_CURRENT_BINARY_DIR}/scenario_check_captures_selftest)
  list(APPEND fzgx_quick_tests scenario_check_captures_selftest)
endif()
