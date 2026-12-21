# The setting "When the game window is not in front" (docs/SETTINGS.md; tests/cmake/v090_focus.cmake):
#   cmake -DEXE=<fzgx> -DMODE=<mode> -DSRC=<repository> -DOUT=<fresh folder> [-DPYTHON=<python>] -P check_focus.cmake
# launcher: the launcher's Game page headless (fzgx --ui-dump, tests/app/launcher_focus.txt): Keep running is the
#   default and saved as keep_running; Pause chosen and saved; Keep running again. The pictures of both choices are
#   written (launcher_focus_pause.png, launcher_focus_keep.png).
# pause (needs FZGX_DATA and Python): tests/app/ingame_menu_race.txt (a time attack race, the computer driving) three
#   times, headless in virtual time, each with --state-log and --audio-out:
#   base:  as it is;
#   pause: the in-game menu sets Pause (menu_focus_pause.txt) at frame 4400; "!not-in-front=50" at 4410 makes the window
#          count as not in front for 50 checks: the game must stop there (the same retrace before and after, at least
#          0.4 s paused) and go on; the menu sets Keep running again (menu_focus_keep.txt, the menu works after the
#          pause); "!not-in-front=20" then leaves the game running (the retrace goes on); "!report" (the problem report
#          key) still writes its report;
#   keep:  "!not-in-front=50" with the default Keep running: the game runs on (the retrace goes on), no pause.
#   The game state of every race frame (tools/test/state_log.py compare) and the sound (byte for byte) of the pause and
#   keep runs must be identical to the base run's: the pause stops the game at a safe point and changes nothing of it.
#   held: two more runs, the computer driving no more and the host's keyboard holding A (controller 1's "X" key) from
#   frame 4410 on, one of them with "!not-in-front=5" (Pause set) at 4440: the game state of every frame is the same in
#   both - a button held through the pause still counts after it (only the menu's own resume treats held buttons as
#   released until they are let go: one of them closed it).
#   window: the same pause in a window nobody sees (FZGX_HIDDEN_WINDOW=1, virtual time): the menu sets Pause at frame
#   100, "!not-in-front=30" at 110: the game waits (the same retrace before and after, 30 checks), the run goes on to
#   its end, the session log has the lines; the paused picture with its notice is presented in the window: with
#   FZGX_VK_WINDOW_DUMP (only the presents that carry the UI are written) the run has more such presents than the same
#   run without "!not-in-front" (window_menu_only).
#   real: the pause the player gets, not simulated: FZGX_FOCUS_TEST=1000 (main.cpp) lets Pause apply to the hidden
#   window of this scripted run, which never has the keyboard focus; the menu sets Pause at frame 100, the game pauses
#   at its next event pump ("... is paused (retrace R)", no "(simulated)"), and the program is asked to quit 1 s later
#   while it waits: "... asked to quit while the game is paused", exit 0, the script never reaches its end (frame 200),
#   and the session log has both lines.
#   unattended: a player-style start in a window nobody sees (the launcher's test mode, FZGX_LAUNCHER_TEST=start:30)
#   with settings.ini's Pause and --frames 240 (a scripted run): the run plays its 240 frames and the session log says
#   the setting does not apply (a smoke check; which runs Pause applies to - a window nobody sees never, as it never has
#   the focus - is checked by app_settings_focus, settings.h not_in_front_pause_off).
#   (0.9.1) The menu's changes are lines of the output (the session log): the pause run has exactly "menu: setting
#   changed: settings.ini [game] when_not_in_front: keep_running -> pause" before the first "menu: closed (back to the
#   game)" and "... pause -> keep_running" before the second; base and keep (no menu): none; the window run's session
#   log has the first one.
# A real window's focus is not seen by any test (no window is ever shown): that is tried by hand.
if(MODE STREQUAL "pause" AND (NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL ""))
  message("focus test skipped: FZGX_DATA not set")
  return()
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")

