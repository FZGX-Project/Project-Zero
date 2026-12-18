# The input thread in a real session (docs/INPUT_AND_SAVES.md "Threads / SDL" and "Older gamepads", docs/DIAGNOSTICS.md
# "Stalls"; ctest app_input_thread):
#   cmake -DEXE=<ProjectZero> -DOUT=<folder> -P check_input_thread.cmake
# Needs FZGX_DATA (skipped without). Two real-time runs from the boot (tests/app/stall_boot.txt; 240 and 150 frames: the
# game reaches the memory card prompt and reads the controllers every frame) in a window that is never shown
# (FZGX_HIDDEN_WINDOW=1, --null-audio), each with FZGX_TEST_VIRTUAL_PAD=slow:500@500: an SDL virtual gamepad whose update
# sleeps 500 ms every 0.5 s inside SDL_UpdateJoysticks, with SDL's joystick lock held - what SDL's gamepad detection did
# on a player's PC after a device change (DirectInput asking every HID device for its name: 150 ms to over 1 s). SDL's
# real gamepad drivers that open devices are off (SDL's hints as environment variables) and FZGX_TEST_VIRTUAL_PAD makes
# the program open only virtual gamepads, so the PC's own gamepads are left alone.
#   run 1 (the input thread, the default; DirectInput off: the default of scripted runs): the slow updates happen on the
#     input thread while the game keeps presenting: no stall line finds the game thread in the window event pump or in
#     a gamepad call; the game read the controllers during them, so the log says the controls stood still ("gamepads:
#     no update for N ms (SDL's device scan) - the controls kept their last state") and the input thread's end line
#     counts it;
#   run 2 (FZGX_INPUT_THREAD=0, the way before 0.2.1; DirectInput on by SDL_JOYSTICK_DIRECTINPUT=1, which wins over the
#     default): the same slow updates run inside the game thread's event pump (SDL_PollEvent): the stall catcher finds
#     the game thread there (the problem the input thread removes; this run shows the test can see it).
# On Linux the program has no DirectInput (its line says so) and no stall catcher yet (docs/BUILDING.md "Linux"): the
# DirectInput lines are Linux's, and run 2 checks the slow updates on the game thread without the stall line.
# The two runs take about 13 s together (the quick tier's 20 s rule; the second run is slower: the game waits there).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("input thread test skipped: FZGX_DATA not set")
  return()
endif()
set(input "${CMAKE_CURRENT_LIST_DIR}/stall_boot.txt")
if(CMAKE_HOST_WIN32)
  set(directinput_default "gamepads: DirectInput off \\(the default of scripted runs\\)")
  set(directinput_by_variable
      "gamepads: DirectInput on \\(the environment variable SDL_JOYSTICK_DIRECTINPUT=1 decides over [^\n]*: off\\)")
  set(stall_in_event_pump "stall: [^\n]*the game thread is in window event pump \\(SDL_PollEvent\\) for [0-9]+ ms")
else()
  set(directinput_default "gamepads: DirectInput off \\(the default of scripted runs; only Windows has DirectInput\\)")
  set(directinput_by_variable "${directinput_default}")
  set(stall_in_event_pump "")
endif()

# One run: its session log and its output in `out_var`.
function(input_run name thread directinput frames out_var)
  set(dir "${OUT}/${name}")
  file(REMOVE_RECURSE "${dir}")
  file(MAKE_DIRECTORY "${dir}/save")
  file(WRITE "${dir}/save/settings.ini" "[graphics]\nwindow_width = 1280\nwindow_height = 720\n")
  set(di)
  if(directinput)
    set(di SDL_JOYSTICK_DIRECTINPUT=1)
  endif()
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_HIDDEN_WINDOW=1 FZGX_STALL_PER_MINUTE=100
                          FZGX_INPUT_THREAD=${thread} FZGX_TEST_VIRTUAL_PAD=slow:500@500 ${di}
                          SDL_JOYSTICK_HIDAPI=0 SDL_XINPUT_ENABLED=0 SDL_JOYSTICK_RAWINPUT=0 SDL_JOYSTICK_WGI=0
                          SDL_JOYSTICK_GAMEINPUT=0
                          "${EXE}" --save "${dir}/save" --data "$ENV{FZGX_DATA}" --null-audio --frames ${frames}
                          --input "${input}"
                  TIMEOUT 100
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err ENCODING UTF8)
  if(NOT rc EQUAL 0 OR err MATCHES "PANIC|not decompiled yet|\\[vulkan error\\]")
    message(FATAL_ERROR "input thread (${name}): the run failed (exit ${rc}):\n${out}\n${err}")
  endif()
  file(GLOB logs "${dir}/save/logs/ProjectZero-*.log")
  list(LENGTH logs nlogs)
  if(NOT nlogs EQUAL 1)
    message(FATAL_ERROR "input thread (${name}): expected one session log in ${dir}/save/logs, found ${nlogs}")
  endif()
  file(READ "${logs}" log)
  set(${out_var} "${log}\n${out}" PARENT_SCOPE)
endfunction()

function(expect name text)
  foreach(re IN LISTS ARGN)
    if(NOT text MATCHES "${re}")
      message(FATAL_ERROR "input thread (${name}): no line matching: ${re}\n${text}")
    endif()
  endforeach()
endfunction()

# At least 3 slow updates during the run.
function(expect_slow name text)
  if(NOT text MATCHES "pad test: the virtual gamepad's update was slow ([0-9]+) times \\(500 ms each\\)")
    message(FATAL_ERROR "input thread (${name}): no count of the slow updates:\n${text}")
  endif()
  if(CMAKE_MATCH_1 LESS 3)
    message(FATAL_ERROR "input thread (${name}): only ${CMAKE_MATCH_1} slow updates happened (3 or more expected)")
  endif()
  message("input thread (${name}): ${CMAKE_MATCH_1} slow updates of 500 ms")
endfunction()

input_run(thread 1 OFF 240 text)
expect(thread "${text}"
       "${directinput_default}"
       "pad: gamepads are read on the input thread"
       "pad test: virtual gamepad attached \\(FZGX_TEST_VIRTUAL_PAD=slow:500@500\\)"
       "pad: gamepad connected: Project Zero test gamepad"
       "pad: controller 1 <- gamepad Project Zero test gamepad"
       "gamepads: no update for [0-9]+ ms \\(SDL's device scan\\) - the controls kept their last state"
       "pad: the input thread ran [0-9]+ s: [^\n]*times the controls stood still: [1-9]")
expect_slow(thread "${text}")
if(text MATCHES "stall: [^\n]*the game thread is in (window event pump|gamepad)[^\n]*")
  message(FATAL_ERROR "input thread (thread): the game thread waited for the gamepads:\n${CMAKE_MATCH_0}")
endif()

input_run(direct 0 ON 150 text)
expect(direct "${text}"
       "${directinput_by_variable}"
       "pad: gamepads are read on the game thread \\(FZGX_INPUT_THREAD=0"
       "pad: gamepad connected: Project Zero test gamepad"
       ${stall_in_event_pump})
expect_slow(direct "${text}")
if(text MATCHES "gamepads: no update for")
  message(FATAL_ERROR "input thread (direct): a \"no update\" line without the input thread:\n${text}")
endif()
message("input thread test passed")
