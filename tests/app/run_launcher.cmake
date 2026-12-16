# Runs the launcher (docs/SETTINGS.md "Tests") in a fresh folder OUT and checks the run:
#   cmake -DEXE=<fzgx> -DMODE=<mode> -DOUT=<folder> [-DSCRIPT=<ui script>] [-DMENU_SCRIPT=<input script>]
#         -P run_launcher.cmake
# pages:  fzgx --ui-dump: every page drawn headless into OUT/dump/launcher_<page>.png
# script: fzgx --ui-dump --ui-script SCRIPT: the script's clicks, keys and expectations (exit code)
# window: the launcher in a hidden window (FZGX_LAUNCHER_TEST=quit:30, Vulkan swapchain and the UI overlay), then quit;
#         settings.ini, input.ini and memcard.ini must be written, without the command line's --data, --aspect and
#         --frame-rate; (0.9.1) the output says how long the graphics took to start ("graphics: Vulkan started in N ms
#         (the window N ms, the renderer N ms)")
# start:  the same, Start game after 30 frames, then 240 frames of the game (needs FZGX_DATA; skipped without)
# menu:   as start, and the input script MENU_SCRIPT opens the in-game menu ("!menu" = F1) in the hidden window, which
#         FZGX_MENU_TEST=close:60 closes again; the game goes on to frame 400 (needs FZGX_DATA)
# restart: as menu, but the menu presses "Restart now" (FZGX_MENU_TEST=restart:20): the program ends and starts again
#         with --no-launcher, whose menu closes, and that run reaches frame 400 (two session logs; needs FZGX_DATA);
#         (0.9.1) the first run's session log says so ("menu: restart: the program starts again when this one has
#         ended" before "menu: closed (restart)")
# The graphics API (docs/SETTINGS.md "Graphics API"):
# pages_gl, start_gl, menu_gl, restart_gl: as above with --renderer opengl (the OpenGL backend's overlay and window)
# window_gl: as window, but settings.ini chooses OpenGL (a player's run: the setting decides); it stays chosen; (0.9.1)
#         the output has the OpenGL start's parts ("render: OpenGL started in N ms: contexts ...") and "graphics: OpenGL
#         started in N ms (...)"
# fallback: FZGX_FORCE_VULKAN_FAIL=1 makes Vulkan fail in a player's run: the window is made again for OpenGL, the
#         launcher opens on OpenGL with the notice, settings.ini keeps vulkan
# fallback_start: the same in a player-style start (the launcher's test mode) that starts the game and plays 240 frames
#         on OpenGL (needs FZGX_DATA)
# no_fallback_headless, no_fallback_scripted (a hidden window, --frames), no_fallback_renderer (--renderer opengl,
#         FZGX_FORCE_OPENGL_FAIL=1), no_fallback_scenario (run_scenario.cmake): headless and scripted runs never fall
#         back - "<API> could not start: <reason>" on stderr and in the session log, a non-zero exit code, the other API
#         never tried (the headless and scenario ones need FZGX_DATA)
# no_graphics: both APIs fail (FZGX_FORCE_VULKAN_FAIL=1 FZGX_FORCE_OPENGL_FAIL=1): exit code 1 with the message, no
#         message box (the window is never shown)
# switch: the launcher's test script (FZGX_LAUNCHER_TEST=script:FILE) chooses OpenGL and presses Start game: the window
#         and the renderer are made again for OpenGL at the same place, the game runs 240 frames on it, the session log
#         says so (one "graphics API:" line) and settings.ini keeps opengl (needs FZGX_DATA)
# switch_fail: the same with OpenGL made to fail at its context (FZGX_GL_FAIL_AT=context): the launcher opens again on
#         Vulkan with the notice, the choice back on vulkan; Start game then plays on Vulkan, settings.ini keeps vulkan
# switch_fail_vk: the other way: settings.ini chooses OpenGL, the script Vulkan, which fails (FZGX_FORCE_VULKAN_FAIL=1):
#         back on OpenGL, settings.ini keeps opengl (needs FZGX_DATA)
# menu_api, menu_api_gl: headless, the in-game menu (input script "!menu=FILE") chooses the other graphics API:
#         "Restart now" is offered, choosing the API in use again needs none, and Restart now
#         (FZGX_MENU_TEST=dry-restart: the command line is printed instead of started) saves the choice and leaves
#         --renderer out; menu_api_fallback:
#         after a fallback (a player-style start in the hidden window, FZGX_FORCE_VULKAN_FAIL=1) neither API needs a
#         restart (needs FZGX_DATA)
# aspect*: the ultrawide option's request for the game's own Wide Screen option
#         (docs/WIDESCREEN.md "The game's Wide Screen option") in player-style starts (the launcher's test mode) on one
#         save folder, booting with tests/scenarios/boot_to_title.txt to the title's attract race (needs FZGX_DATA):
# aspect: (1) on a new memory card the launcher's script chooses the aspect ratio 21:9 and starts (frame 1600): the
#         game switches its Wide Screen option on (session log), the attract race is widened (2240 x 896) and
#         settings.ini keeps the request (wide_screen_request = pending: the game data was saved before the switch,
#         in Normal); (2) the next start with 21:9 unchanged (frame 600) asks again: switched on again, widened, still
#         pending (the game has not saved Wide Screen on)
# aspect_normal: (1) as (1) above, then tests/app/aspect_normal.txt sets Normal in OPTIONS > Screen Mode and saves
#         (frame 3900): the request is dropped (wide_screen_request = none); (2) the next start with 21:9 unchanged:
#         no switch, the attract race is the game's 4:3 picture (1280 x 896) - the game's own setting wins
# aspect_saved: a headless run of tests/scenarios/wide_screen.txt saves the game data with Wide Screen on (the
#         player's own choice in OPTIONS > Screen Mode; frame 3800); then a start with aspect_ratio = 21:9 and
#         wide_screen_request = pending in settings.ini: the loaded game data has Wide Screen, so the request is done
#         (none) and the game's option "is on already"; the attract race is widened
# aspect_reload: (1) as (1) above, then tests/app/aspect_reload.txt loads the same card's game data again in OPTIONS >
#         Memory Card > Manage Game Data (frame 3900; Normal, the same save time): no choice of the player, so the
#         request stays pending (the session log says so) and the picture is the game's 4:3 again (1280 x 896); (2) the
#         next start with 21:9 unchanged asks again: switched on, widened, still pending
# aspect_other_card: a card with game data in Normal saved a minute later (a headless run of
#         tests/app/card_later.txt) in the folder card_a, slot A set to the new folder card_x; (1) the launcher's
#         script chooses 21:9 and tests/app/aspect_other_card.txt (frame 4900) plays the new card's first start (the
#         request taken), puts card_a into slot A in the in-game menu (tests/app/menu_card_a.txt), loads its game data
#         (no choice: still pending), then sets Wide Screen and Normal again on OPTIONS > Screen Mode and leaves it
#         without "Save changes?": the player's Normal drops the request; (2) the next start (card_a): no switch, the
#         attract race is the game's 4:3 picture
# Every session log of a run has at most one "graphics API:" line.
# The OpenGL modes are skipped without an OpenGL 4.1 core context. No window is ever shown and no sound is played
# (--null-audio).
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(expect "")
set(renderer "")
set(gl OFF)
set(base_mode "${MODE}")
if(MODE MATCHES "^(pages|start|menu|restart)_gl$")
  set(renderer --renderer opengl)
  set(gl ON)
  string(REGEX REPLACE "_gl$" "" base_mode "${MODE}")
