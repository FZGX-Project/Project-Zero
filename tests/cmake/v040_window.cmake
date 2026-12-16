# 0.4.0, the window's tests (docs/RENDERER.md "The window's picture", "Console colours"; included by tests/CMakeLists.txt
# after the test tiers' list, so its quick tests are added to fzgx_quick_tests here). The in-game menu's Sharpening and
# Brightness sliders have a menu script of their own (tests/app/menu_picture.txt): tests/app/menu_scale.txt,
# ingame_menu_race.txt and ingame_menu_wide.txt are vk_guard's and stay as they are.
if(TARGET test_gx_scene)
  set(scene $<TARGET_FILE:test_gx_scene>)
  set(scene_dir ${CMAKE_CURRENT_BINARY_DIR}/render_v040_window)
  # render_gx_scene_window (+ _gl, _gl_plain41; tests/render/scene_window.cpp, about 1-2 s): the window's picture read
  # with render::read_window_rgba - the default blit's place and colours in 2560x1080, 1280x720 and 800x600 windows
  # with black bars, every option changes the picture there and switched off gives the default's bytes again; area
  # keeps thin lines' brightness when downscaling 1.5 times (bilinear does not) and gives at most one mixed pixel per
  # boundary when upscaling; sharpening raises a line's and a step's contrast more with more strength, leaves flat
  # areas exactly as they are and makes no halos; brightness keeps black and white and follows its curve within 1.
  # render_gx_scene_console_colour (+ _gl, _gl_plain41, _wide, _msaa4, _msaa4_gl; tests/render/scene_colour.cpp): the
  # console's 6-bit colours with its 2x2 dither per native pixel in display copies (a flat 129: 125 / 130 / 130 / 130,
  # a gradient only on the 64 values, 3x3 blocks at internal resolution 3x, 3 columns per native one with the
  # ultrawide EFB, the multisampled EFB's resolve), without the game's dithering, an RGB8 EFB untouched, RGBA8 and
  # IA8 texture copies with it, and off byte-identical. The *_gl_same tests: OpenGL's pictures (also its window
  # pictures, w_*.png) byte-identical to Vulkan's (compare_scene_dumps.cmake).
  foreach(kind IN ITEMS window console_colour)
    string(REPLACE "_" "-" flag ${kind})
    add_test(NAME render_gx_scene_${kind} COMMAND ${scene} --${flag})
    add_test(NAME render_gx_scene_${kind}_gl COMMAND ${scene} --opengl --${flag})
    add_test(NAME render_gx_scene_${kind}_gl_plain41 COMMAND ${scene} --opengl --${flag})
    set_tests_properties(render_gx_scene_${kind} render_gx_scene_${kind}_gl render_gx_scene_${kind}_gl_plain41
                         PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(render_gx_scene_${kind}_gl PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=0)
    set_tests_properties(render_gx_scene_${kind}_gl_plain41 PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=1)
    foreach(plain IN ITEMS 0 1)
      set(name render_gx_scene_${kind}_gl_same)
      if(plain)
        set(name render_gx_scene_${kind}_gl_same_plain41)
      endif()
      add_test(NAME ${name}
               COMMAND ${CMAKE_COMMAND} -DEXE=${scene} -DOUT=${scene_dir}/${name} -DARGS=--${flag}
                       -P ${PROJECT_SOURCE_DIR}/tests/render/compare_scene_dumps.cmake)
      set_tests_properties(${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scene comparison skipped"
                                              ENVIRONMENT FZGX_GL_PLAIN41=${plain})
    endforeach()
    list(APPEND fzgx_quick_tests render_gx_scene_${kind} render_gx_scene_${kind}_gl render_gx_scene_${kind}_gl_plain41
         render_gx_scene_${kind}_gl_same render_gx_scene_${kind}_gl_same_plain41)
  endforeach()
  add_test(NAME render_gx_scene_console_colour_wide COMMAND ${scene} --console-colour --wide)
  add_test(NAME render_gx_scene_console_colour_msaa4 COMMAND ${scene} --console-colour --msaa 4)
  add_test(NAME render_gx_scene_console_colour_msaa4_gl COMMAND ${scene} --opengl --console-colour --msaa 4)
  set_tests_properties(render_gx_scene_console_colour_wide render_gx_scene_console_colour_msaa4
                       render_gx_scene_console_colour_msaa4_gl PROPERTIES SKIP_RETURN_CODE 77)
  set_tests_properties(render_gx_scene_console_colour_msaa4_gl PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=0)
  list(APPEND fzgx_quick_tests render_gx_scene_console_colour_wide render_gx_scene_console_colour_msaa4
       render_gx_scene_console_colour_msaa4_gl)
endif()

if(TARGET fzgx)
  find_package(Python3 COMPONENTS Interpreter QUIET)
  set(win_out ${CMAKE_CURRENT_BINARY_DIR}/v040_window)
  # The in-game menu's Sharpening and Brightness sliders (tests/app/ingame_menu_picture.txt with menu_picture.txt,
  # check_menu_picture.cmake, about 8 s): Sharpening clicked to 50 %, Brightness given +20 by keyboard, saved in
  # settings.ini, and the window's picture after the menu is exactly the one of those values set by the development
  # commands, another than with both at 0; with Python 3 also the menu mostly see-through while the Sharpening slider
  # is held (tests/app/check_see_through.py). Vulkan and OpenGL (quick tier).
  # The window passes in a real window (tests/app/window_passes.txt, check_window_passes.cmake, about 5 s): the boot
  # in a hidden window started with area, sharpening and brightness; the program ends normally, Vulkan's pipeline worker
  # made the passes' pipelines for the swapchain's format and RGBA8, OpenGL its program (quick tier). The _real ones
  # (full tier, about 30 s): the same with FZGX_VK_WINDOW_DUMP / FZGX_GL_WINDOW_DUMP, the window's last picture as the
  # present gave it to the window must be read_window_rgba's, byte for byte.
  foreach(api IN ITEMS vulkan gl)
    set(suffix "")
    set(renderer "")
    if(api STREQUAL "gl")
      set(suffix _gl)
      set(renderer -DRENDERER=opengl)
    endif()
    set(see_through "")
    if(Python3_FOUND)
      set(see_through -DPYTHON=${Python3_EXECUTABLE} -DSRC=${PROJECT_SOURCE_DIR})
    endif()
    add_test(NAME app_ingame_menu_picture${suffix}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                     -DSCRIPT=${PROJECT_SOURCE_DIR}/tests/app/ingame_menu_picture.txt
                     -DOUT=${win_out}/menu_picture${suffix} ${renderer} ${see_through}
                     -P ${PROJECT_SOURCE_DIR}/tests/app/check_menu_picture.cmake)
    add_test(NAME app_window_passes${suffix}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                     -DSCRIPT=${PROJECT_SOURCE_DIR}/tests/app/window_passes.txt
                     -DOUT=${win_out}/window_passes${suffix} ${renderer}
                     -P ${PROJECT_SOURCE_DIR}/tests/app/check_window_passes.cmake)
    add_test(NAME app_window_passes_real${suffix}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                     -DSCRIPT=${PROJECT_SOURCE_DIR}/tests/app/window_passes.txt
                     -DOUT=${win_out}/window_passes_real${suffix} ${renderer} -DREAL=ON
                     -P ${PROJECT_SOURCE_DIR}/tests/app/check_window_passes.cmake)
    set_tests_properties(app_ingame_menu_picture${suffix} app_window_passes${suffix} app_window_passes_real${suffix}
                         PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped" TIMEOUT 180
                                    ENVIRONMENT FZGX_GL_PLAIN41=0)
    list(APPEND fzgx_quick_tests app_ingame_menu_picture${suffix} app_window_passes${suffix})
  endforeach()
  # The window's options switched during a race (tests/scenarios/picture_live.txt, check_picture_live.cmake, about 30 s:
  # two race runs): the game does not notice (cards, sound, every dumped race picture), each option changes the
  # window's picture and switched off gives it back byte for byte. Vulkan, OpenGL and plain OpenGL 4.1 (full tier).
  # Console colours switched during a race (tests/scenarios/console_colour_live.txt, check_console_colour.cmake, about
  # 45 s: three runs): the race pictures while on are 6-bit and dithered (the same in two runs), the others and the
  # game's files as without. Vulkan and OpenGL (full tier; Python 3 reads the pictures).
  foreach(api IN ITEMS vulkan gl gl_plain41)
    set(suffix "")
    set(renderer "")
    set(plain 0)
    if(NOT api STREQUAL "vulkan")
      set(suffix _${api})
      set(renderer -DRENDERER=opengl)
    endif()
    if(api STREQUAL "gl_plain41")
      set(plain 1)
    endif()
    add_test(NAME scenario_picture_live${suffix}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSRC=${PROJECT_SOURCE_DIR}
                     -DOUT=${win_out}/picture_live${suffix} ${renderer}
                     -P ${PROJECT_SOURCE_DIR}/tests/scenarios/check_picture_live.cmake)
    set_tests_properties(scenario_picture_live${suffix} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                                                                   TIMEOUT 600 ENVIRONMENT FZGX_GL_PLAIN41=${plain})
    fzgx_scenario_scripts_used(scenario_picture_live${suffix} picture_live.txt post_smoothing.txt)
    if(Python3_FOUND AND NOT api STREQUAL "gl_plain41")
      add_test(NAME scenario_console_colour_live${suffix}
               COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSRC=${PROJECT_SOURCE_DIR}
                       -DPYTHON=${Python3_EXECUTABLE} -DOUT=${win_out}/console_colour_live${suffix} ${renderer}
                       -P ${PROJECT_SOURCE_DIR}/tests/scenarios/check_console_colour.cmake)
      set_tests_properties(scenario_console_colour_live${suffix} PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                                                                            TIMEOUT 900 ENVIRONMENT FZGX_GL_PLAIN41=0)
      fzgx_scenario_scripts_used(scenario_console_colour_live${suffix} console_colour_live.txt post_smoothing.txt)
    endif()
  endforeach()
endif()
