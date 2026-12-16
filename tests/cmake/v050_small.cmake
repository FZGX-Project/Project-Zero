# 0.5.0, the small items: the records password's console ID comment, the accepted PORT TODOs' comments and the
# session log's official finish time (docs/DIAGNOSTICS.md). Included by
# tests/CMakeLists.txt after the test tiers' list and the 0.4.0 files, so its quick tests are appended to
# fzgx_quick_tests here; the labels (full, quick) are given by the deferred call at the end of tests/CMakeLists.txt.
#
# This file changes existing tests rather than adding new ones: the finish lines' "# expect:" lines of
# scenario_story_chapter1_clear (full tier), scenario_time_attack_ghost (quick tier; a new "# expect-same:" line kind of
# tests/scenarios/run_scenario.cmake: two values of the output that must be equal) and scenario_time_attack_pause_fall
# (full tier). None of these scripts is one of tools/render/vk_guard.py's (it hashes its scripts' text).
if(TARGET fzgx)
  # The "# expect-same:" lines themselves (about 2 s): a short start-up run whose first check passes (the last match
  # is taken) and whose second check differs on purpose. The test passes only when the runner reports exactly that
  # difference, so the line kind is shown to catch one. (CMake wraps the text of an error at spaces, hence the
  # line ends allowed between the words.)
  add_test(NAME scenario_expect_same_selftest
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                   -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/expect_same_selftest.txt -DFRAMES=40
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_expect_same_selftest
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
  set(fzgx_gap "[ \r\n]+")
  string(CONCAT fzgx_expect_same_pass "same value \"MD_TITLE\".*values${fzgx_gap}differ:${fzgx_gap}"
                "\"MD_ADV\"${fzgx_gap}and${fzgx_gap}\"MD_TITLE\"")
  set_tests_properties(scenario_expect_same_selftest PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                       PASS_REGULAR_EXPRESSION "${fzgx_expect_same_pass}" TIMEOUT 120)
  list(APPEND fzgx_quick_tests scenario_expect_same_selftest)
  fzgx_scenario_test(scenario_expect_same_selftest expect_same_selftest.txt)
endif()
