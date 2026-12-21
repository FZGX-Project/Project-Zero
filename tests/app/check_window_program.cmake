# Checks ProjectZero.exe's standard output and standard error in the starts a window program gets (docs/DIAGNOSTICS.md
# "Session log", tests/cmake/v090_window.cmake):
#   cmake -DEXE=<fzgx> -DMODE=<mode> -DOUT=<folder> [-DHELPER=<start_detached>] [-DSCRIPT=<input script>]
#         -P check_window_program.cmake
# OUT is made fresh. HELPER (tests/app/start_detached.c) starts the program as Explorer or a shortcut does: no standard
# handles, no console.
# detached_log: started that way on a desktop nobody sees, on a processor without FMA3 (simulated with
#   FZGX_FAKE_CPU_WITHOUT_FMA): exit code 3, and the session log still has what the program printed - the command line
#   (standard output, a "|" line), the processor message (standard error, a "!" line) and "output: stdout none, stderr
#   none" - and never "could not be captured".
# detached_launcher: started that way (on the normal desktop: the graphics API needs it) with the launcher's test mode
#   (FZGX_LAUNCHER_TEST=quit:30, a window that is never shown): exit code 0, the session log has the launcher's lines and
#   the "graphics API:" line.
# detached_bad_option: started that way on a desktop nobody sees with an unknown option, once with FZGX_HIDDEN_WINDOW=1
#   and once with --headless after the unknown option (and neither variable), the helper without a console of its own
#   (--no-console: as from Explorer, nowhere to print): exit code 2 within 15 s each (nothing waits for a click).
# console_bad_option: started as from a command prompt (HELPER --hidden-console: no standard handles, but the parent
#   has a console, one without a window, and prints its text afterwards), on a desktop nobody sees, a window never
#   shown: --help prints the list of options into that console (it attaches to it), and an unknown option prints its
#   message and the list there too (it went into NUL before: nothing showed in the prompt); exit code 2 each, no
#   session log (the options are read before it opens).
# detached_report: started that way on a desktop nobody sees, headless in virtual time with the input script SCRIPT
#   (a "!report" = F12, then "!end"; needs FZGX_DATA, skipped without): one problem report whose session.log has the
#   report's own line, and the session log says it was saved.
# console_pipes: --console with both streams given as pipes (as every tool and test gives them): the program keeps the
#   pipes ("output: stdout pipe, stderr pipe" on standard output), the processor message on standard error, exit
#   code 3; --console is no unknown option.
# crt_line: an unattended run (--headless) says that the C runtime's error messages go to standard error (no message
#   box): on standard output and in the session log.
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")

# The one session log in OUT/save/logs (its text in `out_text`).
function(window_session_log out_text)
  file(GLOB logs "${OUT}/save/logs/ProjectZero-*.log")
  list(LENGTH logs n)
  if(NOT n EQUAL 1)
    message(FATAL_ERROR "${MODE}: ${n} session logs in ${OUT}/save/logs, expected 1")
  endif()
  file(READ "${logs}" text)
  set(${out_text} "${text}" PARENT_SCOPE)
endfunction()
# Fails unless `text` (named `what`) matches every regular expression of ARGN.
function(window_expect what text)
  foreach(re IN LISTS ARGN)
    if(NOT text MATCHES "${re}")
      message(FATAL_ERROR "${MODE}: ${what} has no line matching \"${re}\":\n${text}")
    endif()
  endforeach()
endfunction()

if(MODE STREQUAL "detached_log")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_FAKE_CPU_WITHOUT_FMA=1
                          "${HELPER}" --desktop --timeout 30 "${EXE}" --headless --save "${OUT}/save"
                  TIMEOUT 60 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 3)
    message(FATAL_ERROR "${MODE}: exit code ${rc}, expected 3 (the processor check):\n${out}\n${err}")
  endif()
  window_session_log(text)
  window_expect("the session log" "${text}" " \\| command line: [^\r\n]*--headless"
                " ! [^\r\n]*needs an x86-64 processor with the FMA3" " \\| output: stdout none, stderr none")
  if(text MATCHES "could not be captured")
    message(FATAL_ERROR "${MODE}: the session log could not capture the output:\n${text}")
  endif()
elseif(MODE STREQUAL "detached_launcher")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_LAUNCHER_TEST=quit:30
                          "${HELPER}" --timeout 90 "${EXE}" --save "${OUT}/save" --data "${OUT}/no-data" --null-audio
                  TIMEOUT 120 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${MODE}: exit code ${rc}, expected 0:\n${out}\n${err}")
  endif()
  window_session_log(text)
  window_expect("the session log" "${text}" " \\| command line: " " \\| output: stdout none, stderr none"
                " \\| launcher: open" " \\| launcher: quit" " \\| graphics API: ")
  if(text MATCHES "could not be captured")
    message(FATAL_ERROR "${MODE}: the session log could not capture the output:\n${text}")
  endif()
