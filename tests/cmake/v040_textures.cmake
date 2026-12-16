# 0.4.0, the textures' tests (docs/RENDERER.md "Texture options", "Shadow pass"; included by tests/CMakeLists.txt after
# the test tiers' list, so its quick tests are added to fzgx_quick_tests here).
#
# Quick tier (the render scenes, 1-6 s each, on Vulkan, OpenGL and the plain OpenGL 4.1 fallback):
# - render_gx_scene_textures (+ _gl, _gl_plain41; tests/render/scene_textures.cpp): the default options are the
#   picture of no option at all; Nearest, Bilinear, sharpness +-4 and +8 each change what they must (3D textures;
#   sharpness also 2D ones) and nothing else (2D draws, point-sampled textures, EFB copies); anisotropic filtering keeps
#   more of the finest detail levels on a grazing plane with 4x than 1x and 16x than 4x, forced 4x on the game's own
#   4x is the game's picture (plain OpenGL 4.1: no anisotropic filtering, every value the default picture); 20 live
#   switches keep the samplers few.
# - render_gx_scene_shadow (+ _gl, _gl_plain41, _msaa4 on each API, _wide on Vulkan and OpenGL;
#   tests/render/scene_shadow.cpp): normal quality is the picture without the pass markers; high and very high change
#   only the shadow textures (2x / 4x their texels, renderer-made detail levels, the boulders' INV pass at 2x), the EFB
#   around them stays; very high at the internal resolution 6 is capped at 1024 texels.
# - app_ingame_menu_shadow_wait (tests/app/menu_shadow_wait.txt, check_pipelines.cmake, about 5 s): the boot with MSAA
#   4x and a slow pipeline worker; the in-game menu raises the shadow quality to High and waits for the worker to make
#   the shadow pass's single-sample pipelines before the game goes on; none made on the game thread.
# Full tier:
# - render_pipelines_prebuilt_msaa4_shadow: the start of a time attack race with MSAA 4x and high shadows: the shadow
#   pass's single-sample pipelines are made by the worker too, none on the game thread (check_pipelines.cmake).
# - render_pipelines_msaa4_shadow_live (+ _decline; tests/scenarios/shadow_quality_msaa_live.txt): MSAA 4x and Normal
#   shadows from the start, "!shadow-quality=high" in the race without the menu: none made on the game thread and the
#   pass at 2x appears; the headless run waits for the worker at the pass, _decline (FZGX_SHADOW_PASS_WAIT=0, a slow
#   worker) draws the shadow at normal quality until the worker has made them, as a player's window, then again.
# - scenario_texture_options_<run> (+ _gl, _gl_plain41) on post_smoothing.txt's practice race (none, --texture-filter
#   game, nearest, --anisotropic 16x, --texture-sharpness 4, texture_options_live.txt switching them during the race;
#   _af16b: 16x again, Vulkan only), race frames dumped every 10 frames from 5000 on, and scenario_texture_options_check
#   (check_texture_options.cmake): the game does not notice, each option changes every race picture, the live run's
#   pictures are those of the option in use, 16x is deterministic.
# - scenario_shadow_quality_<run> (+ _gl, _gl_plain41) on the same race with --state-log (none, normal, high,
#   shadow_quality_live.txt; _live_again: Vulkan only) and scenario_shadow_quality_check (check_shadow_quality.cmake):
#   the game state of every frame is that of the run without the option, high changes the race pictures, the live
#   switches draw the shadow again (and Normal again draws the start's shadow), twice identical.
# - scenario_story_chapter2_shadow_<normal|high> (+ _gl) and scenario_story_chapter2_shadow_check (+ _gl): story
#   chapter 2's boulders: their shadow pass at full resolution (the log line), the game's files unchanged, race
#   pictures changed (check_story_shadow.cmake).

