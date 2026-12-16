# The unlocked frame rate must not change the game (docs/FRAMERATE.md; ctests parity_framerate_unlocked,
# parity_framerate_stress, parity_framerate_switch, interp_replay_identity):
#   cmake -DEXE=<fzgx> -DPYTHON=<python> -DSRC=<repository> -DOUT=<fresh folder> -DMODE=<mode> [-DRENDERER=opengl]
#         -P check_framerate.cmake
# Plays the time attack scenario of tests/parity (as check_state_log.cmake: the menus of ta_split_oval.menu.txt, then
# race_short.txt for 600 race frames) once with
#   MODE unlocked: --frame-rate unlocked --frame-limit 240 (the frame pacer presents 240 pictures a second of virtual
#                  time, about three interpolated pictures between two game pictures),
#   MODE stress:   --frame-rate unlocked --frame-stress 7 (an interpolated picture at every 7th service of the
#                  scheduler, mostly at safe points inside the game's own work),
#   MODE switch:   --frame-rate unlocked --frame-limit 144 --frame-switch 97 (switched between unlocked and fixed 60
#                  every 97 frames, as the in-game menu does it),
# and checks that every race frame is the original's state, bit for bit (the digests of
# tests/parity/ta_split_oval_short.digest, as the fixed 60 run of parity_state_log) and that interpolated pictures were
# presented;
#   MODE replay:   --interp 1 (every game picture with camera views is replayed from its recording without moving
#                  anything) and checks that every replayed picture equals the game's own, pixel for pixel.
# Needs FZGX_DATA=<extracted data folder> (skipped without).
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
set(tool "${SRC}/tools/test/state_log.py")
execute_process(COMMAND "${PYTHON}" -I "${tool}" input "${SRC}/tests/parity/race_short.txt" -o "${OUT}/race.rin"
                RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "state_log.py input failed")
endif()
if(MODE STREQUAL "unlocked")
  set(extra --frame-rate unlocked --frame-limit 240)
elseif(MODE STREQUAL "stress")
  set(extra --frame-rate unlocked --frame-stress 7)
elseif(MODE STREQUAL "switch")
  set(extra --frame-rate unlocked --frame-limit 144 --frame-switch 97)
elseif(MODE STREQUAL "replay")
  set(extra --interp 1)
else()
  message(FATAL_ERROR "MODE must be unlocked, stress, switch or replay")
endif()
execute_process(
  COMMAND "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save" --headless --virtual-time --frames 20000
          --input "${SRC}/tests/parity/ta_split_oval.menu.txt" --race-input "${OUT}/race.rin" --state-log "${OUT}/run.fzst"
          ${extra} ${renderer}
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "the run failed (exit ${rc}):\n${out}")
endif()
if(out MATCHES "is tried for this run")  # never on the other graphics API (docs/SETTINGS.md "Graphics API")
  message(FATAL_ERROR "the run fell back to the other graphics API:\n${out}")
endif()
if(NOT out MATCHES "\\[parity\\] end at race frame 600")
  message(FATAL_ERROR "the run did not reach race frame 600:\n${out}")
endif()
if(MODE STREQUAL "replay")
  string(REGEX MATCH "replayed and compared ([0-9]+), differ ([0-9]+)" m "${out}")
  message("${m}")
  if(NOT m OR CMAKE_MATCH_1 LESS 1000 OR NOT CMAKE_MATCH_2 EQUAL 0)
    message(FATAL_ERROR "replayed pictures differ from the game's (or too few were replayed):\n${out}")
  endif()
  return()
endif()
string(REGEX MATCH "\\[pacer\\] [a-z0-9 ]+: [0-9]+ presents to the window \\(game [0-9]+, interpolated ([0-9]+)" m "${out}")
message("${m}")
if(NOT m OR CMAKE_MATCH_1 LESS 1000)
  message(FATAL_ERROR "too few interpolated pictures:\n${out}")
endif()
execute_process(COMMAND "${PYTHON}" -I "${tool}" digest-check "${OUT}/run.fzst" "${SRC}/tests/parity/ta_split_oval_short.digest"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
message("${out}")
if(NOT rc EQUAL 0 OR NOT out MATCHES "601 frames checked against ta_split_oval_short.digest: 0 differ, 0 missing")
  message(FATAL_ERROR "with the unlocked frame rate the race differs from the original's")
endif()
