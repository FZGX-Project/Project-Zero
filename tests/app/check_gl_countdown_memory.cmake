# The process memory over four race starts with OpenGL in a never-shown window (docs/PROBLEMS.md P-921; ctest
# app_gl_countdown_memory, about 15-30 s):
#   cmake -DEXE=<fzgx> -DSCRIPT=<tests/app/countdown_retry_loop.txt> -DOUT=<folder> -P check_gl_countdown_memory.cmake
# Needs FZGX_DATA (skipped without); Windows only (the memory log's private bytes are read there only). The run:
# OpenGL, a 640x480 window that is never shown (FZGX_HIDDEN_WINDOW=1, as long play runs its sessions: the window
# presents every picture), vsync off, scale 1, virtual time, the time attack retry loop to its end (about 7000 frames),
# the memory log (--mem-log) every 1200 frames and at every scene change.
# A race start (countdown) is a memory log row of the scene kind with race state 40 followed by the next one with
# race state 41 at least 100 frames later (that leaves out the title demo's one-frame state 40). The private bytes at
# the fourth race start's GO row minus those at the first one's must stay under 30 MB. The game starts a thread for
# every frame of a race start (the gate panel's picture decoder, about 420 a race start); before the fix of P-921 each
# ran on a new host thread, and one vendor's OpenGL driver with its threaded optimization kept about 60-70 KB for every
# host thread that ever ran: +73.8 MB over the three race starts here without the fix. With the host threads used
# again the steps are about 0.
# This only catches a driver that keeps memory for every host thread (it passes on others, and in a headless run,
# where the driver's threaded mode never starts); the guard on every machine is test_sched (ctest sched), which counts
# the host threads.
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
if(NOT WIN32 AND NOT CMAKE_HOST_WIN32)
  message("scenario skipped: the memory log's private bytes are read on Windows only")
  return()
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/save")
file(WRITE "${OUT}/save/settings.ini"
     "[graphics]\nwindow_mode = windowed\nwindow_width = 640\nwindow_height = 480\ninternal_scale = 1\nvsync = 0\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_HIDDEN_WINDOW=1
                        "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save" --no-launcher --null-audio
                        --renderer opengl --scale 1 --virtual-time --frames 7600 --input "${SCRIPT}"
                        --mem-log "${OUT}/mem.csv" --mem-every 1200
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 600)
file(WRITE "${OUT}/out.txt" "${out}")
file(WRITE "${OUT}/err.txt" "${err}")
if(NOT rc EQUAL 0 OR err MATCHES "not decompiled yet|PANIC")
  message(FATAL_ERROR "OpenGL race starts: the run failed (exit ${rc}):\n${err}")
endif()
# the script's "# expect:" lines
file(STRINGS "${SCRIPT}" expects REGEX "^# expect: ")
foreach(line IN LISTS expects)
  string(REGEX REPLACE "^# expect: " "" text "${line}")
  string(FIND "${out}${err}" "${text}" at)
  if(at LESS 0)
    message(FATAL_ERROR "OpenGL race starts: the run's output has no line with \"${text}\"")
  endif()
endforeach()
if(NOT EXISTS "${OUT}/mem.csv")
  message(FATAL_ERROR "OpenGL race starts: ${OUT}/mem.csv was not written")
endif()
file(STRINGS "${OUT}/mem.csv" rows)
list(GET rows 0 header)
string(REPLACE "," ";" names "${header}")
list(FIND names frame col_frame)
list(FIND names why col_why)
list(FIND names race_state col_state)
list(FIND names private_mb col_private)
if(col_frame LESS 0 OR col_why LESS 0 OR col_state LESS 0 OR col_private LESS 0)
  message(FATAL_ERROR "OpenGL race starts: mem.csv has the header \"${header}\"")
endif()
list(REMOVE_AT rows 0)
set(start_frame "")
set(start_mb "")
set(go_frames "")
set(go_mbs "")
set(steps_text "")
foreach(row IN LISTS rows)
  string(REPLACE "," ";" values "${row}")
  list(LENGTH values n)
  if(n LESS_EQUAL col_private)
    continue()
  endif()
  list(GET values ${col_why} why)
  if(NOT why STREQUAL "scene")
    continue()
  endif()
  list(GET values ${col_frame} frame)
  list(GET values ${col_state} state)
  list(GET values ${col_private} mb)
  if(state STREQUAL "40")
    set(start_frame "${frame}")
    set(start_mb "${mb}")
  elseif(state STREQUAL "41" AND NOT start_frame STREQUAL "")
    math(EXPR frames "${frame} - ${start_frame}")
    if(frames GREATER_EQUAL 100)
      list(APPEND go_frames "${frame}")
      list(APPEND go_mbs "${mb}")
      string(APPEND steps_text "  race start: state 40 at frame ${start_frame} (${start_mb} MB) -> 41 at frame ${frame} "
             "(${mb} MB)\n")
    endif()
    set(start_frame "")
  endif()
endforeach()
list(LENGTH go_frames countdowns)
if(NOT countdowns EQUAL 4)
  message(FATAL_ERROR "OpenGL race starts: ${countdowns} race start(s) in mem.csv, 4 expected:\n${steps_text}")
endif()
list(GET go_mbs 0 first_mb)
list(GET go_mbs 3 last_mb)
# MB (as mem.csv writes them, at most one decimal) in tenths of a MB: cmake's math has no fractions.
function(mb_tenths mb out_var)
  if(mb MATCHES "^([0-9]+)\\.([0-9])[0-9]*$")
    set(${out_var} "${CMAKE_MATCH_1}${CMAKE_MATCH_2}" PARENT_SCOPE)
  elseif(mb MATCHES "^[0-9]+$")
    set(${out_var} "${mb}0" PARENT_SCOPE)
  else()
    message(FATAL_ERROR "OpenGL race starts: the private bytes \"${mb}\" are no number like 123.4")
  endif()
endfunction()
mb_tenths("${first_mb}" first_tenths)
mb_tenths("${last_mb}" last_tenths)
math(EXPR growth_tenths "${last_tenths} - ${first_tenths}")
set(growth_sign "+")
set(growth_abs ${growth_tenths})
if(growth_tenths LESS 0)
  set(growth_sign "-")
  math(EXPR growth_abs "0 - ${growth_tenths}")
endif()
math(EXPR growth_whole "${growth_abs} / 10")
math(EXPR growth_part "${growth_abs} % 10")
set(growth_text "${growth_sign}${growth_whole}.${growth_part} MB")
message("OpenGL race starts: private bytes at GO of the first race start ${first_mb} MB, of the fourth ${last_mb} MB "
        "(${growth_text} over three race starts)\n${steps_text}")
if(growth_tenths GREATER_EQUAL 300)
  message(FATAL_ERROR "OpenGL race starts: the private bytes grew ${growth_text} over three race starts (limit "
                      "+30 MB):\n${steps_text}")
endif()
message("OpenGL race starts: ok")
