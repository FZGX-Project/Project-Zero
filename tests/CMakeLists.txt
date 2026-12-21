add_executable(test_extract test_extract.cpp)
target_link_libraries(test_extract PRIVATE fzgx_extract)
add_test(NAME extract COMMAND test_extract ${CMAKE_CURRENT_BINARY_DIR}/extract_scratch)

# The scenario scripts' registry (0.7.0; docs/PROBLEMS.md "Markers"). CMake has no property that gives a test's
# command, so each test that runs an input script says so where it is added (here and in the subdirectories):
#   fzgx_scenario_test(<test> <script>): <test> runs <script> through tests/scenarios/run_scenario.cmake (also through
#     run_v040_tex.cmake, which includes it), which reads the script's known-problem markers; the deferred labeller at
#     the end of this file gives <test> the label known_problem when the script has one.
#   fzgx_scenario_scripts_used(<test> <script>...): <test> runs these scripts in a check file of its own
#     (check_*.cmake, compare runs, a script the check file uses by default) that does not read the markers; a test of
#     this kind that shows a known problem gets WILL_FAIL (or a check of its own) and the label known_problem where it
#     is added, with the P-NNN in a comment (docs/PROBLEMS.md).
#   fzgx_scenario_scripts_elsewhere(<system> <script>...): the tests that run these scripts exist only in <system>'s
#     build (Windows: they test Windows' own parts); another system's build lists them in fzgx_scenarios.txt as
#     "(<system> only)" instead of stopping the configure step.
# <script> is a file name in tests/scenarios or a full path. The labeller's every-scenario check wants every
# tests/scenarios/*.txt registered by one of these (0.7.0; the end of this file).
function(fzgx_register_scenario_script test kind script)
  if(NOT IS_ABSOLUTE "${script}")
    set(script "${PROJECT_SOURCE_DIR}/tests/scenarios/${script}")
  endif()
  get_filename_component(script "${script}" ABSOLUTE)
  if(NOT EXISTS "${script}")
    message(FATAL_ERROR "the scenario script ${script} of the test ${test} does not exist")
  endif()
  set_property(GLOBAL APPEND PROPERTY FZGX_SCENARIO_SCRIPTS "${CMAKE_CURRENT_SOURCE_DIR}|${test}|${kind}|${script}")
  # (a marker added to or taken from the script labels the test again at the next build)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${script}")
endfunction()
function(fzgx_scenario_test test script)
  fzgx_register_scenario_script("${test}" run "${script}")
endfunction()
function(fzgx_scenario_scripts_used test)
  foreach(script IN LISTS ARGN)
    fzgx_register_scenario_script("${test}" check "${script}")
  endforeach()
endfunction()
function(fzgx_scenario_scripts_elsewhere system)
  foreach(script IN LISTS ARGN)
    if(NOT IS_ABSOLUTE "${script}")
      set(script "${PROJECT_SOURCE_DIR}/tests/scenarios/${script}")
    endif()
    get_filename_component(script "${script}" ABSOLUTE)
    if(NOT EXISTS "${script}")
      message(FATAL_ERROR "the scenario script ${script} (${system} only) does not exist")
    endif()
    set_property(GLOBAL PROPERTY "FZGX_SCRIPT_ELSEWHERE_${script}" "${system}")
  endforeach()
endfunction()

# The sweep (0.8.0; the test tiers at the end of this file): breadth runs too long for every version (the interview and
# ending of every machine, the staff ghosts of the four cups after Ruby: hours of runs), run once in a version's check
# and again for the 1.0.0 release candidate, in a build folder of their own:
#   cmake -DFZGX_SWEEP_TESTS=ON ...; ctest -L "^sweep$" -j 6
# Their scripts live in tests/scenarios/sweep/. A sweep test is added only when the option is on and is named to the
# tiers in either case:
#   if(FZGX_SWEEP_TESTS)
#     add_test(NAME <test> ...)  fzgx_scenario_timeout(<test> FRAMES)  fzgx_scenario_test(<test> sweep/<script>.txt)
#   endif()
#   fzgx_sweep_test(<test>)
# The labeller gives it the label `sweep` ONLY (never full, long or quick, so S1 - the full tier and the long group -
# is the same with the option on or off; a marker in its script still adds known_problem); with the option off the
# test is listed in <build>/fzgx_tests.txt as "<test> sweep,off", so the STATUS checklist may name it
# (tools/test/check_problems.py). The every-scenario check counts tests/scenarios/sweep/*.txt only with the option on.
option(FZGX_SWEEP_TESTS "Add the sweep tests (label sweep: hours of breadth runs, tests/scenarios/sweep)" OFF)
function(fzgx_sweep_test)
  foreach(test IN LISTS ARGN)
    set_property(GLOBAL APPEND PROPERTY FZGX_SWEEP_TEST_NAMES "${test}")
  endforeach()
endfunction()

if(FZGX_BUILD_GAME)
  add_subdirectory(app)
  add_subdirectory(port)
  add_subdirectory(audio)
  add_subdirectory(game)
endif()
if(TARGET fzgx_render)
  add_subdirectory(render)
endif()

# Scripted native sessions of the game (tests/scenarios, input format: src/app/input_script.h); they need
# FZGX_DATA=<extracted data folder> and are skipped without it. The race scenarios drive with the self-adjusting
# development drivers ("!autopilot", "!pilot") and key their actions to game events ("!wait-finish", "!wait-race",
# "!wait-scene=...": the frames after a wait count from the event), end with "!end" and check what they show with
# "# expect:" lines (run_scenario.cmake); their FRAMES is only the limit (a race that ends later still fits).
# Each scenario's time limit follows from its FRAMES (fzgx_scenario_timeout): a headless run makes 250-400 frames a
# second alone and 100-200 with ctest -j 8; the limit allows 25 a second (ctest -j 8 beside a build, other tests or a
# second ctest), at least 120 s. A run that hangs ends sooner with a hang report (the watchdog, docs/DIAGNOSTICS.md).
# A scenario of 50,000 frames or more (3-4 minutes alone, 5-9 in a parallel run) also gets the label `long` (0.7.0,
# the test tiers at the end of this file).
function(fzgx_scenario_timeout test frames)
  math(EXPR seconds "${frames} / 25")
  if(seconds LESS 120)
    set(seconds 120)
  endif()
  if(APPLE)  # a MacBook's graphics chip, which two tests at a time share
    math(EXPR seconds "${seconds} * 3")
  endif()
  set_tests_properties(${test} PROPERTIES TIMEOUT ${seconds})
  if(frames GREATER_EQUAL 50000)
    set_property(TEST ${test} APPEND PROPERTY LABELS long)
  endif()