if(MODE STREQUAL "launcher")
  execute_process(COMMAND "${EXE}" --ui-dump "${OUT}/dump" --ui-script "${SRC}/tests/app/launcher_focus.txt"
                          --save "${OUT}/save"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  file(WRITE "${OUT}/launcher.log" "${out}\n${err}")
  if(NOT rc EQUAL 0 OR out MATCHES "FAILED")
    message(FATAL_ERROR "the launcher's script failed (exit ${rc}): the Game page has no working row \"When the game "
                        "window is not in front\":\n${out}\n${err}")
  endif()
  foreach(picture launcher_focus_pause launcher_focus_keep)
    if(NOT EXISTS "${OUT}/dump/${picture}.png")
      message(FATAL_ERROR "the launcher's picture ${picture}.png was not written:\n${out}\n${err}")
    endif()
  endforeach()
  file(READ "${OUT}/save/settings.ini" ini)
  if(NOT ini MATCHES "\n\\[game\\]\n[^[]*\nwhen_not_in_front = keep_running\n")
    message(FATAL_ERROR "settings.ini does not end with Keep running in [game]:\n${ini}")
  endif()
  message("launcher: the Game page's \"When the game window is not in front\": keep_running, pause, keep_running saved")
  return()
elseif(NOT MODE STREQUAL "pause")
  message(FATAL_ERROR "unknown MODE ${MODE}")
endif()

file(COPY "${SRC}/tests/app/menu_focus_pause.txt" "${SRC}/tests/app/menu_focus_keep.txt" DESTINATION "${OUT}")
file(READ "${SRC}/tests/app/ingame_menu_race.txt" base)
set(pause "${base}")
string(REPLACE "# MENU-1" "!menu=menu_focus_pause.txt" pause "${pause}")
string(REPLACE "# MENU-2" "!not-in-front=50" pause "${pause}")
string(REPLACE "# MENU-3" "!menu=menu_focus_keep.txt" pause "${pause}")
string(REPLACE "# MENU-4" "!not-in-front=20" pause "${pause}")
string(REPLACE "# MENU-5" "!report" pause "${pause}")
set(keep "${base}")
string(REPLACE "# MENU-2" "!not-in-front=50" keep "${keep}")
foreach(run IN ITEMS base pause keep)
  file(WRITE "${OUT}/${run}.txt" "${${run}}")
  execute_process(
    COMMAND "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save_${run}" --headless --virtual-time --frames 5100
            --input "${OUT}/${run}.txt" --state-log "${OUT}/${run}.fzst" --audio-out "${OUT}/${run}.wav"
            --problem-reports
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  file(WRITE "${OUT}/${run}.log" "${out}")
  if(NOT rc EQUAL 0 OR out MATCHES "not decompiled yet|PANIC|FAILED")
    message(FATAL_ERROR "the ${run} run failed (exit ${rc}):\n${out}")
  endif()
  if(NOT out MATCHES "script: end")
    message(FATAL_ERROR "the ${run} run did not reach the script's end:\n${out}")
  endif()
  set(out_${run} "${out}")
endforeach()

# pause: the same retrace before and after the pause, and it lasted (50 checks of about 10 ms)
set(paused_re "focus: the game window is not in front \\(simulated\\): the game is paused \\(retrace ([0-9]+)\\)")
set(resumed_re "focus: the game window is in front again \\(simulated\\): the game goes on ")
string(APPEND resumed_re "\\(retrace ([0-9]+), paused ([0-9]+) ms, ([0-9]+) checks\\)")
set(running_re "focus: the game window is not in front \\(simulated\\): the game keeps running \\(retrace ([0-9]+)\\)")
set(back_re "focus: the game window is in front again \\(simulated; the game ran on: retrace ([0-9]+)\\)")
if(NOT out_pause MATCHES "${paused_re}")
  message(FATAL_ERROR "pause: the game did not pause while the window was not in front:\n${out_pause}")
endif()
set(r_paused "${CMAKE_MATCH_1}")
if(NOT out_pause MATCHES "${resumed_re}")
  message(FATAL_ERROR "pause: the game did not go on when the window was in front again:\n${out_pause}")
endif()
set(r_resumed "${CMAKE_MATCH_1}")
set(paused_ms "${CMAKE_MATCH_2}")
set(checks "${CMAKE_MATCH_3}")
if(NOT r_paused EQUAL r_resumed OR paused_ms LESS 400 OR NOT checks EQUAL 50)
  message(FATAL_ERROR "pause: the game ran on while it was paused (retrace ${r_paused} -> ${r_resumed}) or the pause "
                      "was too short (${paused_ms} ms, ${checks} checks):\n${out_pause}")
endif()
string(FIND "${out_pause}" "focus: the game window is in front again (simulated): the game goes on" at_resumed)
string(FIND "${out_pause}" "menu: closed (back to the game)" at_menu1)
string(FIND "${out_pause}" "menu: closed (back to the game)" at_menu2 REVERSE)
if(at_menu1 EQUAL -1 OR at_menu1 EQUAL at_menu2 OR at_menu2 LESS at_resumed)
  message(FATAL_ERROR "pause: the in-game menu did not open and close before and after the pause:\n${out_pause}")
endif()
# (0.9.1) the menu's two changes of the setting, one line each, at the visit that made it
set(to_pause "menu: setting changed: settings.ini [game] when_not_in_front: keep_running -> pause")
set(to_keep "menu: setting changed: settings.ini [game] when_not_in_front: pause -> keep_running")
string(REGEX MATCHALL "menu: setting changed: [^\r\n]*" changed "${out_pause}")
string(FIND "${out_pause}" "${to_pause}" at_to_pause)
string(FIND "${out_pause}" "${to_keep}" at_to_keep)
if(NOT "${changed}" STREQUAL "${to_pause};${to_keep}" OR at_to_pause GREATER at_menu1 OR at_to_keep LESS at_menu1 OR
   at_to_keep GREATER at_menu2)
  message(FATAL_ERROR "pause: the in-game menu's setting lines are \"${changed}\" (expected \"${to_pause}\" before the "
                      "first \"menu: closed\", \"${to_keep}\" before the second):\n${out_pause}")
endif()
foreach(run IN ITEMS base keep)
  if(out_${run} MATCHES "setting changed")
    message(FATAL_ERROR "${run}: a run without the in-game menu printed a setting line:\n${out_${run}}")
  endif()
endforeach()
# ... then Keep running again (set in the menu after the pause): the game runs on through "!not-in-front=20"
string(SUBSTRING "${out_pause}" ${at_menu2} -1 after_menu)
if(NOT after_menu MATCHES "${running_re}")
  message(FATAL_ERROR "pause: with Keep running set again the game did not keep running:\n${out_pause}")
endif()
set(r_away "${CMAKE_MATCH_1}")
if(NOT after_menu MATCHES "${back_re}" OR NOT CMAKE_MATCH_1 GREATER r_away OR NOT r_away GREATER r_resumed)
  message(FATAL_ERROR "pause: Keep running after the pause: the retrace did not go on (${r_away} -> "
                      "${CMAKE_MATCH_1}):\n${out_pause}")
endif()
# the problem report key after the pause
file(GLOB reports "${OUT}/save_pause/reports/report-*/session.log")
if(NOT out_pause MATCHES "report: problem report asked for \\(!report\\)" OR NOT reports)
  message(FATAL_ERROR "pause: the problem report after the pause was not written:\n${out_pause}")
endif()
# keep: the game runs on, never paused
if(out_keep MATCHES "the game is paused" OR NOT out_keep MATCHES "${running_re}")
  message(FATAL_ERROR "keep: with Keep running (the default) the game paused or the window was not seen leaving:\n"
                      "${out_keep}")
endif()
set(r_away "${CMAKE_MATCH_1}")
if(NOT out_keep MATCHES "${back_re}" OR NOT CMAKE_MATCH_1 GREATER r_away)
  message(FATAL_ERROR "keep: the retrace did not go on while the window was not in front:\n${out_keep}")
endif()
math(EXPR ran "${CMAKE_MATCH_1} - ${r_away}")
if(out_base MATCHES "focus: ")
  message(FATAL_ERROR "base: a run without the setting or the command printed focus lines:\n${out_base}")
endif()

# the same game and the same sound in all three runs
foreach(run IN ITEMS pause keep)
  file(SHA256 "${OUT}/base.wav" a)
  file(SHA256 "${OUT}/${run}.wav" b)
  if(NOT a STREQUAL b)
    message(FATAL_ERROR "the ${run} run played other sound than the base run (the game was not paused at a safe point)")
  endif()
  execute_process(COMMAND "${PYTHON}" -I "${SRC}/tools/test/state_log.py" compare "${OUT}/base.fzst"
                          "${OUT}/${run}.fzst" --max 3
                  RESULT_VARIABLE rc OUTPUT_VARIABLE cmp ERROR_VARIABLE cmp)
  if(NOT rc EQUAL 0 OR NOT cmp MATCHES "compared [1-9][0-9]+ frames, 0 with differences")
    message(FATAL_ERROR "the ${run} run changed the game:\n${cmp}")
  endif()
endforeach()
file(SIZE "${OUT}/base.fzst" n)
if(n LESS 1000)
  message(FATAL_ERROR "the state log is empty (no race?)")
endif()

# held: the host's keyboard holds A through a pause (the computer no longer driving): the game goes on with A held, as
# without the pause
set(held_base "${base}")
string(REPLACE "# MENU-1" "!autopilot-off !menu=menu_focus_pause.txt" held_base "${held_base}")
string(REPLACE "# MENU-2" "!host=1 !keys=X" held_base "${held_base}")
set(held_pause "${held_base}")
string(REPLACE "# MENU-3" "!not-in-front=5" held_pause "${held_pause}")
foreach(run IN ITEMS held_base held_pause)
  file(WRITE "${OUT}/${run}.txt" "${${run}}")
  execute_process(
    COMMAND "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save_${run}" --headless --virtual-time --frames 5100
            --input "${OUT}/${run}.txt" --state-log "${OUT}/${run}.fzst" --null-audio
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  file(WRITE "${OUT}/${run}.log" "${out}")
  if(NOT rc EQUAL 0 OR out MATCHES "not decompiled yet|PANIC|FAILED" OR NOT out MATCHES "script: end")
    message(FATAL_ERROR "the ${run} run failed (exit ${rc}):\n${out}")
  endif()
  set(out_${run} "${out}")
endforeach()
if(NOT out_held_pause MATCHES "${paused_re}" OR NOT out_held_pause MATCHES "${resumed_re}")
  message(FATAL_ERROR "held: the game did not pause and go on:\n${out_held_pause}")
endif()
execute_process(COMMAND "${PYTHON}" -I "${SRC}/tools/test/state_log.py" compare "${OUT}/held_base.fzst"
                        "${OUT}/held_pause.fzst" --max 3
                RESULT_VARIABLE rc OUTPUT_VARIABLE cmp ERROR_VARIABLE cmp)
if(NOT rc EQUAL 0 OR NOT cmp MATCHES "compared [1-9][0-9]+ frames, 0 with differences")
  message(FATAL_ERROR "held: a button held through the pause did not count after it (the game changed):\n${cmp}")
endif()

# window: the pause in a window (hidden): the paused picture and its notice presented, the session log has the lines;
# window_menu_only: the same run without the pause (its count of presents with the UI: the menu's)
foreach(run IN ITEMS window window_menu_only)
  file(MAKE_DIRECTORY "${OUT}/save_${run}" "${OUT}/dump_${run}")
  set(away "110 !not-in-front=30\n")
  if(run STREQUAL "window_menu_only")
    set(away "")
  endif()
  file(WRITE "${OUT}/${run}.txt" "# the pause in a window nobody sees (check_focus.cmake)\n"
             "100 !menu=menu_focus_pause.txt\n${away}200 !end\n")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_HIDDEN_WINDOW=1 FZGX_VK_WINDOW_DUMP=${OUT}/dump_${run}/ui_%d.png
                          "${EXE}" --save "${OUT}/save_${run}" --data "$ENV{FZGX_DATA}" --null-audio --virtual-time
                          --frames 300 --input "${OUT}/${run}.txt"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  file(WRITE "${OUT}/${run}.log" "${out}")
  if(NOT rc EQUAL 0 OR out MATCHES "not decompiled yet|PANIC|FAILED|\\[vulkan error\\]" OR NOT out MATCHES "script: end")
    message(FATAL_ERROR "${run}: the run failed (exit ${rc}):\n${out}")
  endif()
  file(GLOB dumps "${OUT}/dump_${run}/ui_*.png")
  list(LENGTH dumps ui_presents_${run})
  set(out_${run} "${out}")
endforeach()
if(NOT out_window MATCHES "${paused_re}")
  message(FATAL_ERROR "window: the game did not pause:\n${out_window}")
endif()
set(w_paused "${CMAKE_MATCH_1}")
if(NOT out_window MATCHES "${resumed_re}" OR NOT CMAKE_MATCH_1 EQUAL w_paused OR NOT CMAKE_MATCH_3 EQUAL 30)
  message(FATAL_ERROR "window: the game ran on while it was paused, or did not go on:\n${out_window}")
endif()
if(ui_presents_window_menu_only LESS 1 OR NOT ui_presents_window GREATER ui_presents_window_menu_only)
  message(FATAL_ERROR "window: no picture with the notice was presented while the game was paused (presents with the "
                      "UI: ${ui_presents_window} with the pause, ${ui_presents_window_menu_only} without it)")
endif()
file(GLOB logs "${OUT}/save_window/logs/*.log")
list(LENGTH logs n)
if(NOT n EQUAL 1)
  message(FATAL_ERROR "window: expected one session log, found ${n}")
endif()
file(READ "${logs}" text)
if(NOT text MATCHES "${paused_re}" OR NOT text MATCHES "${resumed_re}")
  message(FATAL_ERROR "window: the session log does not have the pause's lines:\n${text}")
endif()
string(FIND "${text}" "${to_pause}" at)
if(at EQUAL -1)
  message(FATAL_ERROR "window: the session log does not have the menu's setting line \"${to_pause}\":\n${text}")
endif()

# real: the player's pause (not simulated) in the hidden window of this scripted run (FZGX_FOCUS_TEST=1000), and the
# program asked to quit 1 s into it
file(MAKE_DIRECTORY "${OUT}/save_real")
file(WRITE "${OUT}/real.txt" "# the real pause, then a quit while it waits (check_focus.cmake)\n"
           "100 !menu=menu_focus_pause.txt\n200 !end\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_HIDDEN_WINDOW=1 FZGX_FOCUS_TEST=1000
                        "${EXE}" --save "${OUT}/save_real" --data "$ENV{FZGX_DATA}" --null-audio --virtual-time
                        --frames 300 --input "${OUT}/real.txt"
                TIMEOUT 120 RESULT_VARIABLE rc OUTPUT_VARIABLE out_real ERROR_VARIABLE out_real)
file(WRITE "${OUT}/real.log" "${out_real}")
set(real_paused_re "focus: the game window is not in front: the game is paused \\(retrace [0-9]+\\)")
set(real_quit_re "focus: the program is asked to quit while the game is paused \\(after ([0-9]+) ms\\)")
if(NOT rc EQUAL 0 OR out_real MATCHES "not decompiled yet|PANIC|FAILED|\\[vulkan error\\]|script: end" OR
   NOT out_real MATCHES "${real_paused_re}" OR NOT out_real MATCHES "${real_quit_re}")
  message(FATAL_ERROR "real: the game did not pause for real and end when asked to quit while paused (exit ${rc}):\n"
                      "${out_real}")
endif()
if(CMAKE_MATCH_1 LESS 900)
  message(FATAL_ERROR "real: the quit came after ${CMAKE_MATCH_1} ms (about 1000 expected):\n${out_real}")
endif()
file(GLOB logs "${OUT}/save_real/logs/*.log")
list(LENGTH logs n)
if(NOT n EQUAL 1)
  message(FATAL_ERROR "real: expected one session log, found ${n}")
endif()
file(READ "${logs}" text)
if(NOT text MATCHES "${real_paused_re}" OR NOT text MATCHES "${real_quit_re}")
  message(FATAL_ERROR "real: the session log does not have the pause's and the quit's lines:\n${text}")
endif()

# unattended: a window nobody sees with Pause set plays on (a smoke check: with --frames it is also a scripted run)
file(MAKE_DIRECTORY "${OUT}/save_unattended")
file(WRITE "${OUT}/save_unattended/settings.ini" "[game]\nwhen_not_in_front = pause\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_LAUNCHER_TEST=start:30
                        "${EXE}" --save "${OUT}/save_unattended" --data "$ENV{FZGX_DATA}" --null-audio --virtual-time
                        --frames 240
                RESULT_VARIABLE rc OUTPUT_VARIABLE out_unattended ERROR_VARIABLE out_unattended)
file(WRITE "${OUT}/unattended.log" "${out_unattended}")
set(no_pause "focus: the setting Pause \\(when the game window is not in front\\) does not apply to this run: a ")
string(APPEND no_pause "scripted run")
if(NOT rc EQUAL 0 OR NOT out_unattended MATCHES "\\[frame 240\\]" OR NOT out_unattended MATCHES "${no_pause}" OR
   out_unattended MATCHES "the game is paused")
  message(FATAL_ERROR "unattended: a window nobody sees with the setting Pause must play on (exit ${rc}):\n"
                      "${out_unattended}")
endif()
message("focus: paused at retrace ${r_paused} for ${paused_ms} ms (${checks} checks), went on at ${r_resumed}; Keep "
        "running ran ${ran} retraces while not in front; state and sound identical; a held button counts after the "
        "pause; the notice presented (${ui_presents_window} UI presents, ${ui_presents_window_menu_only} without the "
        "pause); the real pause ended by a quit; a window nobody sees plays on")
