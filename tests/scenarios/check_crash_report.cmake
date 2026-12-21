# Runs a scripted session that crashes ("!crash", crash_report.txt) or hangs ("!hang", hang_report.txt) on purpose and
# checks the report (docs/DIAGNOSTICS.md "Crash and hang reports"):
#   cmake -DEXE=<fzgx> -DSCRIPT=<input script> -DFRAMES=<n> -DOUT=<fresh folder> -DKIND=crash|hang [-DHIDDEN=ON]
#         [-DSYMBOLIZER=<llvm-symbolizer>] [-DLLDB=<lldb>] [-DNO_BUFFERS=ON] -P check_crash_report.cmake
# The program must end with a non-zero exit code (124 for a hang) without a message box (--headless: a box would wait
# for a click and the test would time out), and OUT/save/reports/<KIND>-*/ must hold <KIND>.txt with the function
# fzgx_dev_crash / fzgx_dev_hang on the faulting / hung thread's stack, the minidump (Windows), state.txt, input.txt,
# audio.wav, frames/ and session.log; the session log must end with the report's final line. With SYMBOLIZER, the
# report's first program offset must give that function and its line in crash.cpp; with LLDB (Windows), the minidump
# opened in lldb must show the function on the stack of its exception thread.
# HIDDEN=ON runs the same session in a window that is never shown instead of --headless (FZGX_HIDDEN_WINDOW=1,
# --no-launcher, --null-audio, a 640x480 window from settings.ini): an unattended run as well, so the program must end
# the same way without a message box; its session log must say "unattended: the window is never shown". The run is
# stopped after 150 s (a message box would wait for a click until then) and the test fails.
# The run gets --problem-reports (1.0.1), which keeps the buffers of the last moments. NO_BUFFERS=ON runs without it:
# the report must have no input.txt, audio.wav and frames/ (nothing was kept), and everything else the same.
# Needs FZGX_DATA=<extracted data folder> (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
if(KIND STREQUAL "crash")
  set(fn fzgx_dev_crash)
else()
  set(fn fzgx_dev_hang)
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
if(NOT NO_BUFFERS)
  list(APPEND run_how --problem-reports)
