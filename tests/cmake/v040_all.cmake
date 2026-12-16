# 0.4.0, every option at once (docs/SETTINGS.md "Graphics", docs/RENDERER.md; included by tests/CMakeLists.txt after
# the test tiers' list and the areas' own files, so its quick tests are added to fzgx_quick_tests here).
#
# Quick tier: render_gx_scene_v040_all (+ _gl, _gl_plain41; tests/render/scene_v040_all.cpp, 1-3 s each) runs with
# MSAA 4x and SMAA: one scene with the texture options' quads, the shadow passes (a machine's at 4x, the boulders' at
# 2x), the console's colours on a flat grey and a grazing ground plane, and the window's picture, with two sets of every
# 0.4.0 renderer option. Each option still does what it does alone, the same options twice give the same pictures, and
# everything back at its default gives the picture of before (the game's and the window's), byte for byte. Also
# app_fps_counter_textures (+ _gl_plain41): the frame-rate counter's details name the texture options that run.
#
# Full tier: scenario_v040_all_options_<run> (+ _gl, _gl_plain41) on post_smoothing.txt's practice race with
# --state-log and the race frames dumped every 10 frames from 5000 on: base (no option) and all (every 0.4.0 option
# away from its default: --texture-filter nearest, --texture-sharpness 4, --anisotropic 16x, --shadow-quality very_high,
# --console-colour on, --scaling area, --sharpening 60, --brightness 20; the shadow pass's log line must show 4x), on
# Vulkan also all_again; scenario_v040_all_options_check (+ _gl, _gl_plain41; tests/scenarios/check_v040_all.cmake):
# the game state of every frame (tools/test/state_log.py compare) and the game's files (cards, settings, sound) of "all"
# are those of "base" - every option is drawing only -, every race picture differs, and two "all" runs are the same
# picture for picture (edge smoothing stays off, so OpenGL is exact too). About 30 s a run.
if(TARGET test_gx_scene)
  add_test(NAME render_gx_scene_v040_all COMMAND test_gx_scene --v040-all --msaa 4 --post smaa)
  add_test(NAME render_gx_scene_v040_all_gl COMMAND test_gx_scene --opengl --v040-all --msaa 4 --post smaa)
  add_test(NAME render_gx_scene_v040_all_gl_plain41 COMMAND test_gx_scene --opengl --v040-all --msaa 4 --post smaa)
  set_tests_properties(render_gx_scene_v040_all render_gx_scene_v040_all_gl render_gx_scene_v040_all_gl_plain41
                       PROPERTIES SKIP_RETURN_CODE 77)
  set_tests_properties(render_gx_scene_v040_all_gl PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=0)
  set_tests_properties(render_gx_scene_v040_all_gl_plain41 PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=1)
  list(APPEND fzgx_quick_tests render_gx_scene_v040_all render_gx_scene_v040_all_gl
       render_gx_scene_v040_all_gl_plain41)
endif()

if(TARGET fzgx)
  # The frame-rate counter's details name the texture options that run (tests/app/check_fps_counter.cmake with TEX=1,
  # about 10 s, quick tier): --anisotropic 16x --texture-filter nearest give "... 2x · AF 16x · nearest · Vulkan"
  # (app_fps_counter_textures); the plain OpenGL 4.1 path has no anisotropic filtering, so there only "nearest"
  # (app_fps_counter_textures_gl_plain41).
  add_test(NAME app_fps_counter_textures
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DTEX=1
                   -DSCRIPT=${PROJECT_SOURCE_DIR}/tests/app/fps_counter.txt
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/app_fps_counter_textures
                   -P ${PROJECT_SOURCE_DIR}/tests/app/check_fps_counter.cmake)
  add_test(NAME app_fps_counter_textures_gl_plain41
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DTEX=1 -DRENDERER=opengl -DPLAIN41=1
                   -DSCRIPT=${PROJECT_SOURCE_DIR}/tests/app/fps_counter.txt
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/app_fps_counter_textures_gl_plain41
                   -P ${PROJECT_SOURCE_DIR}/tests/app/check_fps_counter.cmake)
  set_tests_properties(app_fps_counter_textures app_fps_counter_textures_gl_plain41 PROPERTIES
                       TIMEOUT 180 SKIP_REGULAR_EXPRESSION "fps counter test skipped")
  list(APPEND fzgx_quick_tests app_fps_counter_textures app_fps_counter_textures_gl_plain41)

  find_package(Python3 COMPONENTS Interpreter QUIET)
  set(sc ${PROJECT_SOURCE_DIR}/tests/scenarios)
  set(all_options "--texture-filter$<SEMICOLON>nearest$<SEMICOLON>--texture-sharpness$<SEMICOLON>4")
  string(APPEND all_options "$<SEMICOLON>--anisotropic$<SEMICOLON>16x$<SEMICOLON>--shadow-quality$<SEMICOLON>very_high")
  string(APPEND all_options "$<SEMICOLON>--console-colour$<SEMICOLON>on$<SEMICOLON>--scaling$<SEMICOLON>area")
  string(APPEND all_options "$<SEMICOLON>--sharpening$<SEMICOLON>60$<SEMICOLON>--brightness$<SEMICOLON>20")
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
    set(dir ${CMAKE_CURRENT_BINARY_DIR}/scenario_v040_all_options/${api})
    set(runs base all)
    if(api STREQUAL "vulkan")
      list(APPEND runs all_again)
    endif()
    foreach(run IN LISTS runs)
      set(options "")
      set(expect "")
      if(run MATCHES "^all")
        set(options "${all_options}$<SEMICOLON>")
        set(expect "-DEXPECT_OUTPUT=render: shadow pass [(]a machine's shadow[)] at 4x")
      endif()
      set(name scenario_v040_all_options_${run}${suffix})
      add_test(NAME ${name}
               COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${sc}/post_smoothing.txt -DFRAMES=5600
                       -DOUT=${dir}/${run} -DDUMP_EVERY=10 -DDUMP_FROM=5000 ${renderer}
                       "-DARGS=${options}--state-log$<SEMICOLON>${dir}/${run}/state.log" ${expect}
                       -P ${sc}/run_v040_tex.cmake)
      set_tests_properties(${name} PROPERTIES
                           SKIP_REGULAR_EXPRESSION "scenario skipped;no usable OpenGL 4.1 core context"
                           ENVIRONMENT FZGX_GL_PLAIN41=${plain} FIXTURES_SETUP scenario_v040_all_options${suffix}_runs)
      fzgx_scenario_timeout(${name} 5600)
      fzgx_scenario_test(${name} post_smoothing.txt)
    endforeach()
    if(Python3_FOUND)  # (tools/test/state_log.py compares the state logs)
      add_test(NAME scenario_v040_all_options_check${suffix}
               COMMAND ${CMAKE_COMMAND} -DDIR=${dir} -DPYTHON=${Python3_EXECUTABLE} -DSRC=${PROJECT_SOURCE_DIR}
                       -P ${sc}/check_v040_all.cmake)
      set_tests_properties(scenario_v040_all_options_check${suffix} PROPERTIES
                           SKIP_REGULAR_EXPRESSION "scenario skipped"
                           FIXTURES_REQUIRED scenario_v040_all_options${suffix}_runs
                           ENVIRONMENT "FZGX_CLANG=${CMAKE_C_COMPILER}")
    endif()
  endforeach()
endif()
