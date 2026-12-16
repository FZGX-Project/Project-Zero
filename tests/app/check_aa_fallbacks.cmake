# Anti-aliasing that cannot run (docs/RENDERER.md "Anti-aliasing"; ctest app_aa_fallbacks):
#   cmake -DEXE=<ProjectZero> -DSRC=<repository> -DOUT=<fresh folder> [-DRENDERER=opengl] -P check_aa_fallbacks.cmake
# Four headless runs of the boot (virtual time, 400 frames; the edge run on Vulkan only):
#   edge: tests/app/edge_retry.txt with --edge-smoothing msaa4 and FZGX_FORCE_EDGE_FAIL=1: the first multisampled EFB
#         "cannot be made", edge smoothing goes off with its log line; the in-game menu then sets the internal
#         resolution to 3x and the EFB made again at that size must run MSAA 4x again ("render: edge smoothing: MSAA
#         4x"), not stay off while the setting still says MSAA 4x. (Vulkan only: the fault injection is Vulkan's.)
#   post: tests/app/post_fallback.txt with --post-smoothing smaa and FZGX_FORCE_SMAA_FAIL=1: SMAA is reported not
#         available and its pictures are those of the run without smoothing; FXAA chosen at frame 200 still runs (the
#         failure of SMAA's textures does not turn FXAA off): a picture after it differs from the run without smoothing.
#         The script's "!expect-post=off" (frame 150) and "!expect-post=fxaa" (frame 250) check what the display copies
#         get (render::post_smoothing_in_use), not the mode set.
#   off:  the same script without smoothing (the pictures to compare with).
#   expect: the same start with only "!expect-post=smaa" at frame 100: SMAA is set but cannot run, so the check must
#         fail - the run ends with exit code 1 and says "expect-post=smaa failed: the renderer runs off".
# Needs FZGX_DATA=<extracted data folder> (skipped without).
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("aa fallbacks test skipped: FZGX_DATA not set")
  return()
endif()
set(renderer "")
if(RENDERER STREQUAL "opengl")
  set(renderer --renderer opengl)
endif()
file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")
file(COPY "${SRC}/tests/app/edge_retry.txt" "${SRC}/tests/app/edge_retry_menu.txt" DESTINATION "${OUT}")
file(READ "${SRC}/tests/app/post_fallback.txt" script)
file(WRITE "${OUT}/off.txt" "${script}")
string(REPLACE "200 !pad=switch # SWITCH" "150 !expect-post=off\n200 !post-smoothing=fxaa\n250 !expect-post=fxaa"
       script "${script}")
file(WRITE "${OUT}/post.txt" "${script}")
file(WRITE "${OUT}/expect.txt" "# SMAA set, but it cannot run: this check must fail\n100 !expect-post=smaa\n120 !end\n")

# run(NAME SCRIPT ENV ARGS...): the output in out_NAME
function(run name script env)
  file(MAKE_DIRECTORY "${OUT}/${name}")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env ${env}
                          "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/${name}/save" --headless --virtual-time
                          --frames 400 --null-audio --input "${OUT}/${script}" --dump "${OUT}/${name}/dump"
                          --dump-every 50 ${renderer} ${ARGN}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE out)
  file(WRITE "${OUT}/${name}.log" "${out}")
  if(out MATCHES "no usable OpenGL 4.1 core context")
    message("aa fallbacks test skipped: no usable OpenGL 4.1 core context")
    set(skipped 1 PARENT_SCOPE)
    return()
  endif()
  if(NOT rc EQUAL 0 OR out MATCHES "not decompiled yet|PANIC|FAILED" OR NOT out MATCHES "script: end")
    message(FATAL_ERROR "the ${name} run failed (exit ${rc}):\n${out}")
  endif()
  set(out_${name} "${out}" PARENT_SCOPE)
endfunction()

