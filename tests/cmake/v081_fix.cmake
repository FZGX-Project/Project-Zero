# 0.8.1: reads of the game past the end of a heap block (docs/PROBLEMS.md P-920); the process memory
# over race starts with OpenGL (P-921). Included by tests/CMakeLists.txt after v081_pictures.cmake.
#
# scenario_gp_ending_35_silver_rat_heap_same (sweep tier: only with -DFZGX_SWEEP_TESTS=ON, label sweep): the sweep's
# Silver Rat script twice, its arena (the game's memory, where every heap cell's header holds host pointers) placed at
# two different addresses with the development switch FZGX_ARENA_AT (docs/SETTINGS.md): 0x30000000000, where the low
# half of every pointer is a small number (a tiny float, as a console address is), and 0x300E0000000, where it reads
# as a negative float of magnitude 2^65 or more. Both runs must write the same memory cards, frames (every 1200) and
# sound. Before the fix of P-920 the winner ceremony's frame 74400 differed (the corner of Super Arrow's cape lit or
# not: one vertex's light): the normal of the last node of that cape (podium set: every vertex its own node) was made
# from the node after the block, whose z is the next cell's `prev` link (src/game/main/accessory.c
# accessory_next_node). Two runs of about 91,000 frames at once (6 to 14 minutes for the pair as measured, with other
# runs on the machine); the comparison also checks that both runs say where their arena was placed.
if(TARGET fzgx AND Python3_FOUND)
  set(fzgx_heap_script ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/sweep/gp_ending_35_silver_rat.txt)
  set(fzgx_heap_out ${CMAKE_CURRENT_BINARY_DIR}/scenario_gp_ending_35_silver_rat_heap)
  if(FZGX_SWEEP_TESTS)
    fzgx_endings_frames(${fzgx_heap_script} 15000 fzgx_heap_frames)
    foreach(fzgx_heap_base IN ITEMS 30000000000 300E0000000)
      set(fzgx_heap_name scenario_gp_ending_35_silver_rat_heap_${fzgx_heap_base})
      add_test(NAME ${fzgx_heap_name}
               COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${fzgx_heap_script}
                       -DFRAMES=${fzgx_heap_frames} -DOUT=${fzgx_heap_out}/at_${fzgx_heap_base} -DDUMP_EVERY=1200
                       -DPOST_CHECK=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_rewards.py
                       "-DPOST_CHECK_ARGS=check$<SEMICOLON>--won" -DPYTHON=${Python3_EXECUTABLE}
                       -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
      set_tests_properties(${fzgx_heap_name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                           ENVIRONMENT FZGX_ARENA_AT=${fzgx_heap_base}
                           FIXTURES_SETUP scenario_gp_ending_35_silver_rat_heap_runs)
      fzgx_scenario_timeout(${fzgx_heap_name} ${fzgx_heap_frames})
      fzgx_scenario_test(${fzgx_heap_name} sweep/gp_ending_35_silver_rat.txt)
    endforeach()
    add_test(NAME scenario_gp_ending_35_silver_rat_heap_same
             COMMAND ${CMAKE_COMMAND} -DA=${fzgx_heap_out}/at_30000000000 -DB=${fzgx_heap_out}/at_300E0000000
                     "-DEXPECT_OUT=arena: at 0x3" -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/compare_runs.cmake)
    set_tests_properties(scenario_gp_ending_35_silver_rat_heap_same PROPERTIES
                         SKIP_REGULAR_EXPRESSION "scenario skipped"
                         FIXTURES_REQUIRED scenario_gp_ending_35_silver_rat_heap_runs)
  endif()
  fzgx_sweep_test(scenario_gp_ending_35_silver_rat_heap_30000000000 scenario_gp_ending_35_silver_rat_heap_300E0000000
                  scenario_gp_ending_35_silver_rat_heap_same)
endif()

# app_gl_countdown_memory (full tier, about 15-30 s; Windows, needs FZGX_DATA): four race starts with OpenGL in a window
# that is never shown, the private bytes at the fourth race start's GO less than 30 MB above those at the first one's
# (tests/app/check_gl_countdown_memory.cmake, script tests/app/countdown_retry_loop.txt). The game starts a thread for
# every frame of a race start; before the fix of P-921 each ran on a new host thread, and one OpenGL driver with
# its threaded optimization kept memory for every one (about +26 MB a race countdown, about 30 MB a race start). It
# catches only a driver that keeps memory per host thread; the host threads themselves are counted by test_sched (ctest
# sched, every machine).
if(TARGET fzgx)
  add_test(NAME app_gl_countdown_memory
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                   -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/app/countdown_retry_loop.txt
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/app_gl_countdown_memory
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_gl_countdown_memory.cmake)
  set_tests_properties(app_gl_countdown_memory PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped" TIMEOUT 600)
endif()
