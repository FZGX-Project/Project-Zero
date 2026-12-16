# 0.8.0, the scaffold of the mega testing part 2 (docs/STATUS.md "Checklist (phase 6)"; included by tests/CMakeLists.txt
# after the 0.7.0 files, so its quick tests are appended to fzgx_quick_tests here; the labels are given by the deferred
# call at the end of tests/CMakeLists.txt). All quick but the sweep's own test.
#
# scenario_dev_commands_v080 (tests/scenarios/dev_commands_v080.txt, 2320 frames, about 10 s): the development commands
# of 0.8.0 at the mode select of a new game data: "!story-cleared=D-C" and "!staff-ghost=COURSE" change exactly their
# bits of the progress ("!unlocks" before and after), "!ghosts" outside a race. ("!rivals-weak" in story races and
# "!ghosts" in a race are used by the story and staff ghost scenarios; the pilot points of "!results" by the Grand Prix
# ones.)
# dev_commands_v080_refused (tests/scenarios/check_refused_commands.cmake, nine starts that stop at once): the wrong
# forms (a course without a staff ghost, a difficulty or chapter out of range, a bad label; since the 0.8.0 release a
# balance slider above 100 and a "trig" word without two values of 0..255) are refused when the script loads.
# scenario_sweep_selftest (sweep, only with FZGX_SWEEP_TESTS) and sweep_tier_check: the sweep tier (below).
# longplay_report_selftest, longplay_selftest (Python, no game run: under a second, and a few seconds for the time
# limit's real processes): tools/perf/longplay_report.py's rules on made-up memory logs (our own values keep their
# thresholds; the process totals, which include the graphics driver, may grow 64 MB per session and 8 MB in the last
# hour, their levels the medians of 5-minute windows and the session's start level from minute 15 on, or from a fifth of
# a shorter session: a warm-up step and dips at scene changes pass, steady growth fails, also in sessions of 25 and 60
# minutes; the scene visit counts) and tools/perf/longplay.py's scan of a run's out.txt / err.txt (the renderer's real
# error formats, the Vulkan validation layer's lines, the read-back and display-list warnings that fail, its
# informational lines, a line on no list, a stall line whose stack names the renderer), its --args and the option checks
# of the input script; (0.8.1) each session's wall-clock limit with real processes (a sleeping Python): one still
# running at its limit is stopped after its state is kept (Windows: a minidump, and with lldb, the toolchain's when
# found, the stacks of its threads read from it), it fails as a timeout, and a batch goes on with the next session,
# which ends by itself and passes.
if(TARGET fzgx)
  add_test(NAME scenario_dev_commands_v080
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                   -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/dev_commands_v080.txt -DFRAMES=2400
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_dev_commands_v080
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
  set_tests_properties(scenario_dev_commands_v080 PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
  fzgx_scenario_timeout(scenario_dev_commands_v080 2400)
  fzgx_scenario_test(scenario_dev_commands_v080 dev_commands_v080.txt)
  list(APPEND fzgx_quick_tests scenario_dev_commands_v080)

  add_test(NAME dev_commands_v080_refused
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/dev_commands_v080_refused
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_refused_commands.cmake)
  set_tests_properties(dev_commands_v080_refused PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped" TIMEOUT 300)
  list(APPEND fzgx_quick_tests dev_commands_v080_refused)

  # The sweep tier's own sweep test (tests/scenarios/sweep/sweep_selftest.txt, 250 frames of the start-up): added only
  # with FZGX_SWEEP_TESTS, named to the tiers in either case (the top of tests/CMakeLists.txt).
  if(FZGX_SWEEP_TESTS)
    add_test(NAME scenario_sweep_selftest
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                     -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/sweep/sweep_selftest.txt -DFRAMES=300
                     -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_sweep_selftest
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(scenario_sweep_selftest PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
    fzgx_scenario_timeout(scenario_sweep_selftest 300)
    # (the label long on purpose: the labeller must take it away from a sweep test, sweep_tier_check proves it)
    set_property(TEST scenario_sweep_selftest APPEND PROPERTY LABELS long)
    fzgx_scenario_test(scenario_sweep_selftest sweep/sweep_selftest.txt)
  endif()
  fzgx_sweep_test(scenario_sweep_selftest)
endif()

# sweep_tier_check (tests/scenarios/check_sweep_tier.cmake, under a second, no game run): in <build>/fzgx_tests.txt a
# sweep test has no other tier label, with the option off every sweep test is listed as left out, and the sweep's own
# test is named (the sweep keeps S1 - the full tier and the long group - the same with the option on or off).
# (in the build with the game only: the build of the extractor alone names no sweep test)
if(TARGET fzgx)
  add_test(NAME sweep_tier_check
           COMMAND ${CMAKE_COMMAND} -DTESTS=${CMAKE_BINARY_DIR}/fzgx_tests.txt -DSWEEP=${FZGX_SWEEP_TESTS}
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_sweep_tier.cmake)
  set_tests_properties(sweep_tier_check PROPERTIES TIMEOUT 60)
  list(APPEND fzgx_quick_tests sweep_tier_check)
endif()

if(Python3_FOUND)
  add_test(NAME longplay_report_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/perf/longplay_report.py --self-test
                   ${CMAKE_CURRENT_BINARY_DIR}/longplay_report_selftest)
  set_tests_properties(longplay_report_selftest PROPERTIES PASS_REGULAR_EXPRESSION "longplay_report: self-test ok"
                                                           TIMEOUT 60)
  set(fzgx_longplay_lldb)
  if(FZGX_LLDB)
    set(fzgx_longplay_lldb --lldb ${FZGX_LLDB})
  endif()
  add_test(NAME longplay_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/perf/longplay.py self-test
                   ${CMAKE_CURRENT_BINARY_DIR}/longplay_selftest ${fzgx_longplay_lldb})
  set_tests_properties(longplay_selftest PROPERTIES PASS_REGULAR_EXPRESSION "longplay: self-test ok" TIMEOUT 60)
  list(APPEND fzgx_quick_tests longplay_report_selftest longplay_selftest)
endif()