# edge (Vulkan): off after the fault, back at the next remake
if(NOT RENDERER STREQUAL "opengl")
  run(edge edge_retry.txt FZGX_FORCE_EDGE_FAIL=1 --edge-smoothing msaa4 --scale 2 --perf)
  string(FIND "${out_edge}" "render: edge smoothing (4 samples) is off: its EFB could not be made" fell)
  string(FIND "${out_edge}" "menu: open" opened)
  string(FIND "${out_edge}" "render: edge smoothing: MSAA 4x" back)
  # (and the multisampled EFB was really used: its resolves, "[perf] EFB resolves N", happen only with edge smoothing)
  if(fell EQUAL -1 OR opened EQUAL -1 OR back LESS opened OR NOT out_edge MATCHES "\\[perf\\] EFB resolves [1-9]")
    message(FATAL_ERROR "edge smoothing did not come back after its fallback when the EFB was made again:\n${out_edge}")
  endif()
  # (the menu's 3x shows in the pictures: 1920 pixels wide)
  file(READ "${OUT}/edge/dump/frame_000350.png" header OFFSET 16 LIMIT 4 HEX)
  math(EXPR w "0x${header}")
  if(NOT w EQUAL 1920)
    message(FATAL_ERROR "the internal resolution of the menu did not apply (last picture ${w} pixels wide)")
  endif()
endif()

# post: SMAA unavailable (unsmoothed), FXAA after it smooths
run(post post.txt FZGX_FORCE_SMAA_FAIL=1 --post-smoothing smaa)
if(skipped)
  return()
endif()
run(off off.txt FZGX_FORCE_SMAA_FAIL=0)
if(NOT out_post MATCHES "SMAA is not available \\(its textures could not be made\\)")
  message(FATAL_ERROR "the failure of SMAA's textures was not reported:\n${out_post}")
endif()
set(differ 0)
foreach(f 100 150 250 300 350)
  file(SHA256 "${OUT}/post/dump/frame_000${f}.png" a)
  file(SHA256 "${OUT}/off/dump/frame_000${f}.png" b)
  if(f LESS 200 AND NOT a STREQUAL b)
    message(FATAL_ERROR "frame ${f}: SMAA could not run, but the picture differs from the one without smoothing")
  endif()
  if(f GREATER 200 AND NOT a STREQUAL b)
    math(EXPR differ "${differ} + 1")
  endif()
endforeach()
if(differ EQUAL 0)
  message(FATAL_ERROR "FXAA chosen after SMAA failed did not smooth any picture (all equal to those without smoothing):"
                      "\n${out_post}")
endif()
if(NOT out_post MATCHES "post-process smoothing in use: off"
   OR NOT out_post MATCHES "post-process smoothing in use: fxaa")
  message(FATAL_ERROR "the post run's \"!expect-post\" lines did not print what runs (off, then fxaa):\n${out_post}")
endif()

# expect: "!expect-post=smaa" fails while SMAA cannot run (it checks what runs, not the mode set)
file(MAKE_DIRECTORY "${OUT}/expect")
execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_FORCE_SMAA_FAIL=1
                        "${EXE}" --data "$ENV{FZGX_DATA}" --save "${OUT}/expect/save" --headless --virtual-time
                        --frames 400 --null-audio --input "${OUT}/expect.txt" --post-smoothing smaa ${renderer}
                RESULT_VARIABLE rc OUTPUT_VARIABLE out_expect ERROR_VARIABLE out_expect)
file(WRITE "${OUT}/expect.log" "${out_expect}")
if(NOT rc EQUAL 1 OR NOT out_expect MATCHES "script: end"
   OR NOT out_expect MATCHES "expect-post=smaa failed: the renderer runs off")
  message(FATAL_ERROR "\"!expect-post=smaa\" did not fail while SMAA could not run (exit ${rc}):\n${out_expect}")
endif()
message("aa fallbacks: edge smoothing back after its fallback, SMAA unavailable, FXAA after it: ${differ} of 3 "
        "pictures smoothed; \"!expect-post=smaa\" failed as it must while SMAA could not run")
