# The in-game menu (docs/SETTINGS.md "Tests"; ctest app_ingame_menu):
#   cmake -DEXE=<fzgx> -DPYTHON=<python> -DSRC=<repository> -DOUT=<fresh folder> -P check_ingame_menu.cmake
# Plays tests/app/ingame_menu_race.txt (a time attack race, the computer driving) three times, headless in virtual
# time, each with --state-log, --audio-out and frame dumps before the menu (frame 4300) and at the end (5000):
#   base:  as it is;
#   scale: "!menu=menu_scale.txt" at frame 4400: the menu opens over the paused race, draws every page, sets the internal
#          resolution to 3x and closes. The game state of every race frame (tools/test/state_log.py compare: field by
#          field) and the sound (byte for byte) must be identical to the base run's (the game was paused: nothing of it
#          ran), the picture before the menu as big as the base run's and the last one 1.5 times as big (2x -> 3x);
#   remap: "!menu=menu_remap.txt" at frame 4400 gives controller 1's A the key J; then the computer stops driving,
#          controller 1 goes back to the host's keyboard ("!host=1", a test keyboard: "!keys=J") and the game must
#          read A ("!pad"); the old key X must no longer press it. The same menu also sets the edge smoothing to
#          supersampling 4x and the post-process smoothing to SMAA (docs/RENDERER.md "Anti-aliasing"): the Vulkan
#          worker makes their pipelines while the game is paused, the menu waits for them before the game goes on, and
#          the race goes on with both - the game thread makes no pipeline of its own after the menu.
# Every run starts with FZGX_PIPELINES=wait (the worker makes the pipelines of the start before the first frame; the
# race needs no other: ctest render_pipelines_prebuilt) and --perf, so that "[perf] pipelines created 0" at the end
# means that the game thread made none after the menu's change either.
# A fourth run, "wait" (tests/app/menu_wait.txt, the boot in a window that is never shown), makes the worker slow
# (FZGX_PIPELINE_DELAY_MS=40: about a second for a mode's pipelines, as with a cold driver shader cache) and sets
# supersampling 4x and SMAA in the menu: closing it must wait for the worker, drawing "Preparing graphics..." over the
# menu, and the game thread must still make no pipeline.
# (0.9.1) Every setting the menu changed is one line in the output (the session log) when it closes, "menu: setting
# changed: <file> [section] key: old -> new": scale: internal_scale 2 -> 3; remap: edge_smoothing off -> ssaa4,
# post_smoothing off -> smaa and input.ini's a.key X -> J; wait: the two smoothing lines; base (no menu): none.
# Needs FZGX_DATA=<extracted data folder> (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("menu test skipped: FZGX_DATA not set")
  return()
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
file(COPY "${SRC}/tests/app/menu_scale.txt" "${SRC}/tests/app/menu_remap.txt" "${SRC}/tests/app/menu_wait.txt"
          "${SRC}/tests/app/menu_wait_menu.txt" DESTINATION "${OUT}")
