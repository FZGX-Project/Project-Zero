# The launcher with gamepads (docs/INPUT_AND_SAVES.md "Threads / SDL" and "Older gamepads", docs/SETTINGS.md; ctest
# app_launcher_gamepad):
#   cmake -DEXE=<ProjectZero> -DOUT=<folder> -DSCRIPT=<launcher_gamepad.txt> -P check_launcher_gamepad.cmake
# No game data needed. SDL's real gamepad drivers that open devices (HIDAPI, XInput, Raw Input, WGI, GameInput) are off
# (SDL's hints as environment variables) and FZGX_TEST_VIRTUAL_PAD makes the program open only SDL's virtual gamepads,
# so the PC's own gamepads are left alone; DirectInput is left to the setting (its detection only lists devices). A
# hidden window has no keyboard focus, so SDL would drop the gamepads' changes: SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS=1.
#   run 1: the launcher's test script SCRIPT (FZGX_LAUNCHER_TEST=script:FILE) with two identical virtual gamepads, the
#     first one's update sleeping 500 ms every 0.3 s: gamepad navigation with either gamepad changes the page (every
#     gamepad navigates), no frame waits for the slow updates, the Controls page's "Older gamepads (DirectInput)"
#     restarts SDL's gamepads with DirectInput on (both virtual gamepads come back with their ids: the log) and
#     settings.ini keeps it; DirectInput was off at the start (the default); then, with the mouse pointer resting on
#     the controller picture (the button test), gamepad presses do not navigate: no capture starts, controller 1 stays
#     plugged in with the keyboard (input.ini) and Older gamepads stays on; with the pointer off the picture they
#     navigate again (controller 1 switched off and on); and a pointer only parked on the picture's spot while a
#     gamepad moves to the Controls page does not stop that gamepad (it goes on to Saves);
#   run 2: the next start (FZGX_LAUNCHER_TEST=quit:10) reads it: DirectInput on before SDL starts.
# On Linux the program's DirectInput lines add that only Windows has DirectInput (the setting still restarts SDL's
# gamepads).
set(env SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS=1 SDL_JOYSTICK_HIDAPI=0 SDL_XINPUT_ENABLED=0 SDL_JOYSTICK_RAWINPUT=0
        SDL_JOYSTICK_WGI=0 SDL_JOYSTICK_GAMEINPUT=0)
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/save")
set(directinput_note "")
if(NOT CMAKE_HOST_WIN32)
  set(directinput_note "; only Windows has DirectInput")
endif()

function(run name out_var)
  execute_process(COMMAND ${CMAKE_COMMAND} -E env ${env} ${ARGN} "${EXE}" --save "${OUT}/save" --null-audio
                  TIMEOUT 60
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err ENCODING UTF8)
  if(NOT rc EQUAL 0 OR out MATCHES "FAILED" OR err MATCHES "failed:")
    message(FATAL_ERROR "launcher gamepad (${name}): the run failed (exit ${rc}):\n${out}\n${err}")
  endif()
  set(${out_var} "${out}\n${err}" PARENT_SCOPE)
endfunction()

function(expect name text)
  foreach(re IN LISTS ARGN)
    if(NOT text MATCHES "${re}")
      message(FATAL_ERROR "launcher gamepad (${name}): no line matching: ${re}\n${text}")
    endif()
  endforeach()
endfunction()

run(script text FZGX_LAUNCHER_TEST=script:${SCRIPT} FZGX_TEST_VIRTUAL_PAD=slow:500@300,pads:2)
expect(script "${text}"
       "gamepads: DirectInput off \\(the setting Older gamepads \\(DirectInput\\)${directinput_note}\\)"
       "pad test: virtual gamepad attached \\(FZGX_TEST_VIRTUAL_PAD=slow:500@300,pads:2: 2 identical ones\\)"
       "ui-dump: expect page graphics: ok"
       "ui-dump: expect page audio: ok"
       "ui-dump: expect 150 frames of at most 250 ms each: ok"
       "gamepads: DirectInput on \\(the setting changed: SDL's gamepads started again in [0-9]+ ms\\)"
       "ui-dump: expect 60 frames of at most 250 ms each: ok"
       "gamepads: SDL's gamepad update took [0-9]+ ms on the input thread")
# both gamepads were found again after the restart of SDL's gamepads and kept their ids (host_gamepads.h keep_id)
string(REGEX MATCHALL "Project Zero test gamepad is the one from before SDL's gamepads started again: it keeps its id"
       kept "${text}")
list(LENGTH kept n)
if(NOT n EQUAL 2)
  message(FATAL_ERROR "launcher gamepad (script): ${n} virtual gamepads kept their ids after the restart of SDL's "
                      "gamepads (2 expected):\n${text}")
endif()
string(REGEX MATCHALL "pad test: virtual gamepad attached" attached "${text}")
list(LENGTH attached n)
if(NOT n EQUAL 2)
  message(FATAL_ERROR "launcher gamepad (script): the virtual gamepad was attached ${n} times (2 expected: at the start "
                      "and after the restart of SDL's gamepads):\n${text}")
endif()
if(NOT text MATCHES "pad test: the virtual gamepad's update was slow ([1-9][0-9]*) times")
  message(FATAL_ERROR "launcher gamepad (script): no slow update of the virtual gamepad happened:\n${text}")
endif()
file(READ "${OUT}/save/settings.ini" ini)
if(NOT ini MATCHES "\\[controls\\][^[]*\nolder_gamepads = 1\n")
  message(FATAL_ERROR "launcher gamepad: settings.ini has no [controls] older_gamepads = 1:\n${ini}")
endif()
# the gamepad presses over the controller picture changed nothing in controller 1's settings
file(READ "${OUT}/save/input.ini" input_ini)
if(NOT input_ini MATCHES "\n\\[port1\\]\nenabled = 1\nkeyboard = 1\n")
  message(FATAL_ERROR "launcher gamepad: input.ini's [port1] is no longer enabled = 1, keyboard = 1 (a gamepad press "
                      "over the controller picture changed a setting):\n${input_ini}")
endif()

run(next text FZGX_LAUNCHER_TEST=quit:10 FZGX_TEST_VIRTUAL_PAD=none)
expect(next "${text}" "gamepads: DirectInput on \\(the setting Older gamepads \\(DirectInput\\)${directinput_note}\\)")
message("launcher gamepad test passed")
