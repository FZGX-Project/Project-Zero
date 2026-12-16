# 0.7.0, the scaffold of the mega testing (docs/PROBLEMS.md; included by tests/CMakeLists.txt after the test tiers'
# list and the 0.4.0 - 0.6.0 files, so its quick tests are appended to fzgx_quick_tests here; the labels are given by
# the deferred call at the end of tests/CMakeLists.txt). All quick.
#
# The known-problem markers of tests/scenarios/run_scenario.cmake ("# known-problem: P-NNN expect: / expect-regex: /
# shows:"), each case with a short run of the start-up and P-000, the self-tests' made-up problem (never an entry of
# docs/PROBLEMS.md, left out of the label known_problem and of tools/test/check_problems.py). The ctests that must see
# the runner fail pass only on its exact message (PASS_REGULAR_EXPRESSION; WILL_FAIL would pass on any failure):
# - scenario_known_problem_selftest_still (selftest_known_problem.txt, 400 frames, about 2 s): the right behaviour
#   still missing and the signature there: passes with "known problem P-000 still there"; its POST_CHECK
#   (selftest_post_check.py) passes and says so.
# - _fixed (selftest_known_problem_fixed.txt): the right behaviour appeared: "P-000 looks fixed".
# - _changed (selftest_known_problem_changed.txt): the signature of the wrong output is gone: "its signature is gone".
# - _unpaired (selftest_known_problem_unpaired.txt, no run): an "expect:" marker without a "shows:" one is refused.
# - _shows (selftest_known_problem_shows.txt, fatal_log.txt's run: "!panic" at frame 900, exit code 3): the failed run
#   passes because the signature matches the panic on the standard error; the checks that need the whole run are "not
#   checked (the run ended by P-000)".
# - _new_failure (selftest_known_problem_new_failure.txt): the same panic with a signature on the standard output only:
#   the runner fails ("no ... shows: signature of the script matches its standard error"), so a wrong value's
#   signature never lets a crash through.
# - _post_check (selftest_known_problem_post_check.txt): a POST_CHECK that fails on purpose with one difference (a DIFF
#   line) that the signature matches: passes with "known problem P-000 still there".
# - _post_check_new (selftest_known_problem_post_check_new.txt): the same POST_CHECK with that difference and a second,
#   new one: the runner fails and names the new DIFF line (every DIFF line of a failed POST_CHECK must be a recorded
#   one, so a recorded problem never hides a new difference of the same check).
#
# scenario_countdown_line (tests/scenarios/check_countdown_line.cmake, countdown_line.txt, two runs of 1700 and 1740
# frames, about 5 s): the session log's line at each race countdown (presented frame in the input script's numbering,
# the game's frame counter, the three random seeds; src/app/diag_game.c, docs/DIAGNOSTICS.md), and that the presented
# frame counts the start-up logo's held retraces (a problem report's input.txt holds them too).
#
# diag_mem_log_heap_histo (below): the memory log's heap histogram files (the known problem P-001 until 0.8.1).
#
# problems_list (tools/test/check_problems.py, under a second): docs/PROBLEMS.md against the tests and the STATUS
# checklist: every marker's P-NNN is an open entry; every open entry's test exists (<build>/fzgx_tests.txt) and carries
# the label known_problem; every test and P-NNN named in docs/STATUS.md's "Checklist (phase 6)" exists; the entries'
# fields and ID ranges. Its --self-test (problems_list_selftest) checks the checker on made-up files.
if(TARGET fzgx)
  set(fzgx_kp_cases
      still:selftest_known_problem.txt:450
      fixed:selftest_known_problem_fixed.txt:450
      changed:selftest_known_problem_changed.txt:450
      unpaired:selftest_known_problem_unpaired.txt:450
      shows:selftest_known_problem_shows.txt:1000
      new_failure:selftest_known_problem_new_failure.txt:1000
      post_check:selftest_known_problem_post_check.txt:450
      post_check_new:selftest_known_problem_post_check_new.txt:450)
  set(fzgx_gap "[ \r\n]+")  # (CMake wraps the text of an error at spaces)
  foreach(fzgx_case IN LISTS fzgx_kp_cases)
    string(REPLACE ":" ";" fzgx_parts "${fzgx_case}")
    list(GET fzgx_parts 0 fzgx_kind)
    list(GET fzgx_parts 1 fzgx_script)
    list(GET fzgx_parts 2 fzgx_frames)
    set(fzgx_name scenario_known_problem_selftest_${fzgx_kind})
    set(fzgx_post "")
    if(fzgx_kind STREQUAL "still" AND Python3_FOUND)
      set(fzgx_post -DPOST_CHECK=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/selftest_post_check.py
                    -DPYTHON=${Python3_EXECUTABLE})
    elseif(fzgx_kind STREQUAL "post_check")
      set(fzgx_post -DPOST_CHECK=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/selftest_post_check.py
                    -DPOST_CHECK_ARGS=--wrong -DPYTHON=${Python3_EXECUTABLE})
    elseif(fzgx_kind STREQUAL "post_check_new")
      set(fzgx_post -DPOST_CHECK=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/selftest_post_check.py
                    -DPOST_CHECK_ARGS=--wrong-two -DPYTHON=${Python3_EXECUTABLE})
    endif()
    if(fzgx_kind MATCHES "^post_check" AND NOT Python3_FOUND)
      continue()
    endif()
    add_test(NAME ${fzgx_name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                     -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${fzgx_script} -DFRAMES=${fzgx_frames}
                     -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_known_problem_selftest/${fzgx_kind} ${fzgx_post}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    if(fzgx_kind STREQUAL "still")
      set(fzgx_pass "known problem P-000 still there")
      if(Python3_FOUND)
        set(fzgx_pass "post-check: ok \\([0-9]+ lines read\\).*known problem P-000 still there")
      endif()
    elseif(fzgx_kind STREQUAL "fixed")
      string(REPLACE " " "${fzgx_gap}" fzgx_pass "P-000 looks fixed: make it an expect line")
    elseif(fzgx_kind STREQUAL "changed")
      string(REPLACE " " "${fzgx_gap}" fzgx_pass "known problem P-000: its signature is gone")
    elseif(fzgx_kind STREQUAL "unpaired")
      string(REPLACE " " "${fzgx_gap}" fzgx_pass "known problem P-000 has an .expect:. marker but no")
    elseif(fzgx_kind STREQUAL "shows")
      string(CONCAT fzgx_pass "the run ended with exit 3: known problem P-000.*"
             "not checked \\(the run ended by P-000\\): expect: scene: MD_TITLE / SMD_TITLE_MEMCARD.*"
             "known problem P-000 still there")
    elseif(fzgx_kind STREQUAL "new_failure")
      string(REPLACE " " "${fzgx_gap}" fzgx_pass "failed \\(exit 3\\) \\(no .# known-problem:")
    elseif(fzgx_kind STREQUAL "post_check_new")
      string(REPLACE " " "${fzgx_gap}" fzgx_pass "failed \\(exit 1\\) with a difference that no .# known-problem:.*"
                                                 "post-check: DIFF a second wrong value 7 \\(the rules say 9\\)")
    else()
      set(fzgx_pass "POST_CHECK failed as known problem P-000 shows.*known problem P-000 still there")
    endif()
    set_tests_properties(${fzgx_name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                         PASS_REGULAR_EXPRESSION "${fzgx_pass}" TIMEOUT 120)
    fzgx_scenario_test(${fzgx_name} ${fzgx_script})
    list(APPEND fzgx_quick_tests ${fzgx_name})
  endforeach()

  add_test(NAME scenario_countdown_line
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                   -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/countdown_line.txt
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_countdown_line
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_countdown_line.cmake)
  set_tests_properties(scenario_countdown_line PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped" TIMEOUT 180)
  fzgx_scenario_scripts_used(scenario_countdown_line countdown_line.txt)
  list(APPEND fzgx_quick_tests scenario_countdown_line)

  # diag_mem_log_heap_histo (tests/app/check_mem_log_histo.cmake, a start-up run of 400 frames, about 2 s): the memory
  # log's heap histogram files (FZGX_HEAP_HISTO) have as many values per row as names in the header, and the region
  # file's module column is filled (P-001, docs/PROBLEMS.md, fixed in 0.8.1: its rows had 6 values for 7 names).
  add_test(NAME diag_mem_log_heap_histo
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DOUT=${CMAKE_CURRENT_BINARY_DIR}/diag_mem_log_heap_histo
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_mem_log_histo.cmake)
  set_tests_properties(diag_mem_log_heap_histo PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped" TIMEOUT 120)
  list(APPEND fzgx_quick_tests diag_mem_log_heap_histo)
endif()

if(Python3_FOUND)
  # (problems_list needs the tests the problems and the checklist name: only in a build with the game and the renderer,
  # not in the build of the extractor only)
  if(TARGET fzgx AND TARGET fzgx_render)
    add_test(NAME problems_list
             COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/test/check_problems.py
                     --repo ${PROJECT_SOURCE_DIR} --tests ${CMAKE_BINARY_DIR}/fzgx_tests.txt)
    set_tests_properties(problems_list PROPERTIES TIMEOUT 60)
    list(APPEND fzgx_quick_tests problems_list)
  endif()
  add_test(NAME problems_list_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/test/check_problems.py
                   --self-test ${CMAKE_CURRENT_BINARY_DIR}/problems_list_selftest)
  set_tests_properties(problems_list_selftest PROPERTIES TIMEOUT 60)
  list(APPEND fzgx_quick_tests problems_list_selftest)
endif()
