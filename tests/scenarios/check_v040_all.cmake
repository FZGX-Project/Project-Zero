# ctest scenario_v040_all_options_check (+ _gl, _gl_plain41; tests/cmake/v040_all.cmake): the runs of
# post_smoothing.txt without any 0.4.0 option (base) and with every one of them away from its default (all; on Vulkan
# also all_again), each with --state-log (the game state of every frame from the race start on) and the race frames
# dumped every 10 frames from 5000 on (docs/SETTINGS.md "Graphics"):
#   cmake -DDIR=<folder with the runs> -DPYTHON=<python> -DSRC=<repository> -P check_v040_all.cmake
# - every option is drawing only: the state of every frame (tools/test/state_log.py compare: field by field; the logs'
#   bytes differ only in host pointers) and the memory cards, settings and sound of "all" are those of "base";
# - the options are on: every race picture of "all" differs from "base";
# - a second run with them (all_again, if there is one) is "all" picture for picture.
# Needs FZGX_DATA like the runs (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
set(runs base all)
if(EXISTS "${DIR}/all_again/dump")
  list(APPEND runs all_again)
endif()
foreach(run IN LISTS runs)
  if(NOT EXISTS "${DIR}/${run}/dump" OR NOT EXISTS "${DIR}/${run}/state.log")
    message(FATAL_ERROR "no run ${DIR}/${run} with its state log (its scenario test failed or did not run)")
  endif()
endforeach()

# the game's files: the cards, the settings and the sound (not the state log, compared below, nor the dumps, the
# output, logs, reports)
function(game_files dir out)
  file(GLOB_RECURSE files RELATIVE "${dir}" "${dir}/*")
  list(FILTER files EXCLUDE
       REGEX "^dump/|^stdout[.]txt$|^state[.]log$|(^|/)(backups|logs|reports|crashes)/|(^|/)vulkan_pipelines[.]txt$")
  list(FILTER files EXCLUDE REGEX "^(out|err|post_check)[.]txt$")  # (run_scenario.cmake's copies of the output)
  list(SORT files)
  set(${out} ${files} PARENT_SCOPE)
endfunction()
game_files("${DIR}/base" base)
list(REMOVE_ITEM runs base)
foreach(run IN LISTS runs)
  execute_process(COMMAND "${PYTHON}" -I "${SRC}/tools/test/state_log.py" compare "${DIR}/base/state.log"
                          "${DIR}/${run}/state.log" --max 1
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  if(NOT rc EQUAL 0 OR NOT out MATCHES "compared ([1-9][0-9]*) frames, 0 with differences")
    message(FATAL_ERROR "the ${run} run's game state differs from the run without the options:
${out}")
  endif()
  set(state_frames ${CMAKE_MATCH_1})
  game_files("${DIR}/${run}" files)
  if(NOT files STREQUAL base)
    message(FATAL_ERROR "the ${run} run wrote other files than the run without the options:\n${files}\n${base}")
  endif()
  foreach(f IN LISTS files)
    file(SHA256 "${DIR}/base/${f}" a)
    file(SHA256 "${DIR}/${run}/${f}" b)
    if(NOT a STREQUAL b)
      message(FATAL_ERROR "the ${run} run's ${f} differs from the run without the options (the game noticed)")
    endif()
  endforeach()
endforeach()

file(GLOB frames RELATIVE "${DIR}/base/dump" "${DIR}/base/dump/frame_*.png")
list(SORT frames)
list(LENGTH frames n)
if(n LESS 10)
  message(FATAL_ERROR "only ${n} pictures dumped by the run without the options")
endif()
foreach(f IN LISTS frames)
  foreach(run IN ITEMS base ${runs})
    if(NOT EXISTS "${DIR}/${run}/dump/${f}")
      message(FATAL_ERROR "the ${run} run has no ${f}")
    endif()
    file(SHA256 "${DIR}/${run}/dump/${f}" h_${run})
  endforeach()
  if(h_all STREQUAL h_base)
    message(FATAL_ERROR "${f}: the run with every option is the picture without them (an option is not on)")
  endif()
  if("all_again" IN_LIST runs AND NOT h_all_again STREQUAL h_all)
    message(FATAL_ERROR "${f}: two runs with every option differ")
  endif()
endforeach()
list(LENGTH runs n_runs)
message("${n} race pictures: every one changed by the options; the game state of ${state_frames} frames and the game's "
        "files unchanged (${n_runs} run(s) with the options)")
