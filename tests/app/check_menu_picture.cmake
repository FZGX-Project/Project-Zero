# ctest app_ingame_menu_picture (+ _gl; docs/RENDERER.md "The window's picture"): the in-game menu's Sharpening and
# Brightness sliders (tests/app/ingame_menu_picture.txt with menu_picture.txt) reach the window's picture and are saved.
#   cmake -DEXE=<fzgx> -DSCRIPT=<tests/app/ingame_menu_picture.txt> -DOUT=<fresh folder> [-DRENDERER=opengl]
#         [-DPYTHON=<python> -DSRC=<repository>] -P check_menu_picture.cmake
# Runs the script headless (run_scenario.cmake: its "# expect:" lines, among them the menu's saved settings.ini lines),
# then compares its window pictures (render.h read_window_rgba): the one right after the menu ("menu") must be the one
# with Sharpening 50 % and Brightness +20 set by the development commands ("cmd"), byte for byte, and differ from the
# same game picture with both at 0 ("plain"). With -DPYTHON=<python> -DSRC=<repository> also the menu's own pictures
# (tests/app/check_see_through.py): mostly see-through while the Sharpening slider is held, as
# before once it is let go. Needs FZGX_DATA (skipped without).
set(FRAMES 2100)
include(${CMAKE_CURRENT_LIST_DIR}/../scenarios/run_scenario.cmake)
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  return()
endif()
foreach(n IN ITEMS before menu cmd plain)
  if(NOT EXISTS "${OUT}/dump/window_${n}.png")
    message(FATAL_ERROR "no window picture ${n}")
  endif()
  file(SHA256 "${OUT}/dump/window_${n}.png" h_${n})
endforeach()
if(NOT h_menu STREQUAL h_cmd)
  message(FATAL_ERROR "the window's picture after the menu is not the one of Sharpening 50 % and Brightness +20")
endif()
if(h_menu STREQUAL h_plain)
  message(FATAL_ERROR "the menu's Sharpening and Brightness did not change the window's picture")
endif()
message("the in-game menu's Sharpening and Brightness: saved and in the window's picture")
if(DEFINED PYTHON AND NOT PYTHON STREQUAL "")
  execute_process(COMMAND "${PYTHON}" -I "${SRC}/tests/app/check_see_through.py" "${SRC}"
                          "${OUT}/dump/see_through_off.png" "${OUT}/dump/see_through_on.png"
                          "${OUT}/dump/see_through_after.png"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  message("${out}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "the in-game menu while the Sharpening slider is held: see above")
  endif()
endif()
