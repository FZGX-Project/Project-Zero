# OpenGL 4.1 core backend (docs/RENDERER.md "OpenGL backend"): GL functions loaded through SDL3 (no GL library to link),
# its own GLSL 410 shaders (shaders/: adapted copies of src/render/shaders), checked with glslangValidator at build time
# and embedded as strings. Built where the Khronos header <GL/glcorearb.h> exists (llvm-mingw, Linux) or on macOS.
include(CheckIncludeFileCXX)
if(APPLE)
  set(FZGX_HAVE_GL_HEADER ON)
else()
  check_include_file_cxx(GL/glcorearb.h FZGX_HAVE_GL_HEADER)
endif()
if(NOT FZGX_HAVE_GL_HEADER)
  message(STATUS "OpenGL backend: not built (no <GL/glcorearb.h>)")
  return()
endif()

set(FZGX_GL_SHADER_SRC ${CMAKE_CURRENT_SOURCE_DIR}/shaders)
set(FZGX_GL_SHADER_OUT ${CMAKE_CURRENT_BINARY_DIR}/gl_shaders)
file(MAKE_DIRECTORY ${FZGX_GL_SHADER_OUT})
set(FZGX_GL_SHADER_FILES gx.vert gx.frag gx_line.geom copy.vert copy.frag present.frag)  # (present.frag: 0.4.0)
if(LINUX OR APPLE)
  list(APPEND FZGX_GL_SHADER_FILES gx_linux.frag)  # gx.frag's version for Linux and macOS (its first lines say why)
endif()
set(FZGX_GL_SHADER_INCS)
set(FZGX_GL_SHADER_PATHS)
foreach(sh IN LISTS FZGX_GL_SHADER_FILES)
  string(REPLACE "." "_" n ${sh})
  set(inc ${FZGX_GL_SHADER_OUT}/gl_${n}.inc)
  add_custom_command(OUTPUT ${inc}
    COMMAND ${CMAKE_COMMAND} -DIN=${FZGX_GL_SHADER_SRC}/${sh} -DOUT=${inc}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/embed_glsl.cmake
    DEPENDS ${FZGX_GL_SHADER_SRC}/${sh} ${CMAKE_CURRENT_SOURCE_DIR}/embed_glsl.cmake
    COMMENT "OpenGL shader ${sh} -> gl_${n}.inc" VERBATIM)
  list(APPEND FZGX_GL_SHADER_INCS ${inc})
  list(APPEND FZGX_GL_SHADER_PATHS ${FZGX_GL_SHADER_SRC}/${sh})
endforeach()

# Post-process smoothing (gl_postaa.cpp): FXAA and SMAA, whose #include of the vendored shader code (third_party/fxaa,
# third_party/smaa) is expanded when they are embedded; the expanded shaders (gl_shaders/expanded) are what
# glslangValidator checks, once per SMAA pass.
set(FZGX_GL_POST_EXPANDED ${FZGX_GL_SHADER_OUT}/expanded)
file(MAKE_DIRECTORY ${FZGX_GL_POST_EXPANDED})
set(FZGX_GL_POST_OUTPUTS)
foreach(entry post.vert:- fxaa.frag:fxaa/fxaa.glsl smaa.vert:smaa/SMAA.hlsl smaa.frag:smaa/SMAA.hlsl)
  string(REPLACE ":" ";" parts ${entry})
  list(GET parts 0 sh)
  list(GET parts 1 dep)
  string(REPLACE "." "_" n ${sh})
  set(inc ${FZGX_GL_SHADER_OUT}/gl_${n}.inc)
  set(args)
  set(deps ${FZGX_GL_SHADER_SRC}/${sh} ${CMAKE_CURRENT_SOURCE_DIR}/embed_glsl.cmake)
  if(NOT dep STREQUAL "-")
    get_filename_component(dir ${PROJECT_SOURCE_DIR}/third_party/${dep} DIRECTORY)
    set(args -DINCLUDE_DIRS=${dir})
    list(APPEND deps ${PROJECT_SOURCE_DIR}/third_party/${dep})
  endif()
  add_custom_command(OUTPUT ${inc} ${FZGX_GL_POST_EXPANDED}/${sh}
    COMMAND ${CMAKE_COMMAND} -DIN=${FZGX_GL_SHADER_SRC}/${sh} -DOUT=${inc} ${args}
            -DEXPANDED=${FZGX_GL_POST_EXPANDED}/${sh} -P ${CMAKE_CURRENT_SOURCE_DIR}/embed_glsl.cmake
    DEPENDS ${deps}
    COMMENT "OpenGL shader ${sh} -> gl_${n}.inc" VERBATIM)
  list(APPEND FZGX_GL_SHADER_INCS ${inc})
  list(APPEND FZGX_GL_POST_OUTPUTS ${FZGX_GL_POST_EXPANDED}/${sh})
