# Runs a scripted native session of the game (ctest; see tests/CMakeLists.txt):
#   cmake -DEXE=<fzgx> -DSCRIPT=<input script> -DFRAMES=<n> -DOUT=<fresh folder>
#         [-DEXPECT_FILE=<glob below OUT/save>] [-DDUMP_EVERY=<n> [-DDUMP_FROM=<frame>]]
#         [-DEXPECT_FRAME_SIZE=<width>x<height>] [-DMOVIE_SYNC=ON] [-DEXPECT_REPORT=ON | -DEXPECT_NO_REPORT=ON]
#         [-DRENDERER=opengl]
#         [-DEDGE=<edge smoothing: msaa4, ssaa4, ...> (the script must have an "!expect-edge" line)]
#         [-DARGS=<more program arguments, a list: e.g. --post-smoothing;fxaa>] [-DREAL_TIME=ON]
#         [-DPOST_CHECK=<python file> [-DPOST_CHECK_ARGS=<list>] [-DPYTHON=<python>]]
#         -P run_scenario.cmake
# The run's memory cards and settings go to OUT/save, its last frame to OUT/dump (PNG) and the mixed audio output
# to OUT/audio.wav, so that two runs can be compared (compare_runs.cmake: virtual time makes them identical). The run's
# standard output and standard error are kept in OUT/out.txt and OUT/err.txt right after the run, also when a check
# fails (0.7.0: to look at a failed long run; POST_CHECK reads out.txt).
# Needs FZGX_DATA=<extracted data folder> (skipped without). Fails on a non-zero exit (crash, OSPanic, a function
# that is not decompiled yet, a graphics API that cannot start), on a fallback to the other graphics API, when
# EXPECT_FILE does not exist after the run and when the last frame is not EXPECT_FRAME_SIZE pixels (16:9 frames of the
# game's wide screen mode are widened, docs/RENDERER.md "Display aspect").
# MOVIE_SYNC: the audio goes through the null device (--null-audio: a sound card's output latency) and the movies' A/V
# sync log (--movie-sync OUT/movie_sync.csv, docs/AUDIO.md "Checking movie A/V sync") must show at least one movie,
# each with the right frame on the screen at 99 % of the presents or more, a mean offset within half a frame and a
# drift under 1 ms per minute.
# EXPECT_REPORT: the script made one problem report ("!report", docs/DIAGNOSTICS.md): OUT/save/reports/report-*/ must
# hold the screenshot, at least 55 pictures of the last 30 s, about 30 s of sound, the input script with the script's
# own lines, the state summary of a race, the session log, the settings and the memory card folder; the session log
# in OUT/save/logs must say that the report was saved. The run gets --problem-reports (1.0.1: off without it).
# EXPECT_NO_REPORT (1.0.1): the same script without --problem-reports: its "!report" must make no report (no
# OUT/save/reports/report-*) and the program's output must say that problem reports are off.
# Lines "# expect: TEXT" of the input script: TEXT must appear in the run's standard output (development commands such
# as "!progress=LABEL" and "!music" print the state a scenario checks, src/app/dev_commands.c; the session log prints
# every race start, race state, finish and retirement, docs/DIAGNOSTICS.md). A script that ends with "!end"
# (src/app/input_script.h) stops there and prints "script: end": "# expect: script: end" checks that it ran to its
# end, i.e. that every game event its "!wait-..." lines waited for happened in time (FRAMES is then only the limit).
# REAL_TIME: the run in real time (the PC's clock) instead of virtual time (--virtual-time, deterministic): for checks
# of what depends on the PC's clock (0.4.0: tests/cmake/v040_game.cmake); such runs are not deterministic.
# EDGE: the run with --edge-smoothing EDGE; its script must check that the renderer runs it: an "!expect-edge" line
# (src/app/main.cpp) prints "edge smoothing in use: MODE", which must be EDGE ("!expect-edge=MODE" lines check a mode
# themselves: a run whose renderer runs another one ends with exit code 1).
# POST_CHECK (0.7.0): after every other check, `<PYTHON> -I <POST_CHECK> [POST_CHECK_ARGS...] OUT/out.txt` runs in OUT
# (e.g. tests/scenarios/check_rewards.py: the Grand Prix rewards against the rules); its output is shown and kept in
# OUT/post_check.txt, and its exit code must be 0. PYTHON defaults to python3 / python on the PATH. POST_CHECK_ARGS
# is a list: in add_test, put $<SEMICOLON> between its words (as for ARGS, e.g. "-DPOST_CHECK_ARGS=check$<SEMICOLON>
# --class$<SEMICOLON>master"). A POST_CHECK program prints each difference it finds on a line of its own with the word
# DIFF (check_rewards.py: "check_rewards: DIFF ...").
#
# Known problems (0.7.0, docs/PROBLEMS.md "Markers"): a problem of the game that a test found stays in that test, which
# passes while the problem is exactly as recorded and FAILS when it changes. Lines of the input script:
#   "# known-problem: P-NNN expect: TEXT", "# known-problem: P-NNN expect-regex: REGEX": the right behaviour that is
#     missing now (what "# expect: TEXT" / "# expect-regex: REGEX" would check). It must still be missing ("known
#     problem P-NNN still there"); when it appears, the test fails with "P-NNN looks fixed: make it an expect line and
#     close the entry".
#   "# known-problem: P-NNN shows: REGEX": the signature of the wrong behaviour as the run shows it now (a CMake regular
#     expression, matched against the standard output, the standard error and the POST_CHECK's output). It must
#     match, or the test fails (the wrong output changed: look again). A problem with an "expect" or "expect-regex"
#     marker needs a "shows" marker too (so that a changed wrong value fails as well).
#   A run that fails (non-zero exit, PANIC, a function not decompiled yet) passes only when a "shows" signature matches
#     its standard error (where the fatal line, the panic and a crash report's lines go); the checks that need the
#     whole run (EDGE, EXPECT_FILE, expect, expect-regex, expect-same, EXPECT_FRAME_SIZE, MOVIE_SYNC, EXPECT_REPORT,
#     POST_CHECK) are then reported "not checked (the run ended by P-NNN)". A POST_CHECK that fails passes only when
#     every DIFF line of its output is matched by a "shows" signature (a second, new difference fails the test), or,
#     when its output has no DIFF line, when a "shows" signature matches its output.
#   Every other check stays as strict as without markers, so a second, new problem still fails the test. The test gets
#   the label known_problem (tests/CMakeLists.txt). P-000 is the self-tests' made-up problem (never an entry).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
# The known-problem markers, read and checked before the run (a malformed or unpaired marker fails at once).
file(STRINGS "${SCRIPT}" kp_lines REGEX "^# known-problem:")
set(kp_ids "")     # every problem the markers name
set(kp_n_expect 0) # kp_expect_<i>_id / _kind / _text
set(kp_n_shows 0)  # kp_shows_<i>_id / _re
foreach(kp_line IN LISTS kp_lines)
  if(NOT kp_line MATCHES "^# known-problem: (P-[0-9][0-9][0-9]) (expect|expect-regex|shows): (.+)$")
    message(FATAL_ERROR "scenario ${SCRIPT}: a known-problem marker is not "
                        "\"# known-problem: P-NNN expect|expect-regex|shows: TEXT\": ${kp_line}")
  endif()
  set(kp_id "${CMAKE_MATCH_1}")
  set(kp_kind "${CMAKE_MATCH_2}")
  set(kp_text "${CMAKE_MATCH_3}")
  if(NOT kp_id IN_LIST kp_ids)
    list(APPEND kp_ids "${kp_id}")
  endif()
  if(NOT kp_kind STREQUAL "expect" AND kp_text MATCHES "\\(\\.\\|")
    message(FATAL_ERROR "scenario ${SCRIPT}: \"(.|\" in a known-problem pattern (use .* : \".\" matches line ends): "
                        "${kp_text}")
  endif()
  if(kp_kind STREQUAL "shows")
    set(kp_shows_${kp_n_shows}_id "${kp_id}")
    set(kp_shows_${kp_n_shows}_re "${kp_text}")
    math(EXPR kp_n_shows "${kp_n_shows} + 1")
  else()
    set(kp_expect_${kp_n_expect}_id "${kp_id}")
    set(kp_expect_${kp_n_expect}_kind "${kp_kind}")
    set(kp_expect_${kp_n_expect}_text "${kp_text}")
    math(EXPR kp_n_expect "${kp_n_expect} + 1")
  endif()
