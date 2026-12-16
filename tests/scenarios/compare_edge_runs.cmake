# Checks two runs of an OpenGL edge smoothing scenario (tests/CMakeLists.txt scenario_edge_*_gl_same): every file but
# the pictures must be identical (compare_runs.cmake: memory cards, settings, the audio output), the pictures (dump/)
# must be the same set and each pair may differ in at most MAX_PIXELS pixels by at most MAX_LEVEL levels
# (compare_pictures): OpenGL's multisampled blending is not reproducible to the last level (docs/RENDERER.md
# "Edge smoothing", "OpenGL: a few edge pixels vary").
#   cmake -DA=<folder> -DB=<folder> -DCOMPARE=<compare_pictures> -DMAX_LEVEL=<levels> -DMAX_PIXELS=<pixels>
#         -P compare_edge_runs.cmake
# Needs FZGX_DATA like the runs (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
set(EXCLUDE "^dump/")
include(${CMAKE_CURRENT_LIST_DIR}/compare_runs.cmake)
execute_process(COMMAND "${COMPARE}" "${A}/dump" "${B}/dump" --max-level ${MAX_LEVEL} --max-pixels ${MAX_PIXELS}
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
message("${out}${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "the runs' pictures differ beyond the tolerance (${MAX_PIXELS} pixels by ${MAX_LEVEL} levels)")
endif()
