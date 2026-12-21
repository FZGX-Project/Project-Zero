# Runs a scripted session that ends in a fatal error (fatal_log.txt: "!panic") and checks what the session log kept
# (docs/DIAGNOSTICS.md): the panic message and the game's state, written out before the program ended, and the
# crash report of the fatal error (crash.txt: the panic, the place that called OSPanic; exit code 3).
#   cmake -DEXE=<fzgx> -DSCRIPT=<input script> -DFRAMES=<n> -DOUT=<fresh folder> [-DHIDDEN=ON] -P check_fatal_log.cmake
# HIDDEN=ON runs the same session in a window that is never shown instead of --headless (FZGX_HIDDEN_WINDOW=1,
# --no-launcher, --null-audio, a 640x480 window from settings.ini): an unattended run as well, so the program must end
# the same way without a message box; its session log must say "unattended: the window is never shown". The run is
# stopped after 150 s (a message box would wait for a click until then) and the test fails.
# Needs FZGX_DATA=<extracted data folder> (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
if(HIDDEN)
  file(MAKE_DIRECTORY "${OUT}/save")
  file(WRITE "${OUT}/save/settings.ini"
       "[graphics]\nwindow_mode = windowed\nwindow_width = 640\nwindow_height = 480\ninternal_scale = 1\nvsync = 0\n")
  set(run_how ${CMAKE_COMMAND} -E env FZGX_HIDDEN_WINDOW=1 "${EXE}" --no-launcher --null-audio)
else()
  set(run_how "${EXE}" --headless)
endif()
execute_process(
  COMMAND ${run_how} --data "$ENV{FZGX_DATA}" --save "${OUT}/save" --virtual-time --frames ${FRAMES} --input "${SCRIPT}"
  TIMEOUT 150 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(rc MATCHES "timeout")  # (the run was stopped: "Process terminated due to timeout")
  message(FATAL_ERROR "scenario ${SCRIPT}: the program did not end by itself (${rc}): a message box?\n${err}")
endif()
if(rc EQUAL 0 OR NOT err MATCHES "PANIC diag.cpp:[0-9]+: !panic")
  message(FATAL_ERROR "scenario ${SCRIPT}: expected an abort with the panic message (exit ${rc}):\n${err}")
endif()
file(GLOB logs "${OUT}/save/logs/ProjectZero-*.log")
list(LENGTH logs n)
if(NOT n EQUAL 1)
  message(FATAL_ERROR "scenario ${SCRIPT}: ${n} session logs in ${OUT}/save/logs, expected 1")
endif()
file(READ "${logs}" text)
if(HIDDEN AND NOT text MATCHES " \\| unattended: the window is never shown \\(FZGX_HIDDEN_WINDOW\\)")
  message(FATAL_ERROR "scenario ${SCRIPT}: the session log does not say that the run is unattended:\n${text}")
endif()
foreach(expect IN ITEMS "--- system ---" " 900 ! PANIC diag.cpp:" " 900 ! fatal: PANIC" "! scene: MD_TITLE / "
                        "! the last scene changes:" "!   frame 305: MD_TITLE / SMD_TITLE_MEMCARD")
  string(FIND "${text}" "${expect}" at)
  if(at LESS 0)
    message(FATAL_ERROR "scenario ${SCRIPT}: the session log has no \"${expect}\":\n${text}")
  endif()
endforeach()
# the crash report of the fatal error (docs/DIAGNOSTICS.md "Crash and hang reports"): the panic, the place that
# called OSPanic (the "!panic" command of diag.cpp) and OSPanic on the stack, the log's final line, exit code 3
if(NOT rc EQUAL 3)
  message(FATAL_ERROR "scenario ${SCRIPT}: expected exit code 3 (a fatal error), got ${rc}")
endif()
file(GLOB reports LIST_DIRECTORIES true "${OUT}/save/reports/crash-*")
list(LENGTH reports n)
if(NOT n EQUAL 1 OR NOT EXISTS "${reports}/crash.txt" OR NOT EXISTS "${reports}/state.txt")
  message(FATAL_ERROR "scenario ${SCRIPT}: expected one crash report with crash.txt and state.txt, found ${n}")
endif()
file(READ "${reports}/crash.txt" crash)
set(caller "diag::open")
if(APPLE)  # (the command's call of OSPanic is its last one: on ARM64 a jump, which leaves the command no stack frame)
  set(caller "run_command")
endif()
foreach(expect IN ITEMS "what: PANIC diag\\.cpp:[0-9]+: !panic"
                        "where: ProjectZero(\\.exe)?\\+0x[0-9a-f]+  [^\n]*${caller}"
                        "\n  #[0-9]+ +ProjectZero(\\.exe)?\\+0x[0-9a-f]+  OSPanic\\+0x")
  if(NOT crash MATCHES "${expect}")
    message(FATAL_ERROR "scenario ${SCRIPT}: crash.txt has no \"${expect}\":\n${crash}")
  endif()
endforeach()
file(STRINGS "${logs}" lines)
list(GET lines -1 last)
if(NOT last MATCHES "! crash report: saved .*the program ends \\(exit code 3\\)$")
  message(FATAL_ERROR "scenario ${SCRIPT}: the session log does not end with the crash report's line: ${last}")
endif()
message("scenario ${SCRIPT}: ok (the log kept the fatal error and the state; crash report ${reports})")