file(READ "${SRC}/tests/app/ingame_menu_race.txt" base)
set(scale "${base}")
string(REPLACE "# MENU-1" "!menu=menu_scale.txt" scale "${scale}")
set(remap "${base}")
string(REPLACE "# MENU-1" "!autopilot-off !menu=menu_remap.txt" remap "${remap}")
string(REPLACE "# MENU-2" "!host=1 !keys=J" remap "${remap}")
string(REPLACE "# MENU-4" "!keys=X" remap "${remap}")
set(ENV{FZGX_PIPELINES} wait)
unset(ENV{FZGX_PIPELINE_KEYS_OUT})
foreach(run IN ITEMS base scale remap)
  file(WRITE "${OUT}/${run}.txt" "${${run}}")
  execute_process(
    COMMAND "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save_${run}" --headless --virtual-time --frames 5100
            --input "${OUT}/${run}.txt" --dump "${OUT}/dump_${run}" --dump-from 4300 --dump-every 4300
            --state-log "${OUT}/${run}.fzst" --audio-out "${OUT}/${run}.wav" --perf
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  file(WRITE "${OUT}/${run}.log" "${out}")
  if(NOT rc EQUAL 0 OR out MATCHES "not decompiled yet|PANIC|FAILED")
    message(FATAL_ERROR "the ${run} run failed (exit ${rc}):\n${out}")
  endif()
  if(NOT out MATCHES "script: end")
    message(FATAL_ERROR "the ${run} run did not reach the script's end:\n${out}")
  endif()
  string(FIND "${out}" "menu: open (the game is paused)" opened)
  string(FIND "${out}" "menu: closed (back to the game)" closed)
  if(NOT run STREQUAL "base" AND (opened EQUAL -1 OR closed LESS opened))
    message(FATAL_ERROR "the ${run} run did not open and close the in-game menu:\n${out}")
  endif()
  set(out_${run} "${out}")
endforeach()

# (0.9.1) a run's "menu: setting changed" lines: exactly the expected ones (ARGN, in this order), printed while the menu
# closes (after its opening, before "menu: closed (...)")
function(check_setting_lines run text)
  string(REGEX MATCHALL "menu: setting changed: [^\r\n]*" lines "${text}")
  if(NOT "${lines}" STREQUAL "${ARGN}")
    message(FATAL_ERROR "the ${run} run's setting lines are \"${lines}\", expected \"${ARGN}\":\n${text}")
  endif()
  if(lines)
    string(FIND "${text}" "menu: setting changed: " at)
    string(FIND "${text}" "menu: open (the game is paused)" opened)
    string(FIND "${text}" "menu: closed (" closed)
    if(opened EQUAL -1 OR at LESS opened OR closed LESS at)
      message(FATAL_ERROR "the ${run} run's setting lines are not inside the menu's visit:\n${text}")
    endif()
  endif()
endfunction()
check_setting_lines(base "${out_base}")
check_setting_lines(scale "${out_scale}" "menu: setting changed: settings.ini [graphics] internal_scale: 2 -> 3")
check_setting_lines(remap "${out_remap}" "menu: setting changed: settings.ini [graphics] edge_smoothing: off -> ssaa4"
                    "menu: setting changed: settings.ini [graphics] post_smoothing: off -> smaa"
                    "menu: setting changed: input.ini [port1] a.key: X -> J")

# a picture's size (PNG header)
function(png_size file var)
  if(NOT EXISTS "${file}")
    message(FATAL_ERROR "no frame ${file}")
  endif()
  file(READ "${file}" header OFFSET 16 LIMIT 8 HEX)
  string(SUBSTRING "${header}" 0 8 w_hex)
  string(SUBSTRING "${header}" 8 8 h_hex)
  math(EXPR w "0x${w_hex}")
  math(EXPR h "0x${h_hex}")
  set(${var} "${w};${h}" PARENT_SCOPE)
endfunction()

# scale: the same game, the same sound, bigger pictures after the menu
file(SHA256 "${OUT}/base.wav" a)
file(SHA256 "${OUT}/scale.wav" b)
if(NOT a STREQUAL b)
  message(FATAL_ERROR "the run with the in-game menu played other sound than the base run (the game was not paused)")
endif()
execute_process(COMMAND "${PYTHON}" -I "${SRC}/tools/test/state_log.py" compare "${OUT}/base.fzst" "${OUT}/scale.fzst"
                        --max 3
                RESULT_VARIABLE rc OUTPUT_VARIABLE cmp ERROR_VARIABLE cmp)
if(NOT rc EQUAL 0 OR NOT cmp MATCHES "compared [1-9][0-9]+ frames, 0 with differences")
  message(FATAL_ERROR "the run with the in-game menu changed the game (the game was not paused, or the internal "
                      "resolution changed the game):\n${cmp}")
endif()
file(SIZE "${OUT}/base.fzst" n)
if(n LESS 1000)
  message(FATAL_ERROR "the state log is empty (no race?)")
endif()
png_size("${OUT}/dump_base/frame_004300.png" base_before)
png_size("${OUT}/dump_scale/frame_004300.png" scale_before)
png_size("${OUT}/dump_base/frame_005000.png" base_after)
png_size("${OUT}/dump_scale/frame_005000.png" scale_after)
list(GET base_after 0 bw)
list(GET base_after 1 bh)
math(EXPR ew "${bw} * 3 / 2")
math(EXPR eh "${bh} * 3 / 2")
if(NOT scale_before STREQUAL base_before OR NOT scale_after STREQUAL "${ew};${eh}")
  message(FATAL_ERROR "frame sizes: before the menu ${scale_before} (base ${base_before}), after it ${scale_after} "
                      "(expected ${ew};${eh})")
endif()
if(NOT EXISTS "${OUT}/dump_scale/menu_graphics.png")
  message(FATAL_ERROR "the menu's Graphics page was not dumped")
endif()
if(NOT out_remap MATCHES "pipelines: [0-9]+ pre-built in [0-9.]+ ms on a worker thread for SSAA 4x")
  message(FATAL_ERROR "the edge smoothing chosen in the menu (supersampling 4x) did not reach the renderer:\n${out_remap}")
endif()
if(NOT out_remap MATCHES
   "post-process smoothing: SMAA's 3 pipelines and 2 textures made in [0-9.]+ ms on the pipeline worker thread")
  message(FATAL_ERROR "SMAA chosen in the menu was not made by the pipeline worker thread:\n${out_remap}")
endif()
string(REGEX MATCH "\\[perf\\] pipelines created ([0-9]+)" made "${out_remap}")
if(NOT made OR NOT CMAKE_MATCH_1 EQUAL 0)
  message(FATAL_ERROR "the game thread made pipelines after the menu's change of the anti-aliasing (\"${made}\"): the "
                      "menu did not wait for the worker thread:\n${out_remap}")
endif()

# remap: J presses A, X no longer does
# controller 1's part of a "pad LABEL: 1[...] 2[...] ..." line: the buttons between "1[" and "]"
function(pad_buttons label var)
  string(FIND "${out_remap}" "pad ${label}: 1[" at)
  if(at EQUAL -1)
    set(${var} "(no line)" PARENT_SCOPE)
    return()
  endif()
  string(LENGTH "pad ${label}: 1[" n)
  math(EXPR at "${at} + ${n}")
  string(SUBSTRING "${out_remap}" ${at} 40 rest)
  string(FIND "${rest}" "]" end)
  string(SUBSTRING "${rest}" 0 ${end} buttons)
  set(${var} " ${buttons} " PARENT_SCOPE)
endfunction()
pad_buttons(m3 m3)
pad_buttons(m5 m5)
string(FIND "${m3}" " A " a3)
string(FIND "${m5}" " A " a5)
if(a3 EQUAL -1 OR NOT a5 EQUAL -1)
  message(FATAL_ERROR "the remapped key: with J held the game read '${m3}' (A expected), with X '${m5}' (no A)")
endif()
file(READ "${OUT}/save_remap/input.ini" ini)
if(NOT ini MATCHES "a.key = J")
  message(FATAL_ERROR "input.ini does not have the new key:\n${ini}")
endif()
# wait: the menu waits for a slow worker (a window: its frames meanwhile with "Preparing graphics...")
file(MAKE_DIRECTORY "${OUT}/save_wait")
execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_HIDDEN_WINDOW=1 FZGX_PIPELINE_DELAY_MS=40
                        "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save_wait" --virtual-time --frames 400
                        --null-audio --input "${OUT}/menu_wait.txt" --perf
                RESULT_VARIABLE rc OUTPUT_VARIABLE out_wait ERROR_VARIABLE out_wait)
