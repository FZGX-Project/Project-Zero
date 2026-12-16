# 0.6.0, the read-back tests: an EFB copy read back from the GPU into memory, GXPortCopyToMemory (include/dolphin/gx.h;
# docs/RENDERER.md "EFB copies"), in both renderers, and the GX texture encoder that writes the copy's bytes in its
# texel format and tile layout (src/render/gx/texencode.h). Included by tests/CMakeLists.txt after the test tiers'
# list and the 0.4.0 and 0.5.0 files, so its quick tests are appended to fzgx_quick_tests here; the labels (full,
# quick) are given by the deferred call at the end of tests/CMakeLists.txt.
#
# The tests this file adds (quick tier, each under 20 s):
# - render_texencode (tests/render/test_texencode.cpp): encode, then tex::decode, gives the same texels back for every
#   format a copy can have, also at odd sizes with partial tiles; I8 at 320 x 224 is 71680 bytes.
# - render_gx_scene_copy_to_memory (+ _wide, _gl, _gl_wide, _gl_plain41; tests/render/scene_copy_to_memory.cpp, run
#   only by `test_gx_scene --copy-to-memory`, so the default test_gx_scene pictures and summary that
#   tools/render/vk_guard.py compares stay the same): two coloured quads, an I8 copy at half size and its read-back
#   (the bytes at their tiled offsets are the colours' Y, yellow 210 +- 1); one RGB565 copy; with a 21:9 display
#   aspect only the middle 640 / k native columns are taken; no copy kept -> GX_FALSE and the memory untouched; after
#   the read-back GXInitTexObj on the buffer samples the written bytes (the GPU copy is forgotten). The _gl_plain41
#   twin runs OpenGL on the plain 4.1 path, every optional feature off (FZGX_GL_PLAIN41=1).

# the encoder (no GPU; not in the build of the extractor only, -DFZGX_BUILD_GAME=OFF, which has no renderer)
if(TARGET fzgx_texformats)
  add_executable(test_texencode ${CMAKE_CURRENT_SOURCE_DIR}/render/test_texencode.cpp)
  target_link_libraries(test_texencode PRIVATE fzgx_texformats)
  add_test(NAME render_texencode COMMAND test_texencode)
  list(APPEND fzgx_quick_tests render_texencode)
endif()
# the read-back scenes on Vulkan (+ the ultrawide option's wider EFB), OpenGL (+ wider EFB) and plain OpenGL 4.1
if(TARGET test_gx_scene)
  add_test(NAME render_gx_scene_copy_to_memory COMMAND test_gx_scene --copy-to-memory)
  add_test(NAME render_gx_scene_copy_to_memory_wide COMMAND test_gx_scene --copy-to-memory --wide)
  add_test(NAME render_gx_scene_copy_to_memory_gl COMMAND test_gx_scene --opengl --copy-to-memory)
  add_test(NAME render_gx_scene_copy_to_memory_gl_wide COMMAND test_gx_scene --opengl --copy-to-memory --wide)
  add_test(NAME render_gx_scene_copy_to_memory_gl_plain41 COMMAND test_gx_scene --opengl --copy-to-memory)
  set_tests_properties(render_gx_scene_copy_to_memory render_gx_scene_copy_to_memory_wide
                       render_gx_scene_copy_to_memory_gl render_gx_scene_copy_to_memory_gl_wide
                       render_gx_scene_copy_to_memory_gl_plain41 PROPERTIES SKIP_RETURN_CODE 77)
  set_tests_properties(render_gx_scene_copy_to_memory_gl render_gx_scene_copy_to_memory_gl_wide
                       PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=0)
  set_tests_properties(render_gx_scene_copy_to_memory_gl_plain41 PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=1)
  list(APPEND fzgx_quick_tests render_gx_scene_copy_to_memory render_gx_scene_copy_to_memory_wide
       render_gx_scene_copy_to_memory_gl render_gx_scene_copy_to_memory_gl_wide
       render_gx_scene_copy_to_memory_gl_plain41)
endif()
