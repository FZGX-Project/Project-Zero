# The game state of a race against the original's (docs/TESTING.md "The digest tests"; ctest parity_state_log, and
# the sweep's parity_digest_<scenario>):
#   cmake -DEXE=<fzgx> -DPYTHON=<python> -DSRC=<repository> -DOUT=<fresh folder> [-DRENDERER=opengl]
#         [-DSCENARIO=<name> -DMENU=<menu script> -DRACE=<race input> -DDIGEST=<digests> -DFRAMES=<end frame>
#          -DRUNS=<1|2> -DDIGEST_IGNORE=<regex> -DDIGEST_FROM=<frame>
#          -DKNOWN_FIRST_DIFF=<frame> -DKNOWN_DIFFER=<count> -DKNOWN_PROBLEM=<P-NNN>
#          -DKNOWN_FIELD=<object>.<field> -DKNOWN_FIELD_ORIGINAL=<value> -DKNOWN_FIELD_SHOWS=<value>
#          -DKNOWN_PROBLEM=<P-NNN>]
#         -P check_state_log.cmake
# Plays the menus of a digest scenario (MENU in tests/parity, default <SCENARIO>.menu.txt; SCENARIO default
# ta_split_oval), then its race input (RACE, default race_short.txt: the computer drives player 1 for 600 frames from
# the start countdown on; FRAMES ends it at that race frame instead of at the script's own !end, as the "end" of
# tests/parity/sweep.json does) with --state-log and --race-input, RUNS times (default 2: both logs must hold
# race frames 0..FRAMES and be identical field by field, tools/test/state_log.py compare), and checks that every frame
# is the original's state, bit for bit: the per-frame digests of the original's state in the same race (DIGEST
# in tests/parity, default ta_split_oval_short.digest, recorded from the original game's code with a development tool
# that is not published; state_log.py digest-check;
# DIGEST_IGNORE: the fields the digests were recorded without, state_log.py digest --ignore; DIGEST_FROM: the digests
# begin at that race frame, default 0: a scenario whose race frame 0 still holds a value of the frame before the
# alignment, which each program computes with its own clock, tests/parity/sweep.json "digest_from").
# A recorded difference (docs/PROBLEMS.md): -DKNOWN_FIRST_DIFF=<frame> -DKNOWN_DIFFER=<count> -DKNOWN_PROBLEM=<P-NNN>
# makes the test pass only while the first differing race frame is that frame and exactly that many race frames differ
# from the original's digests ("known problem P-NNN still there"); it fails when the race is the original's again
# ("looks fixed"), parts at another frame, or differs in more or fewer frames (a changed or new difference).
# A recorded difference in one field that the digests leave out (DIGEST_IGNORE names it; e.g. a value read past the end
# of a table, which holds whatever follows the table in our program): -DKNOWN_FIELD=<object>.<field> (as state_log.py
# show prints it without the element index, e.g. game_settings.spare_machines) -DKNOWN_FIELD_ORIGINAL=<the original's
# value> -DKNOWN_FIELD_SHOWS=<the wrong value recorded> -DKNOWN_PROBLEM=<P-NNN> makes the test pass only while that
# field of race frame 0 is the recorded wrong value ("known problem P-NNN still there (... is N, the original's M)"); it
# fails with "looks fixed" when it is the original's value and with "a changed wrong value" when it is any other value
# (the "shows:" signature of docs/PROBLEMS.md "Markers": a value read past a table is whatever the build placed there,
# so a change of the data layout may change it - look at it, then record the new value as the digests are).
# The sweep's tests (another SCENARIO) remove their state log when they pass (0.1-1.1 GB each; a failing run
# keeps it for state_log.py show). Needs FZGX_DATA=<extracted data folder> (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("parity skipped: FZGX_DATA not set")
  return()
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
# optional -DRENDERER=opengl: the runs with that graphics API (fzgx --renderer; docs/RENDERER.md "OpenGL backend")
set(renderer "")
if(DEFINED RENDERER)
  set(renderer --renderer ${RENDERER})
