# 0.8.1: two rules of the EFB's alpha the console follows (docs/RENDERER.md "Constant destination
# alpha" and "Copies to RGB5A3"), in both renderers. Included by tests/CMakeLists.txt after the 0.8.0 files, so its
# quick tests are appended to fzgx_quick_tests here; the labels (full, quick) are given by the deferred call at the end
# of tests/CMakeLists.txt.
#
# render_gx_scene_alpha_rules (+ _gl, _gl_plain41; tests/render/scene_alpha_rules.cpp, run only by
# `test_gx_scene --alpha-rules`, so the default test_gx_scene pictures and summary that tools/render/vk_guard.py
# compares stay the same; quick tier, about a second each):
# - constant destination alpha (P-860): GXSetDstAlpha's constant is the EFB alpha of every pixel a draw writes (a
#   translucent one, a fully transparent one, without blending, with subtract), the colour is blended by the TEV's
#   alpha, the alpha test tests the TEV's alpha, and a draw blended with the EFB's alpha (the machines' shadow) sees the
#   constant; without it the alpha is blended as the colour;
# - copies to RGB5A3 (the console's rule): EFB alphas 255, 254, 236, 224 give the opaque 5-bit texel, 223, 192, 96, 0
#   the 4-bit colour with the 3-bit alpha: the copy's GPU texture drawn over a background, and its bytes read back
#   (GXPortCopyToMemory). Both fail with the rules before 0.8.1.
# - also a z-texture draw with constant destination alpha (the -DZTEX -DDUAL_SRC variant: alpha and depth);
# render_gx_scene_alpha_rules_msaa4 / _ssaa4 (+ _gl_msaa4, _gl_ssaa4): the same scenes with edge smoothing (multisampled
# EFB, every sample shaded); render_gx_scene_alpha_rules_no_dual_src: Vulkan with FZGX_VK_NO_DUAL_SRC=1 (the device
# without dual-source blending: the fallback, the TEV's alpha times the constant, with that approximation's expected
# values) and the validation layer (FZGX_VK_VALIDATE=1): fails on any "[vulkan" message, skipped when the layer is not
# installed.
if(TARGET test_gx_scene)
  add_test(NAME render_gx_scene_alpha_rules COMMAND test_gx_scene --alpha-rules)
  add_test(NAME render_gx_scene_alpha_rules_gl COMMAND test_gx_scene --opengl --alpha-rules)
  add_test(NAME render_gx_scene_alpha_rules_gl_plain41 COMMAND test_gx_scene --opengl --alpha-rules)
  set_tests_properties(render_gx_scene_alpha_rules render_gx_scene_alpha_rules_gl
                       render_gx_scene_alpha_rules_gl_plain41 PROPERTIES SKIP_RETURN_CODE 77)
  set_tests_properties(render_gx_scene_alpha_rules_gl PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=0)
  set_tests_properties(render_gx_scene_alpha_rules_gl_plain41 PROPERTIES ENVIRONMENT FZGX_GL_PLAIN41=1)
  list(APPEND fzgx_quick_tests render_gx_scene_alpha_rules render_gx_scene_alpha_rules_gl
       render_gx_scene_alpha_rules_gl_plain41)
  add_test(NAME render_gx_scene_alpha_rules_msaa4 COMMAND test_gx_scene --alpha-rules --msaa 4)
  add_test(NAME render_gx_scene_alpha_rules_ssaa4 COMMAND test_gx_scene --alpha-rules --ssaa 4)
  add_test(NAME render_gx_scene_alpha_rules_gl_msaa4 COMMAND test_gx_scene --opengl --alpha-rules --msaa 4)
  add_test(NAME render_gx_scene_alpha_rules_gl_ssaa4 COMMAND test_gx_scene --opengl --alpha-rules --ssaa 4)
  add_test(NAME render_gx_scene_alpha_rules_no_dual_src COMMAND test_gx_scene --alpha-rules)
  set_tests_properties(render_gx_scene_alpha_rules_msaa4 render_gx_scene_alpha_rules_ssaa4
                       render_gx_scene_alpha_rules_gl_msaa4 render_gx_scene_alpha_rules_gl_ssaa4
                       render_gx_scene_alpha_rules_no_dual_src PROPERTIES SKIP_RETURN_CODE 77)
  set_tests_properties(render_gx_scene_alpha_rules_gl_msaa4 render_gx_scene_alpha_rules_gl_ssaa4 PROPERTIES
                       ENVIRONMENT FZGX_GL_PLAIN41=0)
  set_tests_properties(render_gx_scene_alpha_rules_no_dual_src PROPERTIES
                       ENVIRONMENT "FZGX_VK_NO_DUAL_SRC=1;FZGX_VK_VALIDATE=1"
                       FAIL_REGULAR_EXPRESSION "\\[vulkan"
                       SKIP_REGULAR_EXPRESSION "validation layer requested but not installed")
  list(APPEND fzgx_quick_tests render_gx_scene_alpha_rules_msaa4 render_gx_scene_alpha_rules_ssaa4
       render_gx_scene_alpha_rules_gl_msaa4 render_gx_scene_alpha_rules_gl_ssaa4
       render_gx_scene_alpha_rules_no_dual_src)
endif()
