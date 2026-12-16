# 0.7.0, the scenario files' tests: the scenario files of tests/scenarios that had no test (boot_to_title, practice_sand_ocean,
# story_chapter9, unlock_story_chapter8; docs/STATUS.md "Checklist (phase 6)") and the tools of the check step's look
# pass and double run. Included by tests/CMakeLists.txt after the test tiers' list (quick tests are appended to
# fzgx_quick_tests here; long ones get `long` from fzgx_scenario_timeout). Register each test's script where it is added
# (fzgx_scenario_test / fzgx_scenario_scripts_used, the top of tests/CMakeLists.txt): the configure step checks that
# every tests/scenarios/*.txt is run by a test.
#
# - scenario_boot_to_title (full, 5400 frames, about 20 s alone): the boot of every scenario (logos, memory card
#   prompt, the game data created after the name entry, the title's attract demo and its race). boot_to_title.txt must
#   stay exactly as it is (vk_guard's boot_title and boot_logo hash its text; tools/perf/longplay.py and
#   tests/app/run_launcher.cmake play it as the start of their sessions), so its checks are in
#   scenarios/boot_to_title_checks.txt (comment lines only), appended to a copy of boot_to_title.txt in the build folder
#   that the test runs: the same input. Both files are registered with the test (their known-problem markers count).
# - scenario_practice_sand_ocean (full, 9500 frames, about 30 s): a practice Free Run without computer machines on SAND
#   OCEAN Surface Slide, the machine accelerating after GO, the script's end.
# - scenario_story_chapter9 (full, 35200 frames, about 70 s alone, 2-3 minutes at ctest -j 4): story chapter 9 won
#   against the staff ghost, the whole ending (the chapter's movie, the staff credits with the after movies of chapters
#   1-8), chapter 9 cleared on Normal with its 30 tickets, the mode select. Frame dumps every 1200 frames (the look
#   pass's contact sheets, tools/test/contact_sheet.py).
# - scenario_unlock_story_chapter8 (long: 52700 frames, 2-4 minutes alone): chapter 8 cleared on Normal, Hard and Very
#   Hard with the unlocks of each difficulty (docs/STATUS.md "Unlock conditions"). Frame dumps every 1200 frames.
# - contact_sheet_selftest (quick, CPU only, a few seconds): tools/test/contact_sheet.py --self-test on made-up frame
#   dumps in the build folder (no game material): the sheets, their number and the black / flat frames found.
# - compare_runs_selftest (quick, under 2 s): the two-build mode of tests/scenarios/compare_runs.cmake (the check
#   step's double run of the long group: a second build folder of the same commit) on two made-up build folders:
#   identical OUT folders pass; a changed file, a missing folder and a test that did not run fail.
if(TARGET fzgx)
  set(fzgx_v070_card -DEXPECT_FILE=card_a/*-f_zero.dat.gci)

  # boot_to_title.txt with its checks appended (written at configure time when it changed; both files are configure
  # dependencies through the registry below)
  file(READ ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/boot_to_title.txt fzgx_boot_script)
  file(READ ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/boot_to_title_checks.txt fzgx_boot_checks)
  set(fzgx_boot_copy ${CMAKE_CURRENT_BINARY_DIR}/v070_scripts/boot_to_title.txt)
  set(fzgx_boot_old "")
  if(EXISTS ${fzgx_boot_copy})
    file(READ ${fzgx_boot_copy} fzgx_boot_old)
  endif()
  if(NOT fzgx_boot_old STREQUAL "${fzgx_boot_script}${fzgx_boot_checks}")
    file(WRITE ${fzgx_boot_copy} "${fzgx_boot_script}${fzgx_boot_checks}")
  endif()
  add_test(NAME scenario_boot_to_title
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${fzgx_boot_copy} -DFRAMES=5400
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_boot_to_title ${fzgx_v070_card}
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
  set_tests_properties(scenario_boot_to_title PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
  fzgx_scenario_timeout(scenario_boot_to_title 5400)
  fzgx_scenario_test(scenario_boot_to_title boot_to_title.txt)
  fzgx_scenario_test(scenario_boot_to_title boot_to_title_checks.txt)
  fzgx_scenario_test(scenario_boot_to_title ${fzgx_boot_copy})

  # name:FRAMES[:DUMP_EVERY]
  foreach(fzgx_entry IN ITEMS practice_sand_ocean:9500 story_chapter9:35200:1200 unlock_story_chapter8:52700:1200)
    string(REPLACE ":" ";" fzgx_parts "${fzgx_entry}")
    list(GET fzgx_parts 0 fzgx_name)
    list(GET fzgx_parts 1 fzgx_frames)
    set(fzgx_dump "")
    list(LENGTH fzgx_parts fzgx_n)
    if(fzgx_n GREATER 2)
      list(GET fzgx_parts 2 fzgx_every)
      set(fzgx_dump -DDUMP_EVERY=${fzgx_every})
    endif()
    add_test(NAME scenario_${fzgx_name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                     -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${fzgx_name}.txt -DFRAMES=${fzgx_frames}
                     -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_${fzgx_name} ${fzgx_v070_card} ${fzgx_dump}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(scenario_${fzgx_name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
    fzgx_scenario_timeout(scenario_${fzgx_name} ${fzgx_frames})
    fzgx_scenario_test(scenario_${fzgx_name} ${fzgx_name}.txt)
  endforeach()
endif()

if(Python3_FOUND)
  add_test(NAME contact_sheet_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/test/contact_sheet.py
                   --self-test ${CMAKE_CURRENT_BINARY_DIR}/contact_sheet_selftest)
  list(APPEND fzgx_quick_tests contact_sheet_selftest)
endif()
add_test(NAME compare_runs_selftest
         COMMAND ${CMAKE_COMMAND} -DCOMPARE=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/compare_runs.cmake
                 -DCTEST=${CMAKE_CTEST_COMMAND} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/compare_runs_selftest
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/compare_runs_selftest.cmake)
list(APPEND fzgx_quick_tests compare_runs_selftest)
