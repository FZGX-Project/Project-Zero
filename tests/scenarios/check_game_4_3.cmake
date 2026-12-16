# The game's own 4:3 setting wins over the ultrawide option (docs/WIDESCREEN.md "The game's Wide
# Screen option"; ctests ultrawide_game_4_3 and ultrawide_game_4_3_gl):
#   cmake -DEXE=<fzgx> -DPYTHON=<python> -DSRC=<repository> -DOUT=<fresh folder> [-DRENDERER=opengl] [-DASPECT=21:9]
#         [-DFRAME=4260] -P check_game_4_3.cmake
# Plays tests/scenarios/title_to_race.txt (the game in its default screen mode Normal = 4:3; a scripted run never
# switches the game's option) to frame FRAME of its time attack race twice, headless in virtual time at --scale 1:
#   wide:  --aspect ASPECT with the race HUD at the screen's edges (--hud-position edges), frame dumps with
#          --dump-screen ASPECT (the picture as a screen of that shape shows it);
#   plain: without the ultrawide option.
# check_game_4_3.py: the wide run's race picture is the 4:3 race in the middle of the wider screen with black bands
# left and right, and that middle is the plain run's picture (the same race; rendered with the ultrawide option's
# wider EFB and narrowed: small differences only) - not widened, stretched or doubled, and its HUD where the game
# puts it (the HUD position applies only to widened races). Needs FZGX_DATA=<extracted data folder> (skipped
# without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
if(NOT DEFINED ASPECT)
  set(ASPECT 21:9)
endif()
if(NOT DEFINED FRAME)
  set(FRAME 4260)
endif()
set(renderer "")
if(DEFINED RENDERER)
  set(renderer --renderer ${RENDERER})
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
foreach(run IN ITEMS wide plain)
  set(extra "")
  if(run STREQUAL "wide")
    set(extra --aspect ${ASPECT} --hud-position edges --dump-screen ${ASPECT})
  endif()
  execute_process(
    COMMAND "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save_${run}" --headless --virtual-time --null-audio
            --scale 1 --frames ${FRAME} --input "${SRC}/tests/scenarios/title_to_race.txt" --dump "${OUT}/dump_${run}"
            --dump-from ${FRAME} --dump-every ${FRAME} ${renderer} ${extra}
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  file(WRITE "${OUT}/${run}.log" "${out}")
  if(out MATCHES "no usable OpenGL 4.1 core context")
    message("no usable OpenGL 4.1 core context: skipped")
    return()
  endif()
  if(NOT rc EQUAL 0 OR out MATCHES "not decompiled yet|PANIC")
    message(FATAL_ERROR "the ${run} run failed (exit ${rc}):\n${out}")
  endif()
  # the race runs at that frame (its GO is about frame 4195)
  if(NOT out MATCHES "race: state SMD_GAME_RACE \\(was SMD_GAME_RACE_START\\)")
    message(FATAL_ERROR "the ${run} run did not reach the race by frame ${FRAME}:\n${out}")
  endif()
endforeach()
string(LENGTH "${FRAME}" n)
math(EXPR pad "6 - ${n}")
string(REPEAT "0" ${pad} zeros)
set(picture "frame_${zeros}${FRAME}.png")
execute_process(COMMAND "${PYTHON}" -I "${SRC}/tests/scenarios/check_game_4_3.py" "${OUT}/dump_wide/${picture}"
                        "${OUT}/dump_plain/${picture}" ${ASPECT}
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
message("${out}")
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "the game's 4:3 race is not shown as a 4:3 picture with black bars at --aspect ${ASPECT}")
endif()
