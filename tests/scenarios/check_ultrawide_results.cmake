# The race result screens on an ultrawide screen (docs/WIDESCREEN.md "Result screens"; ctests ultrawide_results and
# ultrawide_results_gl):
#   cmake -DEXE=<fzgx> -DPYTHON=<python> -DSRC=<repository> -DOUT=<fresh folder> [-DRENDERER=opengl] [-DASPECT=21:9]
#         -P check_ultrawide_results.cmake
# Plays tests/scenarios/ultrawide_results.txt (a practice race with the game in its Wide Screen mode, then its "time"
# result and its ranking) twice, headless in virtual time at --scale 1: at the game's 16:9 (plain) and with
# --aspect ASPECT (wide), and dumps every 178th frame from 8900 on: the time result at 8900 (the pilot with the machine
# model turning behind him in the left panel), the ranking's rows sliding in at 9078 (the scissor boxes of their right
# parts are still empty at 16:9: nothing of them may show) and the ranking at 9256 (the rows with the place numbers).
# check_ultrawide_results.py: each wide picture is the widened one, and its middle 16:9 area is the plain run's result
# screen (the 3D behind is "Hor+": its middle is the 16:9 picture) - nothing of the panels moved or cut away. Needs
# FZGX_DATA=<extracted data folder> (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
if(NOT DEFINED ASPECT)
  set(ASPECT 21:9)
endif()
set(renderer "")
if(DEFINED RENDERER)
  set(renderer --renderer ${RENDERER})
endif()
set(script "${SRC}/tests/scenarios/ultrawide_results.txt")
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
foreach(run IN ITEMS wide plain)
  set(extra "")
  if(run STREQUAL "wide")
    set(extra --aspect ${ASPECT})
  endif()
  execute_process(
    COMMAND "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save_${run}" --headless --virtual-time --null-audio
            --scale 1 --frames 9500 --input "${script}" --dump "${OUT}/dump_${run}" --dump-from 8900 --dump-every 178
            ${renderer} ${extra}
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  file(WRITE "${OUT}/${run}.log" "${out}")
  if(out MATCHES "no usable OpenGL 4.1 core context")
    message("no usable OpenGL 4.1 core context: skipped")
    return()
  endif()
  if(NOT rc EQUAL 0 OR out MATCHES "not decompiled yet|PANIC")
    message(FATAL_ERROR "the ${run} run failed (exit ${rc}):\n${out}")
  endif()
  # the script's "# expect:" lines (as run_scenario.cmake: the race, the result state, the end of the script) and
  # "# expect-regex:" lines (the finish)
  file(STRINGS "${script}" expects REGEX "^# expect: ")
  foreach(line IN LISTS expects)
    string(SUBSTRING "${line}" 10 -1 needle)
    string(FIND "${out}" "${needle}" at)
    if(at EQUAL -1)
      message(FATAL_ERROR "the ${run} run did not show \"${needle}\" (see ${OUT}/${run}.log)")
    endif()
  endforeach()
  file(STRINGS "${script}" expect_regexes REGEX "^# expect-regex: ")
  foreach(line IN LISTS expect_regexes)
    string(SUBSTRING "${line}" 16 -1 re)
    if(NOT out MATCHES "${re}")
      message(FATAL_ERROR "the ${run} run did not show anything matching \"${re}\" (see ${OUT}/${run}.log)")
    endif()
  endforeach()
endforeach()
set(failed "")
foreach(frame IN ITEMS 8900 9078 9256)
  set(picture "frame_00${frame}.png")
  execute_process(COMMAND "${PYTHON}" -I "${SRC}/tests/scenarios/check_ultrawide_results.py"
                          "${OUT}/dump_wide/${picture}" "${OUT}/dump_plain/${picture}" ${ASPECT}
                          "${OUT}/blocks_${frame}.png"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  message("frame ${frame}: ${out}")
  if(NOT rc EQUAL 0)
    list(APPEND failed ${frame})
  endif()
endforeach()
if(failed)
  message(FATAL_ERROR "the result screens of frames ${failed} are not the 16:9 ones in the middle of the ${ASPECT} "
                      "picture (pictures in ${OUT}/dump_wide and dump_plain, block differences in blocks_*.png)")
endif()
message("ok: the result screens at ${ASPECT} keep their 16:9 layout in the middle")
