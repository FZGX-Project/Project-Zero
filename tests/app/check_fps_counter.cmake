# The frame-rate counter (docs/SETTINGS.md "The frame-rate counter"; ctest app_fps_counter, app_fps_counter_gl):
#   cmake -DEXE=<fzgx> -DOUT=<folder> -DSCRIPT=<tests/app/fps_counter.txt> [-DRENDERER=opengl] -P check_fps_counter.cmake
# Needs FZGX_DATA (skipped without). Two runs of SCRIPT in a window that is never shown (FZGX_HIDDEN_WINDOW=1,
# --null-audio --virtual-time --frames 400; settings.ini gives a 1280x720 window):
# 1. "shown", with FZGX_FPS_TEST=1 (the counter may show in this scripted run): the script's "!fps-check" lines must say
#    off: hidden; on: in the top-right corner with the details ("N fps" | "game N · N.N ms · 2x · <API>"); square (a
#    problem report was asked for: its square shows in the picture's top-right corner): still in the top-right corner,
#    its box clear of the square (the 4:3 picture's square is where the box would be in a 1280x720 window); moved (the
#    in-game menu chose "FPS only" and the bottom-left corner): in the bottom-left corner, one line; off_again (F10):
#    hidden. The hotkey's toggles and the menu's choices are saved (settings.ini: fps_counter = 0, fps_counter_detail =
#    fps, fps_counter_corner = bottom-left), and the output says when it went on, moved and off.
# 2. "hidden", without FZGX_FPS_TEST (a scripted run never shows it; F10 does nothing): every check says hidden.
# (0.9.1) In both runs the in-game menu's two changes are the only "menu: setting changed" lines (the session log):
# fps_counter_detail details -> fps and fps_counter_corner top-right -> bottom-left; F10's own toggles are not the
# menu's (no line for fps_counter).
# The game's pictures of both runs (--dump, every 100 frames) must be identical: the counter is never in them.
# RENDERER=opengl: the same on the OpenGL backend (skipped without an OpenGL 4.1 core context). EDGE=msaa4 (or another
# edge smoothing, --edge-smoothing): both runs with it, and the details name it ("... 2x · MSAA 4x · <API>"); on
# OpenGL with FZGX_GL_EDGE_ALIASED_BLENDS=1, so that the two runs' pictures are identical (0.7.0). POST=smaa
# (or fxaa, --post-smoothing): the details name it too ("... 2x · SMAA · <API>"), unless SMAA_FAIL=1: then SMAA's
# textures "cannot be made" (FZGX_FORCE_SMAA_FAIL=1), it does not run, and the details must not name it (the counter
# shows what runs, not the setting). TEX=1 (0.4.0, ctest app_fps_counter_textures): both runs with --anisotropic 16x
# --texture-filter nearest, and the details name them ("... 2x · AF 16x · nearest · <API>"); with PLAIN41=1 (the plain
# OpenGL 4.1 path, which has no anisotropic filtering) only "nearest": the counter must not claim "AF".
# No window is ever shown and no sound is played.
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("fps counter test skipped: FZGX_DATA not set")
  return()
endif()
set(renderer "")
set(api Vulkan)
set(edge "")
set(edge_re "")
if(DEFINED EDGE AND EDGE MATCHES "^(msaa|ssaa)([248])$")
  set(edge --edge-smoothing ${EDGE})
  string(TOUPPER "${CMAKE_MATCH_1}" kind)
  set(edge_re " .+ ${kind} ${CMAKE_MATCH_2}x")
endif()
set(post "")
set(post_re "")
set(post_env "")
set(tex "")
set(tex_re "")
if(TEX)
  set(tex --anisotropic 16x --texture-filter nearest)
  if(PLAIN41)
    set(tex_re " .+ nearest")
  else()
    set(tex_re " .+ AF 16x .+ nearest")
  endif()
endif()
if(PLAIN41)
  list(APPEND post_env FZGX_GL_PLAIN41=1)
