# 0.7.0, the Grand Prix tests: every cup and class (the won cells gp_<cup>_<class>, the full-strength cups, the menu gate
# test) and the Grand Prix files that had no test (grand_prix_cup, parts_shop, unlock_gp_*, gp_sapphire, gp_emerald,
# gp_diamond, gp_ax; docs/STATUS.md "Checklist (phase 6)", lines GP-01..GP-40). Included by tests/CMakeLists.txt after
# the test tiers' list (long ones get `long` from fzgx_scenario_timeout: FRAMES 50,000 or more). Register each test's
# script where it is added (fzgx_scenario_test / fzgx_scenario_scripts_used, the top of tests/CMakeLists.txt);
# POST_CHECK of run_scenario.cmake runs the rules checker.
#
# The long Grand Prix tests (each a whole cup, 60,000-110,000 frames: 3-8 minutes alone, more in a parallel run).
# FRAMES is the script's "!end" frame + 20,000 (a race lost and raced again adds 5,000-18,000 frames; FRAMES is only
# the limit, the script ends at "!end"); a frame dump every 1200 frames for the contact sheets of the check step.
# POST_CHECK: tests/scenarios/check_rewards.py check (python -I; docs/STATUS.md "Checklist (phase 6)"): the cup's
# courses in the original's order and its class at every race start, the spare machines of the class, the race points
# of every racer in every race (0 when disqualified), the totals and the total ranking (equal totals in race order)
# from the "!results" prints, and the progress after the cup = the rules applied to the progress before it for player
# 1's place and machine (nothing after a GAME OVER). The words after the frames are the checker's options (--won:
# player 1 must win the cup). Without Python 3 the checker cannot run: a script whose progress after the cup is not
# checked by an exact "# expect: unlocks end:" / "# expect: progress end:" line of its own then gives no test (it
# would pass with its rewards unchecked); the configure step names those (end of this file).
function(fzgx_gp_long_test name script frames)
  set(fzgx_gp_post "")
  if(Python3_FOUND)
    set(fzgx_gp_post_args check)
    foreach(fzgx_gp_arg IN LISTS ARGN)
      string(APPEND fzgx_gp_post_args "$<SEMICOLON>${fzgx_gp_arg}")
    endforeach()
    set(fzgx_gp_post -DPOST_CHECK=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_rewards.py
                     "-DPOST_CHECK_ARGS=${fzgx_gp_post_args}" -DPYTHON=${Python3_EXECUTABLE})
  else()
    file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${script} fzgx_gp_exact
         REGEX "^# expect: (unlocks|progress) end: ")
    if(NOT fzgx_gp_exact)
      set_property(GLOBAL APPEND PROPERTY FZGX_GP_LEFT_OUT ${name})
      return()
    endif()
  endif()
  add_test(NAME ${name}
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${script}
                   -DFRAMES=${frames} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${name} -DEXPECT_FILE=card_a/*-f_zero.dat.gci
                   -DDUMP_EVERY=1200 ${fzgx_gp_post} -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
  set_tests_properties(${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
  fzgx_scenario_timeout(${name} ${frames})
  fzgx_scenario_test(${name} ${script})
endfunction()

# rewards_selftest (quick, under a second, no game run): check_rewards.py self-test - the checker against the exact
# progress lines of the six won-cup scripts checked against the original (grand_prix_cup, unlock_gp_*), every ticket
# bucket of every class and cup, the part rows (the Novice steps, the Standard order, levels 4 and 5, the Brave Eagle
# set on Expert only), the Diamond and Master unlocks, Sonic Oval, the Master AX rule won or not, the ending movie of
# a machine, the results rules (race points, disqualified racers, the placings a next course overwrites, a racer still
# running at a race's print who goes out later, the totals, equal totals in race order).
if(Python3_FOUND)
  add_test(NAME rewards_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_rewards.py self-test)
  set_tests_properties(rewards_selftest PROPERTIES PASS_REGULAR_EXPRESSION "check_rewards: self-test ok" TIMEOUT 60)
  list(APPEND fzgx_quick_tests rewards_selftest)
endif()

if(TARGET fzgx)
  # The files that had no test (0.7.0: re-baselined, "!results" printed after the cup; gp_diamond and gp_ax open their
  # cups with "!unlock-diamond-cup" / "!ax-course=1..5" instead of "!unlock-all", so their part reward shows). The
  # Ruby cup won in each class (GP-02..GP-05): grand_prix_cup, unlock_gp_novice, unlock_gp_novice_sixth (Novice),
  # unlock_gp_diamond (Standard), unlock_gp_master_class (Expert), unlock_gp_ending (Master); parts_shop (the tickets
  # spent, GP-36); gp_sapphire .. gp_ax: whole Novice cups at full strength, any place (GP-22).
  # name:end frame (the script's "!end"):checker options
  foreach(fzgx_gp IN ITEMS grand_prix_cup:92114:--won parts_shop:95629:--won unlock_gp_novice:61180:--won
                           unlock_gp_novice_sixth:61180:--won unlock_gp_diamond:59980:--won
                           unlock_gp_master_class:58780:--won unlock_gp_ending:70780:--won
                           gp_sapphire:74919 gp_emerald:91877 gp_diamond:87480 gp_ax:89341)
    string(REPLACE ":" ";" fzgx_gp_parts "${fzgx_gp}")
    list(GET fzgx_gp_parts 0 fzgx_gp_name)
    list(GET fzgx_gp_parts 1 fzgx_gp_end)
    set(fzgx_gp_opts "")
    list(LENGTH fzgx_gp_parts fzgx_gp_count)
    if(fzgx_gp_count GREATER 2)
      list(SUBLIST fzgx_gp_parts 2 -1 fzgx_gp_opts)
    endif()
    math(EXPR fzgx_gp_frames "${fzgx_gp_end} + 20000")
    fzgx_gp_long_test(scenario_${fzgx_gp_name} ${fzgx_gp_name}.txt ${fzgx_gp_frames} ${fzgx_gp_opts})
  endforeach()

  # The 16 won cells of the other cups (GP-06..GP-21; tests/scenarios/gp_<cup>_<class>.txt): each cup won in each class
  # from a start state chosen so that the cell plays one branch of the reward rules (its header names it), with the
  # exact progress before and after computed by check_rewards.py expect from the rules before the first run. Player 1
  # driven by "!autopilot !pilot-resume", the rivals at most 1 energy ("!rivals-weak=1"); "!results" at each race's
  # result and after the cup. Master cells: the winning machine's ending movie to its end, the staff roll, the title.
  foreach(fzgx_gp IN ITEMS sapphire_novice:64030 emerald_novice:88030 diamond_novice:84730 ax_novice:82330
                           sapphire_standard:71230 emerald_standard:82630 diamond_standard:76930 ax_standard:76630
                           sapphire_expert:62230 emerald_expert:81130 diamond_expert:78430 ax_expert:75430
                           sapphire_master:71530 emerald_master:90130 diamond_master:88330 ax_master:83530)
    string(REPLACE ":" ";" fzgx_gp_parts "${fzgx_gp}")
    list(GET fzgx_gp_parts 0 fzgx_gp_name)
    list(GET fzgx_gp_parts 1 fzgx_gp_end)
    math(EXPR fzgx_gp_frames "${fzgx_gp_end} + 20000")
    fzgx_gp_long_test(scenario_gp_${fzgx_gp_name} gp_${fzgx_gp_name}.txt ${fzgx_gp_frames} --won)
  endforeach()

  # Cups not won on purpose or at full strength (no "!rivals-weak"; Fire Stingray, "!autopilot !pilot-resume"):
  # - GP-40: the Ruby and Sapphire cups on Standard and on Expert at full strength, any place: the
  #   checker gives the tickets and the part of the place player 1 gets.
  # - GP-23: gp_master_full, the Ruby cup on Master at full strength after the four Master cups (the branch the race
  #   gives: won, not won or GAME OVER); gp_master_not_won, the same start with player 1 waiting 10 s on the grid of
  #   each race (--not-won: AX courses 1-5 and Sounds of BIG BLUE without a win, Big Tyrant).
  # - GP-28: gp_master_game_over, races 1-4 won with weak rivals, race 5 lost twice: GAME OVER gives
  #   nothing (--game-over: the progress after it equals the progress before).
  foreach(fzgx_gp IN ITEMS gp_ruby_standard_full:58930 gp_ruby_expert_full:57130 gp_sapphire_standard_full:62230
                           gp_sapphire_expert_full:61930 gp_master_full:57880 gp_master_not_won:59550:--not-won
                           gp_master_game_over:57119:--game-over)
    string(REPLACE ":" ";" fzgx_gp_parts "${fzgx_gp}")
    list(GET fzgx_gp_parts 0 fzgx_gp_name)
    list(GET fzgx_gp_parts 1 fzgx_gp_end)
    set(fzgx_gp_opts "")
    list(LENGTH fzgx_gp_parts fzgx_gp_count)
    if(fzgx_gp_count GREATER 2)
      list(SUBLIST fzgx_gp_parts 2 -1 fzgx_gp_opts)
    endif()
    math(EXPR fzgx_gp_frames "${fzgx_gp_end} + 20000")
    fzgx_gp_long_test(scenario_${fzgx_gp_name} ${fzgx_gp_name}.txt ${fzgx_gp_frames} ${fzgx_gp_opts})
  endforeach()

  # The menus' gates (GP-01; tests/scenarios/gp_cup_menu.txt, about 23,500 frames, 1-2 minutes alone; full tier): the
  # Diamond cup only after its unlock, the AX cup only with AX courses 1-5 bought (1-4 not enough, Sonic Oval not
  # needed), the Master class only after its unlock; six passes through the menus to race 1's GO and Quit.
  add_test(NAME scenario_gp_cup_menu
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/gp_cup_menu.txt
                   -DFRAMES=26544 -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_gp_cup_menu
                   -DEXPECT_FILE=card_a/*-f_zero.dat.gci -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
  set_tests_properties(scenario_gp_cup_menu PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
  fzgx_scenario_timeout(scenario_gp_cup_menu 26544)
  fzgx_scenario_test(scenario_gp_cup_menu gp_cup_menu.txt)
endif()
get_property(fzgx_gp_left_out GLOBAL PROPERTY FZGX_GP_LEFT_OUT)
if(fzgx_gp_left_out)
  string(REPLACE ";" " " fzgx_gp_left_out "${fzgx_gp_left_out}")
  message(STATUS "Grand Prix tests left out (no Python 3: only tests/scenarios/check_rewards.py checks their "
                 "rewards): ${fzgx_gp_left_out}")
endif()
