# 0.8.0, the story sweep (docs/STATUS.md "Checklist (phase 6)" ST-16, docs/TESTING.md "The digest tests";
# included by tests/CMakeLists.txt after v080_scaffold.cmake): parity_digest_story_<scenario>
# (labelled `long` here explicitly), the story missions of chapters 2-9 on Normal, chapter 8 on Very Hard and chapter 9
# on Hard and Very Hard against the original's recorded digests. Problem IDs P-800..P-849.
#
# The story scenarios of tests/parity/sweep.json ("story_*") each get a ctest, as the 0.7.0 sweep's digests
# (tests/cmake/v070_parity.cmake, which leaves the story scenarios to this file):
# one native run of the scenario's menus and race input (tests/parity/check_state_log.cmake with -DRUNS=1), every race
# frame <"digest_from", default 0>..<"digest_frames"> against the original's digests tests/parity/<scenario>.digest
# (recorded from the original game's code with a development tool that is not published, those frames;
# "digest_ignore": fields left out, as state_log.py digest --ignore).
# A recorded difference: "known_first_diff" / "known_differ" / "known_problem" (the first differing race frame and how
# many differ, -DKNOWN_FIRST_DIFF / -DKNOWN_DIFFER), or "known_field" / "known_field_original" / "known_field_shows" /
# "known_problem" (one field the digests leave out whose value at race frame 0 must be the recorded wrong value, not
# the original's, -DKNOWN_FIELD / -DKNOWN_FIELD_ORIGINAL / -DKNOWN_FIELD_SHOWS); either gives the test the label
# known_problem (docs/PROBLEMS.md "Markers").
if(Python3_FOUND AND TARGET fzgx)
  file(READ ${CMAKE_CURRENT_SOURCE_DIR}/parity/sweep.json fzgx_story_json)
  string(JSON fzgx_story_count LENGTH "${fzgx_story_json}")
  math(EXPR fzgx_story_last "${fzgx_story_count} - 1")
  foreach(fzgx_story_i RANGE ${fzgx_story_last})
    string(JSON fzgx_story_name MEMBER "${fzgx_story_json}" ${fzgx_story_i})
    if(NOT fzgx_story_name MATCHES "^story_")
      continue()  # (the 0.7.0 sweep: tests/cmake/v070_parity.cmake)
    endif()
    set(fzgx_story_digest ${CMAKE_CURRENT_SOURCE_DIR}/parity/${fzgx_story_name}.digest)
    if(NOT EXISTS ${fzgx_story_digest})
      continue()  # (a scenario not recorded yet: no test)
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${fzgx_story_digest})
    string(JSON fzgx_story_frames GET "${fzgx_story_json}" ${fzgx_story_name} digest_frames)
    string(JSON fzgx_story_machines GET "${fzgx_story_json}" ${fzgx_story_name} machines)
    string(JSON fzgx_story_race GET "${fzgx_story_json}" ${fzgx_story_name} race)
    get_filename_component(fzgx_story_race ${fzgx_story_race} NAME)
    set(fzgx_story_args "")
    string(JSON fzgx_story_problem ERROR_VARIABLE fzgx_story_err GET "${fzgx_story_json}" ${fzgx_story_name}
           known_problem)
    if(NOT fzgx_story_err)
      list(APPEND fzgx_story_args -DKNOWN_PROBLEM=${fzgx_story_problem})
      string(JSON fzgx_story_first ERROR_VARIABLE fzgx_story_err GET "${fzgx_story_json}" ${fzgx_story_name}
             known_first_diff)
      if(NOT fzgx_story_err)
        string(JSON fzgx_story_differ GET "${fzgx_story_json}" ${fzgx_story_name} known_differ)
        list(APPEND fzgx_story_args -DKNOWN_FIRST_DIFF=${fzgx_story_first} -DKNOWN_DIFFER=${fzgx_story_differ})
      endif()
      string(JSON fzgx_story_field ERROR_VARIABLE fzgx_story_err GET "${fzgx_story_json}" ${fzgx_story_name}
             known_field)
      if(NOT fzgx_story_err)
        string(JSON fzgx_story_orig GET "${fzgx_story_json}" ${fzgx_story_name} known_field_original)
        string(JSON fzgx_story_shows GET "${fzgx_story_json}" ${fzgx_story_name} known_field_shows)
        list(APPEND fzgx_story_args -DKNOWN_FIELD=${fzgx_story_field} -DKNOWN_FIELD_ORIGINAL=${fzgx_story_orig}
             -DKNOWN_FIELD_SHOWS=${fzgx_story_shows})
      endif()
    endif()
    string(JSON fzgx_story_ignore ERROR_VARIABLE fzgx_story_err GET "${fzgx_story_json}" ${fzgx_story_name}
           digest_ignore)
    if(NOT fzgx_story_err)
      list(APPEND fzgx_story_args "-DDIGEST_IGNORE=${fzgx_story_ignore}")
    endif()
    # "digest_from": the digests begin at that race frame (race frame 0 still holds a value that each program
    # computed with its own clock in the frame before the alignment)
    string(JSON fzgx_story_from ERROR_VARIABLE fzgx_story_err GET "${fzgx_story_json}" ${fzgx_story_name} digest_from)
    if(NOT fzgx_story_err)
      list(APPEND fzgx_story_args -DDIGEST_FROM=${fzgx_story_from})
    endif()
    set(fzgx_story_test parity_digest_${fzgx_story_name})
    add_test(NAME ${fzgx_story_test}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPYTHON=${Python3_EXECUTABLE}
                     -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${fzgx_story_test}
                     -DSCENARIO=${fzgx_story_name} -DRACE=${fzgx_story_race} -DDIGEST=${fzgx_story_name}.digest
                     -DFRAMES=${fzgx_story_frames} -DRUNS=1 ${fzgx_story_args}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/parity/check_state_log.cmake)
    # the limit: 25 frames a second for the run (the story menus with the intro movie skipped, about 5000 frames, and
    # the race) and the digests (about 13 ms a frame with 30 machines, 3 ms with a few, two or three times that in a
    # loaded long group)
    if(fzgx_story_machines GREATER 4)
      math(EXPR fzgx_story_timeout "300 + (${fzgx_story_frames} + 6000) / 25 + ${fzgx_story_frames} * 40 / 1000")
    else()
      math(EXPR fzgx_story_timeout "300 + (${fzgx_story_frames} + 6000) / 25 + ${fzgx_story_frames} * 10 / 1000")
    endif()
    set_tests_properties(${fzgx_story_test} PROPERTIES SKIP_REGULAR_EXPRESSION "parity skipped"
                         TIMEOUT ${fzgx_story_timeout} LABELS long)
    if(fzgx_story_args MATCHES "KNOWN_PROBLEM")
      set_property(TEST ${fzgx_story_test} APPEND PROPERTY LABELS known_problem)
    endif()
  endforeach()
endif()