endif()
if(DEFINED POST AND POST MATCHES "^(fxaa|smaa)$")
  set(post --post-smoothing ${POST})
  string(TOUPPER "${POST}" post_name)
  if(SMAA_FAIL)
    set(post_env FZGX_FORCE_SMAA_FAIL=1)
  else()
    set(post_re " .+ ${post_name}")
  endif()
endif()
if(RENDERER STREQUAL "opengl")
  set(renderer --renderer opengl)
  set(api OpenGL)
  if(edge)
    # OpenGL's multisampled blending is not reproducible to the last level (docs/RENDERER.md "Edge smoothing"), so
    # the two runs' pictures are compared exactly with the blended draws drawn without multisampling
    # (FZGX_GL_EDGE_ALIASED_BLENDS=1, as scenario_edge_ssaa4_gl_exact; 0.7.0: app_fps_counter_ssaa_gl differed now
    # and then under ctest -j 4)
    list(APPEND post_env FZGX_GL_EDGE_ALIASED_BLENDS=1)
  endif()
endif()
file(REMOVE_RECURSE "${OUT}")
foreach(run shown hidden)
  file(MAKE_DIRECTORY "${OUT}/${run}/save" "${OUT}/${run}/dump")
  file(WRITE "${OUT}/${run}/save/settings.ini" "[graphics]\nwindow_width = 1280\nwindow_height = 720\n")
  set(env FZGX_HIDDEN_WINDOW=1 ${post_env})
  if(run STREQUAL "shown")
    list(APPEND env FZGX_FPS_TEST=1)
  endif()
  execute_process(COMMAND ${CMAKE_COMMAND} -E env ${env}
                          "${EXE}" --save "${OUT}/${run}/save" --data "$ENV{FZGX_DATA}" --null-audio --virtual-time
                          --frames 400 --input "${SCRIPT}" --dump "${OUT}/${run}/dump" --dump-every 100 ${renderer}
                          ${edge} ${post} ${tex} --problem-reports
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err ENCODING UTF8)
  if(err MATCHES "no usable OpenGL 4.1 core context")
    message("fps counter test skipped: no usable OpenGL 4.1 core context")
    return()
  endif()
  if(NOT rc EQUAL 0 OR err MATCHES "PANIC|not decompiled yet|\\[vulkan error\\]" OR out MATCHES "FAILED")
    message(FATAL_ERROR "fps counter (${run}): the run failed (exit ${rc}):\n${out}\n${err}")
  endif()
  set(out_${run} "${out}")
  set(err_${run} "${err}")
  # (0.9.1) the menu's changes, one line each, and nothing else
  string(REGEX MATCHALL "menu: setting changed: [^\r\n]*" changed "${out}")
  set(want "menu: setting changed: settings.ini [graphics] fps_counter_detail: details -> fps"
           "menu: setting changed: settings.ini [graphics] fps_counter_corner: top-right -> bottom-left")
  if(NOT "${changed}" STREQUAL "${want}")
    message(FATAL_ERROR "fps counter (${run}): the in-game menu's setting lines are \"${changed}\", expected "
                        "\"${want}\":\n${out}")
  endif()
endforeach()

# 1. shown: where the counter is at each check, what it says, what was saved
set(n "\"(--|[0-9]+) fps\"")  # the big number (no average yet: "--")
set(expect
    "fps counter: check off: hidden"
    "fps counter: key F10 posted to the window \\(WM_SYSKEYDOWN\\)|fps counter: key F10 pushed as SDL key events"
    "frame-rate counter: on \\(top-right, details\\)"
    "fps counter: check on: shown in the top-right corner of the window 1280x720 \\([^)]*\\): ${n} \\| \"game (--|[0-9]+) .+ (--|[0-9]+\\.[0-9]) ms .+ 2x${edge_re}${post_re}${tex_re} .+ ${api}\""
    "frame-rate counter: on \\(bottom-left, fps only\\)"
    "fps counter: check moved: shown in the bottom-left corner of the window 1280x720 \\([^)]*\\): ${n} \\| \"\""
    "frame-rate counter: off"
    "fps counter: check off_again: hidden")
