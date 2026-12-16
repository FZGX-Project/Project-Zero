# Pre-built Vulkan pipelines (docs/RENDERER.md "Pipelines"): a headless run of a scenario with FZGX_PIPELINES=wait (the
# worker thread makes the clear pipelines and the keys of src/render/vulkan/pipeline_keys.inc before the first frame)
# must print the worker's line ("pipelines: N pre-built in X ms on a worker thread (...)") and create no pipeline on the
# game thread ("[perf] pipelines created 0" of --perf: neither a draw's nor a clear's), i.e. the list has every key the
# scenario uses; and no key may be learned (no save/vulkan_pipelines.txt). When it fails after a renderer change: record the list again
# (python -I tools/render/pipeline_keys.py, see pipeline_keys.inc).
#   cmake -DEXE=<ProjectZero> -DSCRIPT=<input script> -DFRAMES=<n> -DOUT=<fresh folder> [-DEDGE=<mode>]
#         [-DARGS=<more program arguments, a list>] [-DEXPECT_OUTPUT=<CMake regular expressions>]
#         -P check_pipelines.cmake
# EDGE: the run with that edge smoothing (--edge-smoothing msaa2 .. ssaa8): the worker makes the keys for its sample
# mode (docs/RENDERER.md "Edge smoothing"), and its line must name it ("... on a worker thread for MSAA 4x (...)"), so
# that a run in which the setting never reached the renderer fails.
# ARGS (0.4.0): e.g. --shadow-quality high: with edge smoothing on, the shadow pass draws with the single-sample
# pipelines (sample mode 0), which the worker must make too (docs/RENDERER.md "Shadow pass"); EXPECT_OUTPUT: what the
# run must print (the shadow pass's log line, so that a run whose pass never ran fails), one or more CMake regular
# expressions (a list: "-DEXPECT_OUTPUT=A$<SEMICOLON>B" in add_test), each matched against the standard output.
# Needs FZGX_DATA=<extracted data folder> (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(ENV{FZGX_PIPELINES} wait)
unset(ENV{FZGX_PIPELINE_KEYS_OUT})
set(edge "")
if(DEFINED EDGE)
  set(edge --edge-smoothing ${EDGE})
endif()
set(args "")
if(DEFINED ARGS)
  set(args ${ARGS})
endif()
execute_process(
  COMMAND "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save" --headless --virtual-time --frames ${FRAMES}
          --input "${SCRIPT}" --null-audio --perf ${edge} ${args}
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 0 OR err MATCHES "not decompiled yet|PANIC")
  message(FATAL_ERROR "the run failed (exit ${rc}):\n${err}")
endif()
string(REGEX MATCH "pipelines: [0-9]+ pre-built in [0-9.]+ ms on a worker thread[^\n]*" line "${out}")
if(NOT line)
  message(FATAL_ERROR "no line of the pipeline worker:\n${out}\n${err}")
endif()
if(DEFINED EDGE)  # msaa4 -> "MSAA 4x", ssaa8 -> "SSAA 8x" (vk_pipelines.cpp sample_mode_name)
  if(NOT EDGE MATCHES "^(msaa|ssaa)([248])$")
    message(FATAL_ERROR "EDGE=${EDGE}: msaa2, msaa4, msaa8, ssaa2, ssaa4 or ssaa8")
  endif()
  string(TOUPPER "${CMAKE_MATCH_1}" kind)
  set(mode_name "${kind} ${CMAKE_MATCH_2}x")
  string(FIND "${line}" " worker thread for ${mode_name} (" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "the pipeline worker's line does not name ${mode_name} "
                        "(--edge-smoothing ${EDGE} not in use?):\n${line}")
  endif()
endif()
if(DEFINED EXPECT_OUTPUT)
  foreach(want IN LISTS EXPECT_OUTPUT)
    if(NOT out MATCHES "${want}")
      message(FATAL_ERROR "no output matches ${want} (${ARGS} not in use?):\n${out}")
    endif()
  endforeach()
endif()
if(DEFINED EXPECT_NO_OUTPUT)  # lines that must not appear (e.g. the shadow pass declined in a run that must wait)
  foreach(unwanted IN LISTS EXPECT_NO_OUTPUT)
    if(out MATCHES "${unwanted}")
      message(FATAL_ERROR "output matches ${unwanted}, which must not appear:\n${out}")
    endif()
  endforeach()
endif()
string(REGEX MATCH "\\[perf\\] pipelines created ([0-9]+)" made "${out}")
if(NOT made)
  message(FATAL_ERROR "no \"[perf] pipelines created\" line:\n${out}\n${err}")
endif()
set(count "${CMAKE_MATCH_1}")
string(REGEX MATCHALL "pipelines: 0x[0-9a-f]+ was in no list[^\n]*" unknown "${out}")
if(NOT count EQUAL 0 OR unknown OR EXISTS "${OUT}/save/vulkan_pipelines.txt")
  string(REPLACE ";" "\n" unknown "${unknown}")
  message(FATAL_ERROR "${made}: the game thread made pipelines that pipeline_keys.inc does not have (record it again: "
                      "tools/render/pipeline_keys.py)\n${unknown}")
endif()
message("${line}; game thread: ${made}")