endforeach()
set(kp_i 0)
while(kp_i LESS kp_n_expect)  # the pairing: a problem with an "expect" marker has a "shows" marker too
  set(kp_paired FALSE)
  set(kp_j 0)
  while(kp_j LESS kp_n_shows)
    if("${kp_shows_${kp_j}_id}" STREQUAL "${kp_expect_${kp_i}_id}")
      set(kp_paired TRUE)
    endif()
    math(EXPR kp_j "${kp_j} + 1")
  endwhile()
  if(NOT kp_paired)
    message(FATAL_ERROR "scenario ${SCRIPT}: known problem ${kp_expect_${kp_i}_id} has an "
                        "\"${kp_expect_${kp_i}_kind}:\" marker but no \"shows:\" signature of the wrong output it "
                        "gives now (both are needed, docs/PROBLEMS.md \"Markers\")")
  endif()
  math(EXPR kp_i "${kp_i} + 1")
endwhile()
# The problems whose "shows" signature matches `text` (in `out_var`, "" if none).
function(scenario_known_shows text out_var)
  set(ids "")
  set(j 0)
  while(j LESS kp_n_shows)
    if("${text}" MATCHES "${kp_shows_${j}_re}" AND NOT "${kp_shows_${j}_id}" IN_LIST ids)
      list(APPEND ids "${kp_shows_${j}_id}")
    endif()
    math(EXPR j "${j} + 1")
  endwhile()
  set(${out_var} "${ids}" PARENT_SCOPE)
