# 0.9.0: ProjectZero.exe as a window program (no text window when a player starts it; --console shows the messages).
# Included by tests/CMakeLists.txt after v081_fix.cmake, so its quick tests are appended to fzgx_quick_tests here; the
# labels (full, quick) are given by the deferred call at the end of tests/CMakeLists.txt.
#
# The tests of the program's output without a console (the session log, the launcher, problem reports when no
# descriptor is given), the list of options through a pipe, the scenario runner's check that the program's output
# reached the test, and the version information in the program file.
#
# A window program started from Explorer or a shortcut has no standard handles: the C runtime's stdout and stderr have
# no descriptor at all, and without src/app/console.h the session log would keep none of the printed lines while every
# test that passes pipes still passes. tests/app/start_detached.c starts the program that way (no standard handles,
# nothing inherited, no console; in a job object that ends it at its own time limit; with --desktop on a desktop nobody
# sees, for the runs without graphics). tests/app/check_window_program.cmake checks the runs:
#   app_log_without_console (about 1 s): started that way on a processor without FMA3 (simulated): the session log has
#     a standard output line, the processor message on standard error and "output: stdout none, stderr none".
#   app_launcher_without_console (about 5 s, the GPU): the launcher's test mode started that way (a window that is never
#     shown, on the normal desktop): the session log has the launcher's lines and "graphics API:".
#   app_bad_option_detached (about 1 s): an unknown option started that way, with FZGX_HIDDEN_WINDOW=1 and with
#     --headless after it: exit code 2 within 15 s (nothing ever waits for a click).
#   app_bad_option_console (about 1 s): started as typed into a command prompt (no standard handles; start_detached's
#     --hidden-console gives its parent a console without a window and prints that console's text): --help and an
#     unknown option print into that console (the option's message and the list), exit code 2, no session log.
#   reports_without_console (full tier, about 15 s, FZGX_DATA): a problem report ("!report") of a headless run started
#     that way (tests/scenarios/report_without_console.txt): the report's session.log has the program's lines.
#   app_console_switch_pipes (about 1 s): --console with pipes (as every tool gives them) changes nothing: "output:
#     stdout pipe, stderr pipe" and the processor message on the pipes.
#   app_help_pipe (under 1 s): --help through a pipe lists --console.
#   app_unattended_crt_errors (about 1 s): an unattended run says that the C runtime's error messages go to standard
#     error (no message box), also in the session log.
# app_window_subsystem (under a second): ProjectZero.exe is a window program (tests/app/check_subsystem.cmake reads its
#   PE header), so no text window opens with it; the other programs of the build stay console programs.
# app_version_resource (under a second): ProjectZero.exe has version information (Explorer's Properties > Details) with
#   the project's version (tests/app/check_version_resource.cmake reads it with llvm-readobj from the toolchain).
# scenario_output_sentinel_selftest (under a second, no game data): tests/scenarios/run_scenario.cmake fails when the
#   program's standard output did not reach the test (no "command line:" line): run with tests/app/silent.c (prints
#   nothing) and tests/scenarios/selftest_output_sentinel.txt (only an "# expect-not:" line, which would pass on missing
#   output), the runner must stop with its message (FZGX_DATA set to any folder: the runner skips without it).
if(TARGET fzgx AND WIN32)
  add_executable(start_detached ${CMAKE_CURRENT_SOURCE_DIR}/app/start_detached.c)
  target_link_libraries(start_detached PRIVATE shell32)
  set(fzgx_window_check ${CMAKE_CURRENT_SOURCE_DIR}/app/check_window_program.cmake)
  foreach(fzgx_window_case IN ITEMS app_log_without_console:detached_log app_launcher_without_console:detached_launcher
                                    app_bad_option_detached:detached_bad_option
                                    app_bad_option_console:console_bad_option
                                    app_console_switch_pipes:console_pipes app_unattended_crt_errors:crt_line)
    string(REPLACE ":" ";" fzgx_window_case "${fzgx_window_case}")
    list(GET fzgx_window_case 0 fzgx_window_test)
    list(GET fzgx_window_case 1 fzgx_window_mode)
    add_test(NAME ${fzgx_window_test}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DHELPER=$<TARGET_FILE:start_detached>
                     -DMODE=${fzgx_window_mode} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${fzgx_window_test}
                     -P ${fzgx_window_check})
    set_tests_properties(${fzgx_window_test} PROPERTIES TIMEOUT 150)
    list(APPEND fzgx_quick_tests ${fzgx_window_test})
  endforeach()
  add_test(NAME reports_without_console
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DHELPER=$<TARGET_FILE:start_detached>
                   -DMODE=detached_report -DOUT=${CMAKE_CURRENT_BINARY_DIR}/reports_without_console
                   -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/report_without_console.txt -P ${fzgx_window_check})
  set_tests_properties(reports_without_console PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped" TIMEOUT 360)
  fzgx_scenario_scripts_used(reports_without_console report_without_console.txt)
  add_test(NAME app_window_subsystem
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_subsystem.cmake)
  set_tests_properties(app_window_subsystem PROPERTIES TIMEOUT 60)
  list(APPEND fzgx_quick_tests app_window_subsystem)
  get_filename_component(fzgx_window_tool_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
  find_program(FZGX_LLVM_READOBJ llvm-readobj HINTS "${fzgx_window_tool_dir}")
  add_test(NAME app_version_resource
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DREADOBJ=${FZGX_LLVM_READOBJ} -DVERSION=${PROJECT_VERSION}
                   -DVERSION_TEXT=${FZGX_VERSION_TEXT} -P ${CMAKE_CURRENT_SOURCE_DIR}/app/check_version_resource.cmake)
  set_tests_properties(app_version_resource PROPERTIES TIMEOUT 60)
  list(APPEND fzgx_quick_tests app_version_resource)
elseif(TARGET fzgx)
  # (another system: reports_without_console's script is run by the Windows build only)
  fzgx_scenario_scripts_elsewhere(Windows report_without_console.txt)
endif()
if(TARGET fzgx)
  add_executable(silent_program ${CMAKE_CURRENT_SOURCE_DIR}/app/silent.c)
  add_test(NAME scenario_output_sentinel_selftest
           COMMAND ${CMAKE_COMMAND} -E env FZGX_DATA=${CMAKE_CURRENT_BINARY_DIR}
                   ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:silent_program>
                   -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/scenarios/selftest_output_sentinel.txt -DFRAMES=10
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_output_sentinel_selftest
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/run_scenario.cmake)
  set(fzgx_window_gap "[ \r\n]+")  # (CMake wraps the text of an error at spaces)
  string(REPLACE " " "${fzgx_window_gap}" fzgx_window_pass "the program's output did not reach the test")
  set_tests_properties(scenario_output_sentinel_selftest PROPERTIES PASS_REGULAR_EXPRESSION "${fzgx_window_pass}"
                                                                    SKIP_REGULAR_EXPRESSION "scenario skipped"
                                                                    TIMEOUT 60)
  fzgx_scenario_scripts_used(scenario_output_sentinel_selftest selftest_output_sentinel.txt)
  list(APPEND fzgx_quick_tests scenario_output_sentinel_selftest)
  add_test(NAME app_help_pipe COMMAND $<TARGET_FILE:fzgx> --help)
  # "--console" followed by blanks and its text ("--console-colour" is another option)
  set_tests_properties(app_help_pipe PROPERTIES PASS_REGULAR_EXPRESSION "  --console +[a-z]"
                                                FAIL_REGULAR_EXPRESSION "unknown option" TIMEOUT 60)
  list(APPEND fzgx_quick_tests app_help_pipe)
endif()
