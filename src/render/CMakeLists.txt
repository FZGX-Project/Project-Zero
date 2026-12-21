# GX API -> renderer (Vulkan first, OpenGL later). Owns include/dolphin/gx.h's implementation.

# Texture formats (decoding, and encoding for EFB copies read back into memory) and PNG output without any GPU / SDL
# dependency (used by tools and tests).
add_library(fzgx_texformats STATIC gx/texdecode.cpp gx/texencode.cpp png.cpp)
target_include_directories(fzgx_texformats PUBLIC ${PROJECT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR})

add_library(fzgx_render STATIC render.cpp)
target_include_directories(fzgx_render PUBLIC ${PROJECT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(fzgx_render PUBLIC SDL3::SDL3 fzgx_texformats PRIVATE fzgx_third_party fzgx_imgui)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  # Vulkan structures are initialised as {sType} on purpose; VMA's header lacks nullability specifiers
  target_compile_options(fzgx_render PRIVATE -Wno-missing-field-initializers -Wno-nullability-completeness)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
  target_compile_options(fzgx_render PRIVATE -Wno-missing-field-initializers)
endif()

# Shaders: GLSL -> SPIR-V as C initialisers (glslc -mfmt=c), included by vulkan/vk_draw.cpp.
find_program(FZGX_GLSLC NAMES glslc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" "$ENV{VULKAN_SDK_DIR}/Bin")
if(NOT FZGX_GLSLC)
  message(FATAL_ERROR "glslc not found (Vulkan SDK): needed to compile src/render/shaders")
endif()
set(FZGX_SHADER_SRC ${CMAKE_CURRENT_SOURCE_DIR}/shaders)
set(FZGX_SHADER_OUT ${CMAKE_CURRENT_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${FZGX_SHADER_OUT})
set(FZGX_SHADER_INCS)
function(fzgx_shader src name)
  set(out ${FZGX_SHADER_OUT}/${name}.inc)
  add_custom_command(OUTPUT ${out}
    COMMAND ${FZGX_GLSLC} --target-env=vulkan1.3 -O -mfmt=c ${ARGN} -o ${out} ${FZGX_SHADER_SRC}/${src}
    DEPENDS ${FZGX_SHADER_SRC}/${src} ${FZGX_SHADER_DEPS}
    COMMENT "glslc ${src} -> ${name}.inc" VERBATIM)
  set(FZGX_SHADER_INCS ${FZGX_SHADER_INCS} ${out} PARENT_SCOPE)
endfunction()
set(FZGX_GX_FRAG_OPTIONS)
if(APPLE)
  # what Metal's samplers and blending do not have (docs/RENDERER.md "macOS: MoltenVK")
  set(FZGX_GX_FRAG_OPTIONS -DMETAL)
  fzgx_shader(gx.vert gx_vert_lines -DWIDE_LINES)
endif()
fzgx_shader(gx.vert gx_vert)
fzgx_shader(gx.frag gx_frag ${FZGX_GX_FRAG_OPTIONS})
fzgx_shader(gx.frag gx_frag_ztex -DZTEX ${FZGX_GX_FRAG_OPTIONS})
# 0.8.1: constant destination alpha by dual-source blending (vulkan/vk_pipelines.cpp make_gx_pipeline)
fzgx_shader(gx.frag gx_frag_dual -DDUAL_SRC ${FZGX_GX_FRAG_OPTIONS})
fzgx_shader(gx.frag gx_frag_ztex_dual -DZTEX -DDUAL_SRC ${FZGX_GX_FRAG_OPTIONS})
# Linux and macOS: supersampling's versions, whose inputs are interpolated at each sample (vulkan/vk_msaa.cpp; Windows
# keeps the four above for every mode)
if(LINUX OR APPLE)
  fzgx_shader(gx.frag gx_frag_per_sample -DPER_SAMPLE ${FZGX_GX_FRAG_OPTIONS})
  fzgx_shader(gx.frag gx_frag_ztex_per_sample -DZTEX -DPER_SAMPLE ${FZGX_GX_FRAG_OPTIONS})
  fzgx_shader(gx.frag gx_frag_dual_per_sample -DDUAL_SRC -DPER_SAMPLE ${FZGX_GX_FRAG_OPTIONS})
  fzgx_shader(gx.frag gx_frag_ztex_dual_per_sample -DZTEX -DDUAL_SRC -DPER_SAMPLE ${FZGX_GX_FRAG_OPTIONS})
endif()
fzgx_shader(copy.vert copy_vert)
fzgx_shader(copy.frag copy_frag)
fzgx_shader(clear.frag clear_frag)
# Post-process smoothing (vulkan/vk_postaa.cpp): FXAA and SMAA's three passes, which #include the vendored shader code
# (third_party/fxaa/fxaa.glsl, third_party/smaa/SMAA.hlsl; FZGX_SHADER_DEPS: rebuilt when those change)
set(FZGX_FXAA_DIR ${PROJECT_SOURCE_DIR}/third_party/fxaa)
set(FZGX_SMAA_DIR ${PROJECT_SOURCE_DIR}/third_party/smaa)
fzgx_shader(post.vert post_vert)
set(FZGX_SHADER_DEPS ${FZGX_FXAA_DIR}/fxaa.glsl)
fzgx_shader(fxaa.frag fxaa_frag -I${FZGX_FXAA_DIR})
set(FZGX_SHADER_DEPS ${FZGX_SMAA_DIR}/SMAA.hlsl)
foreach(pass 0 1 2)
  fzgx_shader(smaa.vert smaa_vert${pass} -DSMAA_PASS=${pass} -I${FZGX_SMAA_DIR})
  fzgx_shader(smaa.frag smaa_frag${pass} -DSMAA_PASS=${pass} -I${FZGX_SMAA_DIR})
endforeach()
set(FZGX_SHADER_DEPS)
# 0.4.0: the picture in the window (vulkan/vk_present.cpp; drawn with post.vert)
fzgx_shader(present.frag present_frag)
target_sources(fzgx_render PRIVATE ${FZGX_SHADER_INCS})
target_include_directories(fzgx_render PRIVATE ${FZGX_SHADER_OUT})
# SMAA's area and search textures (third_party/smaa/Textures, included by vulkan/vk_postaa.cpp and gl/gl_postaa.cpp)
target_include_directories(fzgx_render PRIVATE ${FZGX_SMAA_DIR})

add_subdirectory(gx)
add_subdirectory(vulkan)
# OpenGL 4.1 core backend (its own shaders in gl/shaders; docs/RENDERER.md "OpenGL backend")
add_subdirectory(gl)

# Texture dump tool: every TPL of the extracted game data -> PNG files.
add_executable(fzgx-tplview tools/tplview.cpp)
target_link_libraries(fzgx-tplview PRIVATE fzgx_texformats fzgx_extract)

# Windowed smoke test of the renderer (swapchain, letterboxing, resize).
add_executable(fzgx-gxdemo tools/gxdemo.cpp)
target_link_libraries(fzgx-gxdemo PRIVATE fzgx_render)
if(WIN32)
  add_custom_command(TARGET fzgx-gxdemo POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:fzgx-gxdemo> $<TARGET_FILE_DIR:fzgx-gxdemo>
    COMMAND_EXPAND_LISTS)
endif()
