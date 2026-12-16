# The session log's countdown line (0.7.0; docs/DIAGNOSTICS.md, src/app/diag_game.c; ctest scenario_countdown_line):
#   cmake -DEXE=<fzgx> -DSCRIPT=<tests/scenarios/countdown_line.txt> -DOUT=<folder> [-DHOLD=40]
#         -P check_countdown_line.cmake
# Needs FZGX_DATA (skipped without). Two headless runs in virtual time:
# 1. SCRIPT as it is (the start-up logo held 0 retraces in a scripted run);
# 2. SCRIPT with every input line HOLD frames later and a first line "0 !boot-logo-hold=HOLD": the start-up logo held
#    HOLD retraces, as a problem report's input.txt replays a player's session (the held retraces count as frames).
# Each run must print one line "race: countdown: presented frame P (the input script's numbering), frame counter C,
# seeds game 0x........, computer drivers 0x........, effects 0x........" at the title demo's countdown, right after the
# line "race: state SMD_GAME_RACE_START (was ...)", and the same line must be in the run's session log at frame P (its
# frame column). The second run's P must be the first run's + HOLD and its C the same: the presented frame counts in
# the input script's numbering (with the held retraces), the frame counter is the game's own. (The seeds differ between
# the two runs: the game seeds its random numbers from the clock, which runs on during the held retraces - so a replay
# of a player's drive must hold the logo as long, which input.txt's first line does; the seeds show whether it met
# the game in the same state.)
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
if(NOT DEFINED HOLD)
  set(HOLD 40)
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
# the held run's script: "0 !boot-logo-hold=HOLD", then every input line HOLD frames later
file(STRINGS "${SCRIPT}" lines)
set(held "0 !boot-logo-hold=${HOLD}\n")
set(last 0)
foreach(line IN LISTS lines)
  if(line MATCHES "^([0-9]+)(.*)$")
    math(EXPR frame "${CMAKE_MATCH_1} + ${HOLD}")
    string(APPEND held "${frame}${CMAKE_MATCH_2}\n")
    set(last ${frame})
  else()
    string(APPEND held "${line}\n")
  endif()
endforeach()
file(WRITE "${OUT}/held.txt" "${held}")
string(CONCAT re_line "race: countdown: presented frame ([0-9]+) \\(the input script's numbering\\), "
       "frame counter (-?[0-9]+), seeds game 0x[0-9a-f]+, computer drivers 0x[0-9a-f]+, effects 0x[0-9a-f]+")
foreach(run plain held)
  set(script "${SCRIPT}")
  if(run STREQUAL "held")
    set(script "${OUT}/held.txt")
  endif()
  math(EXPR frames "${last} + 100")
  execute_process(COMMAND "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/${run}/save" --headless --virtual-time
                          --frames ${frames} --input "${script}"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  file(WRITE "${OUT}/${run}/out.txt" "${out}")
  file(WRITE "${OUT}/${run}/err.txt" "${err}")
  if(NOT rc EQUAL 0 OR err MATCHES "not decompiled yet|PANIC")
    message(FATAL_ERROR "countdown line (${run}): the run failed (exit ${rc}):\n${err}")
  endif()
  if(NOT out MATCHES "race: state SMD_GAME_RACE_START \\(was [^)]*\\)[^\n]*\n${re_line}[\r\n]")
    message(FATAL_ERROR "countdown line (${run}): no countdown line right after the countdown's race state "
                        "line:\n${out}")
  endif()
  set(frame_${run} "${CMAKE_MATCH_1}")
  set(counter_${run} "${CMAKE_MATCH_2}")
  string(REGEX MATCH "${re_line}" line_${run} "${out}")
  file(GLOB logs "${OUT}/${run}/save/logs/ProjectZero-*.log")
  list(LENGTH logs n)
  if(NOT n EQUAL 1)
    message(FATAL_ERROR "countdown line (${run}): ${n} session logs in ${OUT}/${run}/save/logs, expected 1")
  endif()
  file(READ "${logs}" log)
  string(FIND "${log}" " ${frame_${run}} | ${line_${run}}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "countdown line (${run}): the session log has no line \"${line_${run}}\" at frame "
                        "${frame_${run}}")
  endif()
  message("countdown line (${run}): ${line_${run}}")
endforeach()
math(EXPR want "${frame_plain} + ${HOLD}")
if(NOT frame_held EQUAL want OR NOT counter_held EQUAL counter_plain)
  message(FATAL_ERROR "countdown line: with the start-up logo held ${HOLD} retraces the countdown came at presented "
                      "frame ${frame_held}, frame counter ${counter_held}; expected frame ${want} (${frame_plain} + "
                      "${HOLD}) and the frame counter ${counter_plain} of the run without the hold")
endif()
message("countdown line: ok (presented frame ${frame_plain} / ${frame_held} with the logo held ${HOLD} retraces, frame "
        "counter ${counter_plain} in both)")
