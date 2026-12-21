# Vulkan 1.3 backend (volk + VMA); the UI overlay through Dear ImGui's Vulkan renderer (vk_overlay.cpp)
target_sources(fzgx_render PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/vk_device.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/vk_draw.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/vk_interp.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/vk_msaa.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/vk_overlay.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/vk_pipelines.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/vk_vma.cpp)
if(APPLE)
  target_sources(fzgx_render PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/vk_moltenvk.cpp
                                     ${CMAKE_CURRENT_SOURCE_DIR}/vk_wide_lines.cpp)
endif()
# post-process smoothing of the display copies (FXAA, SMAA; docs/RENDERER.md "Post-process smoothing (FXAA, SMAA)")
target_sources(fzgx_render PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/vk_postaa.cpp)
# 0.4.0: the picture in the window (scaling, sharpening, brightness) and the shadow quality's pass (docs/RENDERER.md
# "The window's picture", "Shadow pass")
target_sources(fzgx_render PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/vk_present.cpp
                                   ${CMAKE_CURRENT_SOURCE_DIR}/vk_shadowpass.cpp)
