# 0.7.0: the sweep's state digests (parity_digest_<scenario>, labelled `long` here explicitly; docs/TESTING.md "The
# digest tests"). Included by tests/CMakeLists.txt after the test tiers' list. A digest test that shows a
# recorded difference uses -DKNOWN_FIRST_DIFF=<frame> -DKNOWN_DIFFER=<count> and the label known_problem
# (docs/PROBLEMS.md "Markers").
#
# The sweep (tests/parity/sweep.json) covers every course that the standard scenarios do not race, and the computer
# drivers of every class: four Grand Prix first races with 30 machines (Standard, Expert, Master, the AX cup) and 18
# practice races against three computer rivals (Standard, Expert and Master in turn), each to the rivals' finish. Each
# scenario's state digests (tests/parity/<scenario>.digest: the original's state in every race frame 0..end, recorded
# from the original game's code with a development tool that is not published) make a ctest: one native run of the
# scenario's menus and race input
# (tests/parity/check_state_log.cmake with -DRUNS=1), every frame against the original's digests. About 1-2 minutes
# (practice) and 4-5 minutes (30 machines: the digests of 30 machines take about 13 ms a frame) alone; the long group.
# A scenario whose race differs from the original's has "known_first_diff" (the first differing race frame),
# "known_differ" (how many race frames differ) and "known_problem" in sweep.json, one whose digests leave fields out
# "digest_ignore" (a regex on the field names, as state_log.py digest --ignore).
if(Python3_FOUND AND TARGET fzgx)
  file(READ ${CMAKE_CURRENT_SOURCE_DIR}/parity/sweep.json fzgx_sweep_json)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/parity/sweep.json)
  string(JSON fzgx_sweep_count LENGTH "${fzgx_sweep_json}")
  math(EXPR fzgx_sweep_last "${fzgx_sweep_count} - 1")
  foreach(fzgx_sweep_i RANGE ${fzgx_sweep_last})
    string(JSON fzgx_sweep_name MEMBER "${fzgx_sweep_json}" ${fzgx_sweep_i})
    if(fzgx_sweep_name MATCHES "^story_")
      continue()  # (the story missions of 0.8.0: tests/cmake/v080_parity.cmake)
    endif()
    set(fzgx_sweep_digest ${CMAKE_CURRENT_SOURCE_DIR}/parity/${fzgx_sweep_name}.digest)
    if(NOT EXISTS ${fzgx_sweep_digest})
      continue()  # (a scenario not recorded yet: no test)
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${fzgx_sweep_digest})
    string(JSON fzgx_sweep_end GET "${fzgx_sweep_json}" ${fzgx_sweep_name} end)
    string(JSON fzgx_sweep_machines GET "${fzgx_sweep_json}" ${fzgx_sweep_name} machines)
    string(JSON fzgx_sweep_race GET "${fzgx_sweep_json}" ${fzgx_sweep_name} race)
    get_filename_component(fzgx_sweep_race ${fzgx_sweep_race} NAME)
    set(fzgx_sweep_known "")
    string(JSON fzgx_sweep_first ERROR_VARIABLE fzgx_sweep_err GET "${fzgx_sweep_json}" ${fzgx_sweep_name}
           known_first_diff)
    if(NOT fzgx_sweep_err)
      string(JSON fzgx_sweep_problem GET "${fzgx_sweep_json}" ${fzgx_sweep_name} known_problem)
      string(JSON fzgx_sweep_differ GET "${fzgx_sweep_json}" ${fzgx_sweep_name} known_differ)
      set(fzgx_sweep_known -DKNOWN_FIRST_DIFF=${fzgx_sweep_first} -DKNOWN_DIFFER=${fzgx_sweep_differ}
                           -DKNOWN_PROBLEM=${fzgx_sweep_problem})
    endif()
    # the fields the digests leave out ("digest_ignore": the two random seeds on the seven courses whose backgrounds
    # start the race in another state in the two programs, docs/PROBLEMS.md "Observations"; recorded with
    # state_log.py digest --ignore)
    set(fzgx_sweep_ignore "")
    string(JSON fzgx_sweep_ignore_re ERROR_VARIABLE fzgx_sweep_err GET "${fzgx_sweep_json}" ${fzgx_sweep_name}
           digest_ignore)
    if(NOT fzgx_sweep_err)
      set(fzgx_sweep_ignore "-DDIGEST_IGNORE=${fzgx_sweep_ignore_re}")
    endif()
    set(fzgx_sweep_test parity_digest_${fzgx_sweep_name})
    add_test(NAME ${fzgx_sweep_test}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPYTHON=${Python3_EXECUTABLE}
                     -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${fzgx_sweep_test}
                     -DSCENARIO=${fzgx_sweep_name} -DRACE=${fzgx_sweep_race} -DDIGEST=${fzgx_sweep_name}.digest
                     -DFRAMES=${fzgx_sweep_end} -DRUNS=1 ${fzgx_sweep_known} ${fzgx_sweep_ignore}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/parity/check_state_log.cmake)
    # the limit: 25 frames a second for the run (as the scenarios) and the digests (about 13 ms a frame with 30
    # machines, 3 ms with four, two or three times that in a loaded long group)
    if(fzgx_sweep_machines GREATER 4)
      math(EXPR fzgx_sweep_timeout "300 + (${fzgx_sweep_end} + 6000) / 25 + ${fzgx_sweep_end} * 40 / 1000")
    else()
      math(EXPR fzgx_sweep_timeout "300 + (${fzgx_sweep_end} + 6000) / 25 + ${fzgx_sweep_end} * 10 / 1000")
    endif()
    set_tests_properties(${fzgx_sweep_test} PROPERTIES SKIP_REGULAR_EXPRESSION "parity skipped"
                         TIMEOUT ${fzgx_sweep_timeout} LABELS long)
    if(fzgx_sweep_known)
      set_property(TEST ${fzgx_sweep_test} APPEND PROPERTY LABELS known_problem)
    endif()
  endforeach()
endif()