foreach(re IN LISTS expect)
  if(NOT out_shown MATCHES "${re}")
    message(FATAL_ERROR "fps counter (shown): expected output missing: ${re}\n${out_shown}")
  endif()
endforeach()
if(TEX AND PLAIN41 AND out_shown MATCHES "fps counter: check on: [^\n]*AF ")
  message(FATAL_ERROR "fps counter (shown): the plain OpenGL 4.1 path has no anisotropic filtering, but the counter "
                      "names it:\n${out_shown}")
endif()
if(SMAA_FAIL AND
   (out_shown MATCHES "fps counter: check on: [^\n]*SMAA" OR NOT err_shown MATCHES "SMAA is not available"))
  message(FATAL_ERROR "fps counter (shown): SMAA could not run, but the counter names it (or the failure was not "
                      "reported):\n${out_shown}")
endif()
# the box clear of the problem report's square (box x0,y0 - x1,y1 = matches 1-4, the square's = 5-8)
set(re "fps counter: check square: shown in the top-right corner of the window 1280x720 \\(box ([0-9]+),([0-9]+) - ([0-9]+),([0-9]+); text pixels [^;)]*; the problem report's square ([0-9]+),([0-9]+) - ([0-9]+),([0-9]+)\\)")
if(NOT out_shown MATCHES "${re}")
  message(FATAL_ERROR "fps counter (shown): the check with the problem report's square is missing or shows no square:\n${out_shown}")
endif()
if(NOT (CMAKE_MATCH_3 LESS_EQUAL CMAKE_MATCH_5 OR CMAKE_MATCH_1 GREATER_EQUAL CMAKE_MATCH_7 OR
        CMAKE_MATCH_4 LESS_EQUAL CMAKE_MATCH_6 OR CMAKE_MATCH_2 GREATER_EQUAL CMAKE_MATCH_8))
  message(FATAL_ERROR "fps counter (shown): the counter's box covers the problem report's square: ${CMAKE_MATCH_0}")
endif()
foreach(png on moved)
  if(NOT EXISTS "${OUT}/shown/dump/fps_counter_${png}.png")
    message(FATAL_ERROR "fps counter (shown): the overlay picture fps_counter_${png}.png was not written")
  endif()
endforeach()
file(READ "${OUT}/shown/save/settings.ini" ini)
foreach(line "\nfps_counter = 0\n" "\nfps_counter_detail = fps\n" "\nfps_counter_corner = bottom-left\n"
             "\nfps_counter = F10\n")
  string(FIND "${ini}" "${line}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "fps counter (shown): settings.ini does not have the line \"${line}\":\n${ini}")
  endif()
endforeach()

# 2. hidden: a scripted run without FZGX_FPS_TEST never shows the counter
string(REGEX MATCHALL "fps counter: check [a-z_]+: hidden" hidden "${out_hidden}")
list(LENGTH hidden count)
if(NOT count EQUAL 5 OR out_hidden MATCHES "frame-rate counter: on|shown in the")
  message(FATAL_ERROR "fps counter (hidden): the counter showed in a scripted run:\n${out_hidden}")
endif()

# the game's pictures are the same with and without the counter
foreach(f 100 200 300 400)
  set(name "frame_000${f}.png")
  if(NOT EXISTS "${OUT}/shown/dump/${name}" OR NOT EXISTS "${OUT}/hidden/dump/${name}")
    message(FATAL_ERROR "fps counter: the frame dump ${name} is missing")
  endif()
  file(SHA256 "${OUT}/shown/dump/${name}" a)
  file(SHA256 "${OUT}/hidden/dump/${name}" b)
  if(NOT a STREQUAL b)
    message(FATAL_ERROR "fps counter: the game's picture ${name} differs with the counter shown")
  endif()
endforeach()
message("fps counter (${api}): ok")