endfunction()
# The lines of a POST_CHECK's output `text` that name a difference (the word DIFF) and that no "shows" signature
# matches, one per line, in `out_var` ("" if none); `count_var`: how many DIFF lines the output has.
function(scenario_unmatched_diffs text out_var count_var)
  set(unmatched "")
  set(count 0)
  set(rest "${text}")
  while(NOT rest STREQUAL "")
    string(FIND "${rest}" "\n" nl)
    if(nl EQUAL -1)
      set(line "${rest}")
      set(rest "")
    else()
      string(SUBSTRING "${rest}" 0 ${nl} line)
      math(EXPR nl "${nl} + 1")
      string(SUBSTRING "${rest}" ${nl} -1 rest)
    endif()
    string(REGEX REPLACE "\r$" "" line "${line}")
    if("${line}" MATCHES "(^|[^A-Za-z])DIFF([^A-Za-z]|$)")
      math(EXPR count "${count} + 1")
      set(matched FALSE)
      set(j 0)
      while(j LESS kp_n_shows)
        if("${line}" MATCHES "${kp_shows_${j}_re}")
          set(matched TRUE)
        endif()
        math(EXPR j "${j} + 1")
      endwhile()
      if(NOT matched)
        string(APPEND unmatched "${line}\n")
      endif()
    endif()
  endwhile()
  set(${out_var} "${unmatched}" PARENT_SCOPE)
  set(${count_var} ${count} PARENT_SCOPE)
endfunction()

file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
math(EXPR dump_every "${FRAMES} + 1")  # only the last frame
set(dump_from "")
if(DEFINED DUMP_EVERY)  # optional -DDUMP_EVERY=<n> [-DDUMP_FROM=<frame>]: more frames
  set(dump_every ${DUMP_EVERY})
  if(DEFINED DUMP_FROM)
    set(dump_from --dump-from ${DUMP_FROM})
  endif()