endforeach()
find_program(FZGX_GLSLANG NAMES glslangValidator
             HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" "$ENV{VULKAN_SDK_DIR}/Bin" "$ENV{VULKAN_SDK_DIR}/bin")
if(FZGX_GLSLANG)
  set(e ${FZGX_GL_POST_EXPANDED})
  set(stamp ${FZGX_GL_SHADER_OUT}/post_validated.stamp)
  add_custom_command(OUTPUT ${stamp}
    COMMAND ${FZGX_GLSLANG} -l ${e}/post.vert ${e}/fxaa.frag
    COMMAND ${FZGX_GLSLANG} -l -DSMAA_PASS=0 ${e}/smaa.vert ${e}/smaa.frag
    COMMAND ${FZGX_GLSLANG} -l -DSMAA_PASS=1 ${e}/smaa.vert ${e}/smaa.frag
    COMMAND ${FZGX_GLSLANG} -l -DSMAA_PASS=2 ${e}/smaa.vert ${e}/smaa.frag
    COMMAND ${CMAKE_COMMAND} -E touch ${stamp}
    DEPENDS ${FZGX_GL_POST_OUTPUTS}
    COMMENT "glslangValidator: OpenGL post-process smoothing shaders" VERBATIM)
  list(APPEND FZGX_GL_SHADER_INCS ${stamp})
endif()

# Every program the backend links, in every variant, checked as OpenGL GLSL (glslangValidator without -V) at build time.
find_program(FZGX_GLSLANG NAMES glslangValidator
             HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" "$ENV{VULKAN_SDK_DIR}/Bin" "$ENV{VULKAN_SDK_DIR}/bin")
if(FZGX_GLSLANG)
  set(s ${FZGX_GL_SHADER_SRC})
  set(stamp ${FZGX_GL_SHADER_OUT}/validated.stamp)
  set(FZGX_GL_LINUX_VALIDATE)
  if(LINUX OR APPLE)
    set(FZGX_GL_LINUX_VALIDATE
        COMMAND ${FZGX_GLSLANG} -l ${s}/gx.vert ${s}/gx_linux.frag
        COMMAND ${FZGX_GLSLANG} -l -DZTEX -DDUAL_SRC ${s}/gx.vert ${s}/gx_line.geom ${s}/gx_linux.frag)
  endif()
  add_custom_command(OUTPUT ${stamp}
    COMMAND ${FZGX_GLSLANG} -l ${s}/gx.vert ${s}/gx.frag
    COMMAND ${FZGX_GLSLANG} -l -DZTEX ${s}/gx.vert ${s}/gx.frag
    COMMAND ${FZGX_GLSLANG} -l ${s}/gx.vert ${s}/gx_line.geom ${s}/gx.frag
    COMMAND ${FZGX_GLSLANG} -l -DZTEX ${s}/gx.vert ${s}/gx_line.geom ${s}/gx.frag
    COMMAND ${FZGX_GLSLANG} -l -DFZGX_CLIP_ZERO_ONE ${s}/gx.vert ${s}/gx_line.geom ${s}/gx.frag
    COMMAND ${FZGX_GLSLANG} -l -DZTEX -DFZGX_CLIP_ZERO_ONE ${s}/gx.vert ${s}/gx_line.geom ${s}/gx.frag
    COMMAND ${FZGX_GLSLANG} -l ${s}/copy.vert ${s}/copy.frag
    COMMAND ${FZGX_GLSLANG} -l ${s}/post.vert ${s}/present.frag
    ${FZGX_GL_LINUX_VALIDATE}
    COMMAND ${CMAKE_COMMAND} -E touch ${stamp}
    DEPENDS ${FZGX_GL_SHADER_PATHS} ${s}/post.vert
    COMMENT "glslangValidator: OpenGL shaders" VERBATIM)
  list(APPEND FZGX_GL_SHADER_INCS ${stamp})
else()
  message(WARNING "glslangValidator not found (Vulkan SDK): the OpenGL shaders are not checked at build time")
endif()

# (the shaders are made by a target of this directory: custom command outputs only get build rules in their own one)
add_custom_target(fzgx_gl_shaders DEPENDS ${FZGX_GL_SHADER_INCS})
add_dependencies(fzgx_render fzgx_gl_shaders)
target_sources(fzgx_render PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/gl_loader.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/gl_device.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/gl_draw.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/gl_interp.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/gl_msaa.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/gl_overlay.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/gl_present.cpp)
# post-process smoothing of the display copies (FXAA, SMAA; docs/RENDERER.md "Post-process smoothing (FXAA, SMAA)")
target_sources(fzgx_render PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/gl_postaa.cpp)
# Dear ImGui's OpenGL 3 renderer for the UI overlay (third_party/imgui, unchanged; it loads the GL functions it needs
# itself): built here, with the backend that uses it (the Vulkan one is part of fzgx_imgui)
set(FZGX_IMGUI_GL3 ${PROJECT_SOURCE_DIR}/third_party/imgui/backends/imgui_impl_opengl3.cpp)
target_sources(fzgx_render PRIVATE ${FZGX_IMGUI_GL3})
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  set_source_files_properties(${FZGX_IMGUI_GL3} TARGET_DIRECTORY fzgx_render PROPERTIES COMPILE_OPTIONS -w)  # as it is
endif()
target_include_directories(fzgx_render PRIVATE ${FZGX_GL_SHADER_OUT})
target_compile_definitions(fzgx_render PRIVATE FZGX_HAVE_OPENGL=1)