endif()
if(NOT DEFINED SCENARIO)
  set(SCENARIO ta_split_oval)
endif()
if(NOT DEFINED MENU)
  set(MENU ${SCENARIO}.menu.txt)
endif()
if(NOT DEFINED RACE)
  set(RACE race_short.txt)
endif()
if(NOT DEFINED DIGEST)
  set(DIGEST ta_split_oval_short.digest)
endif()
if(NOT DEFINED RUNS)
  set(RUNS 2)
endif()
set(tool "${SRC}/tools/test/state_log.py")
set(end_args "")
if(DEFINED FRAMES)
  set(end_args --end ${FRAMES})
endif()
execute_process(COMMAND "${PYTHON}" -I "${tool}" input "${SRC}/tests/parity/${RACE}" -o "${OUT}/race.rin" ${end_args}
                RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "state_log.py input failed")
endif()
if(NOT DEFINED FRAMES)  # the race input's own end
  file(STRINGS "${OUT}/race.rin" end_lines REGEX "^[0-9]+ end$")
  list(GET end_lines -1 end_line)
  string(REGEX REPLACE " end$" "" FRAMES "${end_line}")
endif()
# the frame limit of the whole run: the menus (about 5000-6500 frames) and the race
math(EXPR limit "${FRAMES} + 14000")
math(EXPR logged "${FRAMES} + 1")
if(NOT DEFINED DIGEST_FROM)
  set(DIGEST_FROM 0)
endif()
math(EXPR checked "${FRAMES} + 1 - ${DIGEST_FROM}")  # the frames the digests hold
set(run_list 1)
if(RUNS GREATER 1)
  set(run_list 1 2)
endif()
foreach(run IN LISTS run_list)
  execute_process(
    COMMAND "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save${run}" --headless --virtual-time --frames ${limit}
            --input "${SRC}/tests/parity/${MENU}" --race-input "${OUT}/race.rin"
            --state-log "${OUT}/run${run}.fzst" ${renderer}
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "run ${run} failed (exit ${rc}):\n${out}")
  endif()
  if(out MATCHES "is tried for this run")  # never on the other graphics API (docs/SETTINGS.md "Graphics API")
    message(FATAL_ERROR "run ${run} fell back to the other graphics API:\n${out}")
  endif()
  if(out MATCHES "\\[parity\\] unknown (pin|set|poke)")
    message(FATAL_ERROR "run ${run}: the race input names a value the native side does not know:\n${out}")
  endif()
  if(NOT out MATCHES "\\[parity\\] end at race frame ${FRAMES}")
    message(FATAL_ERROR "run ${run} did not reach race frame ${FRAMES}:\n${out}")
  endif()