endif()
execute_process(
  COMMAND ${run_how} --data "$ENV{FZGX_DATA}" --save "${OUT}/save" --virtual-time --frames ${FRAMES} --input "${SCRIPT}"
  TIMEOUT 150 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(rc MATCHES "timeout")  # (the run was stopped: "Process terminated due to timeout")
  message(FATAL_ERROR "scenario ${SCRIPT}: the program did not end by itself (${rc}): a message box?\n${err}")
endif()
if(KIND STREQUAL "hang" AND NOT rc EQUAL 124)
  message(FATAL_ERROR "scenario ${SCRIPT}: expected exit code 124 (hang), got ${rc}:\n${err}")
elseif("${rc}" STREQUAL "0")
  message(FATAL_ERROR "scenario ${SCRIPT}: expected the program to crash (exit ${rc}):\n${err}")
endif()

function(fail what)
  message(FATAL_ERROR "scenario ${SCRIPT}: ${what}\n--- standard error ---\n${err}")
endfunction()
function(expect_text file needle)  # `needle`: a regular expression
  file(READ "${file}" text)
  if(NOT text MATCHES "${needle}")
    fail("${file} has no \"${needle}\"")
  endif()
endfunction()

file(GLOB reports LIST_DIRECTORIES true "${OUT}/save/reports/${KIND}-*")
list(LENGTH reports n)
if(NOT n EQUAL 1)
  fail("${n} ${KIND} reports in ${OUT}/save/reports, expected 1")
endif()
set(dir "${reports}")
foreach(f IN ITEMS ${KIND}.txt state.txt session.log)
  if(NOT EXISTS "${dir}/${f}")
    fail("the report has no ${f}")
  endif()
endforeach()
if(NO_BUFFERS)
  foreach(f IN ITEMS input.txt audio.wav frames)
    if(EXISTS "${dir}/${f}")
      fail("the report has ${f}, though the run had no --problem-reports")
    endif()
  endforeach()
else()
  foreach(f IN ITEMS input.txt audio.wav)
    if(NOT EXISTS "${dir}/${f}")
      fail("the report has no ${f}")
    endif()
  endforeach()
  file(GLOB pictures "${dir}/frames/frame_*.png")
  list(LENGTH pictures n)
  if(n LESS 5)
    fail("the report has ${n} pictures in frames/, expected at least 5")
  endif()
  file(SIZE "${dir}/audio.wav" bytes)
  if(bytes LESS 1000000)
    fail("audio.wav has ${bytes} bytes, expected the last seconds of sound")
  endif()
endif()
if(WIN32)
  if(NOT EXISTS "${dir}/ProjectZero.dmp")
    fail("the report has no minidump ProjectZero.dmp")
  endif()
  file(SIZE "${dir}/ProjectZero.dmp" bytes)
  if(bytes LESS 1000000 OR bytes GREATER 100000000)
    fail("ProjectZero.dmp has ${bytes} bytes, expected a few MB")
  endif()
endif()

# what happened and where
if(KIND STREQUAL "crash")
  if(WIN32)
    expect_text("${dir}/crash.txt" "what: EXCEPTION_ACCESS_VIOLATION \\(0xC0000005\\): writing address 0x0000000000000000")
    expect_text("${dir}/crash.txt" "where: ProjectZero\\.exe\\+0x[0-9a-f]+  ${fn}\\+0x")
  else()
    expect_text("${dir}/crash.txt" "what: SIG(SEGV|BUS)")
  endif()
  expect_text("${dir}/crash.txt" "\n  #[0-9]+ +[^ ]+  ${fn}\\+0x")
else()
  expect_text("${dir}/hang.txt" "what: no new picture for 1[0-9]\\.[0-9] s \\(the last one was frame 600\\)")
  # the first thread listed is the one that presented the last picture, and the function is on its stack
  file(READ "${dir}/hang.txt" text)
  string(FIND "${text}" "presented the last picture):" at)
  if(at LESS 0)
    fail("hang.txt names no thread that presented the last picture")
  endif()
  string(SUBSTRING "${text}" ${at} -1 rest)
  string(FIND "${rest}" "\n\n" end)
  string(SUBSTRING "${rest}" 0 ${end} first_thread)
  if(NOT first_thread MATCHES "  #[0-9]+ +[^ ]+  ${fn}\\+0x")
    fail("the stack of the thread that presented the last picture has no ${fn}:\n${first_thread}")
  endif()
endif()
# where the source lines are: the program run here is a build with debug information and no symbols folder next to it,
# so the report names the program itself, in words that are right for a play folder's program too (it has no debug
# information; the developers keep the full program by build id: tools/package/make_play_folder.sh --symbols)
string(CONCAT symbols_re "\nsymbols with source lines: [^\n]*ProjectZero(\\.exe)? \\(the program itself if it has "
       "debug information; a play folder's program has none(: the developers keep the full program of build id "
       "[0-9A-Fa-f]+)?\\)\n")
expect_text("${dir}/${KIND}.txt" "${symbols_re}")
expect_text("${dir}/state.txt" "scene: MD_TITLE / SMD_TITLE_MEMCARD")
if(NOT NO_BUFFERS)
  expect_text("${dir}/input.txt" "\n300 A\n310\n")
endif()

# the session log ends with the report's final line (and the report's copy of it too)
file(GLOB logs "${OUT}/save/logs/ProjectZero-*.log")
list(LENGTH logs n)
if(NOT n EQUAL 1)
  fail("${n} session logs in ${OUT}/save/logs, expected 1")
endif()
foreach(log IN ITEMS "${logs}" "${dir}/session.log")
  file(STRINGS "${log}" lines)
  list(GET lines -1 last)
  if(NOT last MATCHES "! ${KIND} report: saved .*the program ends \\(exit code (0x[0-9A-F]+|[0-9]+)\\)$")
    fail("${log} does not end with the report's final line; its last line: ${last}")
  endif()
  expect_text("${log}" "! fatal: ${KIND}: ")
  file(READ "${log}" log_text)
  if(HIDDEN AND NOT log_text MATCHES " \\| unattended: the window is never shown \\(FZGX_HIDDEN_WINDOW\\)")
    fail("${log} does not say that the run is unattended (a window never shown)")
  endif()
endforeach()

# the offsets turn into the function and its source line
if(DEFINED SYMBOLIZER AND EXISTS "${SYMBOLIZER}")
  file(STRINGS "${dir}/${KIND}.txt" cmd REGEX "^source lines: llvm-symbolizer ")
  string(REGEX MATCH "--relative-address (0x[0-9a-f]+)" _ "${cmd}")
  set(offset "${CMAKE_MATCH_1}")
  if(offset STREQUAL "")
    fail("${KIND}.txt has no llvm-symbolizer command with an offset")
  endif()
  execute_process(COMMAND "${SYMBOLIZER}" "--obj=${EXE}" --relative-address ${offset} OUTPUT_VARIABLE sym
                  RESULT_VARIABLE src)
  if(NOT sym MATCHES "${fn}\r?\n[^\n]*crash\\.cpp:[0-9]+")
    fail("llvm-symbolizer --relative-address ${offset} gave no ${fn} in crash.cpp (exit ${src}):\n${sym}")
  endif()
endif()
# the minidump opens in lldb at the function
if(WIN32 AND DEFINED LLDB AND EXISTS "${LLDB}")
  execute_process(COMMAND "${LLDB}" -b -c "${dir}/ProjectZero.dmp" "${EXE}" -o "bt 8" OUTPUT_VARIABLE dbg ERROR_VARIABLE dbg
                  RESULT_VARIABLE drc TIMEOUT 120)
  if(NOT dbg MATCHES "frame #[0-9]+: 0x[0-9a-f]+ ProjectZero\\.exe`[^\n]*${fn}[^\n]* at crash\\.cpp:[0-9]+")
    fail("lldb -c ProjectZero.dmp does not show ${fn} at its line in crash.cpp (exit ${drc}):\n${dbg}")
  endif()
endif()
message("scenario ${SCRIPT}: ok (${KIND} report in ${dir})")
