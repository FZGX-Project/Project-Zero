# ctest box_probe_selftest (tests/cmake/v091_boxes.cmake): the message-box helper itself (tests/app/box_probe.c), so
# that a broken call or a box that does not close fails with its own message:
#   cmake -DPROBE=<box_probe> -DSTUBBORN=<box_probe_stubborn> -P check_box_probe.cmake
# - an option without its value at the end (--press, --timeout, --output), a 33rd --press, or options without a
#   program: the usage text and exit code 64 (never an attempt to start a program called "--press");
# - a box that stays open after its answer (tests/app/box_probe_stubborn.c ignores OK, Escape and the close command):
#   counted once, answered once, then "the box stayed open after the answer" and exit code 72, within seconds (not the
#   same box answered again and again until the time-out). The helper's own desktop: nothing is shown on the screen.
function(expect_usage what)
  execute_process(COMMAND "${PROBE}" ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 30)
  if(NOT rc EQUAL 64 OR NOT err MATCHES "usage: box_probe ")
    message(FATAL_ERROR "${what}: expected the usage text and exit code 64, got exit code ${rc}:\n${out}${err}")
  endif()
  message("${what}: exit code 64 with the usage text")
endfunction()

expect_usage("--press without a label at the end" --press)
expect_usage("--timeout without seconds at the end" --timeout)
expect_usage("--output without a file at the end" --output)
expect_usage("--press with a label but no program" --press OK)
set(presses)
foreach(n RANGE 1 33)
  list(APPEND presses --press OK)
endforeach()
expect_usage("33 --press options" ${presses} "${STUBBORN}" 1)

string(TIMESTAMP started "%s")
execute_process(COMMAND "${PROBE}" --timeout 60 "${STUBBORN}" 30
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 90)
string(TIMESTAMP ended "%s")
math(EXPR took "${ended} - ${started}")
message("a box that stays open (${took} s):\n${out}${err}")
string(REGEX MATCHALL "(^|\n)box: " boxes "${out}")
list(LENGTH boxes box_count)
if(NOT rc EQUAL 72 OR NOT err MATCHES "box_probe: the box stayed open after the answer")
  message(FATAL_ERROR "a box that stays open: expected \"the box stayed open after the answer\" and exit code 72, "
                      "got exit code ${rc} (124: the time-out)")
endif()
if(NOT box_count EQUAL 1 OR NOT out MATCHES "box: box_probe test - a box that stays open\n")
  message(FATAL_ERROR "a box that stays open: expected it once, found ${box_count} boxes")
endif()
if(took GREATER 20)
  message(FATAL_ERROR "a box that stays open: the helper took ${took} s (expected about 5 s after the answer)")
endif()