file(WRITE "${OUT}/wait.log" "${out_wait}")
if(NOT rc EQUAL 0 OR out_wait MATCHES "not decompiled yet|PANIC|FAILED" OR NOT out_wait MATCHES "script: end")
  message(FATAL_ERROR "the wait run failed (exit ${rc}):\n${out_wait}")
endif()
string(REGEX MATCH
       "menu: prepared the graphics of the new options \\(([0-9]+) ms; \"Preparing graphics...\" shown\\)"
       waited "${out_wait}")
set(wait_ms "${CMAKE_MATCH_1}")
string(REGEX MATCH "\\[perf\\] pipelines created ([0-9]+)" made "${out_wait}")
if(NOT waited OR wait_ms LESS 300 OR NOT made OR NOT CMAKE_MATCH_1 EQUAL 0)
  message(FATAL_ERROR "with a slow pipeline worker the menu did not wait for it, or the game thread made pipelines "
                      "(\"${waited}\", \"${made}\"):\n${out_wait}")
endif()
check_setting_lines(wait "${out_wait}" "menu: setting changed: settings.ini [graphics] edge_smoothing: off -> ssaa4"
                    "menu: setting changed: settings.ini [graphics] post_smoothing: off -> smaa")
message("in-game menu: state and sound identical with the menu, pictures ${base_after} -> ${scale_after}, remap: "
        "${m3} / ${m5}; the menu waited ${wait_ms} ms for a slow pipeline worker")
