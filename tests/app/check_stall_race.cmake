# The stall catcher in a race (docs/DIAGNOSTICS.md "Stalls"; ctest app_stall_catcher_race, full tier only: about 3
# minutes):
#   cmake -DEXE=<ProjectZero> -DOUT=<folder> -P check_stall_race.cmake
# Needs FZGX_DATA (skipped without); Windows only (elsewhere skipped, as app_stall_catcher). One real-time run of
# tests/scenarios/title_to_race.txt to frame 9900 (the time attack race runs from about frame 4195, the machine finishes
# at about frame 9174, the result comes at about frame 9610-9690 in real time) in a window that is never shown
# (FZGX_HIDDEN_WINDOW=1, --null-audio, 1280x720) with FZGX_STALL_PER_MINUTE=100 (every stall gets a full look: the
# checks below need the stacks, and on a busy PC other stalls could use up the 4 full looks a minute and turn one of
# them into a short line), with the development switch FZGX_TEST_STALL:
#   frame 1700 (the title screen's attract race, its race state SMD_GAME_RACE): ":idle" - the game thread stands still
#     for 400 ms at its next wait for the display with the scheduler and the retraces held back, the time counted as
#     idle (the whole program or the PC standing still while the game waits for the display) - a full look that is
#     neither "loading" nor "in a race" (the attract race counts as elsewhere). Its line may name a later frame, up to
#     49 later (the checks accept 1700-1749; the stack's fzgx_test_idle_freeze and the scene say which stall it is): the
#     freeze comes at the game thread's next idle sleep in a wait for the display (sched.cpp), and on a busy PC the game
#     is late with its frames - it finds the retrace already past and does not wait, while the retrace service
#     presents at safe points - for some pictures: a full ctest run had "after frame 1701", another "1711". The same
#     for 4500 and 4600 (4500-4549, 4600-4649);
#   frame 2900 (the course select): ":suspend-in-loading" 400 ms - at the catcher's first look at the next loading pause
#     (the machine select's, about frame 3068) a helper thread suspends the game thread for 400 ms, outside a disc read
#     (a slow read would be part of the game's loading): a loading pause that turns into a freeze of the whole program.
#     The second look finds that the retraces stopped and replaces the loading line by a full look that says so ("a
#     loading pause at the first look ..., then the retraces stopped");
#   frame 4300 (the race): ":idle-all" 600 ms and ":idle" 1 ms - the catcher's own thread alone stands still 600 ms
#     while the game goes on (the entries of one frame run in order and the idle freeze has one slot: the second sets
#     the game's freeze to 1 ms, the catcher's pause stays): the ring of the last 16 pictures wraps meanwhile, and that
#     gap must give no "over before the catcher looked" line (a check found a made-up 384 ms race stall there);
#   frame 4500 (the race): ":idle" as at 1700 - a full look "in a race", never "loading", with its evidence: the stack
#     in fzgx_test_idle_freeze, the page faults, the system's CPU use, and why it is no loading pause (a race ran, no
#     retraces came);
#   frame 4600 (the race): ":idle-all" - the same while the catcher's own thread stands still as long: a line "in a
#     race" that says the catcher's own thread did not run.
# The game's real loading pauses before GO (the name entry, the attract race's course, the menus, the course) still
# give "loading" lines (at least 4; 8 on an idle PC), each with the display retraces that came, the page faults and the
# system's CPU use; no line of the racing state is "loading". The game's loading pause when the race's result comes
# (game_race_result_init loads its pictures, about 330 ms after the last picture of the race, which still had the race
# state SMD_GAME_RACE) is a loading line "race state SMD_GAME_RACE, then race state SMD_GAME_RACE_RESULT, loading",
# never "in a race".
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("stall catcher race test skipped: FZGX_DATA not set")
  return()
endif()
set(dir "${OUT}")
file(REMOVE_RECURSE "${dir}")
file(MAKE_DIRECTORY "${dir}/save")
file(WRITE "${dir}/save/settings.ini" "[graphics]\nwindow_width = 1280\nwindow_height = 720\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_HIDDEN_WINDOW=1 FZGX_STALL_PER_MINUTE=100
                        "FZGX_TEST_STALL=400@1700:idle;400@2900:suspend-in-loading;600@4300:idle-all;1@4300:idle;400@4500:idle;400@4600:idle-all"
                        "${EXE}" --save "${dir}/save" --data "$ENV{FZGX_DATA}" --null-audio --frames 9900
                        --input "${CMAKE_CURRENT_LIST_DIR}/../scenarios/title_to_race.txt"
                TIMEOUT 420
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err ENCODING UTF8)
if(out MATCHES "stall catcher: not on this system yet")
  message("stall catcher race test skipped: the stall catcher is not on this system yet")
  return()
endif()
if(NOT rc EQUAL 0 OR err MATCHES "PANIC|not decompiled yet|\\[vulkan error\\]")
  message(FATAL_ERROR "stall catcher race test: the run failed (exit ${rc}):\n${out}\n${err}")
endif()
file(GLOB logs "${dir}/save/logs/ProjectZero-*.log")
list(LENGTH logs nlogs)
if(NOT nlogs EQUAL 1)
  message(FATAL_ERROR "stall catcher race test: expected one session log in ${dir}/save/logs, found ${nlogs}")
endif()
file(READ "${logs}" log)

