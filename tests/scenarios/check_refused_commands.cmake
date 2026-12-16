# The development commands of 0.8.0 refuse what they cannot do (ctest dev_commands_v080_refused, 0.8.0; the commands:
# src/app/dev_commands.c, docs/SETTINGS.md "Development commands of input scripts"):
#   cmake -DEXE=<fzgx> -DOUT=<folder> -P check_refused_commands.cmake
# Needs FZGX_DATA (skipped without). For each wrong command below it writes a one-line input script to OUT and starts
# the program with it: the program must stop before the game starts (exit code not 0) and name the command on its
# standard error ("<script>:1: unknown command '<word>'", src/app/input_script.cpp), as for any unknown command. The
# right forms run in scenario_dev_commands_v080 (tests/scenarios/dev_commands_v080.txt). Also (0.8.0 release) a
# balance slider out of range and a "trig" word without two values of 0..255 ("<script>:1: trig needs L and R
# (0..255)"); their right forms run in scenario_problem_report (trig) and the recorded drives' tests (!balance).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
# a course without a staff ghost (not in the five cups' lists), course 0, a number beyond any course, a difficulty
# above Very Hard, a chapter above 9, a label with a character the print labels do not take
set(refused "!staff-ghost=2" "!staff-ghost=0" "!staff-ghost=99999" "!story-cleared=3-1" "!story-cleared=0-10"
            "!ghosts=a.b" "!balance=101")
set(case 0)
set(failed "")
foreach(word IN LISTS refused)
  math(EXPR case "${case} + 1")
  file(WRITE "${OUT}/refused_${case}.txt" "100 ${word}\n")
  execute_process(COMMAND "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save_${case}" --headless --virtual-time
                          --frames 200 --input "${OUT}/refused_${case}.txt"
                  RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 60)
  string(FIND "${err}" "unknown command '${word}'" at)
  if(code EQUAL 0 OR at EQUAL -1)
    list(APPEND failed "${word} (exit code ${code}; standard error: ${err})")
  else()
    message(STATUS "refused as it should be: ${word}")
  endif()
endforeach()
# input words with a value out of range: the program must name the word's rule for each line
set(bad_lines "A trig 300 0" "A trig 120")
foreach(words IN LISTS bad_lines)
  math(EXPR case "${case} + 1")
  file(WRITE "${OUT}/refused_${case}.txt" "100 ${words}\n")
  execute_process(COMMAND "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save_${case}" --headless --virtual-time
                          --frames 200 --input "${OUT}/refused_${case}.txt"
                  RESULT_VARIABLE code OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 60)
  string(FIND "${err}" "refused_${case}.txt:1: trig needs L and R (0..255)" at)
  if(code EQUAL 0 OR at EQUAL -1)
    list(APPEND failed "${words} (exit code ${code}; standard error: ${err})")
  else()
    message(STATUS "refused as it should be: ${words}")
  endif()
endforeach()
if(failed)
  string(REPLACE ";" "\n  " failed "${failed}")
  message(FATAL_ERROR "these wrong development commands were not refused when the script loaded:\n  ${failed}")
endif()
message(STATUS "development commands refused: all ${case}")
