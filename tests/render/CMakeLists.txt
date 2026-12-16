# Renderer tests. test_texdecode needs no GPU; test_gx_scene needs a Vulkan 1.3 device (skipped otherwise).
add_executable(test_texdecode test_texdecode.cpp)
target_link_libraries(test_texdecode PRIVATE fzgx_texformats)
add_test(NAME render_texdecode COMMAND test_texdecode)

add_executable(test_gx_scene test_gx_scene.cpp)
target_link_libraries(test_gx_scene PRIVATE fzgx_render)
add_test(NAME render_gx_scene COMMAND test_gx_scene)
set_tests_properties(render_gx_scene PROPERTIES SKIP_RETURN_CODE 77)
# the same scenes with the wider EFB of the ultrawide option (separate horizontal / vertical scale, docs/WIDESCREEN.md)
add_test(NAME render_gx_scene_wide COMMAND test_gx_scene --wide)
set_tests_properties(render_gx_scene_wide PROPERTIES SKIP_RETURN_CODE 77)
# the same scenes with the OpenGL 4.1 backend (src/render/gl, docs/RENDERER.md "OpenGL backend"): with the optional
# features the driver offers, and as plain OpenGL 4.1 (FZGX_GL_PLAIN41=1: every optional feature off, the fallback for
# older drivers on Windows and Linux); skipped without OpenGL 4.1
foreach(plain IN ITEMS 0 1)
  set(suffix "")
  if(plain)
    set(suffix _plain41)
  endif()
  add_test(NAME render_gx_scene_gl${suffix} COMMAND test_gx_scene --opengl)
  add_test(NAME render_gx_scene_gl_wide${suffix} COMMAND test_gx_scene --opengl --wide)
  set_tests_properties(render_gx_scene_gl${suffix} render_gx_scene_gl_wide${suffix}
                       PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT FZGX_GL_PLAIN41=${plain})
  # ... and every picture byte-identical to Vulkan's (compare_scene_dumps.cmake)
  foreach(wide IN ITEMS "" --wide)
    set(name render_gx_scene_gl_same${suffix})
    if(wide)
      set(name render_gx_scene_gl_wide_same${suffix})
    endif()
    add_test(NAME ${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:test_gx_scene> -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${name}
                     -DARGS=${wide} -P ${CMAKE_CURRENT_SOURCE_DIR}/compare_scene_dumps.cmake)
    set_tests_properties(${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scene comparison skipped"
                                            ENVIRONMENT FZGX_GL_PLAIN41=${plain})
  endforeach()
endforeach()
# Edge smoothing (docs/RENDERER.md "Edge smoothing"): every scene with a multisampled EFB of 2, 4 and 8 samples (MSAA)
# and with every sample shaded (supersampling), then the edge scenes (smoothed triangle edges, alpha-tested texture
# edges smoothed by supersampling only, resolved peeks on a flat area, a live switch off and on again); on Vulkan,
# OpenGL and plain OpenGL 4.1 (about 1-2 s each)
foreach(mode IN ITEMS msaa ssaa)
  foreach(n IN ITEMS 2 4 8)
    add_test(NAME render_gx_scene_${mode}${n} COMMAND test_gx_scene --${mode} ${n})
    add_test(NAME render_gx_scene_${mode}${n}_gl COMMAND test_gx_scene --opengl --${mode} ${n})
    add_test(NAME render_gx_scene_${mode}${n}_gl_plain41 COMMAND test_gx_scene --opengl --${mode} ${n})
    set_tests_properties(render_gx_scene_${mode}${n} render_gx_scene_${mode}${n}_gl render_gx_scene_${mode}${n}_gl_plain41
                         PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(render_gx_scene_${mode}${n}_gl PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=0)
    set_tests_properties(render_gx_scene_${mode}${n}_gl_plain41 PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=1)
  endforeach()
endforeach()
# Post-process smoothing (0.3.0; docs/RENDERER.md "Post-process smoothing (FXAA, SMAA)"): test_gx_scene --post
# fxaa|smaa draws a triangle with a hard diagonal edge: the edge smoothed, flat areas unchanged, the mode from
# render::Config at the start, switched off and on again and at another display copy size (live, the same pictures);
# with Vulkan, OpenGL and plain OpenGL 4.1, and render_gx_scene_<mode>_gl_same (+ _plain41): OpenGL's pictures
# byte-identical to Vulkan's (compare_scene_dumps.cmake). Skipped without the API.
foreach(mode IN ITEMS fxaa smaa)
  add_test(NAME render_gx_scene_${mode} COMMAND test_gx_scene --post ${mode})
  set_tests_properties(render_gx_scene_${mode} PROPERTIES SKIP_RETURN_CODE 77)
  foreach(plain IN ITEMS 0 1)
    set(suffix "")
    if(plain)
      set(suffix _plain41)
    endif()
    add_test(NAME render_gx_scene_${mode}_gl${suffix} COMMAND test_gx_scene --opengl --post ${mode})
    set_tests_properties(render_gx_scene_${mode}_gl${suffix} PROPERTIES SKIP_RETURN_CODE 77
                                                                    ENVIRONMENT FZGX_GL_PLAIN41=${plain})
    set(name render_gx_scene_${mode}_gl_same${suffix})
    add_test(NAME ${name}
             COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:test_gx_scene> -DOUT=${CMAKE_CURRENT_BINARY_DIR}/${name}
                     "-DARGS=--post$<SEMICOLON>${mode}" -P ${CMAKE_CURRENT_SOURCE_DIR}/compare_scene_dumps.cmake)
    set_tests_properties(${name} PROPERTIES SKIP_REGULAR_EXPRESSION "scene comparison skipped"
                                            ENVIRONMENT FZGX_GL_PLAIN41=${plain})
  endforeach()
endforeach()
# Both anti-aliasing settings together (docs/RENDERER.md "Anti-aliasing"): the post-process smoothing scenes on a
# multisampled EFB (MSAA 4x + SMAA, supersampling 4x + FXAA; the edge smoothing must be in use, and the post-process
# smoothing must still change the smoothed edge), on Vulkan, OpenGL and plain OpenGL 4.1
foreach(combo IN ITEMS "msaa;smaa" "ssaa;fxaa")
  list(GET combo 0 edge)
  list(GET combo 1 post)
  set(name render_gx_scene_${edge}4_${post})
  add_test(NAME ${name} COMMAND test_gx_scene --${edge} 4 --post ${post})
  add_test(NAME ${name}_gl COMMAND test_gx_scene --opengl --${edge} 4 --post ${post})
  add_test(NAME ${name}_gl_plain41 COMMAND test_gx_scene --opengl --${edge} 4 --post ${post})
  set_tests_properties(${name} ${name}_gl ${name}_gl_plain41 PROPERTIES SKIP_RETURN_CODE 77)
  set_tests_properties(${name}_gl PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=0)
  set_tests_properties(${name}_gl_plain41 PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=1)
endforeach()
# the OpenGL shaders were brought up to date after every change of the Vulkan ones they are adapted from
# (src/render/gl/shaders/adapted_from.txt)
add_test(NAME render_gl_shader_sync
         COMMAND ${CMAKE_COMMAND} -DRENDER=${PROJECT_SOURCE_DIR}/src/render
                 -P ${PROJECT_SOURCE_DIR}/src/render/gl/check_shader_sync.cmake)
# The UI overlay (render.h: the launcher and the in-game menu, Dear ImGui drawn by the backend's ImGui renderer):
# render_overlay_rgba of a UI frame with rectangles, text and a line, headless, with Vulkan and with OpenGL (+ the plain
# 4.1 path); render_ui_overlay_gl_window: the UI over presented pictures in a hidden OpenGL window (present,
# present_paused) and GX pictures drawn after it unchanged (the UI renderer sets GL state through the backend's state
# cache, which must still be right afterwards); render_ui_overlay_compare: Vulkan and OpenGL draw the same UI frame alike. Skipped (77) without the API.
add_executable(test_ui_overlay test_ui_overlay.cpp)
target_link_libraries(test_ui_overlay PRIVATE fzgx_render fzgx_imgui)
add_test(NAME render_ui_overlay COMMAND test_ui_overlay)
add_test(NAME render_ui_overlay_gl COMMAND test_ui_overlay --opengl)
add_test(NAME render_ui_overlay_gl_plain41 COMMAND test_ui_overlay --opengl)
add_test(NAME render_ui_overlay_gl_window COMMAND test_ui_overlay --opengl --window)
add_test(NAME render_ui_overlay_compare COMMAND test_ui_overlay --compare)
set_tests_properties(render_ui_overlay render_ui_overlay_gl render_ui_overlay_gl_plain41 render_ui_overlay_gl_window
                     render_ui_overlay_compare PROPERTIES SKIP_RETURN_CODE 77)
set_tests_properties(render_ui_overlay_gl_plain41 PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=1)
# The OpenGL backend made to fail at each stage of its start (FZGX_GL_FAIL_AT): render::init returns false and leaves
# nothing behind, then Vulkan and OpenGL start in the same process and draw (the fallback of src/app/main.cpp).
add_test(NAME render_gl_init_failure COMMAND test_ui_overlay --gl-init-failure)
add_test(NAME render_gl_init_failure_plain41 COMMAND test_ui_overlay --gl-init-failure)
set_tests_properties(render_gl_init_failure render_gl_init_failure_plain41 PROPERTIES SKIP_RETURN_CODE 77)
set_tests_properties(render_gl_init_failure_plain41 PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=1)
# The frame interpolation's tags of 0.2.0 (gx.h GXPortInterpObjectEx, Queue / Dequeue, Anchor2D, TexScroll;
# docs/FRAMERATE.md "Tags (0.2.0)"): two synthetic recorded game pictures replayed at t = 0.5, 0 and 1 - every tagged
# draw halfway / where the older picture has it, t = 1 byte-identical to the newest picture; with Vulkan and OpenGL;
# render_interp_tags_off: the development switch FZGX_INTERP_NO_NEW_TAGS=1 ignores the new tags (the 0.1.x tag still
# works). Skipped (77) without the graphics API.
add_executable(test_interp test_interp.cpp)
target_link_libraries(test_interp PRIVATE fzgx_render)
add_test(NAME render_interp_tags COMMAND test_interp)
add_test(NAME render_interp_tags_gl COMMAND test_interp --opengl)
add_test(NAME render_interp_tags_off COMMAND test_interp --no-new-tags)
# ... with edge smoothing (MSAA 4x): the replays' second EFB is multisampled too (docs/RENDERER.md "Edge smoothing").
# Every variant ends with the interpolation switched off, which must give the second EFB back (its size off the GPU
# bytes of render::resources; backend.h drop_replay_target, 0.3.0).
add_test(NAME render_interp_tags_msaa4 COMMAND test_interp --msaa 4)
add_test(NAME render_interp_tags_msaa4_gl COMMAND test_interp --opengl --msaa 4)
set_tests_properties(render_interp_tags render_interp_tags_gl render_interp_tags_off render_interp_tags_msaa4
                     render_interp_tags_msaa4_gl PROPERTIES SKIP_RETURN_CODE 77)
set_tests_properties(render_interp_tags_off PROPERTIES ENVIRONMENT FZGX_INTERP_NO_NEW_TAGS=1)
set_tests_properties(render_interp_tags_msaa4_gl PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=0)
# The Vulkan backend's pre-built pipelines (docs/RENDERER.md "Pipelines"). render_pipeline_list: the pipeline key (every
# pipeline state survives it), the clear pipelines' slots and the learned list file <save>/vulkan_pipelines.txt (load,
# add, another key layout, a damaged file, a cut-off last line, a folder in its place), no GPU.
# render_pipelines_prebuilt: the start of a time attack race (title_to_race.txt to frame 4400; the race starts at about
# frame 4195) headless with FZGX_PIPELINES=wait - the worker thread makes the clear pipelines and the keys of
# src/render/vulkan/pipeline_keys.inc before the first frame, and the game thread then makes none (check_pipelines.cmake;
# about 10 s; skipped without FZGX_DATA).
add_executable(test_pipeline_list test_pipeline_list.cpp)
target_link_libraries(test_pipeline_list PRIVATE fzgx_render)
add_test(NAME render_pipeline_list COMMAND test_pipeline_list ${CMAKE_CURRENT_BINARY_DIR}/render_pipeline_list)
if(TARGET fzgx)
  add_test(NAME render_pipelines_prebuilt
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx>
                   -DSCRIPT=${PROJECT_SOURCE_DIR}/tests/scenarios/title_to_race.txt -DFRAMES=4400 -DOUT=${CMAKE_CURRENT_BINARY_DIR}/render_pipelines_prebuilt
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/check_pipelines.cmake)
  set_tests_properties(render_pipelines_prebuilt PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped" TIMEOUT 240)
  fzgx_scenario_scripts_used(render_pipelines_prebuilt title_to_race.txt)
  # ... with edge smoothing (MSAA 4x): the worker makes the keys for its sample mode (docs/RENDERER.md "Edge smoothing")
  add_test(NAME render_pipelines_prebuilt_msaa4
           COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:fzgx> -DEDGE=msaa4
                   -DSCRIPT=${PROJECT_SOURCE_DIR}/tests/scenarios/title_to_race.txt -DFRAMES=4400
                   -DOUT=${CMAKE_CURRENT_BINARY_DIR}/render_pipelines_prebuilt_msaa4
                   -P ${CMAKE_CURRENT_SOURCE_DIR}/check_pipelines.cmake)
  set_tests_properties(render_pipelines_prebuilt_msaa4 PROPERTIES SKIP_REGULAR_EXPRESSION "scenario skipped"
                                                                  TIMEOUT 240)
  fzgx_scenario_scripts_used(render_pipelines_prebuilt_msaa4 title_to_race.txt)
endif()
if(WIN32)
  # the SDL3 DLL next to the test executables (build directory only)
  foreach(t IN ITEMS test_gx_scene test_ui_overlay test_interp test_pipeline_list)
    add_custom_command(TARGET ${t} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:${t}> $<TARGET_FILE_DIR:${t}>
      COMMAND_EXPAND_LISTS)
  endforeach()
endif()