set(expected
    "race: state SMD_GAME_RACE \\(was SMD_GAME_RACE_START\\)"
    "stall test: the game thread stops for 400 ms at frame 1700 \\(at its next wait for the display"
    "stall: [0-9]+ ms without a game picture \\(after frame 17[0-4][0-9], scene MD_TITLE / SMD_TITLE_DEMO, race state SMD_GAME_RACE\\): the game thread is[^\n]*\\(it waits\\) \\| stack: [^\n]*fzgx_test_idle_freeze[^\n]* \\| page faults \\+[0-9]+ \\| system CPU [0-9]+ % \\| idle [0-9]+ % of it, [0-9]+ of about [0-9]+ display retraces came \\(not a loading pause: a race ran and the retraces stopped\\)"
    "stall test: the game thread will be suspended for 400 ms at the next loading pause's first look \\(armed at frame 2900\\)"
    "stall test: the game thread is suspended for 400 ms from the first look at a loading pause"
    "stall: [0-9]+ ms without a game picture \\(after frame (29[0-9][0-9]|3[0-9][0-9][0-9]), scene [^\n]*\\): the game thread is[^\n]* \\| stack: [^\n]* \\| idle [0-9]+ % of it, [0-9]+ of about [0-9]+ display retraces came \\(a loading pause at the first look after [0-9]+ ms: idle [0-9]+ %, [0-9]+ of about [0-9]+ retraces; then the retraces stopped: [0-9]+ of about [0-9]+ since[^)\n]*\\)"
    "stall test: the game thread stops for 1 ms at frame 4300 \\(at its next wait for the display"
    "stall test: the game thread stops for 400 ms at frame 4500 \\(at its next wait for the display"
    "stall: [0-9]+ ms without a game picture \\(after frame 45[0-4][0-9], scene MD_GAME / [A-Z_]+, race state SMD_GAME_RACE, in a race\\): the game thread is[^\n]*\\(it waits\\) \\| stack: [^\n]*fzgx_test_idle_freeze[^\n]* \\| page faults \\+[0-9]+ \\| system CPU [0-9]+ % \\| idle [0-9]+ % of it, [0-9]+ of about [0-9]+ display retraces came \\(not a loading pause: a race ran and the retraces stopped\\)"
    "stall test: the game thread stops for 400 ms at frame 4600 \\(at its next wait for the display[^\n]*the catcher's own thread stands still as long\\)"
    "stall: [0-9]+ ms without a game picture[^\n]*\\(after frame 46[0-4][0-9], scene MD_GAME / [A-Z_]+, race state SMD_GAME_RACE, in a race\\)[^\n]*\\| the catcher's own thread did not run for [0-9]+ ms of it \\(it got no processor: the whole program or the PC stood still, or other work kept every processor busy\\)"
    "race: P1 finished: "
    "race: state SMD_GAME_RACE_RESULT \\(was SMD_GAME_RACE\\)")
foreach(re IN LISTS expected)
  if(NOT log MATCHES "${re}")
    message(FATAL_ERROR "stall catcher race test: the session log has no line matching: ${re}\n${log}")
  endif()
endforeach()
if(log MATCHES "race state SMD_GAME_RACE, loading\\)" OR log MATCHES "after frame (17[0-4][0-9]|45[0-4][0-9]|46[0-4][0-9]),[^\n]*, loading\\)")
  message(FATAL_ERROR "stall catcher race test: a stall in the racing state was taken for a loading pause:\n${log}")
endif()
if(log MATCHES "after frame 4(29[0-9]|3[0-3][0-9]),[^\n]*over before the catcher looked")
  message(FATAL_ERROR "stall catcher race test: the catcher's own pause at frame 4300 (the game went on) made up a stall:\n${log}")
endif()
# the result's loading pause: the stall after the last picture of the race (the frame before the session log's
# "race: state SMD_GAME_RACE_RESULT" line, which the log writes at the result's first picture)
if(NOT log MATCHES "([0-9]+) \\| race: state SMD_GAME_RACE_RESULT \\(was SMD_GAME_RACE\\)")
  message(FATAL_ERROR "stall catcher race test: no frame of the race's result in the session log:\n${log}")
endif()
math(EXPR last_race "${CMAKE_MATCH_1} - 1")
if(NOT log MATCHES "stall: [0-9]+ ms without a game picture \\(after frame ${last_race}, scene MD_GAME / [A-Z_]+, race state SMD_GAME_RACE, then race state SMD_GAME_RACE_RESULT, loading\\): the game's own pause")
  message(FATAL_ERROR "stall catcher race test: the result's loading pause after frame ${last_race} is no loading line:\n${log}")
endif()
if(log MATCHES "after frame ${last_race},[^\n]*in a race")
  message(FATAL_ERROR "stall catcher race test: the result's loading pause after frame ${last_race} was taken for a race stall:\n${log}")
endif()
string(REGEX MATCHALL
       "stall: [0-9]+ ms without a game picture \\(after frame [0-9]+, scene [^\n]*, loading\\): the game's own pause - it waited for the display without drawing \\(idle [0-9]+ % of it, [0-9]+ of about [0-9]+ display retraces; its CPU time [0-9]+ ms of [0-9]+ \\(it (waits|computes)\\)\\) \\| page faults \\+[0-9]+ \\| system CPU [0-9]+ %"
       loading "${log}")
list(LENGTH loading nloading)
if(nloading LESS 5)
  message(FATAL_ERROR "stall catcher race test: only ${nloading} loading lines (at least 4 before GO and the result's expected):\n${log}")
endif()
message("stall catcher race test: ${nloading} loading pauses (the result's after frame ${last_race} among them); the "
        "freezes in the attract race and the race are full looks with their evidence, never loading; a loading pause "
        "that turned into a freeze got a full look")
