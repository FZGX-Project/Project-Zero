# 0.4.0, the game's part (included by tests/CMakeLists.txt after the test tiers' list).
#
# The machines' draw times (car.c car_models_measure_lod; docs/SETTINGS.md "Graphics"): the game measures how long each
# machine model takes to draw at a race's start and lowers the models' detail when the sum is over its budget. The port
# stores 0 for every machine, so the race is the same on every PC; the development switch --lod-costs measured stores
# them as measured (as 0.3.0). Virtual time measures 0 anyway (one clock read is 40 ticks, under a microsecond), so
# these runs are in REAL time (run_scenario.cmake -DREAL_TIME=ON: the PC's clock): scenarios/lod_costs.txt (the start
# of the time attack race of title_to_race.txt, about 75 s in real time) checks with "!expect-lod-costs" that every
# stored time is 0 (scenario_lod_costs_realtime), and that with --lod-costs measured some are not
# (scenario_lod_costs_realtime_measured); a failed check ends the run with exit code 1. Full tier only (real time).
if(TARGET fzgx)
  foreach(mode IN ITEMS zero measured)
    set(name scenario_lod_costs_realtime)
    set(args "")
    if(mode STREQUAL "measured")
      set(name scenario_lod_costs_realtime_measured)
      set(args "-DARGS=--lod-costs$<SEMICOLON>measured")
    endif()
    add_test(NAME ${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                     -DSCRIPT=${PROJECT_SOURCE_DIR}/tests/scenarios/lod_costs.txt -DFRAMES=6000 -DREAL_TIME=ON
                     -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_lod_costs/${mode} ${args}
                     -P ${PROJECT_SOURCE_DIR}/tests/scenarios/run_scenario.cmake)
    set_tests_properties(${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped" TIMEOUT 400)
    fzgx_scenario_test(${name} lod_costs.txt)
  endforeach()
endif()
