# 0.8.0, the staff ghosts, the ticket economy and the pilot points (docs/STATUS.md "Checklist (phase
# 6)" SG-01..SG-04, TK-01, PP-01, PP-02; included by tests/CMakeLists.txt after v080_scaffold.cmake). What goes here:
# - scenario_staff_unlock_<cup> and scenario_staff_unlock_<course> (long): a staff ghost on sale within 10 s of the
#   staff time (10 tickets, flag 01) on each course the computer-driven player reaches (tests/scenarios/check_rewards.py
#   ta-check / staff-table; the <course> ones with a machine other than the four starters);
# - scenario_staff_ghost_ruby (long) and scenario_staff_ghost_sapphire / _emerald / _diamond / _ax (the sweep: added
#   only with FZGX_SWEEP_TESTS, scripts in tests/scenarios/sweep, fzgx_sweep_test(<test>) in either case - the top of
#   tests/CMakeLists.txt): "!tickets=N", "!staff-ghost=COURSE", the shop, 'Battle with Staff Ghost' ("!ghosts" shows
#   the STAFF plate), the prices taken, flags 07, no 25-ticket rise;
# - scenario_staff_ghost_beaten (long; a recorded human drive through tools/scenario/report_drive.py, if one comes);
# - the pilot point rules over the Grand Prix long tests (check_rewards.py pilot-points: "!results" prints the pilot
#   points of the last race since 0.8.0).
# Register each test's script (fzgx_scenario_test), time limits with fzgx_scenario_timeout, `LABELS long` where it is
# added; known problems: markers in the script (docs/PROBLEMS.md "Markers"), IDs P-700..P-749.

# report_drive_selftest (quick, under a second, no game run): tools/scenario/report_drive.py self-test - a made-up
# problem report (a session log with countdown, finish, result and end lines of several races, an input.txt of the
# last minutes) turned into a test script and a race input: the race chosen, the controllers at the countdown, every
# change of the drive at the same distance from the countdown, the finish expected, the seeds and the frame counter
# of race frame 0 (the countdown line's seeds, its frame counter + 1), a replay's finish line compared with the
# report's; a template that plays the drive twice (after Retry); a story report (a mission failed, then cleared
# without laps: the result state chosen and compared). Also: the computer drivers' draws before
# the countdown (the LCG inverse anchored on real values, the per-course table, --enemy-draws, check's draw note and
# its failure on another seed), a finished but failed story mission, the trig and balance words, a "#@balance"
# template line and the balance expect line that "P1 30" does not take for "P1 300".
if(Python3_FOUND)
  add_test(NAME report_drive_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/scenario/report_drive.py self-test)
  set_tests_properties(report_drive_selftest PROPERTIES PASS_REGULAR_EXPRESSION "report_drive: self-test ok" TIMEOUT 60)
  list(APPEND fzgx_quick_tests report_drive_selftest)
endif()

# The time attack sessions of the staff ghosts (SG-01, SG-02): each "!unlocks=LABEL" print against the one before it
# by tests/scenarios/check_rewards.py ta-check (POST_CHECK; the rules of game_record_time_attack and the shop's price
# of a staff ghost, 25 tickets); the "# expect-regex:" lines of each script check the staff ghost flags and the tickets
# at its end also without Python. A frame dump every 1200 frames (the look of the contact sheets).
function(fzgx_staff_test name script frames)
  set(fzgx_staff_post "")
  if(Python3_FOUND)
    set(fzgx_staff_post -DPOST_CHECK=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_rewards.py
                        -DPOST_CHECK_ARGS=ta-check -DPYTHON=${Python3_EXECUTABLE})
  endif()
  add_test(NAME ${name}
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${script}
                   -DFRAMES=${frames} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${name} -DEXPECT_FILE=card_a/*-f_zero.dat.gci
                   -DDUMP_EVERY=1200 ${fzgx_staff_post} -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
  set_tests_properties(${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
  fzgx_scenario_timeout(${name} ${frames})
  set_property(TEST ${name} APPEND PROPERTY LABELS long)
  fzgx_scenario_test(${name} ${script})
endfunction()

if(TARGET fzgx)
  # SG-02: the Ruby cup's five staff ghosts bought (125 tickets), chosen and raced (the long group, about 4 minutes
  # alone); the other four cups in the sweep tier (below).
  fzgx_staff_test(scenario_staff_ghost_ruby staff_ghost_ruby.txt 92893)

  # SG-01: a staff ghost put on sale by a time attack within 10 s of its staff time (10 tickets, flag 01) on each
  # course where the computer-driven player at the master level gets there (docs/STATUS.md SG-01; the Ruby cup's Twist
  # Road also in scenario_unlock_staff_ghost). The long group (one or two races each, 1-2 minutes alone). One session
  # per cup with a starter machine; the courses only another machine reaches, one race each
  # with "!unlock-all" (staff_unlock_<course>.txt).
  # name:FRAMES (the script's "!end" + 20,000)
  foreach(fzgx_staff IN ITEMS staff_unlock_ruby:46383 staff_unlock_sapphire:44673 staff_unlock_emerald:38840
                              staff_unlock_diamond:37195 staff_unlock_ax:32951 staff_unlock_sonic_oval:31183
                              staff_unlock_loop_cross:35937 staff_unlock_cylinder_wave:35529
                              staff_unlock_half_pipe:38840)
    string(REPLACE ":" ";" fzgx_staff_parts "${fzgx_staff}")
    list(GET fzgx_staff_parts 0 fzgx_staff_name)
    list(GET fzgx_staff_parts 1 fzgx_staff_frames)
    fzgx_staff_test(scenario_${fzgx_staff_name} ${fzgx_staff_name}.txt ${fzgx_staff_frames})
  endforeach()

  # SG-02, the other four cups (the sweep tier: 100,000-120,000 frames each, 5-7 minutes alone; added only with
  # FZGX_SWEEP_TESTS, scripts in tests/scenarios/sweep, named to the tiers in either case: the top of
  # tests/CMakeLists.txt). Machines: Blue Falcon (Sapphire, Diamond), Wild Goose (Emerald: it finishes Double
  # Branches, where the others fall out), Golden Fox (AX; Cylinder Wave last: every machine falls off there with some
  # seeds, the script then ends after that race's progress).
  foreach(fzgx_staff IN ITEMS staff_ghost_sapphire:96863 staff_ghost_emerald:118200 staff_ghost_diamond:111579
                              staff_ghost_ax:117517)
    string(REPLACE ":" ";" fzgx_staff_parts "${fzgx_staff}")
    list(GET fzgx_staff_parts 0 fzgx_staff_name)
    list(GET fzgx_staff_parts 1 fzgx_staff_frames)
    if(FZGX_SWEEP_TESTS)
      fzgx_staff_test(scenario_${fzgx_staff_name} sweep/${fzgx_staff_name}.txt ${fzgx_staff_frames})
    endif()
    fzgx_sweep_test(scenario_${fzgx_staff_name})
  endforeach()
endif()