elseif(MODE STREQUAL "detached_bad_option")
  # (--no-console: the helper leaves its console, so the program finds none to print into, as from Explorer)
  set(run_1 ${CMAKE_COMMAND} -E env --unset=FZGX_LAUNCHER_TEST FZGX_HIDDEN_WINDOW=1
            "${HELPER}" --desktop --no-console --timeout 15 "${EXE}" --no-such-option --save "${OUT}/save")
  set(run_2 ${CMAKE_COMMAND} -E env --unset=FZGX_LAUNCHER_TEST --unset=FZGX_HIDDEN_WINDOW
            "${HELPER}" --desktop --no-console --timeout 15 "${EXE}" --no-such-option --headless --save "${OUT}/save")
  foreach(run IN ITEMS run_1 run_2)
    execute_process(COMMAND ${${run}} TIMEOUT 40 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 2)
      message(FATAL_ERROR "${MODE}: ${${run}}: exit code ${rc}, expected 2 within 15 s:\n${out}\n${err}")
    endif()
  endforeach()
elseif(MODE STREQUAL "console_bad_option")
  foreach(run IN ITEMS help bad)
    if(run STREQUAL "help")
      set(option --help)
      set(expected "usage: ProjectZero \\[options\\]")
    else()
      set(option --no-such-option)
      set(expected "unknown option --no-such-option" "usage: ProjectZero \\[options\\]")
    endif()
    execute_process(COMMAND ${CMAKE_COMMAND} -E env --unset=FZGX_LAUNCHER_TEST FZGX_HIDDEN_WINDOW=1
                            "${HELPER}" --hidden-console --desktop --timeout 15 "${EXE}" ${option} --save "${OUT}/save"
                    TIMEOUT 40 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 2)
      message(FATAL_ERROR "${MODE} (${option}): exit code ${rc}, expected 2 within 15 s:\n${out}\n${err}")
    endif()
    string(FIND "${out}" "start_detached: console text:" at_start)
    string(FIND "${out}" "start_detached: end of console text" at_end)
    if(at_start EQUAL -1 OR at_end EQUAL -1)
      message(FATAL_ERROR "${MODE} (${option}): the helper printed no console text:\n${out}\n${err}")
    endif()
    string(SUBSTRING "${out}" ${at_start} -1 console_text)
    window_expect("the command prompt's console (${option})" "${console_text}" ${expected})
  endforeach()
  file(GLOB logs "${OUT}/save/logs/ProjectZero-*.log")
  if(logs)
    message(FATAL_ERROR "${MODE}: a session log was written (the options are read before it opens): ${logs}")
  endif()
elseif(MODE STREQUAL "detached_report")
  if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
    message("scenario skipped: FZGX_DATA not set")
    return()
  endif()
  execute_process(COMMAND "${HELPER}" --desktop --timeout 240 "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save"
                          --headless --virtual-time --frames 700 --input "${SCRIPT}" --problem-reports
                  TIMEOUT 300 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${MODE}: exit code ${rc}, expected 0:\n${out}\n${err}")
  endif()
  file(GLOB reports LIST_DIRECTORIES true "${OUT}/save/reports/report-*")
  list(LENGTH reports n)
  if(NOT n EQUAL 1 OR NOT EXISTS "${reports}/session.log")
    message(FATAL_ERROR "${MODE}: expected one problem report with its session.log, found ${n}: ${reports}")
  endif()
  file(READ "${reports}/session.log" report_log)
  window_expect("the problem report's session.log" "${report_log}"
                " \\| report: problem report asked for \\(!report\\)" " \\| output: stdout none, stderr none")
  window_session_log(text)
  window_expect("the session log" "${text}" " \\| report: problem report asked for \\(!report\\)" " \\| report: saved "
                " \\| \\[frame [0-9]+\\] script: end")
elseif(MODE STREQUAL "console_pipes")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_FAKE_CPU_WITHOUT_FMA=1
                          "${EXE}" --console --headless --save "${OUT}/save"
                  TIMEOUT 60 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if("${out}${err}" MATCHES "unknown option")
    message(FATAL_ERROR "${MODE}: --console is an unknown option:\n${out}\n${err}")
  endif()
  if(NOT rc EQUAL 3)
    message(FATAL_ERROR "${MODE}: exit code ${rc}, expected 3 (the processor check):\n${out}\n${err}")
  endif()
  window_expect("standard output" "${out}" "(^|\n)output: stdout pipe, stderr pipe\r?\n")
  window_expect("standard error" "${err}" "needs an x86-64 processor with the FMA3")
elseif(MODE STREQUAL "crt_line")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_FAKE_CPU_WITHOUT_FMA=1 "${EXE}" --headless --save "${OUT}/save"
                  TIMEOUT 60 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  set(crt_re "unattended: the C runtime's error messages [^\r\n]* go to standard error")
  window_expect("standard output" "${out}" "${crt_re}")
  window_session_log(text)
  window_expect("the session log" "${text}" " \\| ${crt_re}")
else()
  message(FATAL_ERROR "check_window_program.cmake: unknown MODE ${MODE}")
endif()
message("${MODE}: ok")
