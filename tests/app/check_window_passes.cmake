# ctest app_window_passes (+ _gl, _real, _real_gl; docs/RENDERER.md "The window's picture"): the window passes in a
# real window.
#   cmake -DEXE=<fzgx> -DSCRIPT=<tests/app/window_passes.txt> -DOUT=<fresh folder> [-DRENDERER=opengl] [-DREAL=ON]
#         -P check_window_passes.cmake
# The boot (390 frames, virtual time) in a window that is never shown (FZGX_HIDDEN_WINDOW=1), started with area scaling,
# sharpening 50 % and brightness +20: the program must end normally, the renderer must have made what the passes need
# for the window - Vulkan: the pipelines of the swapchain's colour format and of the sharpening's intermediate image
# (RGBA8), by the pipeline worker thread (one pipeline when the swapchain is RGBA8 itself, as some drivers give it;
# the swapchain's format is in the "render: swapchain made" line); OpenGL: the program - and the window's pictures must
# have been written ("!window-dump", render.h read_window_rgba). REAL: FZGX_VK_WINDOW_DUMP / FZGX_GL_WINDOW_DUMP write
# the picture of every present as the window got it (real.png: the last one, the last present's, before the script's
# last "!window-dump=last"): it must be read_window_rgba's picture, byte for byte (each present then waits for the GPU
# and writes a PNG: about 30 s). Needs FZGX_DATA (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("scenario skipped: FZGX_DATA not set")
  return()
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
set(renderer "")
if(DEFINED RENDERER)
  set(renderer --renderer ${RENDERER})
endif()
set(dump_env "")
if(REAL)
  set(dump_env "FZGX_VK_WINDOW_DUMP=${OUT}/real.png" "FZGX_GL_WINDOW_DUMP=${OUT}/real.png")
endif()
execute_process(
  COMMAND ${CMAKE_COMMAND} -E env FZGX_HIDDEN_WINDOW=1 ${dump_env}
          "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/save" --virtual-time --null-audio --frames 400
          --scaling area --sharpening 50 --brightness 20 --input "${SCRIPT}" --dump "${OUT}/dump" --dump-every 401
          ${renderer}
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
file(WRITE "${OUT}/run.log" "${out}\n${err}")
if("${out}${err}" MATCHES "no usable OpenGL 4.1 core context")
  message("scenario skipped: no usable OpenGL 4.1 core context")
  return()
endif()
if(NOT rc EQUAL 0 OR err MATCHES "not decompiled yet|PANIC" OR NOT out MATCHES "script: end")
  message(FATAL_ERROR "the run failed (exit ${rc}):\n${out}\n${err}")
endif()
if("${out}${err}" MATCHES "is tried for this run")
  message(FATAL_ERROR "the run fell back to the other graphics API:\n${out}\n${err}")
endif()
if(NOT EXISTS "${OUT}/dump/window_boot.png" OR NOT EXISTS "${OUT}/dump/window_last.png")
  message(FATAL_ERROR "the window's pictures were not written:\n${out}")
endif()
if(REAL)
  if(NOT EXISTS "${OUT}/real.png")
    message(FATAL_ERROR "the presents did not write the window's picture (real.png):\n${out}\n${err}")
  endif()
  file(SHA256 "${OUT}/real.png" a)
  file(SHA256 "${OUT}/dump/window_last.png" b)
  if(NOT a STREQUAL b)
    message(FATAL_ERROR "the window got another picture (real.png) than read_window_rgba composes (window_last.png)")
  endif()
endif()
if(RENDERER STREQUAL "opengl")
  if(NOT err MATCHES "window picture: its program made in")
    message(FATAL_ERROR "OpenGL: the window passes' program was not made:\n${err}")
  endif()
else()
  # the swapchain's colour format (vk_device.cpp: "render: swapchain made (...): WxH, N images BGRA8, ..."): its
  # pipeline is the RGBA8 one when the driver gave an RGBA8 swapchain (one line), else a second line names it
  string(REGEX MATCH "render: swapchain made [(][^)]*[)]: [0-9]+x[0-9]+, [0-9]+ images ([^,\r\n]+)," sc "${out}")
  if(NOT sc)
    message(FATAL_ERROR "Vulkan: no \"render: swapchain made\" line with the swapchain's format:\n${out}")
  endif()
  set(sc_format "${CMAKE_MATCH_1}")
  if(sc_format STREQUAL "RGBA8" OR sc_format STREQUAL "BGRA8")
    set(sc_line "${sc_format}")
  else()
    set(sc_line "another format")  # (vk_present.cpp format_name)
  endif()
  string(REGEX MATCHALL "window picture: the pipeline for [^\r\n]* targets made in [0-9.]+ ms on the pipeline worker"
         made "${err}")
  list(LENGTH made n)
  if(NOT err MATCHES "the pipeline for RGBA8 targets made"
     OR NOT err MATCHES "the pipeline for ${sc_line} targets made")
    message(FATAL_ERROR "Vulkan: the pipeline worker did not make the window passes' pipelines of the swapchain's "
                        "format (${sc_format}) and RGBA8 (${n} made):\n${err}")
  endif()
  if(err MATCHES "could not be made")
    message(FATAL_ERROR "Vulkan: a window pass pipeline could not be made:\n${err}")
  endif()
endif()
message("the window passes ran in a real window (${renderer} ${REAL})")
