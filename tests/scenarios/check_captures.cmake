# The race captures of the Master-class staff roll (0.6.0; tests/cmake/v060_game.cmake):
#   cmake -DEXE=<fzgx> -DPYTHON=<python> -DSRC=<repository> -DOUT=<fresh folder> -DSCRIPT=<scenario of
#         tests/scenarios> -DFRAMES=<limit> -DCOUNT=<captures expected> [-DRENDERER=opengl] [-DASPECT=21:9]
#         [-DDUMP_FROM=<frame> [-DDUMP_EVERY=<n>]] [-DRACE=ON] [-DCAP_SCREENS=ON] [-DLABEL=<label of "!captures">]
#         -P check_captures.cmake
# Plays the scenario headless in virtual time (deterministic), with frame dumps every DUMP_EVERY frames (default 1) from
# frame DUMP_FROM on (default: only the last frame) and FZGX_CAPTURE_DUMP=OUT/readback (each read-back of a copy as a
# PNG, docs/DIAGNOSTICS.md); its standard output goes to OUT/out.txt, the dumps and the pictures "!captures" writes to
# OUT/dump. Fails on a non-zero exit, on a fallback to the other graphics API, when a "# expect:" / "# expect-regex:"
# line of the script is not in the output (as run_scenario.cmake), and when check_captures.py finds the captures wrong
# (its checks and thresholds: the count COUNT, every photo a picture, the photos different from each other, each ARAM
# slot holds exactly what its read-back wrote (OUT/readback); RACE: the last photo is the race picture of the copy's
# frame; CAP_SCREENS: the staff roll draws each photo). ASPECT: the run with the game's Wide Screen mode on (a
# "!wide-screen" line at frame 2050, before the title's START, as tests/parity/check_ultrawide.cmake puts it in) and
# widened to ASPECT (--aspect): the photo is the middle 16:9 part.
# Needs FZGX_DATA=<extracted data folder> (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
if(IS_ABSOLUTE "${SCRIPT}")
  set(script "${SCRIPT}")
else()
  set(script "${SRC}/tests/scenarios/${SCRIPT}")
endif()
get_filename_component(script_name "${script}" NAME)
set(wide "")
if(DEFINED ASPECT)
  file(READ "${script}" text)
  if(NOT text MATCHES "!wide-screen")
    # before the first input line at frame 2000..2999 (the title's START)
    string(REGEX MATCH "\n2[0-9][0-9][0-9] [^\n]*" first "${text}")
    if(first STREQUAL "")
      message(FATAL_ERROR "${script_name}: no input line at frame 2000..2999 to put \"!wide-screen\" before")
    endif()
    string(FIND "${text}" "${first}" pos)
    string(SUBSTRING "${text}" 0 ${pos} head)
    string(SUBSTRING "${text}" ${pos} -1 tail)
    set(script "${OUT}/${script_name}")
    file(WRITE "${script}" "${head}\n2050 !wide-screen${tail}")
  endif()
  set(wide --aspect ${ASPECT})
endif()
math(EXPR dump_every "${FRAMES} + 1")  # only the last frame
set(dump_from "")
if(DEFINED DUMP_FROM)
  set(dump_every 1)
  if(DEFINED DUMP_EVERY)
    set(dump_every ${DUMP_EVERY})
  endif()
  set(dump_from --dump-from ${DUMP_FROM})
endif()
set(renderer "")
if(DEFINED RENDERER)
  set(renderer --renderer ${RENDERER})
endif()
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env --unset=FZGX_ASPECT --unset=FZGX_HUD_SPREAD "FZGX_CAPTURE_DUMP=${OUT}/readback"
          "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save" --headless --virtual-time --frames ${FRAMES}
          --input "${script}" --dump "${OUT}/dump" --dump-every ${dump_every} ${dump_from} ${renderer} ${wide}
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
file(WRITE "${OUT}/out.txt" "${out}")
file(WRITE "${OUT}/err.txt" "${err}")
if(NOT rc EQUAL 0 OR err MATCHES "not decompiled yet|PANIC")
  message(FATAL_ERROR "scenario ${script_name} failed (exit ${rc}):\n${err}")
endif()
if("${out}${err}" MATCHES "is tried for this run")  # never on the other graphics API (docs/SETTINGS.md)
  message(FATAL_ERROR "scenario ${script_name}: the run fell back to the other graphics API:\n${out}\n${err}")
endif()
file(STRINGS "${script}" expects REGEX "^# expect: ")
foreach(line IN LISTS expects)
  string(SUBSTRING "${line}" 10 -1 needle)
  string(FIND "${out}" "${needle}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "scenario ${script_name}: expected output missing: ${needle}")
  endif()
endforeach()
file(STRINGS "${script}" expect_regexes REGEX "^# expect-regex: ")
foreach(line IN LISTS expect_regexes)
  string(SUBSTRING "${line}" 16 -1 re)
  if(NOT out MATCHES "${re}")
    message(FATAL_ERROR "scenario ${script_name}: no output matches the expected pattern: ${re}")
  endif()
endforeach()
set(checks --count ${COUNT} --readback "${OUT}/readback")
if(DEFINED LABEL)
  list(APPEND checks --label ${LABEL})
endif()
if(RACE)
  list(APPEND checks --race)
endif()
if(CAP_SCREENS)
  list(APPEND checks --cap-screens)
endif()
execute_process(
  COMMAND "${PYTHON}" -I "${SRC}/tests/scenarios/check_captures.py" --log "${OUT}/out.txt" --dumps "${OUT}/dump"
          --report "${OUT}/check_captures.json" ${checks}
  RESULT_VARIABLE check_rc OUTPUT_VARIABLE check_out ERROR_VARIABLE check_err)
message("${check_out}${check_err}")
if(NOT check_rc EQUAL 0)
  message(FATAL_ERROR "scenario ${script_name}: the captures are wrong (check_captures.py exit ${check_rc})")
endif()
message("scenario ${script_name}: ok")
