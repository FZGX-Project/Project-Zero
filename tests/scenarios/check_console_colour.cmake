# ctest scenario_console_colour_live (+ _gl; docs/RENDERER.md "Console colours"): console colours switched on and off
# during a race.
#   cmake -DEXE=<fzgx> -DSRC=<repository> -DPYTHON=<python> -DOUT=<fresh folder> [-DRENDERER=opengl]
#         -P check_console_colour.cmake
# Runs post_smoothing.txt (base) and console_colour_live.txt twice (live, again: "!console-colour=on" at frame 5045,
# "=off" at 5095), headless in virtual time at internal resolution 1x (--scale 1: the 6-bit check reads every pixel),
# the race frames dumped every 10 frames from 5000 on. Checks:
# - what the renderer runs: "console colours in use: on" after the switch on, "off" after the switch off;
# - the game does not notice: the cards, settings and sound of the runs are the base run's;
# - the race pictures dumped while it is on (5050 .. 5090) differ from the base run's and have every colour channel of
#   every pixel on the 64 six-bit values (check_six_bit.py: two of them, the decoder is plain Python), those before
#   (5000 .. 5040) and after it (5100 ..) are the base run's, byte for byte;
# - both live runs give the same pictures (the console's dither pattern is fixed).
# Needs FZGX_DATA (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
file(REMOVE_RECURSE "${OUT}")
set(renderer "")
if(DEFINED RENDERER)
  set(renderer --renderer ${RENDERER})
endif()
foreach(run IN ITEMS base live again)
  set(script "${SRC}/tests/scenarios/console_colour_live.txt")
  if(run STREQUAL "base")
    set(script "${SRC}/tests/scenarios/post_smoothing.txt")
  endif()
  file(MAKE_DIRECTORY "${OUT}/${run}")
  execute_process(
    COMMAND "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/${run}/save" --headless --virtual-time --frames 5600
            --scale 1 --input "${script}" --dump "${OUT}/${run}/dump" --dump-every 10 --dump-from 5000
            --audio-out "${OUT}/${run}/audio.wav" ${renderer}
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  file(WRITE "${OUT}/${run}/run.log" "${out}\n${err}")
  if("${out}${err}" MATCHES "no usable OpenGL 4.1 core context")
    message("scenario skipped: no usable OpenGL 4.1 core context")
    return()
  endif()
  if(NOT rc EQUAL 0 OR err MATCHES "not decompiled yet|PANIC" OR NOT out MATCHES "script: end")
    message(FATAL_ERROR "the ${run} run (${script}) failed (exit ${rc}):\n${out}\n${err}")
  endif()
  if("${out}${err}" MATCHES "is tried for this run")
    message(FATAL_ERROR "the ${run} run fell back to the other graphics API:\n${out}\n${err}")
  endif()
  if(NOT run STREQUAL "base" AND NOT out MATCHES "console colours in use: on[\r\n].*console colours in use: off[\r\n]")
    message(FATAL_ERROR "the ${run} run: the renderer did not run console colours on, then off:\n${out}")
  endif()
endforeach()

# the game's files: the cards, the settings and the sound (not the dumps, logs, reports, backups, learned pipelines)
function(game_files dir out)
  file(GLOB_RECURSE files RELATIVE "${dir}" "${dir}/*")
  list(FILTER files EXCLUDE REGEX "^dump/|(^|/)(backups|logs|reports|crashes)/|(^|/)vulkan_pipelines[.]txt$|run[.]log$")
  list(SORT files)
  set(${out} ${files} PARENT_SCOPE)
endfunction()
game_files("${OUT}/base" base)
foreach(run IN ITEMS live again)
  game_files("${OUT}/${run}" files)
  if(NOT base OR NOT files STREQUAL base)
    message(FATAL_ERROR "the ${run} run wrote other files:\n${files}\n${base}")
  endif()
  foreach(f IN LISTS base)
    file(SHA256 "${OUT}/base/${f}" a)
    file(SHA256 "${OUT}/${run}/${f}" b)
    if(NOT a STREQUAL b)
      message(FATAL_ERROR "the ${run} run's ${f} differs from the base run's (the game noticed the console colours)")
    endif()
  endforeach()
endforeach()

file(GLOB frames RELATIVE "${OUT}/base/dump" "${OUT}/base/dump/frame_*.png")
list(SORT frames)
list(LENGTH frames n)
if(n LESS 12)
  message(FATAL_ERROR "only ${n} race pictures dumped by the base run")
endif()
set(on_frames "")
foreach(f IN LISTS frames)
  string(REGEX MATCH "frame_0*([0-9]+)[.]png" _ "${f}")
  set(frame ${CMAKE_MATCH_1})
  foreach(run IN ITEMS base live again)
    if(NOT EXISTS "${OUT}/${run}/dump/${f}")
      message(FATAL_ERROR "the ${run} run has no ${f}")
    endif()
    file(SHA256 "${OUT}/${run}/dump/${f}" h_${run})
  endforeach()
  if(NOT h_live STREQUAL h_again)
    message(FATAL_ERROR "${f}: the two runs with console colours give different pictures")
  endif()
  if(frame GREATER 5045 AND frame LESS 5095)
    if(h_live STREQUAL h_base)
      message(FATAL_ERROR "${f}: console colours on, but the picture is the base run's")
    endif()
    list(APPEND on_frames "${frame}")
  elseif(NOT h_live STREQUAL h_base)
    message(FATAL_ERROR "${f}: console colours off, but the picture is not the base run's")
  endif()
endforeach()
execute_process(COMMAND "${PYTHON}" -I "${SRC}/tests/scenarios/check_six_bit.py" "${SRC}"
                        "${OUT}/live/dump/frame_005050.png" "${OUT}/live/dump/frame_005080.png"
                RESULT_VARIABLE rc OUTPUT_VARIABLE six ERROR_VARIABLE six)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "console colours on: not every channel on the 64 six-bit values:\n${six}")
endif()
message("console colours: race pictures ${on_frames} 6-bit and dithered (the same in both runs), the others and the "
        "game's files as without:\n${six}")
