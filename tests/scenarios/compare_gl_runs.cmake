# Checks an OpenGL run of a scenario against its Vulkan run where the two drivers may round differently (Linux:
# tests/CMakeLists.txt scenario_title_to_race_gl_same): every file but the pictures must be identical
# (compare_runs.cmake: memory cards, settings, the audio output), the pictures (dump/) must be the same set, and in each
# pair at most MAX_OVER_SHARE % of the pixels may differ by more than TOLERANCE levels (tools/render/compare_dumps.py).
# Mesa's OpenGL and Vulkan drivers (AMD's on the Steam Deck, the CPU ones) round some of the same shader math in the
# last bit differently: 1 level along soft 2D edges and a few single pixels more (docs/RENDERER.md "OpenGL backend").
#   cmake -DA=<folder> -DB=<folder> -DPYTHON=<python> -DCOMPARE=<compare_dumps.py> -DTOLERANCE=<levels>
#         -DMAX_OVER_SHARE=<percent> -P compare_gl_runs.cmake
# Needs FZGX_DATA like the runs (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
set(EXCLUDE "^dump/")
include(${CMAKE_CURRENT_LIST_DIR}/compare_runs.cmake)
file(GLOB pictures_a RELATIVE "${A}/dump" "${A}/dump/*.png")
file(GLOB pictures_b RELATIVE "${B}/dump" "${B}/dump/*.png")
list(SORT pictures_a)
list(SORT pictures_b)
if(NOT pictures_a OR NOT pictures_a STREQUAL pictures_b)
  message(FATAL_ERROR "the runs' pictures are not the same set:\n${A}/dump: ${pictures_a}\n${B}/dump: ${pictures_b}")
endif()
execute_process(COMMAND "${PYTHON}" -I "${COMPARE}" "${A}/dump" "${B}/dump" --tolerance ${TOLERANCE}
                        --max-over-share ${MAX_OVER_SHARE} --jobs 1
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
message("${out}${err}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "the runs' pictures differ by more than rounding (over ${MAX_OVER_SHARE} % of a picture's "
                      "pixels by more than ${TOLERANCE} levels)")
endif()