endif()
if(MODE MATCHES "fallback|_gl$")
  set(gl ON)
endif()
if(MODE MATCHES "^no_fallback")
  set(gl OFF)
endif()
if(base_mode MATCHES "^(start|menu|restart)$|^aspect|^fallback_|^menu_api|^switch" OR
   base_mode MATCHES "^no_fallback_(headless|renderer|scenario)$")
  if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
    message("launcher test skipped: FZGX_DATA not set")
    return()
  endif()
endif()

# the fallback's line of a player's start when Vulkan is made to fail (main.cpp GraphicsApi::fall_back)
set(vk_fallback "fallback: Vulkan could not start (made to fail on purpose (FZGX_FORCE_VULKAN_FAIL)); OpenGL is tried")
string(APPEND vk_fallback " for this run")

# the in-game menu's graphics API test (menu_api*): an input script that opens the menu with a UI script at frame 100
macro(write_menu_api in_use other failed)
  set(m "# the in-game menu chooses the graphics API (tests/app/run_launcher.cmake ${MODE})\npage graphics\n")
  string(APPEND m "expect-restart 0\nclick graphics.backend\nclick graphics.backend.${other}\n")
  if(failed)
    string(APPEND m "expect-restart 0\nclick graphics.backend\nclick graphics.backend.${in_use}\nexpect-restart 0\nclose\n")
  else()
    string(APPEND m "expect-restart 1\nclick graphics.backend\nclick graphics.backend.${in_use}\nexpect-restart 0\n")
    string(APPEND m "click graphics.backend\nclick graphics.backend.${other}\nexpect-restart 1\nclick restart\n")
    string(APPEND m "frames 2\nclick confirm.yes\n")
  endif()
  file(WRITE "${OUT}/menu_api.txt" "${m}")
  file(WRITE "${OUT}/input.txt" "# the in-game menu at frame 100 (run_launcher.cmake ${MODE})\n100 !menu=menu_api.txt\n")
endmacro()