endfunction()
if(TARGET fzgx)
  # The processor check (src/app/cpu_check.h): on a processor without FMA3 (simulated with FZGX_FAKE_CPU_WITHOUT_FMA)
  # the program says so and stops before any game code runs; no game data needed.
  add_test(NAME app_cpu_check
           COMMAND ${CMAKE_COMMAND} -E env FZGX_FAKE_CPU_WITHOUT_FMA=1 $<TARGET_FILE:fzgx> --headless
                   --save ${CMAKE_CURRENT_BINARY_DIR}/app_cpu_check)
  set_tests_properties(app_cpu_check PROPERTIES PASS_REGULAR_EXPRESSION "needs an x86-64 processor with the FMA3"
                                                TIMEOUT 60)

  # title -> time attack -> a whole race (the computer drives: "!autopilot") -> result, record name, ghost saved to
  # memory card A -> quit (about 45 s). It runs twice (in parallel with ctest -j) and
  # scenario_title_to_race_same checks that both runs wrote identical memory cards, last frames and audio
  # (virtual time is deterministic, including the clock and the calendar).
  set(ttr ${CMAKE_CURRENT_BINARY_DIR}/scenario_title_to_race)
  foreach(run IN ITEMS 1 2)
    if(run EQUAL 1)
      set(name scenario_title_to_race)
    else()
      set(name scenario_title_to_race_again)
    endif()
    add_test(NAME ${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                     -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/title_to_race.txt -DFRAMES=14000
                     -DOUT=${ttr}/run${run} -DEXPECT_FILE=card_a/*-fzg*.gci
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                                            FIXTURES_SETUP scenario_title_to_race_runs)
    fzgx_scenario_timeout(${name} 14000)
    fzgx_scenario_test(${name} title_to_race.txt)
  endforeach()
  add_test(NAME scenario_title_to_race_same
           COMMAND ${CMAKE_COMMAND} -DA=${ttr}/run1 -DB=${ttr}/run2
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/compare_runs.cmake)
  set_tests_properties(scenario_title_to_race_same PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                                                              FIXTURES_REQUIRED scenario_title_to_race_runs)
  # The same session with the OpenGL backend (--renderer opengl; docs/RENDERER.md "OpenGL backend"), with the
  # driver's optional features and as plain OpenGL 4.1 (FZGX_GL_PLAIN41=1): the game must not notice the graphics API -
  # the memory cards (the ghost), the settings, the last frame and the audio equal the Vulkan run's
  # (scenario_title_to_race_gl_same; on Linux the last frame within rounding: compare_gl_runs.cmake). Skipped without
  # OpenGL 4.1. Each OpenGL run is the fixture of its own comparison
  # only (scenario_title_to_race_gl_runs, scenario_title_to_race_gl_plain41_runs), so that `ctest -L quick` runs the
  # OpenGL session without the plain 4.1 one (the test tiers at the end of this file).
  foreach(plain IN ITEMS 0 1)
    set(name scenario_title_to_race_gl)
    if(plain)
      set(name scenario_title_to_race_gl_plain41)
    endif()
    add_test(NAME ${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                     -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/title_to_race.txt -DFRAMES=14000
                     -DOUT=${ttr}/gl${plain} -DEXPECT_FILE=card_a/*-fzg*.gci -DRENDERER=opengl
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(${name} PROPERTIES
                         SKIP_REGULAR_EXPRESSION "scenario skipped;no usable OpenGL 4.1 core context"
                         ENVIRONMENT FZGX_GL_PLAIN41=${plain} FIXTURES_SETUP ${name}_runs)
    fzgx_scenario_timeout(${name} 14000)
    fzgx_scenario_test(${name} title_to_race.txt)
    if(LINUX)
      # Linux: the pictures may differ by rounding (Mesa's two drivers; compare_gl_runs.cmake), the rest is identical
      find_package(Python3 COMPONENTS Interpreter QUIET)
      set(gl_rounding_levels 8)        # a pixel's difference that still counts as rounding
      set(gl_rounding_max_share 0.01)  # % of a picture's pixels that may differ more (the Steam Deck: 0.001 %)
      add_test(NAME ${name}_same
               COMMAND ${CMAKE_COMMAND} -DA=${ttr}/run1 -DB=${ttr}/gl${plain} -DPYTHON=${Python3_EXECUTABLE}
                       -DCOMPARE=${PROJECT_SOURCE_DIR}/tools/render/compare_dumps.py -DTOLERANCE=${gl_rounding_levels}
                       -DMAX_OVER_SHARE=${gl_rounding_max_share}
                       -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/compare_gl_runs.cmake)
    else()
      add_test(NAME ${name}_same
               COMMAND ${CMAKE_COMMAND} -DA=${ttr}/run1 -DB=${ttr}/gl${plain}
                       -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/compare_runs.cmake)
    endif()
    set_tests_properties(${name}_same PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                         FIXTURES_REQUIRED "scenario_title_to_race_runs;${name}_runs")
  endforeach()

  # Edge smoothing (docs/RENDERER.md "Edge smoothing"; scenarios/edge_race.txt: the start of the time attack race of
  # title_to_race.txt and 600 frames of it, about 15 s headless): each mode twice with the race's pictures every 200
  # frames. Vulkan, MSAA 4x: the two runs must be identical (scenario_edge_msaa4_same: a multisampled EFB is
  # deterministic too); supersampling 4x once. OpenGL (MSAA 4x, supersampling 4x, MSAA 4x on plain OpenGL 4.1): the
  # memory cards, the audio and the number of pictures must be identical, the pictures may differ a little in a few
  # pixels (*_gl_same, compare_edge_runs.cmake with compare_pictures): OpenGL's multisampled blending is not
  # reproducible to the last level (docs/RENDERER.md "Edge smoothing", "OpenGL: a few edge pixels vary"); with
  # FZGX_GL_EDGE_ALIASED_BLENDS=1 (blended draws without multisampling) two OpenGL runs with supersampling 4x must be
  # identical (scenario_edge_ssaa4_gl_exact_same: everything else of OpenGL's edge smoothing is deterministic).
  # scenario_edge_switch (scenarios/edge_switch.txt): the edge smoothing switched every 100 frames during the race
  # ("!edge-smoothing=MODE", as the in-game menu does it) through MSAA 4x, supersampling 8x, MSAA 2x, off, supersampling
  # 4x and MSAA 8x; on Vulkan and OpenGL.
  add_executable(compare_pictures scenarios/compare_pictures.cpp)
  target_link_libraries(compare_pictures PRIVATE SDL3::SDL3)
  set(edge ${CMAKE_CURRENT_BINARY_DIR}/scenario_edge)
  # macOS: Apple's GPUs have 4 samples at most, so the modes with 8 run with 4 (their expectations in a copy of the
  # script)
  set(edge_switch_script ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/edge_switch.txt)
  if(APPLE)
    file(READ ${edge_switch_script} text)
    string(REGEX REPLACE "(!expect-edge=|in use: )([ms]saa)8" "\\1\\24" text "${text}")
    set(edge_switch_script ${CMAKE_CURRENT_BINARY_DIR}/edge_switch_macos.txt)
    file(WRITE ${edge_switch_script} "${text}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS scenarios/edge_switch.txt)
  endif()
  set(edge_pairs msaa4 msaa4_gl ssaa4_gl msaa4_gl_plain41 ssaa4_gl_exact)
  foreach(t IN ITEMS msaa4 msaa4_again ssaa4 msaa4_gl msaa4_gl_again ssaa4_gl ssaa4_gl_again msaa4_gl_plain41
                     msaa4_gl_plain41_again ssaa4_gl_exact ssaa4_gl_exact_again switch switch_gl)
    string(REGEX MATCH "^(msaa4|ssaa4|switch)" mode "${t}")
    set(script edge_race.txt)
    set(script_file ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${script})
    set(args -DEDGE=${mode} -DDUMP_EVERY=200 -DDUMP_FROM=4200)
    if(mode STREQUAL "switch")
      set(script edge_switch.txt)
      set(script_file ${edge_switch_script})
      set(args -DDUMP_EVERY=50 -DDUMP_FROM=4250)
    endif()
    set(plain 0)
    if(t MATCHES "_gl")
      list(APPEND args -DRENDERER=opengl)
      if(t MATCHES "_plain41")
        set(plain 1)
      endif()
    endif()
    set(aliased 0)
    if(t MATCHES "_exact")
      set(aliased 1)
    endif()
    add_test(NAME scenario_edge_${t}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${script_file}
                     -DFRAMES=5000 -DOUT=${edge}/${t} ${args} -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(scenario_edge_${t} PROPERTIES
                         SKIP_REGULAR_EXPRESSION "scenario skipped;no usable OpenGL 4.1 core context"
                         ENVIRONMENT "FZGX_GL_PLAIN41=${plain};FZGX_GL_EDGE_ALIASED_BLENDS=${aliased}")
    fzgx_scenario_timeout(scenario_edge_${t} 5000)
    fzgx_scenario_test(scenario_edge_${t} ${script})
  endforeach()
  foreach(t IN LISTS edge_pairs)
    set_tests_properties(scenario_edge_${t} scenario_edge_${t}_again PROPERTIES FIXTURES_SETUP scenario_edge_${t}_runs)
    if(t MATCHES "_gl" AND NOT t MATCHES "_exact")
      # OpenGL, of a picture's 1280x896 pixels: MSAA at most 570 (0.05 %) by 3 levels (measured: up to 44 pixels by 1,
      # the plain 4.1 path up to 18), supersampling at most 3440 (0.3 %) by 6 levels (measured: up to 655 pixels by up
      # to 3; 3 levels seen more than once, so 3 levels of margin)
      set(tolerance -DMAX_LEVEL=3 -DMAX_PIXELS=570)
      if(t MATCHES "^ssaa")
        set(tolerance -DMAX_LEVEL=6 -DMAX_PIXELS=3440)
      endif()
      add_test(NAME scenario_edge_${t}_same
               COMMAND ${CMAKE_COMMAND} -DA=${edge}/${t} -DB=${edge}/${t}_again
                       -DCOMPARE=$<TARGET_FILE:compare_pictures> ${tolerance}
                       -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/compare_edge_runs.cmake)
    else()
      add_test(NAME scenario_edge_${t}_same
               COMMAND ${CMAKE_COMMAND} -DA=${edge}/${t} -DB=${edge}/${t}_again
                       -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/compare_runs.cmake)
    endif()
    set_tests_properties(scenario_edge_${t}_same PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                                                            FIXTURES_REQUIRED scenario_edge_${t}_runs)
  endforeach()
  # The OpenGL backend's shader embedding (src/render/gl/embed_glsl.cmake, used for post-process smoothing's shaders)
  # expands every #include line, also two on consecutive lines (under 1 s)
  add_test(NAME render_gl_embed_includes
           COMMAND ${CMAKE_COMMAND} -DEMBED=${PROJECT_SOURCE_DIR}/src/render/gl/embed_glsl.cmake
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/render_gl_embed_includes
                   -P ${PROJECT_SOURCE_DIR}/src/render/gl/check_embed_glsl.cmake)

  # The race modes (menu tour, part 1; 30-45 s headless each): Grand Prix (Ruby cup novice: first race, results,
  # standings, start of the second race), Practice (Big Blue, Fire Stingray, 3 computer rivals, back to the mode
  # select) and VS battle with 2 players (split screen, results, winner ceremony, back to the mode select). They check
  # the exit code, the game data save created at boot and their "# expect:" lines (the race finished, its result).
  # practice_lateral_shift (about 15 s) loads SAND OCEAN Lateral Shift, whose models, collision data and background
  # need the race heaps' extra room (game.c GAME_BLOCK_PORT_EXTRA).
  # The problem report key ("!report" = F12, docs/DIAGNOSTICS.md) during the race of practice_lateral_shift: the
  # report's files (run_scenario.cmake EXPECT_REPORT; about 20 s).
  add_test(NAME scenario_problem_report
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/problem_report.txt
                   -DFRAMES=6000 -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_problem_report -DEXPECT_REPORT=ON
                   -DEXPECT_FILE=card_a/*-f_zero.dat.gci -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
  set_tests_properties(scenario_problem_report PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
  fzgx_scenario_timeout(scenario_problem_report 6000)
  fzgx_scenario_test(scenario_problem_report problem_report.txt)
  # The same script without --problem-reports (1.0.1: problem reports are off without it): its "!report" makes no
  # report and the output says why (run_scenario.cmake EXPECT_NO_REPORT; about 20 s).
  add_test(NAME scenario_problem_report_off
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/problem_report.txt
                   -DFRAMES=6000 -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_problem_report_off -DEXPECT_NO_REPORT=ON
                   -DEXPECT_FILE=card_a/*-f_zero.dat.gci -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
  set_tests_properties(scenario_problem_report_off PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
  fzgx_scenario_timeout(scenario_problem_report_off 6000)
  fzgx_scenario_scripts_used(scenario_problem_report_off problem_report.txt)
  # A fatal error ("!panic", an OSPanic) leaves the panic message and the game's state in the session log
  # (check_fatal_log.cmake; about 5 s).
  add_test(NAME scenario_fatal_log
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/fatal_log.txt
                   -DFRAMES=1200 -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_fatal_log
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_fatal_log.cmake)
  set_tests_properties(scenario_fatal_log PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped" TIMEOUT 120)
  fzgx_scenario_scripts_used(scenario_fatal_log fatal_log.txt)
  # scenario_fatal_log_hidden, scenario_crash_report_hidden, scenario_hang_report_hidden: the same three in a window
  # that is never shown (HIDDEN=ON: FZGX_HIDDEN_WINDOW=1, --no-launcher, --null-audio instead of --headless), as long
  # play runs its sessions: an unattended run as well, so the same report and exit code and no message box (the check
  # script stops a run after 150 s, the test's limit is above it; about 5, 5 and 20 s).
  add_test(NAME scenario_fatal_log_hidden
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                   -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/fatal_log.txt -DFRAMES=1200
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_fatal_log_hidden -DHIDDEN=ON
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_fatal_log.cmake)
  set_tests_properties(scenario_fatal_log_hidden PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped" TIMEOUT 180)
  fzgx_scenario_scripts_used(scenario_fatal_log_hidden fatal_log.txt)
  # Crash and hang reports (docs/DIAGNOSTICS.md): "!crash" writes to address 0 and "!hang" stops the game thread at
  # the memory card screen; check_crash_report.cmake checks the report folder, the session log's final line, the
  # source line llvm-symbolizer gives for the report's offset and (Windows) the minidump in lldb, both from the
  # toolchain next to the compiler when found (crash about 5 s, hang about 20 s: the watchdog waits 10 s).
  get_filename_component(fzgx_tool_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
  find_program(FZGX_LLVM_SYMBOLIZER llvm-symbolizer HINTS "${fzgx_tool_dir}")
  find_program(FZGX_LLDB lldb HINTS "${fzgx_tool_dir}")
  set(fzgx_debug_tools "")
  if(FZGX_LLVM_SYMBOLIZER)
    list(APPEND fzgx_debug_tools -DSYMBOLIZER=${FZGX_LLVM_SYMBOLIZER})
  endif()
  if(FZGX_LLDB)
    list(APPEND fzgx_debug_tools -DLLDB=${FZGX_LLDB})
  endif()
  foreach(kind IN ITEMS crash hang)
    add_test(NAME scenario_${kind}_report
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                     -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${kind}_report.txt -DFRAMES=900
                     -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_${kind}_report -DKIND=${kind} ${fzgx_debug_tools}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_crash_report.cmake)
    set_tests_properties(scenario_${kind}_report PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped" TIMEOUT 180)
    fzgx_scenario_scripts_used(scenario_${kind}_report ${kind}_report.txt)
    add_test(NAME scenario_${kind}_report_hidden
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                     -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${kind}_report.txt -DFRAMES=900
                     -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_${kind}_report_hidden -DKIND=${kind} -DHIDDEN=ON
                     ${fzgx_debug_tools} -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_crash_report.cmake)
    set_tests_properties(scenario_${kind}_report_hidden PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                                                                    TIMEOUT 300)
    fzgx_scenario_scripts_used(scenario_${kind}_report_hidden ${kind}_report.txt)
  endforeach()
  # A crash report without --problem-reports (1.0.1): written all the same, without input.txt, audio.wav and frames/
  # (check_crash_report.cmake NO_BUFFERS; about 5 s).
  add_test(NAME scenario_crash_report_no_buffers
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                   -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/crash_report.txt -DFRAMES=900
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_crash_report_no_buffers -DKIND=crash -DNO_BUFFERS=ON
                   ${fzgx_debug_tools} -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_crash_report.cmake)
  set_tests_properties(scenario_crash_report_no_buffers PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                                                                    TIMEOUT 180)
  fzgx_scenario_scripts_used(scenario_crash_report_no_buffers crash_report.txt)
  foreach(scenario IN ITEMS grand_prix:22000 practice_big_blue:13500 versus_2p:16000 practice_lateral_shift:5600)
    string(REPLACE ":" ";" parts "${scenario}")
    list(GET parts 0 name)
    list(GET parts 1 frames)
    add_test(NAME scenario_${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${name}.txt
                     -DFRAMES=${frames} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_${name}
                     -DEXPECT_FILE=card_a/*-f_zero.dat.gci -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(scenario_${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
    fzgx_scenario_timeout(scenario_${name} ${frames})
    fzgx_scenario_test(scenario_${name} ${name}.txt)
  endforeach()

  # Post-process smoothing (0.3.0; docs/RENDERER.md "Post-process smoothing (FXAA, SMAA)"): post_smoothing.txt (the
  # practice race of practice_lateral_shift, about 15 s) with --post-smoothing off / fxaa / smaa, and
  # post_smoothing_live.txt (the same with "!post-smoothing=MODE" switching it during the race, as the in-game menu
  # does), race frames dumped every 10 frames from 5000 on; with Vulkan, OpenGL and plain OpenGL 4.1
  # (FZGX_GL_PLAIN41=1). scenario_post_smoothing_check (+ _gl, _gl_plain41; check_post_smoothing.cmake): the game does
  # not notice (cards, settings, sound), FXAA and SMAA change every race picture, the live run's pictures are those of
  # the mode in use.
  set(pst ${CMAKE_CURRENT_BINARY_DIR}/scenario_post_smoothing)
  foreach(api IN ITEMS vulkan gl gl_plain41)
    set(suffix "")
    set(renderer "")
    set(plain 0)
    if(NOT api STREQUAL "vulkan")
      set(suffix _${api})
      set(renderer -DRENDERER=opengl)
    endif()
    if(api STREQUAL "gl_plain41")
      set(plain 1)
    endif()
    foreach(run IN ITEMS off fxaa smaa live)
      set(name scenario_post_smoothing_${run}${suffix})
      if(run STREQUAL "live")
        set(script post_smoothing_live.txt)
        set(args "")
      else()
        set(script post_smoothing.txt)
        set(args "-DARGS=--post-smoothing$<SEMICOLON>${run}")
      endif()
      add_test(NAME ${name}
               COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                       -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${script}
                       -DFRAMES=5600 -DOUT=${pst}/${api}/${run} -DDUMP_EVERY=10 -DDUMP_FROM=5000
                       -DEXPECT_FILE=card_a/*-f_zero.dat.gci ${renderer} ${args}
                       -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
      set_tests_properties(${name} PROPERTIES
                           SKIP_REGULAR_EXPRESSION "scenario skipped;no usable OpenGL 4.1 core context"
                           ENVIRONMENT FZGX_GL_PLAIN41=${plain} FIXTURES_SETUP scenario_post_smoothing${suffix}_runs)
      fzgx_scenario_timeout(${name} 5600)
      fzgx_scenario_test(${name} ${script})
    endforeach()
    add_test(NAME scenario_post_smoothing_check${suffix}
             COMMAND ${CMAKE_COMMAND} -DDIR=${pst}/${api}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_post_smoothing.cmake)
    set_tests_properties(scenario_post_smoothing_check${suffix} PROPERTIES
                         SKIP_REGULAR_EXPRESSION "scenario skipped"
                         FIXTURES_REQUIRED scenario_post_smoothing${suffix}_runs)
  endforeach()

  # Story mode, ghosts and replays (menu tour, part 2; 20-40 s headless each): story_chapter1 plays the prologue
  # movie and chapter 1's intro movie (Sofdec player) and the chapter's mission until it fails; time_attack_ghost and
  # replay run the race of title_to_race.txt, then a second time attack race against the ghost it saved (loaded from
  # memory card A on the course menu; a new record), or Save Replay -> REPLAY mode -> the replay from memory card A
  # played back. They check the game data / ghost / replay file and their "# expect:" lines.
  foreach(scenario IN ITEMS story_chapter1:21000:card_a/*-f_zero.dat.gci time_attack_ghost:25000:card_a/*-fzg*.gci
                            replay:19000:card_a/*-fzr*.gci)
    string(REPLACE ":" ";" parts "${scenario}")
    list(GET parts 0 name)
    list(GET parts 1 frames)
    list(GET parts 2 expect)
    add_test(NAME scenario_${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${name}.txt
                     -DFRAMES=${frames} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_${name} -DEXPECT_FILE=${expect}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(scenario_${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
    fzgx_scenario_timeout(scenario_${name} ${frames})
    fzgx_scenario_test(scenario_${name} ${name}.txt)
  endforeach()

  # Everything outside the races (menu tour, part 3; 10-25 s headless each): customize_garage builds a machine from
  # parts in the garage, changes its colours and pastes an emblem (garage file); emblem_memcard draws and saves an
  # emblem, then copies and erases it in the memory card manager of OPTIONS and saves / loads the game data (emblem
  # file); options_settings changes and saves the calibration, button assignment, rumble and screen mode;
  # pilot_profiles browses the pilots and opens a pilot's page and machine viewer; records shows, sorts and erases a
  # course record and opens the record password panel with the cup's button code (the game data must exist in all).
  foreach(scenario IN ITEMS customize_garage:11600:card_a/*-fzc.dat.gci emblem_memcard:11800:card_a/*-fze0200*.gci
                            options_settings:7900:card_a/*-f_zero.dat.gci pilot_profiles:5500:card_a/*-f_zero.dat.gci
                            records:4800:card_a/*-f_zero.dat.gci)
    string(REPLACE ":" ";" parts "${scenario}")
    list(GET parts 0 name)
    list(GET parts 1 frames)
    list(GET parts 2 expect)
    add_test(NAME scenario_${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${name}.txt
                     -DFRAMES=${frames} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_${name} -DEXPECT_FILE=${expect}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(scenario_${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
    fzgx_scenario_timeout(scenario_${name} ${frames})
    fzgx_scenario_test(scenario_${name} ${name}.txt)
  endforeach()
endif()

# The game's button codes (docs/STATUS.md "Cheat codes"; 25-35 s headless each, on a fresh game data): shop_codes
# enters wrong sequences and the ten codes of the F-ZERO shop (AX machines, Dark Schneider, AX courses, the five gold
# part sets on all four controllers, the two sound items) and buys one item of each kind; shop_cover_music buys the
# sound items and plays a race with each cover version (Z on the course screen); records_codes opens the record
# password panel of the Sapphire, Emerald, Diamond and AX cups (the Ruby cup's is in records). Their "# expect:"
# lines check the game state the development commands "!progress", "!music" and "!records-panel" print.
if(TARGET fzgx)
  foreach(scenario IN ITEMS shop_codes:14800 shop_cover_music:15500 records_codes:12700)
    string(REPLACE ":" ";" parts "${scenario}")
    list(GET parts 0 name)
    list(GET parts 1 frames)
    add_test(NAME scenario_${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${name}.txt
                     -DFRAMES=${frames} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_${name}
                     -DEXPECT_FILE=card_a/*-f_zero.dat.gci -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(scenario_${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
    fzgx_scenario_timeout(scenario_${name} ${frames})
    fzgx_scenario_test(scenario_${name} ${name}.txt)
  endforeach()
endif()

# The hidden features and techniques (docs/STATUS.md "Hidden features and techniques"; 15-45 s headless each):
# replay_music changes the replay's music with R / L ("!bgm" prints the music file), story_captions turns the story
# movies' captions on and off with Z ("!captions"), gp_ko_bonus knocks out five rivals in a Grand Prix race for a spare
# machine, once per race attempt ("!spares"), snaking and spaceflying drive the two techniques ("!car": speed, distance
# and height of player 1's machine; spaceflying also races a custom machine of garage parts).
if(TARGET fzgx)
  foreach(scenario IN ITEMS replay_music:19000:card_a/*-fzr*.gci story_captions:7300:card_a/*-f_zero.dat.gci
                            gp_ko_bonus:12500:card_a/*-f_zero.dat.gci snaking:6200:card_a/*-f_zero.dat.gci
                            spaceflying:14250:card_a/*-fzc.dat.gci)
    string(REPLACE ":" ";" parts "${scenario}")
    list(GET parts 0 name)
    list(GET parts 1 frames)
    list(GET parts 2 expect)
    add_test(NAME scenario_${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${name}.txt
                     -DFRAMES=${frames} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_${name} -DEXPECT_FILE=${expect}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(scenario_${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
    fzgx_scenario_timeout(scenario_${name} ${frames})
    fzgx_scenario_test(scenario_${name} ${name}.txt)
  endforeach()
endif()

# The unlock conditions (docs/STATUS.md "Unlock conditions"; about 30 s headless): unlock_staff_ghost finishes a time
# attack on MUTE CITY Twist Road less than 10 s slower than its staff ghost (the computer drives player 1 at the
# master level), which puts the staff ghost on sale and gives 10 tickets; "!unlocks" prints the progress it checks.
# (story_chapter1_clear checks the story unlocks of a chapter cleared on Normal the same way.)
if(TARGET fzgx)
  add_test(NAME scenario_unlock_staff_ghost
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                   -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/unlock_staff_ghost.txt -DFRAMES=11300
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_unlock_staff_ghost -DEXPECT_FILE=card_a/*-f_zero.dat.gci
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
  set_tests_properties(scenario_unlock_staff_ghost PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
  fzgx_scenario_timeout(scenario_unlock_staff_ghost 11300)
  fzgx_scenario_test(scenario_unlock_staff_ghost unlock_staff_ghost.txt)
endif()

# A pilot's ending movie in PILOT PROFILES with the audio through the null device (a sound card's output latency):
# the movie's picture must follow its sound at the speaker (run_scenario.cmake MOVIE_SYNC; about 15 s).
if(TARGET fzgx)
  add_test(NAME scenario_movie_ending
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/movie_ending.txt
                   -DFRAMES=6700 -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_movie_ending -DMOVIE_SYNC=ON
                   -DEXPECT_FILE=card_a/*-f_zero.dat.gci -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
  set_tests_properties(scenario_movie_ending PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
  fzgx_scenario_timeout(scenario_movie_ending 6700)
  fzgx_scenario_test(scenario_movie_ending movie_ending.txt)
endif()

# A menu module entered a second time starts like the first time (fresh module statics on every load,
# src/game/dol/modules.h): options_twice.txt enters OPTIONS, goes back and enters it again at frame 3500;
# options_once.txt enters it only then. The frames 3500..3660 of the two runs must be identical (about 15 s each).
if(TARGET fzgx)
  set(menu_twice ${CMAKE_CURRENT_BINARY_DIR}/scenario_options_twice)
  foreach(name IN ITEMS options_twice options_once)
    add_test(NAME scenario_${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${name}.txt
                     -DFRAMES=3660 -DDUMP_FROM=3500 -DDUMP_EVERY=20 -DOUT=${menu_twice}/${name}
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(scenario_${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                                                     FIXTURES_SETUP scenario_options_runs)
    fzgx_scenario_timeout(scenario_${name} 3660)
    fzgx_scenario_test(scenario_${name} ${name}.txt)
  endforeach()
  add_test(NAME scenario_options_twice_same
           COMMAND ${CMAKE_COMMAND} -DA=${menu_twice}/options_twice -DB=${menu_twice}/options_once -DSUBDIR=dump
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/compare_runs.cmake)
  set_tests_properties(scenario_options_twice_same PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                                                              FIXTURES_REQUIRED scenario_options_runs)
endif()

# Wide screen (OPTIONS > Screen Mode > Wide Screen, saved, then a Grand Prix race to its results, about 40 s): the
# game's anamorphic 16:9 picture is presented and dumped at 16:9 (docs/RENDERER.md "Display aspect"), so the last
# frame is 1707x896 (4:3 frames: 1280x896 at the default --scale 2).
if(TARGET fzgx)
  add_test(NAME scenario_wide_screen
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/wide_screen.txt
                   -DFRAMES=18500 -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_wide_screen
                   -DEXPECT_FILE=card_a/*-f_zero.dat.gci -DEXPECT_FRAME_SIZE=1707x896
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
  set_tests_properties(scenario_wide_screen PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
  fzgx_scenario_timeout(scenario_wide_screen 18500)
  fzgx_scenario_test(scenario_wide_screen wide_screen.txt)
endif()

# Story mode sweep (30-50 s headless each): story_chapter1_clear clears chapter 1 with a recorded drive (all 25
# capsules, MISSION CLEAR, tickets, chapter 2 for sale in the shop, best time saved); story_chapter2..8 select the
# chapter with "!unlock-all", play its intro movie and its mission (the computer drives from GO with "!autopilot" where
# it can; chapters 2-4 hand the machine back at a point of the lap, "!wait-at=...|out") to MISSION FAILED (2-7) or
# MISSION CLEAR (8: the notices, the chapter's movie, the progress) and go back to the chapter list and the mode select.
# They check the exit code, the game data and their "# expect:" lines (the movies, the race, the machine destroyed /
# over the line, the failed or cleared result, the chapter select, the mode select, the script's end).
# scenario_story_chapter9 (the finale won, the whole ending with the staff credits, about 70 s) and
# scenario_unlock_story_chapter8 (chapter 8 on every difficulty, the long group) are in cmake/v070_scenarios.cmake.
if(TARGET fzgx)
  foreach(scenario IN ITEMS story_chapter1_clear:21000 story_chapter2:16100 story_chapter3:13900 story_chapter4:13400
                            story_chapter5:12900 story_chapter6:13100 story_chapter7:18400 story_chapter8:23000)
    string(REPLACE ":" ";" parts "${scenario}")
    list(GET parts 0 name)
    list(GET parts 1 frames)
    add_test(NAME scenario_${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${name}.txt
                     -DFRAMES=${frames} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_${name}
                     -DEXPECT_FILE=card_a/*-f_zero.dat.gci -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(scenario_${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
    fzgx_scenario_timeout(scenario_${name} ${frames})
    fzgx_scenario_test(scenario_${name} ${name}.txt)
  endforeach()
endif()

# Race mishaps (35-60 s headless each): what a real player does wrong in a race. time_attack_pause_fall: the pause
# menu (Continue, Retry, Settings, Select Course, Quit), driving backwards, falling off into Mute City (RETIRED) and
# Retry from the result menu; practice_fall_rescue: spin and side attacks, a fall rescued by the UFO, Retry from the
# result menu, Quit mid-race; grand_prix_retry_last: two pause restarts (spare machines 05 -> 03), last place, Quit of
# the Grand Prix; grand_prix_lost: master class, out of energy twice, the spare machine used up, GAME OVER;
# versus_pause_knockout: both players' pause menus, Settings and Retry from the pause, a player knocked out by spin
# attacks (Restore Off), a player left alone on the grid, Retry from the result menu, Quit mid-race, the winner
# ceremony. They check the exit code, the game data save created at boot and their "# expect:" lines (the restarts,
# the falls, the results, GAME OVER, the mode select).
if(TARGET fzgx)
  foreach(scenario IN ITEMS time_attack_pause_fall:14500 practice_fall_rescue:13500 grand_prix_retry_last:22000
                            grand_prix_lost:15000 versus_pause_knockout:22000)
    string(REPLACE ":" ";" parts "${scenario}")
    list(GET parts 0 name)
    list(GET parts 1 frames)
    add_test(NAME scenario_${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${name}.txt
                     -DFRAMES=${frames} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_${name}
                     -DEXPECT_FILE=card_a/*-f_zero.dat.gci -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(scenario_${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
    fzgx_scenario_timeout(scenario_${name} ${frames})
    fzgx_scenario_test(scenario_${name} ${name}.txt)
  endforeach()
endif()

# VS battle with 3 and 4 players (30-80 s headless each; controllers 2-4 from the input script): versus_3p: BIG BLUE
# with computer machines and the course map in the fourth quarter, the pause's Settings by player 3, player 2's pause,
# each player's camera, results, Quit from the result menu, the 3-player ceremony; versus_3p_live: the same, then
# Select Course -> FIRE FIELD Cylinder Knot with the live camera in the fourth quarter, player 1's pause, Quit, the
# ceremony; versus_4p: PHANTOM ROAD in four quarters, pauses by players 4 and 3 (Continue, Retry), each player's
# camera, results, Retry, Quit mid-race, the 4-player ceremony. The computer drives the players' machines with the
# debug keys and gives them back once all are over the line ("!wait-finish-all"). They check the exit code, the game
# data save created at boot and their "# expect:" lines (the race, every player over the line, the results, the total
# ranking printed by "!standings", the restarts, the ceremony, the mode select, the script's end).
if(TARGET fzgx)
  foreach(scenario IN ITEMS versus_3p:17000 versus_3p_live:27500 versus_4p:18000)
    string(REPLACE ":" ";" parts "${scenario}")
    list(GET parts 0 name)
    list(GET parts 1 frames)
    add_test(NAME scenario_${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${name}.txt
                     -DFRAMES=${frames} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_${name}
                     -DEXPECT_FILE=card_a/*-f_zero.dat.gci -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(scenario_${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped")
    fzgx_scenario_timeout(scenario_${name} ${frames})
    fzgx_scenario_test(scenario_${name} ${name}.txt)
  endforeach()
endif()

# The OpenGL backend (--renderer opengl; docs/RENDERER.md "OpenGL backend") in the scenarios that show the most of the
# renderer: a Grand Prix race with 30 machines, VS battle in four quarters, story chapter 1 with its movies (Sofdec) and
# the game's Wide Screen mode (16:9 presentation). Their "# expect:" lines must hold as with Vulkan, and the game must not
# notice the graphics API: scenario_<name>_gl_same compares the run's memory cards, settings and audio output with the
# Vulkan run's (not the frame dumps: 3D pictures differ in a few % of their pixels, docs/RENDERER.md). Skipped without
# OpenGL 4.1. (scenario_title_to_race_gl above: the time attack session, also as plain OpenGL 4.1.)
if(TARGET fzgx)
  foreach(scenario IN ITEMS grand_prix:22000 versus_4p:18000 story_chapter1:21000 wide_screen:18500)
    string(REPLACE ":" ";" parts "${scenario}")
    list(GET parts 0 name)
    list(GET parts 1 frames)
    set(size "")
    if(name STREQUAL "wide_screen")
      set(size -DEXPECT_FRAME_SIZE=1707x896)
    endif()
    add_test(NAME scenario_${name}_gl
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${name}.txt
                     -DFRAMES=${frames} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_${name}_gl
                     -DEXPECT_FILE=card_a/*-f_zero.dat.gci ${size} -DRENDERER=opengl
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
    set_tests_properties(scenario_${name}_gl PROPERTIES
                         SKIP_REGULAR_EXPRESSION "scenario skipped;no usable OpenGL 4.1 core context"
                         FIXTURES_SETUP scenario_${name}_gl_runs)
    fzgx_scenario_timeout(scenario_${name}_gl ${frames})
    fzgx_scenario_test(scenario_${name}_gl ${name}.txt)
    # (the Vulkan run is the existing ctest scenario_<name>; its folder is compared, so it is this test's fixture too)
    set_tests_properties(scenario_${name} PROPERTIES FIXTURES_SETUP scenario_${name}_runs)
    add_test(NAME scenario_${name}_gl_same
             COMMAND ${CMAKE_COMMAND} -DA=${CMAKE_CURRENT_BINARY_DIR}/scenario_${name}
                     -DB=${CMAKE_CURRENT_BINARY_DIR}/scenario_${name}_gl -DEXCLUDE=^dump/
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/compare_runs.cmake)
    set_tests_properties(scenario_${name}_gl_same PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                         FIXTURES_REQUIRED "scenario_${name}_runs;scenario_${name}_gl_runs")
  endforeach()
  # The problem report (F12) on OpenGL: its screenshot (read_last_frame_rgba) and the pictures of the last 30 s (the
  # thumbnails: request_thumbnail / take_thumbnail, read through pixel buffers without waiting), as
  # scenario_problem_report checks them with Vulkan (about 20 s).
  add_test(NAME scenario_problem_report_gl
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/problem_report.txt
                   -DFRAMES=6000 -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_problem_report_gl -DEXPECT_REPORT=ON
                   -DEXPECT_FILE=card_a/*-f_zero.dat.gci -DRENDERER=opengl
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
  set_tests_properties(scenario_problem_report_gl PROPERTIES
                       SKIP_REGULAR_EXPRESSION "scenario skipped;no usable OpenGL 4.1 core context")
  fzgx_scenario_timeout(scenario_problem_report_gl 6000)
  fzgx_scenario_test(scenario_problem_report_gl problem_report.txt)
endif()
# The frame interpolation's tags of 0.2.0 (docs/FRAMERATE.md "Tags (0.2.0)"): the Grand Prix race of grand_prix.txt
# (30 machines: boost arcs and flames, sparks, the pit area's arcs and glows, rank plates, a collision; frames
# 6090-7320) replayed with --interp-residual. With the new tags (effects, plates, queued draws ...) the mean residual
# must be at least 20 % lower than with FZGX_INTERP_NO_NEW_TAGS=1 (interp_residual_effects_base, its fixture; about
# 45 s each alone). tests/scenarios/check_interp_residual.cmake prints the means and the largest residuals.
if(TARGET fzgx)
  set(residual_args -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/grand_prix.txt
                    -DFROM=6090 -DTO=7320)
  add_test(NAME interp_residual_effects_base
           COMMAND ${CMAKE_COMMAND} ${residual_args} -DNO_NEW_TAGS=ON
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/interp_residual_effects_base
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_interp_residual.cmake)
  set_tests_properties(interp_residual_effects_base PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                       FIXTURES_SETUP interp_residual_base TIMEOUT 400)
  fzgx_scenario_scripts_used(interp_residual_effects_base grand_prix.txt)
  add_test(NAME interp_residual_effects
           COMMAND ${CMAKE_COMMAND} ${residual_args} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/interp_residual_effects
                   -DBASE=${CMAKE_CURRENT_BINARY_DIR}/interp_residual_effects_base -DMIN_GAIN=20
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_interp_residual.cmake)
  set_tests_properties(interp_residual_effects PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                       FIXTURES_REQUIRED interp_residual_base TIMEOUT 400)
  fzgx_scenario_scripts_used(interp_residual_effects grand_prix.txt)
endif()

# The game state against the original's (docs/TESTING.md "The state log", tools/test/state_log.py).
# parity_layout_lint: the /* 0x.. */ offset comments of every structure of the game (the headers of src/game and
# include, and the structures the .c files of src/game define) against clang's layout for the console (32-bit PowerPC,
# the SDK's objects at their console sizes; the comparison reads the original's memory with it; about 20 s).
# parity_state_log: the native state log of a time attack race (600
# frames from the start countdown), written twice and identical (tests/parity/check_state_log.cmake, about 40 s).
# parity_ultrawide: a Grand Prix race in the game's Wide Screen mode at 16:9 and widened to 32:9 (docs/WIDESCREEN.md)
# gives the same game state in every race frame (tests/parity/check_ultrawide.cmake, about 90 s).
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
  add_test(NAME parity_layout_lint
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/test/state_log.py lint --all)
  set_tests_properties(parity_layout_lint PROPERTIES ENVIRONMENT "FZGX_CLANG=${CMAKE_C_COMPILER}")
  if(TARGET fzgx)
    add_test(NAME parity_state_log
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPYTHON=${Python3_EXECUTABLE}
                     -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/parity_state_log
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/parity/check_state_log.cmake)
    set_tests_properties(parity_state_log PROPERTIES SKIP_REGULAR_EXPRESSION "parity skipped" TIMEOUT 300
                                                     ENVIRONMENT "FZGX_CLANG=${CMAKE_C_COMPILER}")
    add_test(NAME parity_ultrawide
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPYTHON=${Python3_EXECUTABLE}
                     -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/parity_ultrawide
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/parity/check_ultrawide.cmake)
    set_tests_properties(parity_ultrawide PROPERTIES SKIP_REGULAR_EXPRESSION "parity skipped" TIMEOUT 600)
    fzgx_scenario_scripts_used(parity_ultrawide ultrawide_race.txt)  # (check_ultrawide.cmake's default script)
    # the same for the split screens (4 players in quarters, 21:9, the HUDs half way to their views' edges) and a story
    # mission with its movies (chapter 1, 21:9)
    add_test(NAME parity_ultrawide_versus_4p
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPYTHON=${Python3_EXECUTABLE}
                     -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/parity_ultrawide_versus_4p
                     -DSCRIPT=versus_4p.txt -DFRAMES=18000 -DASPECT=21:9 -DSPREAD=50 "-DWIDE_SIZE=1707 x 896"
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/parity/check_ultrawide.cmake)
    add_test(NAME parity_ultrawide_story
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPYTHON=${Python3_EXECUTABLE}
                     -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/parity_ultrawide_story
                     -DSCRIPT=story_chapter1.txt -DFRAMES=21000 -DASPECT=21:9 -DSPREAD=0 "-DWIDE_SIZE=1707 x 896"
                     -P ${CMAKE_CURRENT_SOURCE_DIR}/parity/check_ultrawide.cmake)
    set_tests_properties(parity_ultrawide_versus_4p parity_ultrawide_story
                         PROPERTIES SKIP_REGULAR_EXPRESSION "parity skipped" TIMEOUT 900)
    fzgx_scenario_scripts_used(parity_ultrawide_versus_4p versus_4p.txt)
    fzgx_scenario_scripts_used(parity_ultrawide_story story_chapter1.txt)
    # The game's own 4:3 setting wins over the ultrawide option (docs/WIDESCREEN.md): a time
    # attack race with the game in 4:3 and --aspect 21:9 (HUD at the edges) is the game's 4:3 race in the middle of a
    # 21:9 screen with black bands left and right, as without the option (tests/scenarios/check_game_4_3.cmake: two
    # runs to frame 4260, --dump-screen; about 10 s alone on an idle PC, 25-40 s in the whole suite at -j 4), with Vulkan
    # and with OpenGL (skipped without OpenGL 4.1).
    foreach(api IN ITEMS vulkan opengl)
      set(name ultrawide_game_4_3)
      if(api STREQUAL "opengl")
        set(name ultrawide_game_4_3_gl)
      endif()
      add_test(NAME ${name}
               COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPYTHON=${Python3_EXECUTABLE}
                       -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${name} -DRENDERER=${api}
                       -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_game_4_3.cmake)
      set_tests_properties(${name} PROPERTIES SKIP_REGULAR_EXPRESSION
                                              "scenario skipped;no usable OpenGL 4.1 core context" TIMEOUT 300)
      fzgx_scenario_scripts_used(${name} title_to_race.txt)
    endforeach()
    # The race result screens at ultrawide aspects (0.2.1, docs/WIDESCREEN.md "Result screens"): a practice race with
    # the game in its Wide Screen mode, its "time" result (the machine model behind the pilot), its ranking's rows
    # sliding in and its ranking (the place numbers) at the game's 16:9 and widened; the middle 16:9 area of the
    # widened screens must be the 16:9 screens (tests/scenarios/check_ultrawide_results.cmake: two runs to frame 9500
    # at --scale 1, about 50 s alone, 190-220 s in the whole suite at -j 4 beside other work), Vulkan at 21:9 and
    # OpenGL at 32:9 (skipped without OpenGL 4.1).
    foreach(api IN ITEMS vulkan opengl)
      set(name ultrawide_results)
      set(aspect 21:9)
      if(api STREQUAL "opengl")
        set(name ultrawide_results_gl)
        set(aspect 32:9)
      endif()
      add_test(NAME ${name}
               COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPYTHON=${Python3_EXECUTABLE}
                       -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${name} -DRENDERER=${api}
                       -DASPECT=${aspect} -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/check_ultrawide_results.cmake)
      set_tests_properties(${name} PROPERTIES SKIP_REGULAR_EXPRESSION
                                              "scenario skipped;no usable OpenGL 4.1 core context" TIMEOUT 600)
      fzgx_scenario_scripts_used(${name} ultrawide_results.txt)
    endforeach()
    # the unlocked frame rate (docs/FRAMERATE.md): the time attack race of parity_state_log with the frame pacer at 240
    # pictures a second and with interpolated pictures at arbitrary safe points is still the original's race, bit for
    # bit; every replayed recording equals the game's own picture (tests/parity/check_framerate.cmake, about 2 min each)
    foreach(mode IN ITEMS unlocked stress switch replay)
      if(mode STREQUAL "replay")
        set(name interp_replay_identity)
      else()
        set(name parity_framerate_${mode})
      endif()
      add_test(NAME ${name}
               COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPYTHON=${Python3_EXECUTABLE}
                       -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${name} -DMODE=${mode}
                       -P ${CMAKE_CURRENT_SOURCE_DIR}/parity/check_framerate.cmake)
      set_tests_properties(${name} PROPERTIES SKIP_REGULAR_EXPRESSION "parity skipped" TIMEOUT 600)
    endforeach()
    # The same checks with the OpenGL backend (--renderer opengl; docs/RENDERER.md "OpenGL backend"): the race is
    # still the original's, bit for bit (parity_state_log_gl), also at 240 interpolated pictures a second
    # (parity_framerate_unlocked_gl: the replays drawn into OpenGL's second EFB from static buffers), every replayed
    # recording equals the game's own picture (interp_replay_identity_gl) and an ultrawide 32:9 Grand Prix race keeps the
    # 16:9 game state (parity_ultrawide_gl). Skipped without OpenGL 4.1.
    foreach(check IN ITEMS state_log:check_state_log: framerate_unlocked:check_framerate:-DMODE=unlocked
                           replay:check_framerate:-DMODE=replay ultrawide:check_ultrawide:)
      string(REPLACE ":" ";" parts "${check}")
      list(GET parts 0 what)
      list(GET parts 1 script)
      list(LENGTH parts n)
      set(mode "")
      if(n GREATER 2)
        list(GET parts 2 mode)
      endif()
      if(what STREQUAL "replay")
        set(name interp_replay_identity_gl)
      else()
        set(name parity_${what}_gl)
      endif()
      add_test(NAME ${name}
               COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DPYTHON=${Python3_EXECUTABLE}
                       -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${name} ${mode} -DRENDERER=opengl
                       -P ${CMAKE_CURRENT_SOURCE_DIR}/parity/${script}.cmake)
      set_tests_properties(${name} PROPERTIES SKIP_REGULAR_EXPRESSION "parity skipped;no usable OpenGL 4.1 core context"
                                              TIMEOUT 900 ENVIRONMENT "FZGX_CLANG=${CMAKE_C_COMPILER}")
      if(what STREQUAL "ultrawide")
        fzgx_scenario_scripts_used(${name} ultrawide_race.txt)  # (check_ultrawide.cmake's default script)
      endif()
    endforeach()
    if(APPLE)  # two races each, on a MacBook's graphics chip, which two tests at a time share
      set_tests_properties(parity_ultrawide parity_ultrawide_gl parity_ultrawide_versus_4p parity_ultrawide_story
                           PROPERTIES TIMEOUT 2700)
    endif()
  endif()
endif()

# ---------------------------------------------------------------------------------------------------------------------
# Test tiers (ctest labels; docs/TESTING.md; 0.2.1, the long group 0.7.0). Keep this block at the end of the file.
#   full  - every test, the long group included: `ctest -L "^full$" -j 4` (= plain `ctest -j 4`).
#   quick - the tests of the list fzgx_quick_tests: `ctest -L "^quick$" -j 8` (192 tests in 0.6.0, about 4 minutes at
#           -j 4). The check while you work (run it at -j 4).
#   long  - the long group (0.7.0): a scenario of FRAMES 50,000 or more (3-4 minutes alone; fzgx_scenario_timeout gives
#           the label by itself), any test over 5 minutes at ctest -j 4, or a breadth test of the mega testing labelled
#           `long` where it is added (the parity digests). Long tests carry `long` and `full` (long is part of full,
#           0.6.0) and are never quick (the configure step warns). The long group runs alone on the machine:
#           `ctest -L "^long$" -j 6 --output-on-failure`.
#   The check step of a version and the clean copy before a tag run full without long, then the long group, never
#   at the same time (the real-time tests of full need a quiet machine): `ctest -L "^full$" -LE "^long$" -j 4`, then
#   `ctest -L "^long$" -j 6`; both must end with 0 failed and 0 not run. (The anchors keep "long" from matching other
#   labels.)
#   known_problem - (0.7.0, docs/PROBLEMS.md) a test that shows a recorded problem of the game and passes while it is
#           exactly as recorded: the labeller gives it to a scenario test whose script has a "# known-problem:" marker
#           (tests registered with fzgx_scenario_test at the top of this file); other tests get it where they are
#           added (WILL_FAIL, with the P-NNN in a comment). `ctest -LE known_problem` is the problem-free set, `ctest -L
#           known_problem -N` the list of the problems' tests.
#   sweep - (0.8.0) the breadth runs of hours (every machine's interview and ending, the staff ghosts of the four cups
#           after Ruby): only with the CMake option FZGX_SWEEP_TESTS=ON (default OFF), in a build folder of their own,
#           once in a version's check and for the 1.0.0 release candidate: `ctest -L "^sweep$" -j 6`, alone on the
#           machine. A sweep test has no other tier label (not full, not long), so full and long are the same with the
#           option on or off (fzgx_sweep_test, the top of this file).
# The configure step prints "Test tiers: N tests (full), Q quick, L long, K known_problem, S sweep" (off: "S sweep left
# out"), writes every test's name and labels to <build>/fzgx_tests.txt (tools/test/check_problems.py reads it; a sweep
# test left out is listed as "sweep,off") and every scenario script's tests to <build>/fzgx_scenarios.txt, and checks
# that every tests/scenarios/*.txt (with the sweep option also tests/scenarios/sweep/*.txt) is run by a test (the
# registry at the top of this file; in the full development build a script run by no test stops the configure step,
# the every-scenario check in fzgx_label_test_tiers).
# The rule for the quick list: every test that takes under 20 s on the development PC (at ctest -j 8; durations in
# <build>/Testing/Temporary/CTestCostData.txt), plus one long representative per main area of the game. A new test is
# in `full` only until someone adds it here: add it when it takes under 20 s, or when it is the first test of an area
# the list does not cover yet. Labels a test already has are kept (the tiers are appended).
# Fixtures: when a quick test requires a fixture (FIXTURES_REQUIRED), `ctest -L quick` also runs every setup test of
# that fixture, whatever its labels, so those setup tests belong in the list too (the configure step warns when one is
# missing). That is why these short comparisons are full only: scenario_grand_prix_gl_same, scenario_versus_4p_gl_same,
# scenario_story_chapter1_gl_same and scenario_wide_screen_gl_same (each needs an OpenGL run of 3 minutes), and
# scenario_title_to_race_gl_plain41_same (it needs scenario_title_to_race_gl_plain41: the plain OpenGL 4.1 fallback's
# whole time attack session is full only; its short tests are quick). The OpenGL twins of the long
# representatives are full only too, except scenario_title_to_race_gl.
# The labels are given by a deferred call at the end of this directory, so tests added below this block or in the
# subdirectories get them too.
set(fzgx_quick_tests
  # formats, the platform layer, the console's maths, the game's data converters (under 1 s each; game_fmi, game_mta
  # 4-5 s, game_module_sections 6 s)
  extract audio card diag dvd jpeg mwsfd mwsfd_device pad sched vi crash_helpers float_mode float_mode_ieee
  float_mode_daz
  pad_host # the input thread with SDL virtual gamepads, older gamepads, ids kept, a thread stuck in SDL (0.2.1; 15 s)
  game_coli_file game_fmi game_fzc_file game_gekko_float game_module_data game_module_sections game_msl_math game_mta
  game_replay_machine game_sound_no_car
  # the renderer: Vulkan, OpenGL and the plain OpenGL 4.1 fallback for older drivers (_plain41), synthetic scenes, the
  # UI overlay, the interpolation tags (1-10 s each)
  render_texdecode render_gx_scene render_gx_scene_wide render_gx_scene_gl render_gx_scene_gl_wide
  render_gx_scene_gl_same render_gx_scene_gl_wide_same render_gx_scene_gl_plain41 render_gx_scene_gl_wide_plain41
  render_gx_scene_gl_same_plain41 render_gx_scene_gl_wide_same_plain41 render_gl_shader_sync render_gl_init_failure
  render_gl_init_failure_plain41 render_ui_overlay render_ui_overlay_gl render_ui_overlay_gl_plain41
  render_ui_overlay_gl_window render_ui_overlay_compare render_interp_tags render_interp_tags_gl render_interp_tags_off
  render_pipeline_list render_pipelines_prebuilt # the pre-built Vulkan pipelines (a new area of 0.2.1; under 1 s, 5-20 s)
  # the settings, the processor check, the launcher with both graphics APIs, the frame-rate counter, the ultrawide
  # option from the in-game menu (under 16 s each)
  app_settings app_cpu_check app_launcher_pages app_launcher_script app_launcher_window app_launcher_start
  app_launcher_menu app_launcher_restart app_launcher_pages_gl app_launcher_window_gl app_launcher_start_gl
  app_launcher_menu_gl app_launcher_restart_gl app_launcher_fallback app_launcher_fallback_start
  app_launcher_no_fallback_headless app_launcher_no_fallback_scripted app_launcher_no_fallback_renderer
  app_launcher_no_fallback_scenario app_launcher_no_graphics app_launcher_switch app_launcher_switch_fail
  app_launcher_switch_fail_vk app_launcher_menu_api app_launcher_menu_api_gl app_launcher_menu_api_fallback
  app_fps_counter app_fps_counter_gl app_ingame_menu_wide
  # the diagnostics (session log of a fatal error, crash and hang reports), short scenarios (course records, a menu
  # module entered twice) and the structure layout lint (2-19 s each)
  scenario_fatal_log scenario_crash_report scenario_hang_report scenario_fatal_log_hidden scenario_crash_report_hidden
  scenario_hang_report_hidden scenario_crash_report_no_buffers scenario_records scenario_options_once
  scenario_options_twice scenario_options_twice_same parity_layout_lint
  # edge smoothing (0.3.0): MSAA / supersampling 4x render scenes on each API, the replays' multisampled second EFB, the
  # pipelines pre-built for MSAA, a race twice identical (Vulkan, and OpenGL within the tolerance: the area's
  # representatives, about 9-15 s each), the frame-rate counter (1-17 s each). The live switch during a race
  # (scenario_edge_switch, _gl: about 30 s each) is full only.
  render_gx_scene_msaa4 render_gx_scene_ssaa4 render_gx_scene_msaa4_gl render_gx_scene_ssaa4_gl
  render_gx_scene_msaa4_gl_plain41 render_gx_scene_ssaa4_gl_plain41 render_interp_tags_msaa4 render_interp_tags_msaa4_gl
  render_pipelines_prebuilt_msaa4 scenario_edge_msaa4 scenario_edge_msaa4_again scenario_edge_msaa4_same
  scenario_edge_msaa4_gl scenario_edge_msaa4_gl_again scenario_edge_msaa4_gl_same render_gl_embed_includes
  app_fps_counter_msaa app_fps_counter_ssaa_gl
  stall_capture app_stall_catcher # the stall catcher (under 2 s; about 32 s: three real-time runs, over the
  # 20 s rule on purpose - the catcher's only real-time check in this tier)
  app_input_thread # the input thread in a real-time session with a slow gamepad update (0.2.1; about 12 s: two runs)
  app_menu_combo app_launcher_gamepad # the menu's gamepad combination; the launcher with gamepads (0.2.1; 1 s, 6 s)
  # the long representatives, one per main area (45-145 s each at ctest -j 8)
  scenario_title_to_race scenario_title_to_race_again scenario_title_to_race_same # time attack race, twice identical
  scenario_title_to_race_gl scenario_title_to_race_gl_same   # the same session on OpenGL, equal to the Vulkan run
  scenario_grand_prix            # Grand Prix race and standings
  scenario_story_chapter5        # story mode with its movies
  scenario_versus_2p             # VS battle on the split screen
  scenario_time_attack_ghost     # a race against the ghost saved on the memory card
  scenario_customize_garage      # garage, parts, colours, emblem
  parity_state_log               # the race against the original's state digests
  interp_replay_identity         # unlocked frame rate: replayed pictures equal the game's own
  app_ingame_menu                # the in-game menu in a race changes nothing the game sees
  scenario_problem_report        # the problem report (F12) in a race
  scenario_problem_report_off    # ... and none without --problem-reports (1.0.1)
  ultrawide_game_4_3             # the game's 4:3 setting wins over the ultrawide option (0.2.1; about 10 s alone)
)
# 0.3.0, post-process smoothing (FXAA, SMAA): the render scenes on every graphics API (1-3 s each). The races with each
# mode and the live switch (scenario_post_smoothing_*: 13-20 s each alone, 40-70 s at ctest -j 6) are full only.
foreach(fzgx_mode IN ITEMS fxaa smaa)
  list(APPEND fzgx_quick_tests render_gx_scene_${fzgx_mode} render_gx_scene_${fzgx_mode}_gl
       render_gx_scene_${fzgx_mode}_gl_plain41 render_gx_scene_${fzgx_mode}_gl_same
       render_gx_scene_${fzgx_mode}_gl_same_plain41)
endforeach()
# 0.3.0, both anti-aliasing settings together (render scenes, 1-3 s each)
foreach(fzgx_combo IN ITEMS msaa4_smaa ssaa4_fxaa)
  list(APPEND fzgx_quick_tests render_gx_scene_${fzgx_combo} render_gx_scene_${fzgx_combo}_gl
       render_gx_scene_${fzgx_combo}_gl_plain41)
endforeach()
# 0.3.0, anti-aliasing that cannot run (edge smoothing back after its fallback, SMAA unavailable while FXAA works) and
# the frame-rate counter naming the post-process smoothing that runs (5-15 s each)
list(APPEND fzgx_quick_tests app_aa_fallbacks app_aa_fallbacks_gl app_fps_counter_smaa app_fps_counter_smaa_fail)
# 0.4.0, the other graphics options: each area's tests in a file of its own (they may add quick tests to the list above)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v040_textures.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v040_window.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v040_game.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v040_all.cmake)  # (every option at once: after the areas' files)
# 0.5.0, the last missing pieces of the game: each area's tests in a file of its own (they may add quick tests to the
# list above): the start-up logo and the synthesized waves from main.dol, main.dol's rand and qsort, the small items
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v050_assets.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v050_msl.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v050_small.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v050_integration.cmake)  # (every PORT TODO fixed or accepted)
# 0.6.0, race captures read back from the GPU (they may add quick tests to the list above): the read-back in both
# renderers and its encoder, then the staff roll's six photos
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v060_render.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v060_game.cmake)

# 0.7.0: the mega testing's tests, each area's in a file of its own (they may add quick tests to the list above; long
# tests get the label `long` from fzgx_scenario_timeout or where they are added): the scaffold (the known-problem
# markers' self-tests, the problem list's check, the countdown line), the scenario files without a test so far, the
# Grand Prix of every cup and class, the parity sweep's digests
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v070_scaffold.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v070_scenarios.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v070_gp.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v070_parity.cmake)
# 0.8.0: the mega testing part 2, each area's tests in a file of its own (as 0.7.0's; the sweep tests with
# fzgx_sweep_test, the top of this file): the scaffold (the new development commands, the long-play tools' self-test),
# story mode on every chapter and difficulty, the staff ghosts and pilot points, the endings and interviews, the
# parity story sweep's digests
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v080_scaffold.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v080_story.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v080_ghosts.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v080_endings.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v080_parity.cmake)
# 0.8.1: the EFB alpha's rules (constant destination alpha, P-860; copies to RGB5A3)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v081_pictures.cmake)
# 0.8.1: reads past the end of a heap block under two arena addresses (P-920; sweep tier) and the
# process memory over four OpenGL race starts (P-921; full tier)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v081_fix.cmake)
# 0.9.0, Windows comfort and docs: each area's tests in a file of its own (they may add quick tests to the list
# above): the program as a window program (no text window; its output without a console), the play folder in its
# release layout with its licences, the game paused while its window is not in front, the documentation's check
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v090_window.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v090_package.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v090_focus.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v090_docs.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v100_public_text.cmake)
# 0.9.1, fixes: each area's tests in a file of its own (they may add quick tests to the list above): the message
# boxes (their buttons fit their texts), a sound device chosen by its name (unplugged and plugged in again), the
# session log's lines (settings changed in the in-game menu, slow stretches, the in-game menu's time in the stall lines)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v091_boxes.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v091_audio.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v091_diag.cmake)
# 0.10.0: importing GameCube / Dolphin saves (docs/INPUT_AND_SAVES.md)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v0100_import.cmake)
# 0.11.0: the checking build (docs/OUT_OF_BOUNDS.md), P-1000, and the sound code's car index
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v0110_p1000.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v0110_sanitize.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v0110_fixes.cmake)
# 0.12.0: clean code (docs/CODING.md "Clean code"): the clean-code checks and the same-code proof's tools
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v0120_clean.cmake)
# 1.0.0: the long texts read from the player's data folder (the loader and the data folder's check)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v100_texts.cmake)
# Linux: the play folder (tools/package/make_play_folder_linux.sh; Linux only)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/linux_package.cmake)
# macOS: the app (tools/package/make_app_macos.sh; macOS only)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/macos_package.cmake)
# The every-scenario check (0.7.0, in fzgx_label_test_tiers below): every tests/scenarios/*.txt must be run by a test,
# or the configure step of the full development build stops (a new script is registered where its test is added:
# fzgx_scenario_test / fzgx_scenario_scripts_used, the top of this file); since 0.8.0 also every
# tests/scenarios/sweep/*.txt when FZGX_SWEEP_TESTS is on (off: they are only counted). A reduced build (the extractor
# only, -DFZGX_BUILD_GAME=OFF, or no Python 3) leaves tests out by design, so there the scripts they run are only
# listed.

