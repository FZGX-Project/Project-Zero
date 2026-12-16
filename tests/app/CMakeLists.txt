# The application's diagnostics helpers and session log (src/app, docs/DIAGNOSTICS.md).
add_executable(test_diag test_diag.cpp ${PROJECT_SOURCE_DIR}/src/app/diag_util.cpp
                         ${PROJECT_SOURCE_DIR}/src/app/session_log.cpp)
target_include_directories(test_diag PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
target_link_libraries(test_diag PRIVATE fzgx_port)
add_test(NAME diag COMMAND test_diag)

# The crash reports' helpers (src/app/crash_util.h): names, formatting, the program's own symbol table, stack walks.
add_executable(test_crash test_crash.cpp ${PROJECT_SOURCE_DIR}/src/app/crash_util.cpp)
target_include_directories(test_crash PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
target_link_libraries(test_crash PRIVATE fzgx_port)
if(WIN32)
  target_link_libraries(test_crash PRIVATE dbghelp)
else()
  target_link_libraries(test_crash PRIVATE ${CMAKE_DL_LIBS})
endif()
add_test(NAME crash_helpers COMMAND test_crash)

# The stall catcher's markers and stack capture (src/app/stall.h, src/render/stall_marker.h, docs/DIAGNOSTICS.md
# "Stalls"): nested markers read from another thread, a sleeping helper thread's stack naming its function, stacks
# made to mislead the walk (it must end without reading outside its copy), the walk against the system's own, a first
# frame in an epilogue, threads that end around the capture, opening a thread by its id, the precise CPU time, and a
# module of "another program" (stall_test_foreign, built into a folder of its own) shown without its name when the
# privacy setting is off.
add_executable(test_stall test_stall.cpp ${PROJECT_SOURCE_DIR}/src/app/stall_stack.cpp
                          ${PROJECT_SOURCE_DIR}/src/app/crash_util.cpp)
target_include_directories(test_stall PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
target_link_libraries(test_stall PRIVATE fzgx_port)
if(WIN32)
  target_link_libraries(test_stall PRIVATE dbghelp)
  add_library(stall_test_foreign SHARED stall_foreign.c)
  set_target_properties(stall_test_foreign PROPERTIES PREFIX "" RUNTIME_OUTPUT_DIRECTORY
                                                                   ${CMAKE_CURRENT_BINARY_DIR}/foreign)
  add_dependencies(test_stall stall_test_foreign)
  target_compile_definitions(test_stall PRIVATE STALL_FOREIGN_DLL="$<TARGET_FILE:stall_test_foreign>")
else()
  target_link_libraries(test_stall PRIVATE ${CMAKE_DL_LIBS})
endif()
add_test(NAME stall_capture COMMAND test_stall)

# The application's settings model and the memory card slots file of a settings UI (src/app/settings.h,
# docs/SETTINGS.md).
add_executable(test_settings test_settings.cpp ${PROJECT_SOURCE_DIR}/src/app/settings.cpp)
target_include_directories(test_settings PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
target_link_libraries(test_settings PRIVATE fzgx_port)
# (0.4.0: a settings.ini of 0.3.0 as it wrote it, which must load with all its values and the new keys' defaults)
target_compile_definitions(test_settings PRIVATE FZGX_SETTINGS_V030="${CMAKE_CURRENT_SOURCE_DIR}/settings_v030.ini")
add_test(NAME app_settings COMMAND test_settings)

# The in-game menu's gamepad combination (src/app/ui/menu_combo.h): Back and Start within one SDL update, a button held
# from before, released buttons, one gamepad's buttons apart from another's.
add_executable(test_menu_combo test_menu_combo.cpp)
target_include_directories(test_menu_combo PRIVATE ${PROJECT_SOURCE_DIR}/src/app)
target_link_libraries(test_menu_combo PRIVATE fzgx_port)
add_test(NAME app_menu_combo COMMAND test_menu_combo)

# The launcher (src/app/ui, docs/SETTINGS.md "Tests"): its pages drawn headless, a script of clicks and keys that
# remaps controls and hotkeys, the launcher in a hidden window that quits, one that starts the game (FZGX_DATA), and
# one that starts the game and opens and closes the in-game menu in it, and one whose menu restarts the program
# (FZGX_DATA). The graphics API (docs/SETTINGS.md "Graphics API"): the same on OpenGL (*_gl; window_gl: chosen by
# settings.ini), the fallback to OpenGL when Vulkan fails in a player's start (fallback*, FZGX_FORCE_VULKAN_FAIL),
# none in headless and scripted runs (no_fallback_*: they stop with "<API> could not start: <reason>" and a non-zero
# exit code),
# no API at all (no_graphics), the launcher's Start game switching to the API chosen in it, and back when that cannot
# start (switch*), and the in-game menu's choice of the API with Restart now (menu_api*). The ultrawide aspect ratio
# chosen in the launcher switches the game's Wide Screen option on and the request is kept in settings.ini until the
# game has saved it (docs/WIDESCREEN.md): the next start asks again while the game data is in Normal
# (aspect), the player's Normal set in the game's options drops it (aspect_normal: the next start stays 4:3), game
# data saved with Wide Screen ends it (aspect_saved), a memory card load is no choice of the player: the same card
# loaded again keeps it (aspect_reload: the next start widened again), another card's game data too, and the player's
# Normal after it drops it (aspect_other_card); about 10-40 s each alone, up to 60 s in the whole suite. The
# OpenGL tests are skipped without an OpenGL 4.1 core context (tests/app/run_launcher.cmake).
if(TARGET fzgx)
  foreach(mode pages script window start menu restart pages_gl window_gl start_gl menu_gl restart_gl fallback
               fallback_start no_fallback_headless no_fallback_scripted no_fallback_renderer no_fallback_scenario
               no_graphics switch switch_fail switch_fail_vk menu_api menu_api_gl menu_api_fallback aspect
               aspect_normal aspect_saved aspect_reload aspect_other_card)
    add_test(NAME app_launcher_${mode}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DMODE=${mode}
                     -DOUT=${CMAKE_CURRENT_BINARY_DIR}/launcher_${mode}
                     -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/launcher_script.txt
                     -DMENU_SCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/ingame_menu_window.txt
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/run_launcher.cmake)
    set_tests_properties(app_launcher_${mode} PROPERTIES TIMEOUT 120 SKIP_REGULAR_EXPRESSION "launcher test skipped")
    if(mode MATCHES "^aspect")  # (two or three game runs each)
      set_tests_properties(app_launcher_${mode} PROPERTIES TIMEOUT 300)
    endif()
  endforeach()
endif()

# The in-game menu (docs/SETTINGS.md "Tests", tests/app/check_ingame_menu.cmake): a race with the menu opened and
# closed by an input script's "!menu=FILE" gives the same game state (state log) and sound as without it, its change
# of the internal resolution shows in the pictures after it, and a key remapped in it presses the button in the game.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(TARGET fzgx AND Python3_FOUND)
  add_test(NAME app_ingame_menu
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPYTHON=${Python3_EXECUTABLE} -DSRC=${PROJECT_SOURCE_DIR}
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/ingame_menu -P ${CMAKE_CURRENT_SOURCE_DIR}/check_ingame_menu.cmake)
  set_tests_properties(app_ingame_menu PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "menu test skipped")
endif()

# The ultrawide option switches the game's own Wide Screen option on (docs/WIDESCREEN.md "The game's Wide Screen
# option", tests/app/ingame_menu_wide.txt, about 20 s): the in-game menu at the title sets 21:9 and the HUD at the
# screen's edges (menu_wide.txt); the game's OPTIONS > Screen Mode page then has Wide Screen as the game data's mode
# (no "Save changes?" after LEFT RIGHT A B), and the time attack race after it is widened (last frame 2240 x 896).
if(TARGET fzgx)
  add_test(NAME app_ingame_menu_wide
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/ingame_menu_wide.txt
                   -DFRAMES=6500 -DOUT=${CMAKE_CURRENT_BINARY_DIR}/ingame_menu_wide -DEXPECT_FRAME_SIZE=2240x896
                   -P ${PROJECT_SOURCE_DIR}/tests/scenarios/run_scenario.cmake)
  set_tests_properties(app_ingame_menu_wide PROPERTIES TIMEOUT 300 SKIP_REGULAR_EXPRESSION "scenario skipped")
  fzgx_scenario_test(app_ingame_menu_wide ${CMAKE_CURRENT_SOURCE_DIR}/ingame_menu_wide.txt)
endif()

# The stall catcher in a real-time session (docs/DIAGNOSTICS.md "Stalls", tests/app/check_stall.cmake, three runs,
# about 32 s): in a window that is never shown, FZGX_TEST_STALL stops the game thread for 600 ms inside a named marker,
# busy in a named function, waiting for the game's baton held by a test game context, while the catcher is told the
# window is minimized, and at its wait for the display with the scheduler and the retraces held back (not a loading
# pause); the session log must name each, and a loading pause whose disc read is held 200 ms (a slow disc) must stay
# a loading line. A second run with the privacy setting name_other_programs off must name no other programs (and the
# catcher's own thread standing still is said), and a loading pause over the loading lines' limit that turns into a
# freeze must still get its line; a third ends the program while the watchdog
# thread is stuck on its way out, which must not keep the program from ending. Skipped without FZGX_DATA and where the
# catcher is not available (not Windows: it says so at start).
# app_stall_catcher_race (tests/app/check_stall_race.cmake, about 3 minutes, full tier only): title to race and its
# result in real time; freezes in the title's attract race (elsewhere) and in the race ("in a race") are never loading
# pauses, while the real loading pauses before GO and the one when the race's result comes still are; a loading pause
# that turns into a freeze gets a full look.
if(TARGET fzgx)
  add_test(NAME app_stall_catcher
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DOUT=${CMAKE_CURRENT_BINARY_DIR}/stall_catcher
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/check_stall.cmake)
  set_tests_properties(app_stall_catcher PROPERTIES TIMEOUT 200 SKIP_REGULAR_EXPRESSION "stall catcher test skipped")
  add_test(NAME app_stall_catcher_race
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DOUT=${CMAKE_CURRENT_BINARY_DIR}/stall_catcher_race
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/check_stall_race.cmake)
  set_tests_properties(app_stall_catcher_race PROPERTIES TIMEOUT 540 SKIP_REGULAR_EXPRESSION
                                                         "stall catcher race test skipped")
endif()

# The frame-rate counter (docs/SETTINGS.md "The frame-rate counter", tests/app/check_fps_counter.cmake, about 10 s each):
# in a hidden window from the boot towards the title, its hotkey F10 (posted as Windows sends it) shows it in the
# top-right corner with the details, the in-game menu moves it to the bottom-left corner with the fps only, F10 hides
# it; the choices are saved; a scripted run without FZGX_FPS_TEST=1 never shows it; the game's pictures are identical
# either way. On Vulkan and on OpenGL (skipped without an OpenGL 4.1 core context).
if(TARGET fzgx)
  foreach(api vulkan opengl)
    set(name app_fps_counter)
    if(api STREQUAL "opengl")
      set(name app_fps_counter_gl)
    endif()
    add_test(NAME ${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DRENDERER=${api}
                     -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/fps_counter.txt -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${name}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/check_fps_counter.cmake)
    set_tests_properties(${name} PROPERTIES TIMEOUT 180 SKIP_REGULAR_EXPRESSION "fps counter test skipped")
  endforeach()
  # ... with edge smoothing (MSAA 4x on Vulkan, supersampling 4x on OpenGL; docs/RENDERER.md "Edge smoothing"): the
  # details name it; a window's presents of a multisampled EFB
  foreach(api vulkan opengl)
    set(name app_fps_counter_msaa)
    set(edge msaa4)
    if(api STREQUAL "opengl")
      set(name app_fps_counter_ssaa_gl)
      set(edge ssaa4)
    endif()
    add_test(NAME ${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DRENDERER=${api} -DEDGE=${edge}
                     -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/fps_counter.txt -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${name}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/check_fps_counter.cmake)
    set_tests_properties(${name} PROPERTIES TIMEOUT 180 SKIP_REGULAR_EXPRESSION "fps counter test skipped")
  endforeach()
  # ... with post-process smoothing (docs/RENDERER.md "Post-process smoothing"): SMAA named in the details
  # (app_fps_counter_smaa), and not named when it cannot run (app_fps_counter_smaa_fail: FZGX_FORCE_SMAA_FAIL=1, SMAA's
  # textures "cannot be made"; the counter shows what runs, not the setting)
  foreach(fail 0 1)
    set(name app_fps_counter_smaa)
    if(fail)
      set(name app_fps_counter_smaa_fail)
    endif()
    add_test(NAME ${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPOST=smaa -DSMAA_FAIL=${fail}
                     -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/fps_counter.txt -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${name}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/check_fps_counter.cmake)
    set_tests_properties(${name} PROPERTIES TIMEOUT 180 SKIP_REGULAR_EXPRESSION "fps counter test skipped")
  endforeach()
endif()

# Anti-aliasing that cannot run (docs/RENDERER.md "Anti-aliasing", tests/app/check_aa_fallbacks.cmake, four runs of
# the boot, about 5-10 s): edge smoothing that went off because its multisampled EFB could not be made
# (FZGX_FORCE_EDGE_FAIL=1) runs again when the in-game menu changes the internal resolution (Vulkan only); SMAA whose
# textures cannot be made (FZGX_FORCE_SMAA_FAIL=1) leaves the pictures unsmoothed, FXAA chosen after it still smooths
# them, and the input script's "!expect-post=smaa" fails meanwhile (it checks what runs). app_aa_fallbacks_gl: the
# post-process part on OpenGL (skipped without an OpenGL 4.1 core context).
if(TARGET fzgx)
  foreach(api vulkan opengl)
    set(name app_aa_fallbacks)
    if(api STREQUAL "opengl")
      set(name app_aa_fallbacks_gl)
    endif()
    add_test(NAME ${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DRENDERER=${api} -DSRC=${PROJECT_SOURCE_DIR}
                     -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${name} -P ${CMAKE_CURRENT_SOURCE_DIR}/check_aa_fallbacks.cmake)
    set_tests_properties(${name} PROPERTIES TIMEOUT 180 SKIP_REGULAR_EXPRESSION "aa fallbacks test skipped")
  endforeach()
endif()

# The input thread in a real-time session (docs/INPUT_AND_SAVES.md "Threads / SDL", tests/app/check_input_thread.cmake,
# two runs, about 12 s): in a window that is never shown, an SDL virtual gamepad whose update sleeps 500 ms every 0.5 s
# (FZGX_TEST_VIRTUAL_PAD, as SDL's gamepad detection did on a player's PC); with the input thread no stall line finds the
# game thread in the window event pump or a gamepad call, and the log says the controls stood still; with
# FZGX_INPUT_THREAD=0 (the way before 0.2.1) the stall catcher finds it in the event pump. "Older gamepads": DirectInput
# off in the first run, on in the second. The PC's real gamepads are left alone. Skipped without FZGX_DATA.
# The launcher with gamepads (tests/app/check_launcher_gamepad.cmake, about 5-8 s; no game data needed): two virtual
# gamepads navigate the pages, each of them (the UI's gamepad navigation from the input thread's snapshot, every gamepad
# merged), the launcher keeps drawing while the first one's update is slow, the Controls page's "Older gamepads
# (DirectInput)" restarts SDL's gamepads (both gamepads come back with their ids) and is read at the next start.
if(TARGET fzgx)
  add_test(NAME app_input_thread
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DOUT=${CMAKE_CURRENT_BINARY_DIR}/input_thread
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/check_input_thread.cmake)
  set_tests_properties(app_input_thread PROPERTIES TIMEOUT 240 SKIP_REGULAR_EXPRESSION "input thread test skipped")
  add_test(NAME app_launcher_gamepad
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DOUT=${CMAKE_CURRENT_BINARY_DIR}/launcher_gamepad
                   -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/launcher_gamepad.txt
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/check_launcher_gamepad.cmake)
  set_tests_properties(app_launcher_gamepad PROPERTIES TIMEOUT 120)
endif()