endforeach()
if(RUNS GREATER 1)
  execute_process(COMMAND "${PYTHON}" -I "${tool}" compare "${OUT}/run1.fzst" "${OUT}/run2.fzst" --max 1
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  message("${out}")
  if(NOT rc EQUAL 0 OR NOT out MATCHES "compared ${logged} frames, 0 with differences")
    message(FATAL_ERROR "the two state logs differ")
  endif()
endif()
set(ignore_args "")
if(DEFINED DIGEST_IGNORE)
  set(ignore_args --ignore "${DIGEST_IGNORE}")
endif()
execute_process(COMMAND "${PYTHON}" -I "${tool}" digest-check "${OUT}/run1.fzst" "${SRC}/tests/parity/${DIGEST}"
                        ${ignore_args}
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
message("${out}")
if(DEFINED KNOWN_FIRST_DIFF)
  if(NOT DEFINED KNOWN_PROBLEM OR NOT DEFINED KNOWN_DIFFER)
    message(FATAL_ERROR "-DKNOWN_FIRST_DIFF needs -DKNOWN_DIFFER=<count> and -DKNOWN_PROBLEM=<P-NNN>")
  endif()
  if(rc EQUAL 0 AND out MATCHES "${checked} frames checked against ${DIGEST}: 0 differ, 0 missing")
    message(FATAL_ERROR "${KNOWN_PROBLEM} looks fixed: the race is the original's in every frame; drop "
                        "-DKNOWN_FIRST_DIFF and close the entry (docs/PROBLEMS.md)")
  endif()
  if(NOT out MATCHES "${checked} frames checked against ${DIGEST}: ${KNOWN_DIFFER} differ, 0 missing"
     OR NOT out MATCHES "first differing race frames: ${KNOWN_FIRST_DIFF}( |\n|$)")
    message(FATAL_ERROR "the race differs from the original's, but not as ${KNOWN_PROBLEM} recorded (first differing "
                        "race frame ${KNOWN_FIRST_DIFF}, ${KNOWN_DIFFER} differing frames): a changed or new "
                        "difference (state_log.py show prints the fields)")
  endif()
  message("known problem ${KNOWN_PROBLEM} still there (the first differing race frame is ${KNOWN_FIRST_DIFF}, "
          "${KNOWN_DIFFER} frames differ)")
elseif(NOT rc EQUAL 0 OR NOT out MATCHES "${checked} frames checked against ${DIGEST}: 0 differ, 0 missing")
  message(FATAL_ERROR "the race differs from the original's (state_log.py show prints the fields; a changed "
                      "structure layout needs the digests recorded again: docs/TESTING.md)")
endif()
if(DEFINED KNOWN_FIELD)
  # a recorded difference in one field the digests leave out: race frame 0's value against the original's
  if(NOT DEFINED KNOWN_PROBLEM OR NOT DEFINED KNOWN_FIELD_ORIGINAL OR NOT DEFINED KNOWN_FIELD_SHOWS)
    message(FATAL_ERROR "-DKNOWN_FIELD needs -DKNOWN_FIELD_ORIGINAL=<value>, -DKNOWN_FIELD_SHOWS=<the wrong value> and "
                        "-DKNOWN_PROBLEM=<P-NNN>")
  endif()
  string(REGEX REPLACE "\\..*$" "" known_obj "${KNOWN_FIELD}")
  string(REGEX REPLACE "^[^.]*\\." "" known_name "${KNOWN_FIELD}")
  execute_process(COMMAND "${PYTHON}" -I "${tool}" show "${OUT}/run1.fzst" --frame 0 --obj ${known_obj}
                          --only "^${known_obj}\\[0\\]\\.${known_name}$"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  if(NOT rc EQUAL 0 OR NOT out MATCHES "${known_obj}\\[0\\]\\.${known_name} +([-0-9.e]+)")
    message(FATAL_ERROR "no value of ${KNOWN_FIELD} at race frame 0:\n${out}")
  endif()
  set(known_value "${CMAKE_MATCH_1}")
  if(known_value STREQUAL "${KNOWN_FIELD_ORIGINAL}")
    message(FATAL_ERROR "${KNOWN_PROBLEM} looks fixed: ${KNOWN_FIELD} is ${known_value} at race frame 0, the "
                        "original's value; drop -DKNOWN_FIELD, record the digests with it and close the entry "
                        "(docs/PROBLEMS.md)")
  endif()
  if(NOT known_value STREQUAL "${KNOWN_FIELD_SHOWS}")
    message(FATAL_ERROR "${KNOWN_PROBLEM}: a changed wrong value: ${KNOWN_FIELD} is ${known_value} at race frame 0, "
                        "not the recorded ${KNOWN_FIELD_SHOWS} (the original's ${KNOWN_FIELD_ORIGINAL}); look at it (a "
                        "story race only tests the field for 0), then record the new value (tests/parity/sweep.json "
                        "\"known_field_shows\", docs/PROBLEMS.md)")
  endif()
  message("known problem ${KNOWN_PROBLEM} still there (${KNOWN_FIELD} is ${known_value} at race frame 0, the "
          "original's ${KNOWN_FIELD_ORIGINAL})")
endif()
if(NOT SCENARIO STREQUAL "ta_split_oval")
  # the sweep's large state logs (a test cleaning its own output; a failing run above keeps its log)
  file(REMOVE "${OUT}/run1.fzst" "${OUT}/run2.fzst")
endif()