if(base_mode STREQUAL "pages")
  execute_process(COMMAND "${EXE}" --ui-dump "${OUT}/dump" --save "${OUT}/save" ${renderer}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(gl AND err MATCHES "no usable OpenGL 4.1 core context")
    message("launcher test skipped: no usable OpenGL 4.1 core context")
    return()
  endif()
  foreach(page game graphics audio controls saves diagnostics hotkeys about)
    if(NOT EXISTS "${OUT}/dump/launcher_${page}.png")
      message(FATAL_ERROR "launcher page ${page} was not drawn:\n${out}\n${err}")
    endif()
  endforeach()
elseif(MODE STREQUAL "script")
  execute_process(COMMAND "${EXE}" --ui-dump "${OUT}/dump" --ui-script "${SCRIPT}" --save "${OUT}/save"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(out MATCHES "FAILED")
    message(FATAL_ERROR "launcher script: an expectation failed:\n${out}\n${err}")
  endif()
elseif(MODE STREQUAL "window" OR MODE STREQUAL "window_gl")
  if(MODE STREQUAL "window_gl")  # the player's setting chooses OpenGL
    file(WRITE "${OUT}/save/settings.ini" "[graphics]\nbackend = opengl\n")
  endif()
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_LAUNCHER_TEST=quit:30
                          "${EXE}" --save "${OUT}/save" --data "${OUT}/no-data" --null-audio --aspect 21:9
                          --frame-rate unlocked
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  set(expect "launcher: open" "launcher: quit" "graphics API: Vulkan (the setting)" "graphics: Vulkan started in ")
  if(MODE STREQUAL "window_gl")
    if(err MATCHES "no usable OpenGL 4.1 core context")
      message("launcher test skipped: no usable OpenGL 4.1 core context")
      return()
    endif()
    set(expect "launcher: open" "launcher: quit" "graphics API: OpenGL (the setting)" "render: OpenGL started in "
               "graphics: OpenGL started in ")
  endif()
  foreach(f settings.ini input.ini memcard.ini)
    if(NOT EXISTS "${OUT}/save/${f}")
      message(FATAL_ERROR "the launcher did not write ${f}:\n${out}\n${err}")
    endif()
  endforeach()
  file(READ "${OUT}/save/settings.ini" ini)
  if(ini MATCHES "no-data")
    message(FATAL_ERROR "settings.ini took over the command line's --data:\n${ini}")
  endif()
  # the launcher shows the command line's --aspect / --frame-rate but does not save them (the player did not change them)
  if(NOT ini MATCHES "aspect_ratio = game" OR NOT ini MATCHES "frame_rate = fixed60")
    message(FATAL_ERROR "settings.ini took over the command line's --aspect or --frame-rate:\n${ini}")
  endif()
  if(MODE STREQUAL "window_gl" AND NOT ini MATCHES "\nbackend = opengl\n")
    message(FATAL_ERROR "settings.ini lost the graphics API opengl:\n${ini}")
  endif()
elseif(base_mode STREQUAL "start")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_LAUNCHER_TEST=start:30
                          "${EXE}" --save "${OUT}/save" --data "$ENV{FZGX_DATA}" --null-audio --virtual-time --frames 240
                          ${renderer}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  set(expect "launcher: start the game" "[frame 240]")
elseif(base_mode STREQUAL "menu")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_LAUNCHER_TEST=start:30 FZGX_MENU_TEST=close:60
                          "${EXE}" --save "${OUT}/save" --data "$ENV{FZGX_DATA}" --null-audio --virtual-time --frames 400
                          --input "${MENU_SCRIPT}" ${renderer}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  set(expect "launcher: start the game" "menu: open (the game is paused)" "menu: closed (back to the game)"
             "[frame 400]")
elseif(base_mode STREQUAL "restart")
  # the restarted program inherits the output pipes: execute_process waits for it too
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_LAUNCHER_TEST=start:30 FZGX_MENU_TEST=restart:20
                          "${EXE}" --save "${OUT}/save" --data "$ENV{FZGX_DATA}" --null-audio --virtual-time --frames 400
                          --input "${MENU_SCRIPT}" ${renderer}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  set(expect "menu: closed (restart)" "menu: the program starts again" "--no-launcher" "menu: closed (back to the game)"
             "[frame 400]")
  file(GLOB logs "${OUT}/save/logs/*.log")
  list(LENGTH logs n)
  if(NOT n EQUAL 2)
    message(FATAL_ERROR "restart: expected the session logs of two runs, found ${n}:\n${out}\n${err}")
  endif()
  # (0.9.1) the first run's session log says that the program starts again (restart_at_exit's own line comes after
  # the log has closed)
  set(restart_logs "")
  foreach(log IN LISTS logs)
    file(READ "${log}" text)
    string(FIND "${text}" "menu: restart: the program starts again when this one has ended" at_line)
    string(FIND "${text}" "menu: closed (restart)" at_closed)
    if(NOT at_closed EQUAL -1)
      if(at_line EQUAL -1 OR at_closed LESS at_line)
        message(FATAL_ERROR "restart: the session log ${log} does not say before \"menu: closed (restart)\" that the "
                            "program starts again:\n${text}")
      endif()
      list(APPEND restart_logs "${log}")
    elseif(NOT at_line EQUAL -1)
      message(FATAL_ERROR "restart: the restarted run's session log ${log} has the restart line:\n${text}")
    endif()
  endforeach()
  list(LENGTH restart_logs n)
  if(NOT n EQUAL 1)
    message(FATAL_ERROR "restart: expected one session log with \"menu: closed (restart)\", found ${n}")
  endif()
  if(gl)  # both runs on OpenGL (the restart keeps --renderer: the player did not change the graphics API)
    foreach(log IN LISTS logs)
      file(READ "${log}" text)
      if(NOT text MATCHES "graphics API: OpenGL [^\n]*; --renderer")
        message(FATAL_ERROR "restart: the session log ${log} does not say that OpenGL ran:\n${text}")
      endif()
    endforeach()
  endif()
elseif(MODE STREQUAL "fallback")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_LAUNCHER_TEST=quit:30 FZGX_FORCE_VULKAN_FAIL=1
                          "${EXE}" --save "${OUT}/save" --data "${OUT}/no-data" --null-audio
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  set(expect "${vk_fallback} (the setting stays vulkan)"
             "graphics API: OpenGL (fallback: Vulkan, the setting, could not start; this run only)" "launcher: open"
             "launcher: quit")
  file(READ "${OUT}/save/settings.ini" ini)
  if(NOT ini MATCHES "\nbackend = vulkan\n")
    message(FATAL_ERROR "fallback: settings.ini did not keep the player's graphics API vulkan:\n${ini}")
  endif()
elseif(MODE STREQUAL "fallback_start")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_LAUNCHER_TEST=start:30 FZGX_FORCE_VULKAN_FAIL=1
                          "${EXE}" --save "${OUT}/save" --data "$ENV{FZGX_DATA}" --null-audio --virtual-time --frames 240
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  set(expect "${vk_fallback}"
             "launcher: start the game" "[frame 240]")
  set(log_expect "graphics API: OpenGL [^\n]*; fallback: Vulkan, the setting, could not start; this run only")
elseif(MODE MATCHES "^no_fallback_")
  # headless and scripted runs never fall back (docs/SETTINGS.md "Graphics API"): the API they ask for cannot start
  set(api Vulkan)
  if(MODE STREQUAL "no_fallback_headless")
    set(cmd ${CMAKE_COMMAND} -E env FZGX_FORCE_VULKAN_FAIL=1
            "${EXE}" --save "${OUT}/save" --data "$ENV{FZGX_DATA}" --headless --virtual-time --frames 240)
  elseif(MODE STREQUAL "no_fallback_scripted")  # a window (hidden) and --frames: scripted
    set(cmd ${CMAKE_COMMAND} -E env FZGX_FORCE_VULKAN_FAIL=1 FZGX_HIDDEN_WINDOW=1
            "${EXE}" --save "${OUT}/save" --data "${OUT}/no-data" --null-audio --virtual-time --frames 240)
  elseif(MODE STREQUAL "no_fallback_renderer")  # --renderer opengl: never Vulkan instead
    set(api OpenGL)
    set(cmd ${CMAKE_COMMAND} -E env FZGX_FORCE_OPENGL_FAIL=1
            "${EXE}" --save "${OUT}/save" --data "$ENV{FZGX_DATA}" --headless --virtual-time --frames 240
            --renderer opengl)
  else()  # no_fallback_scenario: a scenario ctest's runner fails clearly
    set(cmd ${CMAKE_COMMAND} -E env FZGX_FORCE_VULKAN_FAIL=1
            ${CMAKE_COMMAND} -DEXE=${EXE} -DSCRIPT=${MENU_SCRIPT} -DFRAMES=60 -DOUT=${OUT}/scenario
            -P ${CMAKE_CURRENT_LIST_DIR}/../scenarios/run_scenario.cmake)
  endif()
  execute_process(COMMAND ${cmd} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(rc EQUAL 0 OR NOT err MATCHES "${api} could not start: made to fail on purpose"
     OR "${out}${err}" MATCHES "is tried for this run|\\[frame 240\\]|scenario [^\n]*: ok")
    message(FATAL_ERROR "${MODE}: expected a non-zero exit with \"${api} could not start: ...\" and no fallback "
                        "(exit ${rc}):\n${out}\n${err}")
  endif()
  set(logdir "${OUT}/save/logs")
  if(MODE STREQUAL "no_fallback_scenario")
    set(logdir "${OUT}/scenario/save/logs")
  endif()
  file(GLOB logs "${logdir}/*.log")
  if(NOT logs)
    message(FATAL_ERROR "${MODE}: no session log in ${logdir}")
  endif()
  list(GET logs 0 log)
  file(READ "${log}" text)
  if(NOT text MATCHES "! ${api} could not start: made to fail on purpose")
    message(FATAL_ERROR "${MODE}: the session log does not have the message:\n${text}")
  endif()
  message("launcher ${MODE}: ok (exit ${rc})")
  return()
elseif(MODE MATCHES "^switch")
  # the launcher's Start game after a change of the graphics API (docs/SETTINGS.md "Graphics API"), driven by its test
  # script (FZGX_LAUNCHER_TEST=script:FILE) in the hidden window
  set(env FZGX_LAUNCHER_TEST=script:${OUT}/switch.txt)
  if(MODE STREQUAL "switch")
    set(from Vulkan)
    set(to opengl)
    set(m "expect-api Vulkan\npage graphics\nexpect-restart 0\nclick graphics.backend\nclick graphics.backend.opengl\n")
    string(APPEND m "expect-restart 1\nclick start\n")
  elseif(MODE STREQUAL "switch_fail")
    set(from Vulkan)
    set(to vulkan)
    set(failed OpenGL)
    list(APPEND env FZGX_GL_FAIL_AT=context)
    set(m "page graphics\nclick graphics.backend\nclick graphics.backend.opengl\nclick start\n")
    string(APPEND m "# OpenGL failed: the launcher again, on Vulkan\nexpect-notice OpenGL could not start\n")
    string(APPEND m "expect-backend vulkan\nexpect-api Vulkan\nexpect-restart 0\nclick start\n")
  else()  # switch_fail_vk: settings.ini chooses OpenGL, Vulkan fails
    set(from OpenGL)
    set(to opengl)
    set(failed Vulkan)
    list(APPEND env FZGX_FORCE_VULKAN_FAIL=1)
    file(WRITE "${OUT}/save/settings.ini" "[graphics]\nbackend = opengl\n")
    set(m "expect-api OpenGL\npage graphics\nclick graphics.backend\nclick graphics.backend.vulkan\nclick start\n")
    string(APPEND m "# Vulkan failed: the launcher again, on OpenGL\nexpect-notice Vulkan could not start\n")
    string(APPEND m "expect-backend opengl\nexpect-api OpenGL\nclick start\n")
  endif()
  file(WRITE "${OUT}/switch.txt"
       "# the launcher's switch of the graphics API (tests/app/run_launcher.cmake ${MODE})\n${m}")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env ${env} "${EXE}" --save "${OUT}/save" --data "$ENV{FZGX_DATA}"
                          --null-audio --virtual-time --frames 240
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(err MATCHES "no usable OpenGL 4.1 core context" AND NOT MODE STREQUAL "switch_fail")
    message("launcher test skipped: no usable OpenGL 4.1 core context")
    return()
  endif()
  if(out MATCHES "FAILED")
    message(FATAL_ERROR "${MODE}: an expectation of the launcher's script failed:\n${out}\n${err}")
  endif()
  if(to STREQUAL "opengl")
    set(api OpenGL)
  else()
    set(api Vulkan)
  endif()
  if(MODE STREQUAL "switch")
    set(expect "launcher: the graphics API switches from Vulkan to OpenGL" "launcher: the game runs on OpenGL"
               "[frame 240]")
    set(log_expect "graphics API: OpenGL [^\n]*; the setting, switched from Vulkan in the launcher")
    # the new window where the old one was (the same size and position)
    string(REGEX MATCH "switches from Vulkan to OpenGL \\(window ([^)]*)\\)" _ "${out}")
    set(before "${CMAKE_MATCH_1}")
    string(REGEX MATCH "the game runs on OpenGL \\(window ([^)]*)\\)" _ "${out}")
    if(before STREQUAL "" OR NOT before STREQUAL CMAKE_MATCH_1)
      message(FATAL_ERROR "switch: the new window is not where the old one was (${before} / ${CMAKE_MATCH_1}):\n${out}")
    endif()
  else()
    set(expect "launcher: ${failed} could not start (" "; back to ${from}" "launcher: start the game" "[frame 240]")
    set(log_expect "graphics API: ${api} [^\n]*; the setting[\r\n]")
    string(REGEX MATCHALL "launcher: open" opened "${out}")
    list(LENGTH opened n)
    if(NOT n EQUAL 2 OR out MATCHES "the game runs on")
      message(FATAL_ERROR "${MODE}: the launcher should open twice and the switch fail:\n${out}\n${err}")
    endif()
  endif()
  file(READ "${OUT}/save/settings.ini" ini)
  if(NOT ini MATCHES "\nbackend = ${to}\n")
    message(FATAL_ERROR "${MODE}: settings.ini should have the graphics API ${to}:\n${ini}")
  endif()
  if(NOT out MATCHES "graphics API: ${api}")
    message(FATAL_ERROR "${MODE}: ${api} did not run the game:\n${out}\n${err}")
  endif()
  set(gl OFF)  # (the API the game ran on is checked above)
elseif(MODE STREQUAL "no_graphics")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_LAUNCHER_TEST=quit:30 FZGX_FORCE_VULKAN_FAIL=1
                          FZGX_FORCE_OPENGL_FAIL=1 "${EXE}" --save "${OUT}/save" --data "${OUT}/no-data" --null-audio
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 1 OR NOT err MATCHES "neither Vulkan 1.3 nor OpenGL 4.1 is available" OR out MATCHES "launcher: open")
    message(FATAL_ERROR "no_graphics: expected exit 1 with the message (exit ${rc}):\n${out}\n${err}")
  endif()
  message("launcher no_graphics: ok")
  return()
elseif(base_mode MATCHES "^menu_api")
  set(failed OFF)
  set(env FZGX_MENU_TEST=dry-restart)
  if(MODE STREQUAL "menu_api")
    write_menu_api(vulkan opengl OFF)
  elseif(MODE STREQUAL "menu_api_gl")
    set(renderer --renderer opengl)
    write_menu_api(opengl vulkan OFF)
  else()  # menu_api_fallback: Vulkan (the setting) fails, OpenGL runs: neither choice needs a restart. Only a player's
    # start falls back: the launcher's test mode in the hidden window (headless runs stop instead)
    set(failed ON)
    list(APPEND env FZGX_FORCE_VULKAN_FAIL=1 FZGX_LAUNCHER_TEST=start:30)
    write_menu_api(opengl vulkan ON)
  endif()
  set(headless --headless)
  if(failed)
    set(headless --null-audio)
  endif()
  execute_process(COMMAND ${CMAKE_COMMAND} -E env ${env}
                          "${EXE}" --save "${OUT}/save" --data "$ENV{FZGX_DATA}" ${headless} --virtual-time --frames 200
                          --input "${OUT}/input.txt" ${renderer}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(out MATCHES "FAILED")
    message(FATAL_ERROR "${MODE}: an expectation of the menu script failed:\n${out}\n${err}")
  endif()
  if(failed)
    set(expect "menu: closed (back to the game)" "[frame 200]")
  else()
    set(expect "ui-dump: expect restart 1: ok" "menu: closed (restart)" "menu: restart (dry run):" "--no-launcher")
    file(READ "${OUT}/save/settings.ini" ini)
    if(MODE STREQUAL "menu_api" AND NOT ini MATCHES "\nbackend = opengl\n")
      message(FATAL_ERROR "${MODE}: settings.ini does not have the chosen graphics API opengl:\n${ini}")
    endif()
    if(MODE STREQUAL "menu_api_gl" AND (NOT ini MATCHES "\nbackend = vulkan\n" OR out MATCHES "dry run\\):[^\n]*--renderer"))
      message(FATAL_ERROR "${MODE}: vulkan not saved or the restart keeps --renderer:\n${out}\n${ini}")
    endif()
  endif()
elseif(MODE MATCHES "^aspect")
  # a picture's size (PNG header)
  function(png_size file var)
    if(NOT EXISTS "${file}")
      message(FATAL_ERROR "${MODE}: no frame ${file}")
    endif()
    file(READ "${file}" header OFFSET 16 LIMIT 8 HEX)
    string(SUBSTRING "${header}" 0 8 w_hex)
    string(SUBSTRING "${header}" 8 8 h_hex)
    math(EXPR w "0x${w_hex}")
    math(EXPR h "0x${h_hex}")
    set(${var} "${w}x${h}" PARENT_SCOPE)
  endfunction()
  # one player-style start: the launcher's test mode `launcher_test`, the input script, frames; sets out, size (of the
  # last frame) and ini (settings.ini afterwards)
  macro(aspect_run run launcher_test script frames)
    execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_LAUNCHER_TEST=${launcher_test} "${EXE}" --save "${OUT}/save"
                            --data "$ENV{FZGX_DATA}" --null-audio --virtual-time --frames ${frames} --input "${script}"
                            --dump "${OUT}/dump_${run}" --dump-from ${frames} --dump-every ${frames}
                    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 0 OR out MATCHES "FAILED" OR err MATCHES "PANIC|not decompiled yet|\\[vulkan error\\]")
      message(FATAL_ERROR "${MODE}: the ${run} run failed (exit ${rc}):\n${out}\n${err}")
    endif()
    if(NOT out MATCHES "launcher: start the game" OR NOT out MATCHES "race: start: no records \\(attract race")
      message(FATAL_ERROR "${MODE}: the ${run} run did not start the game and reach the attract race:\n${out}\n${err}")
    endif()
    file(GLOB picture "${OUT}/dump_${run}/frame_*.png")
    png_size("${picture}" size)
    file(READ "${OUT}/save/settings.ini" ini)
  endmacro()
  # session log lines (port: prog.c; aspect: ui/settings_ui.cpp)
  set(switched "port: ultrawide aspect ratio: the game's Wide Screen option switched on")
  set(on_already "port: ultrawide aspect ratio: the game's Wide Screen option is on already")
  set(asked "aspect: the game's Wide Screen option is asked for (kept in settings.ini until the game has saved it on)")
  set(still "aspect: the Wide Screen request of an earlier start is still pending")
  set(dropped "aspect: the player left OPTIONS > Screen Mode with Normal (4:3): the request is dropped")
  string(CONCAT done "aspect: the game data has its Wide Screen option on (loaded from the card, or a new game file "
                     "made with it): the request is done")
  string(CONCAT kept "aspect: the game data's screen mode went back to Normal outside OPTIONS > Screen Mode (game data "
                     "loaded from a memory card): no choice of the player, the request stays")
  set(boot "${CMAKE_CURRENT_LIST_DIR}/../scenarios/boot_to_title.txt")
  file(WRITE "${OUT}/choose.txt" "# the launcher chooses 21:9 (tests/app/run_launcher.cmake ${MODE})\n"
                                 "page graphics\nclick graphics.aspect\nclick graphics.aspect.2\nclick start\n")
  if(MODE STREQUAL "aspect")
    # (the new memory card: its save and name entry end at frame 1445, then the attract race)
    aspect_run(choose "script:${OUT}/choose.txt" "${boot}" 1600)
    string(FIND "${out}" "${switched}" at_switch)
    string(FIND "${out}" "${asked}" at_asked)
    if(at_switch EQUAL -1 OR at_asked EQUAL -1 OR NOT size STREQUAL "2240x896" OR
       NOT ini MATCHES "\naspect_ratio = 21:9\n" OR NOT ini MATCHES "\nwide_screen_request = pending\n")
      message(FATAL_ERROR "aspect: choosing 21:9 in the launcher should switch the game's Wide Screen on, widen the "
                          "attract race (2240x896: ${size}) and keep the request pending:\n${out}\n${ini}")
    endif()
    # (the card's game data loaded: the attract race from frame 370)
    aspect_run(again start:30 "${boot}" 600)
    string(FIND "${out}" "${switched}" at_switch)
    string(FIND "${out}" "${still}" at_still)
    if(at_switch EQUAL -1 OR at_still EQUAL -1 OR NOT size STREQUAL "2240x896" OR
       NOT ini MATCHES "\nwide_screen_request = pending\n")
      message(FATAL_ERROR "aspect: the start after the choice (the game data still in Normal) must ask again: switch "
                          "the game's Wide Screen on and widen the attract race (2240x896: ${size}), the request "
                          "still pending:\n${out}\n${ini}")
    endif()
    message("launcher aspect: ok (21:9 chosen: Wide Screen switched on; the next start, the game data not yet saved in "
            "Wide Screen: switched on again)")
  elseif(MODE STREQUAL "aspect_normal")
    aspect_run(choose "script:${OUT}/choose.txt" "${CMAKE_CURRENT_LIST_DIR}/aspect_normal.txt" 3900)
    string(FIND "${out}" "${switched}" at_switch)
    string(FIND "${out}" "${dropped}" at_dropped)
    if(at_switch EQUAL -1 OR at_dropped EQUAL -1 OR
       NOT out MATCHES "scene: MD_OPTION / SMD_OPTION_SAVE_WAIT \\(was MD_OPTION / SMD_OPTION_WIDE\\)" OR
       NOT ini MATCHES "\nwide_screen_request = none\n")
      message(FATAL_ERROR "aspect_normal: 21:9 chosen, then Normal set and saved in OPTIONS > Screen Mode: the request "
                          "must be dropped:\n${out}\n${ini}")
    endif()
    aspect_run(after start:30 "${boot}" 600)
    string(FIND "${out}" "${switched}" at_switch)
    if(NOT at_switch EQUAL -1 OR NOT size STREQUAL "1280x896" OR NOT ini MATCHES "\nwide_screen_request = none\n")
      message(FATAL_ERROR "aspect_normal: the next start with 21:9 unchanged must leave the game's Normal (4:3) as "
                          "it is (attract race 1280x896: ${size}):\n${out}\n${ini}")
    endif()
    message("launcher aspect_normal: ok (21:9 chosen, Normal set in the game: the request dropped; the next start 4:3)")
  elseif(MODE STREQUAL "aspect_reload")
    aspect_run(choose "script:${OUT}/choose.txt" "${CMAKE_CURRENT_LIST_DIR}/aspect_reload.txt" 3900)
    string(FIND "${out}" "${switched}" at_switch)
    string(FIND "${out}" "scene: MD_OPTION / SMD_OPTION_CARD_GDATA" at_gdata)
    string(FIND "${out}" "card: read slot A f_zero.dat" at_read)
    string(FIND "${out}" "${kept}" at_kept)
    string(FIND "${out}" "${dropped}" at_dropped)
    if(at_switch EQUAL -1 OR at_gdata EQUAL -1 OR at_read LESS at_gdata OR at_kept LESS at_read OR
       NOT at_dropped EQUAL -1 OR NOT size STREQUAL "1280x896" OR
       NOT out MATCHES "scene: MD_OPTION / SMD_OPTION_CARD_MENU \\(was MD_OPTION / SMD_OPTION_CARD_GDATA\\)" OR
       NOT ini MATCHES "\nwide_screen_request = pending\n")
      message(FATAL_ERROR "aspect_reload: 21:9 chosen, then the same card's game data (Normal) loaded again in "
                          "OPTIONS > Memory Card: no choice of the player, the request must stay pending (the game's "
                          "4:3 after the load, 1280x896: ${size}):\n${out}\n${ini}")
    endif()
    aspect_run(again start:30 "${boot}" 600)
    string(FIND "${out}" "${switched}" at_switch)
    string(FIND "${out}" "${still}" at_still)
    if(at_switch EQUAL -1 OR at_still EQUAL -1 OR NOT size STREQUAL "2240x896" OR
       NOT ini MATCHES "\nwide_screen_request = pending\n")
      message(FATAL_ERROR "aspect_reload: the next start must ask again: switch the game's Wide Screen on and widen "
                          "the attract race (2240x896: ${size}), the request still pending:\n${out}\n${ini}")
    endif()
    message("launcher aspect_reload: ok (21:9 chosen, the same card loaded again: the request kept; the next start "
            "switched on again)")
  elseif(MODE STREQUAL "aspect_other_card")
    # another card: game data in Normal, its save time a minute later than the new card's (card_later.txt)
    execute_process(COMMAND "${EXE}" --save "${OUT}/other" --data "$ENV{FZGX_DATA}" --headless --null-audio
                            --virtual-time --frames 5300 --input "${CMAKE_CURRENT_LIST_DIR}/card_later.txt"
                    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 0 OR NOT out MATCHES "card: rename slot A f_zero.000 -> f_zero.dat: READY")
      message(FATAL_ERROR "aspect_other_card: card_later.txt did not make the other card (exit ${rc}):\n${out}\n${err}")
    endif()
    file(COPY "${OUT}/other/card_a" DESTINATION "${OUT}/save")
    file(WRITE "${OUT}/save/memcard.ini" "slot_a = card_x\nslot_b = card_b\n")
    aspect_run(choose "script:${OUT}/choose.txt" "${CMAKE_CURRENT_LIST_DIR}/aspect_other_card.txt" 4900)
    string(FIND "${out}" "${switched}" at_switch)
    string(FIND "${out}" "expect memcard.ini contains \"slot_a = card_a\": ok" at_card_a)
    string(FIND "${out}" "card: read slot A f_zero.dat" at_read)
    string(FIND "${out}" "${kept}" at_kept)
    string(FIND "${out}" "scene: MD_OPTION / SMD_OPTION_WIDE (was MD_OPTION / SMD_OPTION_MENU)" at_page)
    string(FIND "${out}" "${dropped}" at_dropped)
    if(at_switch EQUAL -1 OR at_card_a LESS at_switch OR at_read LESS at_card_a OR at_kept LESS at_read OR
       at_page LESS at_kept OR at_dropped LESS at_page OR NOT EXISTS "${OUT}/save/card_x/8P-GFZE-f_zero.dat.gci" OR
       NOT ini MATCHES "\nwide_screen_request = none\n")
      message(FATAL_ERROR "aspect_other_card: 21:9 chosen on a new card, another card's game data (Normal) loaded: "
                          "the request must stay; then the player's Normal on OPTIONS > Screen Mode must drop it:\n"
                          "${out}\n${ini}")
    endif()
    aspect_run(after start:30 "${boot}" 600)
    string(FIND "${out}" "${switched}" at_switch)
    if(NOT at_switch EQUAL -1 OR NOT size STREQUAL "1280x896" OR NOT ini MATCHES "\nwide_screen_request = none\n")
      message(FATAL_ERROR "aspect_other_card: the next start must leave the game's Normal (4:3) as it is (attract "
                          "race 1280x896: ${size}):\n${out}\n${ini}")
    endif()
    message("launcher aspect_other_card: ok (another card loaded: the request kept; the player's Normal after it: "
            "dropped; the next start 4:3)")
  else()  # aspect_saved
    execute_process(COMMAND "${EXE}" --save "${OUT}/save" --data "$ENV{FZGX_DATA}" --headless --null-audio
                            --virtual-time --frames 3800
                            --input "${CMAKE_CURRENT_LIST_DIR}/../scenarios/wide_screen.txt"
                    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 0 OR NOT out MATCHES "scene: MD_OPTION / SMD_OPTION_SAVE_WAIT")
      message(FATAL_ERROR "aspect_saved: wide_screen.txt did not save Wide Screen (exit ${rc}):\n${out}\n${err}")
    endif()
    file(WRITE "${OUT}/save/settings.ini" "[graphics]\naspect_ratio = 21:9\nwide_screen_request = pending\n")
    aspect_run(saved start:30 "${boot}" 600)
    string(FIND "${out}" "${done}" at_done)
    string(FIND "${out}" "${on_already}" at_on)
    string(FIND "${out}" "${switched}" at_switch)
    if(at_done EQUAL -1 OR at_on EQUAL -1 OR NOT at_switch EQUAL -1 OR NOT size STREQUAL "2240x896" OR
       NOT ini MATCHES "\nwide_screen_request = none\n")
      message(FATAL_ERROR "aspect_saved: game data saved with Wide Screen on must end a pending request (the attract "
                          "race widened, 2240x896: ${size}):\n${out}\n${ini}")
    endif()
    message("launcher aspect_saved: ok (the game data loaded with Wide Screen on: the request is done)")
  endif()
  return()
else()
  message(FATAL_ERROR "unknown MODE ${MODE}")
endif()
if(gl AND err MATCHES "no usable OpenGL 4.1 core context")
  message("launcher test skipped: no usable OpenGL 4.1 core context")
  return()
endif()
if(NOT rc EQUAL 0 OR err MATCHES "PANIC|not decompiled yet|\\[vulkan error\\]")
  message(FATAL_ERROR "launcher ${MODE} failed (exit ${rc}):\n${out}\n${err}")
endif()
foreach(needle IN LISTS expect)
  string(FIND "${out}" "${needle}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "launcher ${MODE}: expected output missing: ${needle}\n${out}\n${err}")
  endif()
endforeach()
if(gl AND NOT base_mode STREQUAL "pages" AND NOT out MATCHES "graphics API: OpenGL")
  message(FATAL_ERROR "launcher ${MODE}: OpenGL did not run:\n${out}\n${err}")
endif()
# one "graphics API:" line per session log (the log's header; the launcher's Quit before it: main.cpp)
file(GLOB logs "${OUT}/save/logs/*.log")
foreach(log IN LISTS logs)
  file(READ "${log}" text)
  string(REGEX MATCHALL "[|!] graphics API: " lines "${text}")
  list(LENGTH lines n)
  if(n GREATER 1)
    message(FATAL_ERROR "launcher ${MODE}: ${n} \"graphics API:\" lines in the session log ${log}:\n${text}")
  endif()
  if(DEFINED log_expect AND NOT text MATCHES "${log_expect}")
    message(FATAL_ERROR "launcher ${MODE}: the session log ${log} does not match \"${log_expect}\":\n${text}")
  endif()
endforeach()
