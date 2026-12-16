# ctest scenario_shadow_quality_check (+ _gl, _gl_plain41; tests/cmake/v040_textures.cmake): the runs of
# post_smoothing.txt without the option (none), with --shadow-quality normal (normal) and high (high), and of
# shadow_quality_live.txt (live: High from frame 5045, Very high from 5075, Normal from 5105), all with --state-log
# (the game state of every frame from the race start on) and the race frames dumped every 10 frames from 5000 on
# (docs/RENDERER.md "Shadow pass"):
#   cmake -DDIR=<folder with the runs> -DPYTHON=<python> -DSRC=<repository> -P check_shadow_quality.cmake
# - the game does not notice: the state of every frame (tools/test/state_log.py compare: field by field; the logs' bytes
#   differ only in host pointers) and the memory cards, settings and sound of every run equal the run without the
#   option (the live run's shadows were drawn again by the game's own prerender: it changes nothing);
# - normal is the run without the option, picture for picture; high changes the race pictures (the machine's shadow);
# - the live run: before the first switch the pictures without the option, after it (High, then Very high) others;
#   after the switch back to Normal the pictures without the option again (the shadow drawn again is the one of the
#   race's start);
# - a second live run (live_again, if there is one) is the live run picture for picture.
# Needs FZGX_DATA like the runs (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
set(runs none normal high live)
set(more "")
if(EXISTS "${DIR}/live_again/dump")
  set(more live_again)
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
game_files("${DIR}/none" base)
foreach(run IN ITEMS normal high live ${more})
  execute_process(COMMAND "${PYTHON}" -I "${SRC}/tools/test/state_log.py" compare "${DIR}/none/state.log"
                          "${DIR}/${run}/state.log" --max 1
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  if(NOT rc EQUAL 0 OR NOT out MATCHES "compared [1-9][0-9]* frames, 0 with differences")
    message(FATAL_ERROR "the ${run} run's game state differs from the run without the option:
${out}")
  endif()
endforeach()
foreach(run IN ITEMS normal high live ${more})
  game_files("${DIR}/${run}" files)
  if(NOT files STREQUAL base)
    message(FATAL_ERROR "the ${run} run wrote other files than the run without the option:\n${files}\n${base}")
  endif()
  foreach(f IN LISTS files)
    file(SHA256 "${DIR}/none/${f}" a)
    file(SHA256 "${DIR}/${run}/${f}" b)
    if(NOT a STREQUAL b)
      message(FATAL_ERROR "the ${run} run's ${f} differs from the run without the option (the game noticed)")
    endif()
  endforeach()
endforeach()

file(GLOB frames RELATIVE "${DIR}/none/dump" "${DIR}/none/dump/frame_*.png")
list(SORT frames)
list(LENGTH frames n)
if(n LESS 10)
  message(FATAL_ERROR "only ${n} pictures dumped by the run without the option")
endif()
set(high_changed 0)
set(live_modes "")
foreach(f IN LISTS frames)
  string(REGEX MATCH "frame_0*([0-9]+)[.]png" _ "${f}")
  set(frame ${CMAKE_MATCH_1})
  foreach(run IN LISTS runs more)
    if(NOT EXISTS "${DIR}/${run}/dump/${f}")
      message(FATAL_ERROR "the ${run} run has no ${f}")
    endif()
    file(SHA256 "${DIR}/${run}/dump/${f}" h_${run})
  endforeach()
  if(NOT h_normal STREQUAL h_none)
    message(FATAL_ERROR "${f}: --shadow-quality normal is not the picture without the option")
  endif()
  if(NOT h_high STREQUAL h_none)
    math(EXPR high_changed "${high_changed} + 1")
  endif()
  if(frame LESS 5045 OR frame GREATER 5105)
    if(NOT h_live STREQUAL h_none)
      message(FATAL_ERROR "${f} of the live run is not the picture without the option (normal quality there)")
    endif()
    string(APPEND live_modes " ${frame}:normal")
  else()
    if(h_live STREQUAL h_none)
      message(FATAL_ERROR "${f} of the live run is the picture without the option (the shadow was not drawn again)")
    endif()
    string(APPEND live_modes " ${frame}:higher")
  endif()
  if(more AND NOT h_live_again STREQUAL h_live)
    message(FATAL_ERROR "${f}: two live runs differ")
  endif()
endforeach()
math(EXPR need "${n} * 8 / 10")
if(high_changed LESS need)
  message(FATAL_ERROR "high changed only ${high_changed} of ${n} race pictures (the shadow pass did not run?)")
endif()
message("${n} race pictures: high changes ${high_changed}; the game state of every frame and the game's files are "
        "unchanged; live run:${live_modes}")
