# 0.8.0, story mode on every chapter and difficulty (docs/STATUS.md "Checklist (phase 6)" ST-01..ST-15;
# included by tests/CMakeLists.txt after v080_scaffold.cmake). Every test here is in the long group.
#
# - scenario_story_clear_c<C>_<n|h|vh> (tests/scenarios/story_clear_c<C>_<n|h|vh>.txt): one independent scenario per
#   cell the tools can clear: a new game data with "!story-unlock=D-C" / "!story-cleared=D-C" (no "!unlock-all", so
#   that the rewards show), START skips the intro movie, one A per reward notice, no press during the after movie.
#   Checks (# expect lines): the exact progress before and after the clear, the story race, player 1 first over the
#   line, MISSION CLEAR and no MISSION FAILED, the after movie played to its end, the chapter select, the mode select,
#   "script: end"; the saved game data (EXPECT_FILE). POST_CHECK: tests/scenarios/check_rewards.py story-check derives
#   the progress after the clear from the progress before it by the original's rules (story_mode.c story_next_init,
#   @orig story 0x1710, checked against the original's assembly). 13,000-31,000 frames each (1-2.5 minutes alone).
#   The cells the tools cannot clear have no test: docs/STATUS.md names the best result reached ("not tested",
#   with the code compared).
# - the extras: scenario_story_seagull (the Hard clear that completes chapters 1-9 on Hard puts Magic Seagull on sale;
#   POST_CHECK as the cells), scenario_story_ghost_h / _vh (chapter 9 against the story ghost of Hard / Very Hard:
#   ghost01/02.bin load and race, to the failed result), scenario_story_mishap (the story pause: Retry, Settings, Quit;
#   MISSION FAILED, then Retry; a chapter refused with too few tickets, then bought in the shop and played).
#   Dark Schneider's machine at chapter 9's Normal clear (ST-12) is scenario_story_clear_c9_n.
# Each test's script is registered (fzgx_scenario_test); known problems: markers in the script (docs/PROBLEMS.md
# "Markers"), IDs P-610..P-699.

# fzgx_story_test(<test> <script> <frames> [<check_rewards.py story-check options>...]): a story scenario of the long
# group (FRAMES is only the limit: the script's "!end" frame + about 8,000); with story-check options (--level L
# --chapter C) POST_CHECK runs the rules checker. Without Python 3 the script's exact "# expect: unlocks end:" line
# still checks the progress after the clear.
function(fzgx_story_test name script frames)
  set(fzgx_story_post "")
  if(ARGN AND Python3_FOUND)
    set(fzgx_story_post_args story-check)
    foreach(fzgx_story_arg IN LISTS ARGN)
      string(APPEND fzgx_story_post_args "$<SEMICOLON>${fzgx_story_arg}")
    endforeach()
    set(fzgx_story_post -DPOST_CHECK=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_rewards.py
                        "-DPOST_CHECK_ARGS=${fzgx_story_post_args}" -DPYTHON=${Python3_EXECUTABLE})
  endif()
  add_test(NAME ${name}
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${script}
                   -DFRAMES=${frames} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${name} -DEXPECT_FILE=card_a/*-f_zero.dat.gci
                   -DDUMP_EVERY=1200 ${fzgx_story_post} -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
  set_tests_properties(${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
  fzgx_scenario_timeout(${name} ${frames})
  set_property(TEST ${name} APPEND PROPERTY LABELS long)
  fzgx_scenario_test(${name} ${script})
endfunction()

if(TARGET fzgx)
  # the cells the tools clear: <chapter>:<n|h|vh>:FRAMES
  foreach(fzgx_cell IN ITEMS 1:n:20000 4:n:23000 4:h:23000 4:vh:23000 7:n:25000 7:h:27000 7:vh:29000 8:n:24000
                             8:h:27000 8:vh:29000 9:n:36000)
    string(REPLACE ":" ";" fzgx_cell_parts "${fzgx_cell}")
    list(GET fzgx_cell_parts 0 fzgx_cell_chapter)
    list(GET fzgx_cell_parts 1 fzgx_cell_level)
    list(GET fzgx_cell_parts 2 fzgx_cell_frames)
    fzgx_story_test(scenario_story_clear_c${fzgx_cell_chapter}_${fzgx_cell_level}
                    story_clear_c${fzgx_cell_chapter}_${fzgx_cell_level}.txt ${fzgx_cell_frames}
                    --level ${fzgx_cell_level} --chapter ${fzgx_cell_chapter})
  endforeach()
  fzgx_story_test(scenario_story_seagull story_seagull.txt 27000 --level h --chapter 8)
  fzgx_story_test(scenario_story_ghost_h story_ghost_h.txt 24000)
  fzgx_story_test(scenario_story_ghost_vh story_ghost_vh.txt 24000)
  fzgx_story_test(scenario_story_mishap story_mishap.txt 33000)
endif()