# (the render test scenes: not in the build of the extractor only, -DFZGX_BUILD_GAME=OFF, which has no renderer)
if(TARGET test_gx_scene)
  foreach(scene IN ITEMS textures shadow)
    add_test(NAME render_gx_scene_${scene} COMMAND test_gx_scene --${scene})
    add_test(NAME render_gx_scene_${scene}_gl COMMAND test_gx_scene --opengl --${scene})
    add_test(NAME render_gx_scene_${scene}_gl_plain41 COMMAND test_gx_scene --opengl --${scene})
    set_tests_properties(render_gx_scene_${scene} render_gx_scene_${scene}_gl render_gx_scene_${scene}_gl_plain41
                         PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(render_gx_scene_${scene}_gl PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=0)
    set_tests_properties(render_gx_scene_${scene}_gl_plain41 PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=1)
    list(APPEND fzgx_quick_tests render_gx_scene_${scene} render_gx_scene_${scene}_gl
         render_gx_scene_${scene}_gl_plain41)
  endforeach()
  # the shadow pass with a multisampled EFB (the pass stays single-sampled) and with the ultrawide option's wider EFB
  add_test(NAME render_gx_scene_shadow_msaa4 COMMAND test_gx_scene --shadow --msaa 4)
  add_test(NAME render_gx_scene_shadow_msaa4_gl COMMAND test_gx_scene --opengl --shadow --msaa 4)
  add_test(NAME render_gx_scene_shadow_msaa4_gl_plain41 COMMAND test_gx_scene --opengl --shadow --msaa 4)
  add_test(NAME render_gx_scene_shadow_wide COMMAND test_gx_scene --shadow --wide)
  add_test(NAME render_gx_scene_shadow_wide_gl COMMAND test_gx_scene --opengl --shadow --wide)
  set_tests_properties(render_gx_scene_shadow_msaa4 render_gx_scene_shadow_msaa4_gl
                       render_gx_scene_shadow_msaa4_gl_plain41 render_gx_scene_shadow_wide
                       render_gx_scene_shadow_wide_gl PROPERTIES SKIP_RETURN_CODE 77)
  set_tests_properties(render_gx_scene_shadow_msaa4_gl render_gx_scene_shadow_wide_gl
                       PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=0)
  set_tests_properties(render_gx_scene_shadow_msaa4_gl_plain41 PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=1)
  list(APPEND fzgx_quick_tests render_gx_scene_shadow_msaa4 render_gx_scene_shadow_msaa4_gl
       render_gx_scene_shadow_msaa4_gl_plain41 render_gx_scene_shadow_wide render_gx_scene_shadow_wide_gl)
endif()

if(TARGET fzgx)
  add_test(NAME render_pipelines_prebuilt_msaa4_shadow
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DEDGE=msaa4
                   "-DARGS=--shadow-quality$<SEMICOLON>high"
                   "-DEXPECT_OUTPUT=render: shadow pass [(]a machine's shadow[)] at 2x"
                   -DSCRIPT=${PROJECT_SOURCE_DIR}/tests/scenarios/title_to_race.txt -DFRAMES=4400
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/render_pipelines_prebuilt_msaa4_shadow
                   -P ${PROJECT_SOURCE_DIR}/tests/render/check_pipelines.cmake)
  set_tests_properties(render_pipelines_prebuilt_msaa4_shadow PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                                                                         TIMEOUT 240)
  fzgx_scenario_scripts_used(render_pipelines_prebuilt_msaa4_shadow title_to_race.txt)
  # the shadow quality raised with edge smoothing on: never a pipeline on the game thread
  set(pass_line "render: shadow pass [(]a machine's shadow[)] at 2x")
  set(pass_worker "pipelines: the shadow pass's single-sample ones: [0-9]+ made in [0-9.]+ ms on the worker thread")
  set(declined "render: shadow pass: drawn at normal quality until the worker thread has made its single-sample")
  # headless runs wait for the worker: the pass is never declined, whatever the worker's speed
  add_test(NAME render_pipelines_msaa4_shadow_live
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DEDGE=msaa4
                   "-DEXPECT_OUTPUT=${pass_worker}$<SEMICOLON>${pass_line}$<SEMICOLON>shadows drawn again: 1[^0-9]"
                   "-DEXPECT_NO_OUTPUT=${declined}$<SEMICOLON>shadows drawn again: [2-9]"
                   -DSCRIPT=${PROJECT_SOURCE_DIR}/tests/scenarios/shadow_quality_msaa_live.txt -DFRAMES=5400
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/render_pipelines_msaa4_shadow_live
                   -P ${PROJECT_SOURCE_DIR}/tests/render/check_pipelines.cmake)
  set(decline_expect "${declined}.*${pass_line}" "${pass_worker}"
             "render: shadow pass: its pipelines are made: the shadows are drawn again" "shadows drawn again: 2[^0-9]")
  string(REPLACE ";" "$<SEMICOLON>" decline_expect "${decline_expect}")
  add_test(NAME render_pipelines_msaa4_shadow_live_decline
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DEDGE=msaa4 "-DEXPECT_OUTPUT=${decline_expect}"
                   -DSCRIPT=${PROJECT_SOURCE_DIR}/tests/scenarios/shadow_quality_msaa_live.txt -DFRAMES=5400
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/render_pipelines_msaa4_shadow_live_decline
                   -P ${PROJECT_SOURCE_DIR}/tests/render/check_pipelines.cmake)
  set_tests_properties(render_pipelines_msaa4_shadow_live render_pipelines_msaa4_shadow_live_decline
                       PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped" TIMEOUT 240)
  fzgx_scenario_scripts_used(render_pipelines_msaa4_shadow_live shadow_quality_msaa_live.txt)
  fzgx_scenario_scripts_used(render_pipelines_msaa4_shadow_live_decline shadow_quality_msaa_live.txt)
  # (a slow worker - 10 ms more a pipeline, as with a cold driver cache: the pass surely comes before it has finished)
  set_tests_properties(render_pipelines_msaa4_shadow_live_decline
                       PROPERTIES ENVIRONMENT "FZGX_SHADOW_PASS_WAIT=0;FZGX_PIPELINE_DELAY_MS=10")
  # the in-game menu raises the shadow quality: it waits for the worker (quick)
  set(menu_line "menu: prepared the graphics of the new options [(][0-9]+ ms")
  add_test(NAME app_ingame_menu_shadow_wait
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DEDGE=msaa4
                   "-DEXPECT_OUTPUT=${menu_line}$<SEMICOLON>${pass_worker}"
                   -DSCRIPT=${PROJECT_SOURCE_DIR}/tests/app/menu_shadow_wait.txt -DFRAMES=400
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/app_ingame_menu_shadow_wait
                   -P ${PROJECT_SOURCE_DIR}/tests/render/check_pipelines.cmake)
  set_tests_properties(app_ingame_menu_shadow_wait PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped" TIMEOUT 120
                                                              ENVIRONMENT FZGX_PIPELINE_DELAY_MS=40)
  list(APPEND fzgx_quick_tests app_ingame_menu_shadow_wait)

  set(sc ${PROJECT_SOURCE_DIR}/tests/scenarios)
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

    # the texture options in a race
    set(tex ${CMAKE_CURRENT_BINARY_DIR}/scenario_texture_options/${api})
    set(runs none game nearest af16 sharp live)
    if(api STREQUAL "vulkan")
      list(APPEND runs af16b)
    endif()
    foreach(run IN LISTS runs)
      set(script post_smoothing.txt)
      set(args "")
      if(run STREQUAL "game")
        set(args "-DARGS=--texture-filter$<SEMICOLON>game")
      elseif(run STREQUAL "nearest")
        set(args "-DARGS=--texture-filter$<SEMICOLON>nearest")
      elseif(run MATCHES "^af16")
        set(args "-DARGS=--anisotropic$<SEMICOLON>16x")
      elseif(run STREQUAL "sharp")
        set(args "-DARGS=--texture-sharpness$<SEMICOLON>4")
      elseif(run STREQUAL "live")
        set(script texture_options_live.txt)
      endif()
      set(name scenario_texture_options_${run}${suffix})
      add_test(NAME ${name}
               COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${sc}/${script} -DFRAMES=5600
                       -DOUT=${tex}/${run} -DDUMP_EVERY=10 -DDUMP_FROM=5000 ${renderer} ${args}
                       -P ${sc}/run_v040_tex.cmake)
      set_tests_properties(${name} PROPERTIES
                           SKIP_REGULAR_EXPRESSION "scenario skipped;no usable OpenGL 4.1 core context"
                           ENVIRONMENT FZGX_GL_PLAIN41=${plain} FIXTURES_SETUP scenario_texture_options${suffix}_runs)
      fzgx_scenario_timeout(${name} 5600)
      fzgx_scenario_test(${name} ${script})
    endforeach()
    add_test(NAME scenario_texture_options_check${suffix}
             COMMAND ${CMAKE_COMMAND} -DDIR=${tex} -DPLAIN41=${plain} -P ${sc}/check_texture_options.cmake)
    set_tests_properties(scenario_texture_options_check${suffix} PROPERTIES
                         SKIP_REGULAR_EXPRESSION "scenario skipped"
                         FIXTURES_REQUIRED scenario_texture_options${suffix}_runs)

    # the shadow quality in a race (with the game state of every frame)
    set(shd ${CMAKE_CURRENT_BINARY_DIR}/scenario_shadow_quality/${api})
    set(runs none normal high live)
    if(api STREQUAL "vulkan")
      list(APPEND runs live_again)
    endif()
    foreach(run IN LISTS runs)
      set(script post_smoothing.txt)
      set(quality "")
      set(expect "")
      if(run STREQUAL "normal" OR run STREQUAL "high")
        set(quality "--shadow-quality$<SEMICOLON>${run}$<SEMICOLON>")
      elseif(run MATCHES "^live")
        set(script shadow_quality_live.txt)
      endif()
      if(run STREQUAL "high")
        set(expect "-DEXPECT_OUTPUT=render: shadow pass [(]a machine's shadow[)] at 2x")
      endif()
      set(name scenario_shadow_quality_${run}${suffix})
      add_test(NAME ${name}
               COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${sc}/${script} -DFRAMES=5600
                       -DOUT=${shd}/${run} -DDUMP_EVERY=10 -DDUMP_FROM=5000 ${renderer}
                       "-DARGS=${quality}--state-log$<SEMICOLON>${shd}/${run}/state.log" ${expect}
                       -P ${sc}/run_v040_tex.cmake)
      set_tests_properties(${name} PROPERTIES
                           SKIP_REGULAR_EXPRESSION "scenario skipped;no usable OpenGL 4.1 core context"
                           ENVIRONMENT FZGX_GL_PLAIN41=${plain} FIXTURES_SETUP scenario_shadow_quality${suffix}_runs)
      fzgx_scenario_timeout(${name} 5600)
      fzgx_scenario_test(${name} ${script})
    endforeach()
    if(Python3_FOUND)  # (tools/test/state_log.py compares the state logs)
      add_test(NAME scenario_shadow_quality_check${suffix}
               COMMAND ${CMAKE_COMMAND} -DDIR=${shd} -DPYTHON=${Python3_EXECUTABLE} -DSRC=${PROJECT_SOURCE_DIR}
                       -P ${sc}/check_shadow_quality.cmake)
      set_tests_properties(scenario_shadow_quality_check${suffix} PROPERTIES
                           SKIP_REGULAR_EXPRESSION "scenario skipped"
                           FIXTURES_REQUIRED scenario_shadow_quality${suffix}_runs
                           ENVIRONMENT "FZGX_CLANG=${CMAKE_C_COMPILER}")
    endif()

    # story chapter 2's boulders (Vulkan and OpenGL)
    if(NOT api STREQUAL "gl_plain41")
      set(st ${CMAKE_CURRENT_BINARY_DIR}/scenario_story_chapter2_shadow/${api})
      foreach(run IN ITEMS normal high)
        set(name scenario_story_chapter2_shadow_${run}${suffix})
        set(expect "")
        if(run STREQUAL "high")
          set(expect "-DEXPECT_OUTPUT=render: shadow pass [(]the boulders' shadows[)] at 2x")
        endif()
        add_test(NAME ${name}
                 COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${sc}/story_chapter2.txt -DFRAMES=16100
                         -DOUT=${st}/${run} -DDUMP_EVERY=250 -DDUMP_FROM=9250 ${renderer}
                         "-DARGS=--shadow-quality$<SEMICOLON>${run}" ${expect}
                         -P ${sc}/run_v040_tex.cmake)
        set_tests_properties(${name} PROPERTIES
                             SKIP_REGULAR_EXPRESSION "scenario skipped;no usable OpenGL 4.1 core context"
                             FIXTURES_SETUP scenario_story_chapter2_shadow${suffix}_runs)
        fzgx_scenario_timeout(${name} 16100)
        fzgx_scenario_test(${name} story_chapter2.txt)
      endforeach()
      add_test(NAME scenario_story_chapter2_shadow_check${suffix}
               COMMAND ${CMAKE_COMMAND} -DDIR=${st} -P ${sc}/check_story_shadow.cmake)
      set_tests_properties(scenario_story_chapter2_shadow_check${suffix} PROPERTIES
                           SKIP_REGULAR_EXPRESSION "scenario skipped"
                           FIXTURES_REQUIRED scenario_story_chapter2_shadow${suffix}_runs)

      # the frame interpolation with the shadow pass (docs/FRAMERATE.md; the boulders' pass is drawn every frame):
      # _replay (--interp 1): every game picture replayed from its recording - the passes into the replay's own
      # target - equals the game's own picture; _stress (--frame-rate unlocked --frame-stress 7): an interpolated
      # picture at every 7th service of the frame pacer, also in the middle of the game's passes (the GX front end
      # puts the pass aside and takes it up again), the race to its end without a fault
      foreach(mode IN ITEMS replay stress)
        set(name scenario_interp_shadow_${mode}${suffix})
        if(mode STREQUAL "replay")
          set(args "-DARGS=--shadow-quality$<SEMICOLON>high$<SEMICOLON>--interp$<SEMICOLON>1")
          set(expect "-DEXPECT_OUTPUT=replayed and compared [1-9][0-9]*, differ 0")
        else()
          set(args "-DARGS=--shadow-quality$<SEMICOLON>high$<SEMICOLON>--frame-rate$<SEMICOLON>unlocked")
          string(APPEND args "$<SEMICOLON>--frame-stress$<SEMICOLON>7")
          set(expect "-DEXPECT_OUTPUT=render: shadow pass [(]the boulders' shadows[)] at 2x")
        endif()
        add_test(NAME ${name}
                 COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DSCRIPT=${sc}/story_chapter2.txt -DFRAMES=16100
                         -DOUT=${CMAKE_CURRENT_BINARY_DIR}/scenario_interp_shadow/${api}/${mode} ${renderer} ${args}
                         ${expect} -P ${sc}/run_v040_tex.cmake)
        set_tests_properties(${name} PROPERTIES
                             SKIP_REGULAR_EXPRESSION "scenario skipped;no usable OpenGL 4.1 core context")
        fzgx_scenario_timeout(${name} 32000)
        fzgx_scenario_test(${name} story_chapter2.txt)
      endforeach()
    endif()
  endforeach()
endif()
