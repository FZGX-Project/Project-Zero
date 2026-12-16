# The 0.4.0 texture options' and shadow quality's scenario runs (tests/cmake/v040_textures.cmake): run_scenario.cmake
# with the same variables, then the run's standard output kept in OUT/stdout.txt (the check scripts read it) and the
# optional -DEXPECT_OUTPUT=<CMake regular expression> required in it (e.g. the shadow pass's log line of a run whose
# script is shared with other tests).
#   cmake <run_scenario.cmake's -D...> [-DEXPECT_OUTPUT=<regex>] -P run_v040_tex.cmake
include(${CMAKE_CURRENT_LIST_DIR}/run_scenario.cmake)
if(NOT DEFINED out)  # (skipped: no FZGX_DATA)
  return()
endif()
file(WRITE "${OUT}/stdout.txt" "${out}")
if(DEFINED EXPECT_OUTPUT AND NOT out MATCHES "${EXPECT_OUTPUT}")
  message(FATAL_ERROR "scenario ${SCRIPT}: no output matches ${EXPECT_OUTPUT}")
endif()