# Gives every test of <dir> and its subdirectories the label `full`, those of fzgx_quick_tests also `quick`, and
# collects what fzgx_label_test_tiers checks (each test's directory, the fixtures' setup tests). A sweep test
# (fzgx_sweep_test) gets the label `sweep` instead and loses `long` (fzgx_scenario_timeout's): it is in no other tier.
function(fzgx_label_tests dir)
  get_property(tests DIRECTORY "${dir}" PROPERTY TESTS)
  get_property(sweep_tests GLOBAL PROPERTY FZGX_SWEEP_TEST_NAMES)
  foreach(test IN LISTS tests)
    if(test IN_LIST sweep_tests)
      get_property(labels TEST "${test}" DIRECTORY "${dir}" PROPERTY LABELS)
      list(REMOVE_ITEM labels full long quick)
      list(APPEND labels sweep)
      set_property(TEST "${test}" DIRECTORY "${dir}" PROPERTY LABELS "${labels}")
      set_property(GLOBAL APPEND PROPERTY FZGX_ALL_TESTS "${test}")
      set_property(GLOBAL PROPERTY "FZGX_TEST_DIR_${test}" "${dir}")
      if(test IN_LIST fzgx_quick_tests)
        message(WARNING "Test tiers: the sweep test ${test} is in fzgx_quick_tests: a sweep test is never quick")
      endif()
      continue()
    endif()
    set_property(TEST "${test}" DIRECTORY "${dir}" APPEND PROPERTY LABELS full)
    set_property(GLOBAL APPEND PROPERTY FZGX_ALL_TESTS "${test}")
    set_property(GLOBAL PROPERTY "FZGX_TEST_DIR_${test}" "${dir}")
    get_property(setups TEST "${test}" DIRECTORY "${dir}" PROPERTY FIXTURES_SETUP)
    foreach(fixture IN LISTS setups)
      set_property(GLOBAL APPEND PROPERTY "FZGX_FIXTURE_SETUP_${fixture}" "${test}")
    endforeach()
    if(test IN_LIST fzgx_quick_tests)
      set_property(TEST "${test}" DIRECTORY "${dir}" APPEND PROPERTY LABELS quick)
      get_property(required TEST "${test}" DIRECTORY "${dir}" PROPERTY FIXTURES_REQUIRED)
      foreach(fixture IN LISTS required)
        set_property(GLOBAL APPEND PROPERTY FZGX_QUICK_FIXTURES "${test}:${fixture}")
      endforeach()
    endif()
  endforeach()
  get_property(subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
  foreach(sub IN LISTS subdirs)
    fzgx_label_tests("${sub}")
  endforeach()
endfunction()
# The labels of `test` (each once) in `out_var`.
function(fzgx_test_labels test out_var)
  get_property(dir GLOBAL PROPERTY "FZGX_TEST_DIR_${test}")
  get_property(labels TEST "${test}" DIRECTORY "${dir}" PROPERTY LABELS)
  list(REMOVE_DUPLICATES labels)
  set(${out_var} "${labels}" PARENT_SCOPE)
endfunction()
# Labels every test, then checks: a quick test whose fixture has a setup test that is not quick, names in the quick
# list that are no test of this build, a test both quick and long, a test outside the long group that needs a long
# setup test; gives known_problem from the scenario scripts' markers; prints the summary, writes fzgx_tests.txt and
# fzgx_scenarios.txt; the every-scenario check.
function(fzgx_label_test_tiers)
  fzgx_label_tests("${CMAKE_CURRENT_SOURCE_DIR}")
  get_property(all GLOBAL PROPERTY FZGX_ALL_TESTS)
  get_property(pairs GLOBAL PROPERTY FZGX_QUICK_FIXTURES)
  foreach(pair IN LISTS pairs)
    string(REPLACE ":" ";" parts "${pair}")
    list(GET parts 0 test)
    list(GET parts 1 fixture)
    get_property(setups GLOBAL PROPERTY "FZGX_FIXTURE_SETUP_${fixture}")
    foreach(setup IN LISTS setups)
      if(NOT setup IN_LIST fzgx_quick_tests)
        message(WARNING "Test tiers: the quick test ${test} requires the fixture ${fixture}, whose setup test ${setup} "
                        "is not quick, so ctest -L quick would run it anyway. Add ${setup} to fzgx_quick_tests "
                        "(tests/CMakeLists.txt) or take ${test} out of the list.")
      endif()
    endforeach()
  endforeach()
  set(missing "")
  foreach(test IN LISTS fzgx_quick_tests)
    if(NOT test IN_LIST all)
      list(APPEND missing "${test}")
    endif()
  endforeach()
  if(missing)
    # the full development build (the game, the renderer, Python 3) has every test of the list: a name missing there is
    # misspelt or the test was renamed
    if(TARGET fzgx AND TARGET fzgx_render AND Python3_FOUND)
      set(kind WARNING)
    else()
      set(kind STATUS)
    endif()
    string(REPLACE ";" " " missing "${missing}")
    message(${kind} "Test tiers: fzgx_quick_tests names tests this build does not have: ${missing}")
  endif()

  # known_problem from the markers of the registered scenario scripts (P-000: the self-tests' made-up problem)
  get_property(entries GLOBAL PROPERTY FZGX_SCENARIO_SCRIPTS)
  set(registered "")
  foreach(entry IN LISTS entries)
    string(REPLACE "|" ";" parts "${entry}")
    list(GET parts 1 test)
    list(GET parts 2 kind)
    list(GET parts 3 script)
    if(NOT test IN_LIST all)
      message(FATAL_ERROR "Test tiers: fzgx_scenario_test / fzgx_scenario_scripts_used name the test ${test} (script "
                          "${script}), which this build does not have")
    endif()
    list(APPEND registered "${script}")
    set_property(GLOBAL APPEND PROPERTY "FZGX_SCRIPT_TESTS_${script}" "${test}")
    file(STRINGS "${script}" markers REGEX "^# known-problem: P-[0-9][0-9][0-9] ")
    list(FILTER markers EXCLUDE REGEX "^# known-problem: P-000 ")
    if(markers)
      if(kind STREQUAL "run")
        get_property(dir GLOBAL PROPERTY "FZGX_TEST_DIR_${test}")
        get_property(labels TEST "${test}" DIRECTORY "${dir}" PROPERTY LABELS)
        if(NOT "known_problem" IN_LIST labels)
          set_property(TEST "${test}" DIRECTORY "${dir}" APPEND PROPERTY LABELS known_problem)
        endif()
      else()
        message(WARNING "Test tiers: ${script} has known-problem markers, but the test ${test} runs it in a check file "
                        "that does not read them: give ${test} WILL_FAIL (or a check of its own) and the label "
                        "known_problem where it is added, or a script of its own (docs/PROBLEMS.md \"Markers\")")
      endif()
    endif()
  endforeach()

  # the summary, the warnings of the long group, the list of the tests
  set(count 0)
  set(n_quick 0)
  set(n_long 0)
  set(n_known 0)
  set(n_sweep 0)
  string(CONCAT listing "# every test of this build and its labels (tests/CMakeLists.txt, the test tiers; written "
                       "by the configure step; \"sweep,off\": a sweep test this build leaves out, FZGX_SWEEP_TESTS "
                       "off)\n")
  foreach(test IN LISTS all)
    fzgx_test_labels("${test}" labels)
    if("sweep" IN_LIST labels)
      math(EXPR n_sweep "${n_sweep} + 1")
    else()
      math(EXPR count "${count} + 1")
    endif()
    if("quick" IN_LIST labels)
      math(EXPR n_quick "${n_quick} + 1")
    endif()
    if("long" IN_LIST labels)
      math(EXPR n_long "${n_long} + 1")
      if("quick" IN_LIST labels)
        message(WARNING "Test tiers: ${test} is both quick and long: a long test is never quick (take it out of "
                        "fzgx_quick_tests, or make it shorter)")
      endif()
    else()
      get_property(dir GLOBAL PROPERTY "FZGX_TEST_DIR_${test}")
      get_property(required TEST "${test}" DIRECTORY "${dir}" PROPERTY FIXTURES_REQUIRED)
      foreach(fixture IN LISTS required)
        get_property(setups GLOBAL PROPERTY "FZGX_FIXTURE_SETUP_${fixture}")
        foreach(setup IN LISTS setups)
          fzgx_test_labels("${setup}" setup_labels)
          if("long" IN_LIST setup_labels)
            message(WARNING "Test tiers: ${test} is not long but requires the fixture ${fixture}, whose setup test "
                            "${setup} is long, so ctest -LE long would run the long setup anyway: label ${test} long "
                            "too, or give it a shorter setup")
          endif()
        endforeach()
      endforeach()
    endif()
    if("known_problem" IN_LIST labels)
      math(EXPR n_known "${n_known} + 1")
    endif()
    string(REPLACE ";" "," labels "${labels}")
    string(APPEND listing "${test} ${labels}\n")
  endforeach()
  # the sweep tests named by fzgx_sweep_test: with the option off listed as left out, with it on each must exist
  get_property(sweep_tests GLOBAL PROPERTY FZGX_SWEEP_TEST_NAMES)
  if(sweep_tests)
    list(REMOVE_DUPLICATES sweep_tests)
  endif()
  set(n_sweep_off 0)
  foreach(test IN LISTS sweep_tests)
    if(NOT test IN_LIST all)
      if(FZGX_SWEEP_TESTS)
        message(WARNING "Test tiers: fzgx_sweep_test names ${test}, which this build does not have although "
                        "FZGX_SWEEP_TESTS is on (add it inside if(FZGX_SWEEP_TESTS), the top of tests/CMakeLists.txt)")
      else()
        string(APPEND listing "${test} sweep,off\n")
        math(EXPR n_sweep_off "${n_sweep_off} + 1")
      endif()
    endif()
  endforeach()
  file(WRITE "${CMAKE_BINARY_DIR}/fzgx_tests.txt" "${listing}")
  if(FZGX_SWEEP_TESTS)
    set(sweep_text "${n_sweep} sweep")
  else()
    set(sweep_text "${n_sweep_off} sweep left out (FZGX_SWEEP_TESTS off)")
  endif()
  message(STATUS "Test tiers: ${count} tests (full), ${n_quick} quick, ${n_long} long, ${n_known} known_problem, "
                 "${sweep_text}")

  # every scenario script of tests/scenarios run by a test (and the list of each script's tests); CONFIGURE_DEPENDS: a
  # script added later runs the configure step again at the next build, so the check sees it
  # (0.8.0) the sweep's scripts (tests/scenarios/sweep) count only with FZGX_SWEEP_TESTS on; off they are listed as
  # left out
  file(GLOB scenario_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/scenarios/*.txt")
  file(GLOB sweep_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/scenarios/sweep/*.txt")
  list(SORT scenario_files)
  list(SORT sweep_files)
  set(unrun "")
  string(CONCAT listing "# every input script of tests/scenarios and the tests that run it (tests/CMakeLists.txt, "
                       "the registry)\n")
  if(FZGX_SWEEP_TESTS)
    list(APPEND scenario_files ${sweep_files})
  else()
    foreach(file IN LISTS sweep_files)
      get_filename_component(name "${file}" NAME)
      string(APPEND listing "sweep/${name} (sweep: FZGX_SWEEP_TESTS off)\n")
    endforeach()
    list(LENGTH sweep_files n_sweep_files)
    if(n_sweep_files GREATER 0)
      message(STATUS "Test tiers: scripts of tests/scenarios/sweep not checked (FZGX_SWEEP_TESTS off): "
                     "${n_sweep_files}")
    endif()
  endif()
  foreach(file IN LISTS scenario_files)
    get_filename_component(file "${file}" ABSOLUTE)
    get_filename_component(name "${file}" NAME)
    if(file MATCHES "/scenarios/sweep/[^/]*$")
      set(name "sweep/${name}")
    endif()
    get_property(tests GLOBAL PROPERTY "FZGX_SCRIPT_TESTS_${file}")
    get_property(elsewhere GLOBAL PROPERTY "FZGX_SCRIPT_ELSEWHERE_${file}")
    if(tests)
      list(REMOVE_DUPLICATES tests)
      string(REPLACE ";" "," tests "${tests}")
      string(APPEND listing "${name} ${tests}\n")
    elseif(elsewhere)
      string(APPEND listing "${name} (${elsewhere} only)\n")
    else()
      string(APPEND listing "${name} -\n")
      list(APPEND unrun "${name}")
    endif()
  endforeach()
  file(WRITE "${CMAKE_BINARY_DIR}/fzgx_scenarios.txt" "${listing}")
  if(unrun)
    # the full development build (the game, the renderer, Python 3) has every test: a script run by no test there stops
    # the configure step; a reduced build (the extractor only, no Python 3) leaves tests out, so it only says so
    if(TARGET fzgx AND TARGET fzgx_render AND Python3_FOUND)
      set(kind FATAL_ERROR)
      string(CONCAT why "Register each where its test is added (fzgx_scenario_test or fzgx_scenario_scripts_used, the "
                        "top of tests/CMakeLists.txt).")
    else()
      set(kind STATUS)
      set(why "(A reduced build, without the game, the renderer or Python 3, leaves their tests out.)")
    endif()
    list(LENGTH unrun n_unrun)
    string(REPLACE ";" " " unrun "${unrun}")
    message(${kind} "Test tiers: ${n_unrun} scripts of tests/scenarios are run by no test: ${unrun}. ${why}")
  endif()
endfunction()
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/v100_version.cmake)
# the label ci, the tests GitHub Actions runs (before the tiers, so <build>/fzgx_tests.txt lists it)
include(${CMAKE_CURRENT_SOURCE_DIR}/ci_tests.cmake)
cmake_language(DEFER CALL fzgx_label_test_tiers)
