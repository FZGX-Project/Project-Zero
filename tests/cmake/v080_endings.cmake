# 0.8.0, the interviews and the endings (docs/STATUS.md "Checklist (phase 6)" IV-01, IV-02,
# EN-01..EN-04; included by tests/CMakeLists.txt after v080_scaffold.cmake). Each test's script is registered where it
# is added (fzgx_scenario_test, the top of tests/CMakeLists.txt); known problems: markers in the script
# (docs/PROBLEMS.md "Markers"), IDs P-750..P-799. The tests need Python 3 (their POST_CHECK); without it they are left
# out (a reduced build only lists their scripts).
#
# - endings_selftest, ending_sweep_scripts (quick, Python, under a second): tests/scenarios/check_endings.py's rules on
#   made-up session logs and A/V sync logs; the scripts that tools/scenario/make_ending_sweep.py writes
#   (ending_movies_*.txt, sweep/gp_ending_*.txt) are what it writes now ("check": they are not edited by hand).
# - scenario_ending_movies_1 .. _4 (long; 37,000-41,000 frames, 1.5-2 minutes alone each, written by
#   make_ending_sweep.py movies): every pilot's ending movie (41: Nos. 00-10, 11-20, 21-30, 40 down to 31) from PILOT
#   PROFILES (Y on the pilot's page) to its end. POST_CHECK tests/scenarios/check_endings.py movies CODES --sync (the
#   codes from the script's "# expect-regex:" lines): each movie started once, in order, and played to its last frame;
#   no other ending movie; each movie's picture follows its sound (--null-audio --movie-sync: the right frame on 99 %
#   of the presents, the mean offset within half a frame, the sound at its speed; the drift of the offset under
#   1 ms/min for the 29.97 fps movies). Parts 1, 2 and 4 run with run_scenario.cmake's MOVIE_SYNC as well; part 3
#   holds Queen Meteor's MAR.sfd, the disc's only ending movie at 30.00 fps (48 kHz sound): on the 59.94 Hz pictures
#   its offset sweeps over the frame's interval by design (a frame shown once every ~500 frames), which MOVIE_SYNC's
#   drift slope reads as -4.7 ms/min although the right frame is shown on 99.9 % of the presents and the sound runs at
#   its speed (check_endings.py's header), so part 3 passes the same program arguments itself and leaves the sync to
#   the POST_CHECK.
# - scenario_gp_ending_dark, scenario_gp_ending_ax (long; about 80,000 frames, 3-5 minutes alone each): the Master
#   path of the machine-to-movie branches that 0.6.0 / 0.7.0 did not take (interview.c interview_movie_number: machine
#   30 Dark Schneider -> No. 00 DBN; an AX machine keeps its number: Bunny Flash 37 -> LIL), each machine bought in
#   the F-ZERO shop with the shop's button codes and "!tickets" (no "!unlock-all", so the ending movie's bit that the
#   cup gives shows in "!unlocks"). POST_CHECK check_rewards.py check --won (the cup, the points, the rewards with the
#   movie's bit, the movie played to its end). The machine below 30 (Samurai Goroh's) is scenario_gp_ending_captures
#   (0.6.0) and the Master cells of 0.7.0.
# - scenario_gp_ending_garage (long; about 67,000 frames): a garage machine built from parts (customize_garage.txt's
#   garage, "Load Garage" with Y on the machine select) wins the Master Ruby cup. It races as machine 50 ("custom machine
#   50"); its champion gets the result board and the notices instead of the interview (the original's winning
#   0x3D04..0x3D4C and 0xC20..0xC44, winning.c s_parts_machine), so no interview and no ending movie: the read of
#   g_pilot_codes[50] past its 41 entries in interview_start_ending_movie is never reached. POST_CHECK check_rewards.py
#   check --won --parts-machine.
# - the sweep (IV-02, EN-01 again from the Master path): scenario_gp_ending_<NN>_<name> x 41 (scripts
#   tests/scenarios/sweep/gp_ending_<NN>_<name>.txt, written by make_ending_sweep.py sweep; 77,000-93,000 frames each,
#   3-5 minutes alone): every machine's Master-class Grand Prix win (Ruby cup; AX cup for the four AX machines that ask
#   the AX row's questions), the ceremony, the interview with ONE question (the question index rotated over the
#   machines so that every question of the Master rows of interview.c's question tables is asked; "!interviews" shows
#   the question's bit), the reporter's photo, the champion's picture and ending movie, the staff roll with the six
#   photos, the title. POST_CHECK tests/scenarios/check_rewards.py check --won (the cup's rewards; the machine's ending
#   movie played to its end). Added only with FZGX_SWEEP_TESTS (label sweep), named to the tiers in either case.
if(TARGET fzgx AND Python3_FOUND)
  add_test(NAME endings_selftest
           COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_endings.py self-test)
  set_tests_properties(endings_selftest PROPERTIES PASS_REGULAR_EXPRESSION "check_endings: self-test ok" TIMEOUT 60)
  add_test(NAME ending_sweep_scripts
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/scenario/make_ending_sweep.py check)
  set_tests_properties(ending_sweep_scripts PROPERTIES PASS_REGULAR_EXPRESSION "make_ending_sweep: check ok"
                                                      TIMEOUT 60)
  list(APPEND fzgx_quick_tests endings_selftest ending_sweep_scripts)

  # FRAMES of a script: its "!end" frame + `margin` (the limit; "# expect: script: end" checks that it ran to its end)
  function(fzgx_endings_frames script margin out_var)
    file(STRINGS "${script}" fzgx_end_lines REGEX "^[0-9]+ !end$")
    if(NOT fzgx_end_lines)
      message(FATAL_ERROR "${script}: no \"!end\" line")
    endif()
    list(GET fzgx_end_lines -1 fzgx_end_line)
    string(REGEX MATCH "^[0-9]+" fzgx_end "${fzgx_end_line}")
    math(EXPR fzgx_frames "${fzgx_end} + ${margin}")
    set(${out_var} ${fzgx_frames} PARENT_SCOPE)
  endfunction()

  # EN-01: every pilot's ending movie from PILOT PROFILES
  foreach(fzgx_part IN ITEMS 1 2 3 4)
    set(fzgx_name scenario_ending_movies_${fzgx_part})
    set(fzgx_script ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/ending_movies_${fzgx_part}.txt)
    set(fzgx_out ${CMAKE_CURRENT_BINARY_DIR}/${fzgx_name})
    file(STRINGS ${fzgx_script} fzgx_movie_lines REGEX "^# expect-regex: Sofdec: movie movie/ending/[A-Za-z]+")
    set(fzgx_codes "")
    foreach(fzgx_line IN LISTS fzgx_movie_lines)
      string(REGEX MATCH "movie/ending/([A-Za-z]+)" fzgx_match "${fzgx_line}")
      list(APPEND fzgx_codes ${CMAKE_MATCH_1})
    endforeach()
    string(REPLACE ";" "," fzgx_codes "${fzgx_codes}")
    if(fzgx_part EQUAL 3)
      # (MAR.sfd, 30.00 fps: the sync is judged by the POST_CHECK only, see above)
      set(fzgx_sync "-DARGS=--null-audio$<SEMICOLON>--movie-sync$<SEMICOLON>${fzgx_out}/movie_sync.csv")
    else()
      set(fzgx_sync -DMOVIE_SYNC=ON)
    endif()
    fzgx_endings_frames(${fzgx_script} 10000 fzgx_frames)
    add_test(NAME ${fzgx_name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${fzgx_script} -DFRAMES=${fzgx_frames}
                     -DOUT=${fzgx_out} ${fzgx_sync} -DDUMP_EVERY=1200
                     -DPOST_CHECK=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_endings.py
                     "-DPOST_CHECK_ARGS=movies$<SEMICOLON>${fzgx_codes}$<SEMICOLON>--sync"
                     -DPYTHON=${Python3_EXECUTABLE} -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(${fzgx_name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
    fzgx_scenario_timeout(${fzgx_name} ${fzgx_frames})
    set_property(TEST ${fzgx_name} APPEND PROPERTY LABELS long)
    fzgx_scenario_test(${fzgx_name} ending_movies_${fzgx_part}.txt)
  endforeach()

  # EN-02: the Master ending of the machine-to-movie branches (name:checker options, "," between options)
  foreach(fzgx_entry IN ITEMS gp_ending_dark:--won gp_ending_ax:--won gp_ending_garage:--won,--parts-machine)
    string(REPLACE ":" ";" fzgx_parts "${fzgx_entry}")
    list(GET fzgx_parts 0 fzgx_base)
    list(GET fzgx_parts 1 fzgx_opts)
    string(REPLACE "," "$<SEMICOLON>" fzgx_opts "${fzgx_opts}")
    set(fzgx_name scenario_${fzgx_base})
    set(fzgx_script ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${fzgx_base}.txt)
    fzgx_endings_frames(${fzgx_script} 15000 fzgx_frames)
    add_test(NAME ${fzgx_name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${fzgx_script} -DFRAMES=${fzgx_frames}
                     -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${fzgx_name} -DEXPECT_FILE=card_a/*-f_zero.dat.gci
                     -DDUMP_EVERY=1200 -DPOST_CHECK=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_rewards.py
                     "-DPOST_CHECK_ARGS=check$<SEMICOLON>${fzgx_opts}" -DPYTHON=${Python3_EXECUTABLE}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(${fzgx_name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
    fzgx_scenario_timeout(${fzgx_name} ${fzgx_frames})
    set_property(TEST ${fzgx_name} APPEND PROPERTY LABELS long)
    fzgx_scenario_test(${fzgx_name} ${fzgx_base}.txt)
  endforeach()

  # IV-02 and the Master path of every machine: the sweep
  file(GLOB fzgx_sweep_scripts CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/sweep/gp_ending_*.txt)
  list(SORT fzgx_sweep_scripts)
  foreach(fzgx_script IN LISTS fzgx_sweep_scripts)
    get_filename_component(fzgx_base ${fzgx_script} NAME_WE)
    set(fzgx_name scenario_${fzgx_base})
    if(FZGX_SWEEP_TESTS)
      fzgx_endings_frames(${fzgx_script} 15000 fzgx_frames)
      add_test(NAME ${fzgx_name}
               COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${fzgx_script} -DFRAMES=${fzgx_frames}
                       -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${fzgx_name} -DDUMP_EVERY=1200
                       -DPOST_CHECK=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_rewards.py
                       "-DPOST_CHECK_ARGS=check$<SEMICOLON>--won" -DPYTHON=${Python3_EXECUTABLE}
                       -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
      set_tests_properties(${fzgx_name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
      fzgx_scenario_timeout(${fzgx_name} ${fzgx_frames})
      fzgx_scenario_test(${fzgx_name} sweep/${fzgx_base}.txt)
    endif()
    fzgx_sweep_test(${fzgx_name})
  endforeach()
endif()