endif()
set(renderer "")
if(DEFINED RENDERER)  # optional -DRENDERER=opengl: the run with that graphics API (fzgx --renderer)
  set(renderer --renderer ${RENDERER})
endif()
set(edge "")
if(DEFINED EDGE)  # optional -DEDGE=<mode>: the run with that edge smoothing (fzgx --edge-smoothing, docs/RENDERER.md)
  set(edge --edge-smoothing ${EDGE})
endif()
set(args "")
if(DEFINED ARGS)  # optional -DARGS=<list>: more program arguments (e.g. --post-smoothing fxaa)
  set(args ${ARGS})
endif()
if(EXPECT_REPORT)
  list(APPEND args --problem-reports)
endif()
set(time --virtual-time)
if(REAL_TIME)  # optional -DREAL_TIME=ON: the PC's clock (not deterministic)
  set(time "")
endif()
set(movie_sync "")
if(MOVIE_SYNC)
  set(movie_sync --null-audio --movie-sync "${OUT}/movie_sync.csv")
endif()
execute_process(
  COMMAND "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save" --headless ${time} --frames ${FRAMES}
          --input "${SCRIPT}" --dump "${OUT}/dump" --dump-every ${dump_every} ${dump_from} --audio-out "${OUT}/audio.wav"
          ${movie_sync} ${renderer} ${edge} ${args}
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
file(WRITE "${OUT}/out.txt" "${out}")
file(WRITE "${OUT}/err.txt" "${err}")
set(ended_by "")  # the known problems that ended the run (a "shows" signature on standard error)
if(NOT rc EQUAL 0 OR err MATCHES "not decompiled yet|PANIC")
  scenario_known_shows("${err}" ended_by)
  if(NOT ended_by)
    set(kp_hint "")
    if(kp_n_shows GREATER 0)
      set(kp_hint " (no \"# known-problem: ... shows:\" signature of the script matches its standard error)")
    endif()
    message(FATAL_ERROR "scenario ${SCRIPT} failed (exit ${rc})${kp_hint}:\n${err}")
  endif()
  string(REPLACE ";" ", " ended_text "${ended_by}")
  message("scenario ${SCRIPT}: the run ended with exit ${rc}: known problem ${ended_text} (its \"shows:\" signature "
          "matches the standard error)")
endif()
# The program's output reached this test (0.9.0): every run prints its "command line:" line on standard output at its
# start (src/app/diag.cpp). Without it every "# expect-not:" line and every known problem's signature below would pass
# on output that never arrived (a window program without its standard handles prints into nothing: src/app/console.h).
# After the exit code's check, so that a failed run keeps its own message (scenario_output_sentinel_selftest).
if(NOT out MATCHES "(^|\n)command line: ")
  message(FATAL_ERROR "scenario ${SCRIPT}: the program's output did not reach the test (no \"command line:\" line on "
                      "its standard output)")
endif()
# A check that needs the whole run, after a run ended by a known problem.
function(scenario_not_checked what)
  string(REPLACE ";" ", " ids "${ended_by}")
  message("scenario ${SCRIPT}: not checked (the run ended by ${ids}): ${what}")
endfunction()
# A test runs on the graphics API it asks for (Vulkan, or RENDERER), never on the other one after a fallback
# (docs/SETTINGS.md "Graphics API": headless runs do not fall back; this guards against it coming back).
if("${out}${err}" MATCHES "is tried for this run")
  message(FATAL_ERROR "scenario ${SCRIPT}: the run fell back to the other graphics API:\n${out}\n${err}")
endif()
if(DEFINED EDGE AND ended_by)
  scenario_not_checked("the edge smoothing in use")
elseif(DEFINED EDGE AND NOT out MATCHES "edge smoothing in use: ${EDGE}[\r\n]")
  string(REGEX MATCHALL "edge smoothing in use: [^\r\n]*" in_use "${out}")
  message(FATAL_ERROR "scenario ${SCRIPT}: --edge-smoothing ${EDGE} is not what the renderer ran "
                      "(the script's \"!expect-edge\" lines printed: ${in_use})")
endif()
if(DEFINED EXPECT_FILE AND ended_by)
  scenario_not_checked("EXPECT_FILE ${EXPECT_FILE}")
elseif(DEFINED EXPECT_FILE)
  file(GLOB found "${OUT}/save/${EXPECT_FILE}")
  if(NOT found)
    message(FATAL_ERROR "scenario ${SCRIPT}: no ${EXPECT_FILE} in ${OUT}/save after the run")
  endif()
endif()
file(STRINGS "${SCRIPT}" expects REGEX "^# expect: ")
foreach(line IN LISTS expects)
  string(SUBSTRING "${line}" 10 -1 needle)
  if(ended_by)
    scenario_not_checked("expect: ${needle}")
    continue()
  endif()
  string(FIND "${out}" "${needle}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "scenario ${SCRIPT}: expected output missing: ${needle}")
  endif()
endforeach()
# Lines "# expect-not: TEXT": TEXT must not appear in the run's standard output (e.g. "race: P1 out of the race" in a
# scenario whose machine must stay in the race). Checked also in a run ended by a known problem (what it printed).
file(STRINGS "${SCRIPT}" rejects REGEX "^# expect-not: ")
foreach(line IN LISTS rejects)
  string(SUBSTRING "${line}" 14 -1 needle)
  string(FIND "${out}" "${needle}" at)
  if(NOT at EQUAL -1)
    message(FATAL_ERROR "scenario ${SCRIPT}: unexpected output: ${needle}")
  endif()
endforeach()
# Lines "# expect-regex: REGEX" (CMake regular expression, matched against the whole standard output; [0-9] ranges let
# a scenario check values that small changes of the physics may move, e.g. "speed 1[0-9][0-9][0-9]\." for 1000-1999).
# In CMake's regular expressions "." also matches the line ends: "A.*B" is B anywhere after A. Never an alternative
# that matches a line end twice, such as "(.|[\r\n])*": the backtracking engine tries both for every line end and
# takes exponentially long (versus_3p_live's checks ran for more than 10 minutes, until ctest's time limit).
file(STRINGS "${SCRIPT}" expect_regexes REGEX "^# expect-regex: ")
foreach(line IN LISTS expect_regexes)
  string(SUBSTRING "${line}" 16 -1 re)
  if(re MATCHES "\\(\\.\\|")
    message(FATAL_ERROR "scenario ${SCRIPT}: \"(.|\" in an expected pattern (use .* : \".\" matches line ends): ${re}")
  endif()
  if(ended_by)
    scenario_not_checked("expect-regex: ${re}")
    continue()
  endif()
  if(NOT out MATCHES "${re}")
    message(FATAL_ERROR "scenario ${SCRIPT}: no output matches the expected pattern: ${re}")
  endif()
endforeach()
# Lines "# expect-same: REGEX_A ;; REGEX_B": two values of the standard output must be equal, e.g. the session log's
# finish time and the time the game stored for the record (0.5.0: time_attack_ghost.txt), without writing the value
# into the script. Each regular expression has one group "( )"; the last match of each in the output is taken, and
# the two groups must have matched the same text. In these two expressions "\n" stands for a line end (the scenario
# runner puts one in), so "[^\n]*" is "anything up to the end of the line"; "." also matches line ends (see above).
function(scenario_last_group text re out_value)  # the group of the last match of `re` in `text` ("" if none)
  set(rest "${text}")
  set(value "")
  while(TRUE)
    string(REGEX MATCH "${re}" match "${rest}")
    if("${match}" STREQUAL "")
      break()
    endif()
    set(value "${CMAKE_MATCH_1}")
    if("${value}" STREQUAL "")
      message(FATAL_ERROR "scenario ${SCRIPT}: \"# expect-same:\" needs one group \"( )\" that matches a value: ${re}")
    endif()
    string(FIND "${rest}" "${match}" at)  # (where the match begins: the same text matches wherever it stands)
    string(LENGTH "${match}" match_length)
    math(EXPR after "${at} + ${match_length}")
    string(SUBSTRING "${rest}" ${after} -1 rest)
  endwhile()
  set(${out_value} "${value}" PARENT_SCOPE)
endfunction()
file(STRINGS "${SCRIPT}" expect_sames REGEX "^# expect-same: ")
foreach(line IN LISTS expect_sames)
  string(SUBSTRING "${line}" 15 -1 pair)
  if(ended_by)
    scenario_not_checked("expect-same: ${pair}")
    continue()
  endif()
  string(FIND "${pair}" ";;" split)
  if(split EQUAL -1)
    message(FATAL_ERROR "scenario ${SCRIPT}: \"# expect-same:\" needs two patterns separated by \";;\": ${pair}")
  endif()
  string(SUBSTRING "${pair}" 0 ${split} re_a)
  math(EXPR split "${split} + 2")
  string(SUBSTRING "${pair}" ${split} -1 re_b)
  string(STRIP "${re_a}" re_a)
  string(STRIP "${re_b}" re_b)
  string(REPLACE "\\n" "\n" re_a "${re_a}")
  string(REPLACE "\\n" "\n" re_b "${re_b}")
  scenario_last_group("${out}" "${re_a}" value_a)
  scenario_last_group("${out}" "${re_b}" value_b)
  if("${value_a}" STREQUAL "" OR "${value_b}" STREQUAL "")
    message(FATAL_ERROR "scenario ${SCRIPT}: no output matches the pattern of \"# expect-same:\" (first: "
                        "\"${value_a}\", second: \"${value_b}\"): ${pair}")
  endif()
  if(NOT "${value_a}" STREQUAL "${value_b}")
    message(FATAL_ERROR "scenario ${SCRIPT}: \"# expect-same:\" values differ: \"${value_a}\" and \"${value_b}\" (${pair})")
  endif()
  message("scenario ${SCRIPT}: same value \"${value_a}\" (${pair})")
endforeach()
if(DEFINED EXPECT_FRAME_SIZE AND ended_by)
  scenario_not_checked("EXPECT_FRAME_SIZE ${EXPECT_FRAME_SIZE}")
elseif(DEFINED EXPECT_FRAME_SIZE)  # width and height of the last frame (PNG IHDR, big-endian words at byte 16)
  file(GLOB frames "${OUT}/dump/frame_*.png")
  list(SORT frames)
  list(GET frames -1 last)
  file(READ "${last}" ihdr OFFSET 16 LIMIT 8 HEX)
  string(SUBSTRING "${ihdr}" 0 8 wx)
  string(SUBSTRING "${ihdr}" 8 8 hx)
  math(EXPR w "0x${wx}")
  math(EXPR h "0x${hx}")
  if(NOT "${w}x${h}" STREQUAL "${EXPECT_FRAME_SIZE}")
    message(FATAL_ERROR "scenario ${SCRIPT}: the last frame is ${w}x${h}, not ${EXPECT_FRAME_SIZE}")
  endif()
endif()
if(MOVIE_SYNC AND ended_by)
  scenario_not_checked("MOVIE_SYNC")
elseif(MOVIE_SYNC)
  # the summary lines "# Sofdec sync <movie> (...): ... offset mean M ms ..., right frame R %, drift D ms/min"
  file(STRINGS "${OUT}/movie_sync.csv" summaries REGEX "^# Sofdec sync")
  if(NOT summaries)
    message(FATAL_ERROR "scenario ${SCRIPT}: no movie in the A/V sync log")
  endif()
  foreach(line IN LISTS summaries)
    string(REGEX MATCH "offset mean (-?[0-9.]+) ms" _ "${line}")
    set(mean "${CMAKE_MATCH_1}")
    string(REGEX MATCH "right frame ([0-9.]+) %" _ "${line}")
    set(right "${CMAKE_MATCH_1}")
    string(REGEX MATCH "drift (-?[0-9.]+) ms/min" _ "${line}")
    set(drift "${CMAKE_MATCH_1}")
    if("${mean}" STREQUAL "" OR "${right}" STREQUAL "" OR "${drift}" STREQUAL "" OR right LESS 99 OR mean LESS -17
       OR mean GREATER 17 OR drift LESS -1 OR drift GREATER 1)
      message(FATAL_ERROR "scenario ${SCRIPT}: movie out of sync:\n${line}")
    endif()
    message("${line}")
  endforeach()
endif()
if(EXPECT_NO_REPORT)
  file(GLOB reports LIST_DIRECTORIES true "${OUT}/save/reports/report-*")
  if(reports OR NOT out MATCHES "report: problem report asked for \\(!report\\), but problem reports are off")
    message(FATAL_ERROR "scenario ${SCRIPT}: without --problem-reports, \"!report\" made a report or said nothing: ${reports}")
  endif()
endif()
if(EXPECT_REPORT AND ended_by)
  scenario_not_checked("EXPECT_REPORT")
elseif(EXPECT_REPORT)
  file(GLOB reports LIST_DIRECTORIES true "${OUT}/save/reports/report-*")
  list(LENGTH reports n)
  if(NOT n EQUAL 1)
    message(FATAL_ERROR "scenario ${SCRIPT}: ${n} problem reports in ${OUT}/save/reports, expected 1")
  endif()
  list(GET reports 0 report)
  foreach(f IN ITEMS screenshot.png audio.wav input.txt state.txt session.log settings/input.ini)
    if(NOT EXISTS "${report}/${f}")
      message(FATAL_ERROR "scenario ${SCRIPT}: the problem report has no ${f}")
    endif()
  endforeach()
  file(GLOB pictures "${report}/frames/frame_*.png")
  list(LENGTH pictures n)
  file(SIZE "${report}/audio.wav" wav)
  file(GLOB cards "${report}/save/card_a/*.gci")
  if(n LESS 55 OR wav LESS 5000000 OR NOT cards)
    message(FATAL_ERROR "scenario ${SCRIPT}: the problem report has ${n} pictures, ${wav} bytes of sound, cards: ${cards}")
  endif()
  file(READ "${report}/state.txt" state)
  file(READ "${report}/input.txt" input)
  # (0.8.0) the analog trigger's travel read from the script's "trig" word, injected and written back
  if(NOT state MATCHES "race: .*Lateral Shift" OR NOT state MATCHES "\n  P1 " OR NOT input MATCHES "\n5200 A stick 40 0\n"
     OR NOT input MATCHES "\n5260 A trig 0 120\n")
    message(FATAL_ERROR "scenario ${SCRIPT}: unexpected state summary or input script:\n${state}\n${input}")
  endif()
  file(GLOB logs "${OUT}/save/logs/ProjectZero-*.log")
  list(GET logs 0 log)
  file(READ "${log}" text)
  if(NOT text MATCHES "report: saved")
    message(FATAL_ERROR "scenario ${SCRIPT}: the session log ${log} does not say that the report was saved")
  endif()
endif()
# The known problems' "expect" markers: the right behaviour must still be missing.
set(kp_i 0)
while(kp_i LESS kp_n_expect)
  set(kp_id "${kp_expect_${kp_i}_id}")
  set(kp_text "${kp_expect_${kp_i}_text}")
  set(kp_there FALSE)
  if("${kp_expect_${kp_i}_kind}" STREQUAL "expect")
    string(FIND "${out}" "${kp_text}" at)
    if(NOT at EQUAL -1)
      set(kp_there TRUE)
    endif()
  elseif(out MATCHES "${kp_text}")
    set(kp_there TRUE)
  endif()
  if(kp_there)
    message(FATAL_ERROR "scenario ${SCRIPT}: ${kp_id} looks fixed: make it an expect line and close the entry "
                        "(docs/PROBLEMS.md): the output now has \"${kp_expect_${kp_i}_kind}: ${kp_text}\"")
  endif()
  math(EXPR kp_i "${kp_i} + 1")
endwhile()
# POST_CHECK: a check of the output by a Python program (after every other check).
set(post_text "")
if(DEFINED POST_CHECK AND ended_by)
  scenario_not_checked("POST_CHECK ${POST_CHECK}")
elseif(DEFINED POST_CHECK)
  if(NOT DEFINED PYTHON)
    find_program(PYTHON NAMES python3 python)
  endif()
  if(NOT PYTHON)
    message(FATAL_ERROR "scenario ${SCRIPT}: POST_CHECK ${POST_CHECK} needs Python (-DPYTHON=<python>)")
  endif()
  execute_process(COMMAND "${PYTHON}" -I "${POST_CHECK}" ${POST_CHECK_ARGS} "${OUT}/out.txt"
                  WORKING_DIRECTORY "${OUT}" RESULT_VARIABLE post_rc OUTPUT_VARIABLE post_text ERROR_VARIABLE post_text)
  file(WRITE "${OUT}/post_check.txt" "${post_text}")
  message("scenario ${SCRIPT}: POST_CHECK ${POST_CHECK} (exit ${post_rc}):\n${post_text}")
  if(NOT post_rc EQUAL 0)
    scenario_known_shows("${post_text}" post_known)
    if(NOT post_known)
      message(FATAL_ERROR "scenario ${SCRIPT}: POST_CHECK ${POST_CHECK} failed (exit ${post_rc}); no "
                          "\"# known-problem: ... shows:\" signature of the script matches its output")
    endif()
    # every difference it names must be a recorded one: a second, new DIFF line fails the test
    scenario_unmatched_diffs("${post_text}" post_unmatched post_n_diffs)
    if(NOT post_unmatched STREQUAL "")
      message(FATAL_ERROR "scenario ${SCRIPT}: POST_CHECK ${POST_CHECK} failed (exit ${post_rc}) with a difference "
                          "that no \"# known-problem: ... shows:\" signature of the script matches (${post_n_diffs} "
                          "DIFF lines; a new problem, or a recorded one that changed):\n${post_unmatched}")
    endif()
    string(REPLACE ";" ", " post_known_text "${post_known}")
    message("scenario ${SCRIPT}: POST_CHECK failed as known problem ${post_known_text} shows")
  endif()
endif()
# The known problems' "shows" signatures: each must still match (the wrong output as recorded).
set(kp_all "${out}\n${err}\n${post_text}")
set(kp_j 0)
while(kp_j LESS kp_n_shows)
  if(NOT "${kp_all}" MATCHES "${kp_shows_${kp_j}_re}")
    message(FATAL_ERROR "scenario ${SCRIPT}: known problem ${kp_shows_${kp_j}_id}: its signature is gone (shows: "
                        "${kp_shows_${kp_j}_re}): the wrong output changed or the problem is fixed - look at the run "
                        "(${OUT}/out.txt, err.txt) and update the markers and docs/PROBLEMS.md")
  endif()
  math(EXPR kp_j "${kp_j} + 1")
endwhile()
foreach(kp_id IN LISTS kp_ids)
  message("scenario ${SCRIPT}: known problem ${kp_id} still there")
endforeach()
if(kp_ids)
  string(REPLACE ";" ", " kp_text "${kp_ids}")
  message("scenario ${SCRIPT}: ok (with the known problems ${kp_text})")
else()
  message("scenario ${SCRIPT}: ok")
endif()
