# Renderer (GX API -> Vulkan and OpenGL)

The game calls the GX API declared in `include/dolphin/gx.h`; `src/render` implements it natively.
There is no GameCube GPU model: API calls update a C++ state structure, draws are decoded into GPU
vertex buffers and drawn by a backend: Vulkan 1.3 or OpenGL 4.1, behind the same interface.

## Status

The renderer is complete and tested, with both backends ("Integration with the program" below).

| part | state |
|---|---|
| GX API (`gx/*.cpp`) | done: every function of `gx.h` (163 names, all 72 GX functions the game calls) |
| texture decoders (`gx/texdecode.*`) | done: all GX formats incl. CMPR, CI4/8/14 with IA8/565/5A3 palettes, copy and Z formats; `test_texdecode` |
| texture encoder (`gx/texencode.*`, 0.6.0) | done: every copy format, for copies read back ("Copies read by the CPU") |
| Vulkan backend (`vulkan/*.cpp`) | done: volk + VMA, EFB at a configurable scale, swapchain, letterboxed present, headless mode, validation clean |
| OpenGL 4.1 backend (`gl/*`) | done (2026-10-28): the whole `Backend` incl. UI overlay, frame interpolation, context loss; scenes byte-identical to Vulkan, scenarios compared frame by frame; see "OpenGL backend" |
| shaders (`shaders/*`) | done: transform + lighting (8 lights, spot / specular / distance attenuation), all texgen types, 16-stage TEV on integers, 4 indirect stages, alpha test, z textures, fog (all functions + range adjustment) |
| headless scene tests (`tests/render/test_gx_scene.cpp`) | 67 checks over 22 scenes, pass (skipped with exit 77 without a Vulkan 1.3 GPU) |
| tplview (`tools/tplview.cpp`) | done: all 1194 TPL files of the disc (1018 `.tpl`, 176 AV-LZ `.tpl.lz`, plain and AV variants) -> 12329 PNGs, all decoded ("ok" in index.csv) |
| gxdemo (`tools/gxdemo.cpp`) | done: windowed lit, fogged, rotating cube (swapchain, resize, vsync, `--dump`) |
| GX-region names | done: `tools/decomp/names/dol_gx.csv` (with `dol_sdk.csv` every function of the GX library in main.dol is named) |

Verification commands (Git Bash, after the build of docs/BUILDING.md):

```
build/windows-clang/tests/render/test_texdecode.exe
FZGX_VK_VALIDATE=1 build/windows-clang/tests/render/test_gx_scene.exe     # FZGX_TEST_DUMP=<dir> writes every frame as PNG
build/windows-clang/src/render/fzgx-tplview.exe <data>/files <out folder>
build/windows-clang/src/render/fzgx-gxdemo.exe --frames 300 --dump cube.png
```

## Layout

```
include/dolphin/gx.h       the API contract (byte order rules at its top)
src/render/render.h        host interface (init/shutdown/present/readback/scale/stats), namespace fzgx::render
src/render/render.cpp      backend lifetime, present, statistics
src/render/backend.h       backend interface used by the GX front end (the Vulkan and the OpenGL backend)
src/render/gx/             GX API implementation
  gx_internal.h              front-end state, contents of the opaque GXTexObj / GXTlutObj / GXLightObj
  gx_state.cpp               init, sync/FIFO bookkeeping, transform, lighting, texgen, TEV, indirect, PE, copies, peeks, debug shapes
  gx_vertex.cpp              vertex descriptions, immediate mode, display lists, vertex decoding, batching
  gx_texture.cpp             texture / TLUT objects, texture cache, EFB-copy textures
  texdecode.*                GX texel formats -> RGBA8 (no GPU dependency, used by tools too)
  texencode.*                RGBA8 -> the GX texel formats of EFB copies (0.6.0: copies read back into memory)
  uniforms.h                 GpuVertex, VertexUniforms, PixelUniforms (std140, shared with the shaders)
  interp.*                   frame interpolation: pictures recorded and replayed with interpolated camera / object transforms (docs/FRAMERATE.md)
src/render/vulkan/         Vulkan 1.3 backend (vk_device.cpp: device, frames, swapchain, readback; vk_draw.cpp: draws, clears, copies; vk_pipelines.cpp/.h + pipeline_keys.inc: the GX draw pipelines and their worker thread, "Pipelines" below; vk_interp.cpp: the second EFB of the frame interpolation; vk_msaa.cpp: edge smoothing, "Anti-aliasing" below; vk_present.cpp: the window's picture and its passes, "The window's picture (0.4.0)"; vk_shadowpass.cpp: the shadow quality's pass, "Shadow pass")
src/render/shaders/        gx.vert (XF + lighting), gx.frag (TEV uber shader; -DZTEX and -DDUAL_SRC variants), copy.vert/frag (EFB copies; 0.4.0: console colours), clear.frag, present.frag (0.4.0: the window's picture)
src/render/gl/             OpenGL 4.1 core backend and its own GLSL 410 shaders (gl/shaders): "OpenGL backend" below
src/render/efb_resolve.h   edge smoothing: the part of the multisampled EFB resolved (vulkan/vk_msaa.cpp, gl/gl_msaa.cpp; "Anti-aliasing")
src/render/png.cpp         PNG writer (tools, tests, screenshots)
src/render/tools/          fzgx-tplview, fzgx-gxdemo
tests/render/              test_texdecode, test_texencode, test_gx_scene, test_interp, test_ui_overlay,
                           test_pipeline_list
tools/render/              vk_guard.py (no-regression check for Vulkan), pipeline_keys.py (records pipeline_keys.inc)
```

## How it works

- **State.** A GX setter that changes drawing state flushes the pending batch, then writes the uniform
  blocks directly (`VertexUniforms` for the transform unit, `PixelUniforms` for TEV / PE) and bumps
  their version; the backend re-uploads a block only when its version changed. A setter that stores
  the value already there does nothing (`vu_write` / `pu_write` / `raster_set` in gx_internal.h: the
  game sets most state again for every model and material). Vertex formats, arrays and the current
  matrix (`GXSetVtxDesc`, `GXSetVtxAttrFmt`, `GXSetArray`, `GXSetCurrentMtx`) only matter while
  vertices are decoded, so they never end a batch. Fixed-function state that becomes
  Vulkan pipeline state is a small `RasterState` (topology, cull, blend, logic op, masks, z mode,
  alpha-test / z-texture shader variant); Vulkan makes its pipelines before the game needs them ("Pipelines").
- **Vertices.** Immediate mode (`GXPosition3f32` ...) appends values in host order to a byte
  stream; `GXEnd` decodes that stream with the same decoder that parses display-list draw
  commands, so both paths are identical. Indexed attributes read the `GXSetArray` arrays (host
  order). Decoded vertices go into a batch (`GpuVertex`, primitives converted to lists) that is
  drawn at the next state change, copy or present. The decoder is compiled per vertex format
  (`Plan`: one routine per attribute, instantiated per type / count / direct-or-indexed, fixed
  offsets in the vertex record); batches grow without initialising memory (`PodBuffer`).
- **Display lists.** `GXBeginDisplayList` records draw commands in the host-order command format;
  state calls made while recording apply immediately (the game records geometry only, AV model
  drawing in main.dol 0x800783B0 sets up the material first). `GXCallDisplayList` parses draw
  commands and XF loads (direct and indexed: matrices / lights loaded from the GX arrays, as
  model data does); CP and BP register loads are skipped (register state is not modelled, the
  game sets state through the API) and unknown opcodes are counted in `Stats::unknown_dl_commands`.
- **Textures.** Decoded from game memory to RGBA8 on first use and cached by image pointer +
  format + size + levels + palette hash; the image bytes are re-hashed at most once per frame, so
  textures the game rewrites in place are picked up. Textures and copies unused for 600 frames
  are freed.
- **EFB.** An RGBA8 colour + D32F depth target at `scale_x` x `scale_y` times 640x528. `Config::internal_scale` (0 =
  from the window height) and `set_internal_scale()` choose `scale_y`; `scale_x` equals it unless the ultrawide option
  asks for pictures wider than 16:9 (`Config::wide_aspect`, `set_wide_aspect()`; backend.h `efb_scale_x`:
  docs/WIDESCREEN.md "Renderer"). All GX coordinates stay native and are scaled per axis in the backend (viewport,
  scissor, clears, copy rectangles and the sizes of their textures, peeks, the shaders' EFB-scale uniform). A size
  change re-makes the EFB at once between frames, else right after the next display copy.
- **EFB copies.** `GXCopyTex(dest)` converts on the GPU into a texture keyed by `dest` (format
  conversion incl. intensity, Z formats, 2x2 box for mipmap copies); a later `GXInitTexObj` on the
  same address samples it while the memory there is unchanged since the copy (hash). Nothing is
  written to `dest`, except for a copy the game reads back with `GXPortCopyToMemory` (0.6.0: the race captures of the
  staff roll; "Copies read by the CPU" below), which is then written there and forgotten. A copy repeated to the same
  `dest` with the same size overwrites the texture of the last one (the game repeats some copies every frame;
  `Stats::efb_copy_images` counts the GPU images made). `GXCopyDisp(xfb)` makes the display image for the pointer
  `xfb` (gamma, y-scale, 7-tap vertical filter (only with `--deflicker`: "Display copies: the deflicker filter"),
  clamp) and stamps it with the current display aspect (`EfbCopy::aspect`); `present(black)` (called by the VI layer
  at retrace) shows the newest one at its aspect with black bars (4:3, 16:9 in the game's wide screen mode, wider with
  the ultrawide option, see "Display aspect"; stretched to the window with `Config::stretch`), or black.
- **Peeks.** `GXPeekZ` / `GXPeekARGB` read EFB pixels back (counted in `Stats::peeks`). The game
  reads lists of points after drawing (background.c `bg_peek_read_all`, the lens flares: dozens of
  peeks per frame), so the first peek after a draw or clear copies the whole colour and depth buffers
  into CPU-mappable video memory in one GPU round trip and later peeks read that copy (the values are
  those of a single-pixel readback; one round trip per pixel cost up to 30 ms per frame).
- **Sync.** `GXSetDrawSync` / `GXDrawDone` / the token and finish callbacks complete immediately
  (the GPU work is ordered by the backend). Callbacks run inside the GX call unless the OS layer
  installs `set_interrupt_dispatcher` to run them at the next safe point.

## Display aspect

OPTIONS > Screen Mode > Wide Screen makes the game render an anamorphic 16:9 picture: the same 640-pixel
frame with a 16:9 projection and a 16:9 2D layout (prog.c: `prog_get_aspect()` 16/9, HUD and menus use
their wide positions); on the console a 16:9 TV stretches it. The console's video hardware has no
aspect setting, so the game tells the platform layer through a port extension of the VI API:
`VISetDisplayAspect(prog_get_aspect())` wherever the screen mode changes (prog.c `init_system`, which
every mode change goes through - options menu, game data load, the wide flag kept across a reset - and
relocation.c `prog_reset_prompt`). The VI layer keeps the value (`vi::display_aspect()`, 4:3 until set) and
hands it to `render::set_display_aspect()` at once; every display copy keeps the aspect current when it was
made and is presented at it (`render::last_frame_aspect()` returns the shown copy's), so a picture never
shows at the aspect of the next scene.

- **Window.** The display copy is scaled to the largest rectangle of the display aspect that fits the
  window (black bars left/right or top/bottom). The window keeps the size the player gave it (a 4:3
  window shows the 16:9 picture with bars above and below, a 16:9 window or fullscreen on a 16:9 screen
  is filled). `Config::stretch` still fills the window in both modes.
- **Frame dumps** (`ProjectZero --dump`) show the picture as the screen shows it: 4:3 frames are the display
  copy unchanged (1280x896 at the default `--scale 2`, as before), 16:9 frames are the display copy
  widened by 4/3 (1707x896; linear filter in fixed point, so dumps stay byte-identical between runs).
  `render::read_last_frame_rgba()` itself still returns the unscaled display copy.
- **16:9: stretch, not a wider EFB.** In the game's own 16:9 mode the EFB keeps square scales (the same
  pictures, copies and dumps as always); the stretch is filtered (`Config::linear_scaling`); at the
  default scale 2 the 1280 EFB columns become at most 1920 window columns on a 1080p screen. Only the
  ultrawide option (wider than 16:9) gives the EFB more columns (`scale_x > scale_y`, above), where a
  stretch alone would make each EFB column up to 2.7 screen columns wide. Frame dumps then resize the
  copy to the screen's shape (`w x aspect / (4/3) x scale_y / scale_x`, diag_util.h `fit_to_aspect`).
- The game's other screen modes (not offered by the options menu): 16:9 letterbox (mode 2, a 640x336
  picture: also presented at 16:9) and 4:3 without overscan margins (mode 3: 4:3).
- Test: ctest `scenario_wide_screen` (`tests/scenarios/wide_screen.txt`: wide screen on, saved, then a
  Grand Prix race to its results; checks that the last frame is 1707x896).
- Wider screens (21:9, 32:9, any aspect): docs/WIDESCREEN.md. The game widens its race scenes itself on top of its
  16:9 mode and sets the presentation aspect every frame (`VISetDisplayAspect(16/9 x k)`, menus stay 16:9); the
  renderer renders them into a wider EFB (`scale_x`) and presents each copy at its aspect. Test: ctest
  `render_gx_scene_wide` (every render scene with 3 EFB columns per native column).

## Display copies: the deflicker filter

The game sets the console's interlaced TV mode with its deflicker filter (`GXNtsc480IntDf`; avsystem.c / prog.c, and
avsystem.c `av_set_deflicker` switches to the unfiltered `{0, 0, 21, 22, 21, 0, 0}` and back). Its vertical copy filter
`{8, 8, 10, 12, 10, 8, 8}` makes every line of a display copy 1/4 of the line above, 1/2 of the line itself and 1/4 of
the line below. On an interlaced TV, which shows every second line in each field, this hides the flicker of thin
horizontal edges. The renderer applies the filter in native lines (copy.frag samples `s` internal rows above and
below, `s` = internal rows per native row), so whatever the internal resolution, every picture is blurred vertically
as much as a 480-line TV picture: the "1080i instead of 1080p" look reported in testing (0.3.0).

- **Measured**: a test build switched the filter (F5), the scaling into the window (F6: sharp / smooth)
  and the internal resolution (F7: auto, 2x .. 6x) live during a race, in a 21:9 window 1080 lines high (auto scale 3,
  an EFB of 3840x1344 with the ultrawide option). Only the filter removed the blur; the other two changed little.
- **Choice** (0.3.0): the program always leaves the filter out, with no option in the launcher or the
  in-game menu. `GXCopyDisp` then puts all of the filter's weight on the line itself (the lines above and below get
  none, the sum stays, so a filter that changes the brightness keeps doing so: with the game's filters, whose weights
  add up to 64, the copy is unfiltered). Dolphin offers the same as its "Disable Copy Filter" enhancement.
- **The console look** for development: `ProjectZero --deflicker` (render.h `set_copy_filter(true)`, the renderer's
  own default: render tests and tools that drive the renderer directly keep the console filter). vk_guard runs with
  `--exe-args="--deflicker"` compare with references recorded before 0.3.0.
- Texture copies (`GXCopyTex`) never had the filter.

## Copies read by the CPU (0.6.0)

On the console `GXCopyTex` writes the copy's texels into main memory. Natively a copy stays on the GPU ("EFB copies"
above), which is all a copy needs that only the GPU samples - every copy of the game but one. The exception are the
race captures: after a Grand Prix race (and in the winner's interview) the game copies the picture before the HUD as
`GX_TF_I8` at half size (320 x 224, 71680 bytes; screen_effect.c `screfc_copy_image`), and the next frame
`game_event_capture_store` (game.c) sends that memory to ARAM by DMA; after a Master-class win the staff roll shows the
six photos from there (movie.c). So the port extension `GXPortCopyToMemory(dest, size)` (gx.h) reads such a copy back,
called by the game right where the console's DMA reads the memory - once per capture (5 a cup, 1 in the interview),
not at each of the 150-300 copies of the capture's countdown, of which only the last one counts.

What it does (gx_state.cpp `GXPortCopyToMemory`, gx_texture.cpp `copy_to_memory`):

1. The pending batch of draws goes to the backend, and the time of steps 2-8 counts as the `--perf` stage "readback".
2. The copy kept at `dest` is looked up. None, or memory the game wrote after the copy (its hash changed; the port
   cannot tell which bytes were written, so the memory stays as it is and the copy is dropped as the texture cache
   drops it - on the console the bytes the game did not write would hold the copy's texels, but the game never writes
   a capture buffer between its copy and the store): `GX_FALSE`, nothing is written.
3. `Backend::read_texture_rgba` reads the copy's texture back, only the columns step 5 uses (`texture_size` gives the
   texture's size first): Vulkan `readback()` (a copy into a host buffer and a wait for the GPU; stall label "GPU
   readback (a picture read by the CPU)"), OpenGL the backend's context made current (`Scope`), `flush_batch`, then
   `read_texture` (glReadPixels of the part from a framebuffer object; rows top-down as Vulkan; the same on the plain
   4.1 path; stall label "GL readback ..."). A lost device or context, or any failure: a warning on standard error
   ("render: warning: an EFB copy (...) could not be read back ..."), `GX_FALSE`, memory and copy as they were.
4. The texture (internal resolution, RGBA8 holding what the copy's format decodes to: `copy.frag`) is reduced to the
   copy's native size by an area average: each native texel is the mean of the internal pixels it covers - the
   console's 2x2 box of native pixels, supersampled. The console's copy is native size, and so is everything that reads
   these bytes (the ARAM slot, the movie's 320 x 224 picture); Dolphin also encodes copies to memory at native size.
5. **Ultrawide** (docs/WIDESCREEN.md): the copy keeps the display aspect of the picture it was copied from (render.h
   `set_display_aspect` at `GXCopyTex`). Above 16:9 the picture is the 16:9 frame widened by `k = aspect / (16/9)` with
   the same vertical field of view, so the console's 16:9 view is native columns `320 + (x - 320) / k`: only those are
   averaged (21:9: the middle 487.6 of 640 columns; 32:9: the middle half). The capture then shows what a console in
   16:9 would have captured, not the whole wide picture squeezed. Pictures up to 16:9 (4:3, the game's 16:9, the
   interview, menus) are taken whole.
6. `tex::encode` (gx/texencode.*) writes the texels in the copy's format and tile layout, the reverse of `tex::decode`:
   each channel rounded to the format's nearest level; RGB5A3 opaque from alpha 0xE0 on, the console encoder's rule,
   applied to the encoder's input. That input is `copy.frag`'s GPU-side texture, which follows the same rule since 0.8.1
   ("Copies to RGB5A3" below; before, it was opaque only at alpha 255). The game reads back only I8 (its RGB5A3 copies,
   the pilots' faces and the screen effects' images, stay on the GPU). At most `size` bytes are written at `dest`.
7. The copy is forgotten: its texture is destroyed (through `interp::defer_destroy` while frame interpolation records
   pictures that may draw it) and its entry erased. From then on the memory is the copy: a texture object on `dest`
   decodes those bytes, and a later buffer the game allocates at the same address can never be given this GPU copy by
   mistake. The next copy to `dest` makes a new texture (`Stats::efb_copy_images` counts one more).
8. One line on standard output (the session log): `render: EFB copy read back to memory: 320x224 I8 from 960x672, the
   whole picture, picture 11423, 2.4 ms` (or `..., the middle 1/1.31 (the 16:9 view of a picture shown at 2.33:1),
   ...`); "picture" is the renderer's count of display copies, the time is the whole read-back. `Stats::copy_readbacks`
   counts them; the statistics line the program prints (`[frame N]`, compared by vk_guard) is unchanged.

Development: `FZGX_CAPTURE_DUMP=<folder>` writes every read-back as `copy_readback_<n>.png` (n from 001 in the
session; the folder is made when it is not there): what the memory now holds, decoded at native size, opaque;
written after the "readback" stage (`write_copy_readback_dump`), so `--perf` counts only the read-back in a dump run
too. Nothing else on screen, in the sound or in the game state changes: no game logic reads the bytes, so the game
state stays the original's (the standard comparison races never reach a capture's store; a race that does was
compared with the original's with a development tool that is not published).

The bytes differ slightly from a console capture: the port's EFB holds 8 bits a channel (the console's RGBA6 has 6;
with the console colours option `copy.frag` reduces them as the console does), and the averaging rounds.

**Cost** (on the test PC; the whole `GXPortCopyToMemory`: the wait for the GPU, the reduction and the
encoding). "Bench": `test_gx_scene --copy-to-memory-bench`, headless, a draw after the copy, median of 5 read-backs in
a run, the median of 3 runs. "In a race": `capture_store.txt` headless in virtual time with
`--perf --perf-csv` (16:9 = the game's own Wide Screen mode at `--scale 3`; 32:9 = `--aspect 32:9 --scale 6`), the
session log line's time and, in brackets, the time of the store's frame; the median of 3 runs:

| internal resolution | copy texture | bench Vulkan | bench OpenGL | in a race Vulkan | in a race OpenGL |
|---|---|---|---|---|---|
| 3, 16:9 | 960 x 672 (2.6 MB) | 2.4 ms | 2.8 ms | 2.4 ms (5.3 ms) | 2.4 ms (6.0 ms) |
| 6, 32:9 (the widest ultrawide; half read) | 5120 x 1344 (27.5 MB) | 8.2 ms | 13.2 ms | 9.6 ms (13.8 ms) | 33.2 ms (38.0 ms) |

Once per capture, on the game thread, in the frame after the capture was taken, far below the stall catcher's 150 ms.
The read-back first waits for all the GPU work queued before it: the frame's work so far, and when the GPU is the
bottleneck, the frames still in the driver's queue. The bench queues almost nothing. In a race at scale 6, 32:9
OpenGL is GPU-bound (a race frame takes 15-17 ms there, most of it the present waiting for the GPU), so its read-back
waits about 20 ms for the queue on top of the bench's 13 ms, and the store's frame takes 38 ms: at 60 Hz one or two
retraces are missed, once after each race finish (Vulkan at the same setting: 13.8 ms, within a frame). The plan
allowed a GPU step halving the copy texture before the read (as the shadow pass makes its detail levels) if the worst
case took more than a frame (16 ms). That is so only for this OpenGL case, and there the halving would shorten only
the transfer and the averaging (the bench's part), not the wait for the queued frames, so it was not made. An
asynchronous read (a pixel buffer and a fence at the copy, read at the store) could hide the wait, but the renderer
cannot tell which of the 150-300 copies of a capture's countdown is the last: it would read back every one of them,
or the game would have to announce the capture beforehand. Not done: a short hitch
once per race end, only at OpenGL's most demanding setting, against extra GPU work every countdown frame or a second
game-code change; it can be added if it is ever wanted. The first version read the whole texture and averaged all its columns
with floats: 14 ms (Vulkan) and 18 ms (OpenGL) at scale 6, 32:9 in the bench, about 4 ms of it the averaging; reading
only the columns the crop uses and summing whole rows as integers brought it to the numbers above. At scale 3 most of
the time is the GPU round trip itself (the frame's work so far is finished first).

Tests: `render_texencode` (every copy format: encode then decode gives the texels back, also at odd sizes; the tiled
places; rounding; the RGB5A3 rule; I8 at 320 x 224 = 71680 bytes) and `render_gx_scene_copy_to_memory` (+ `_wide`,
`_gl`, `_gl_wide`, `_gl_plain41`; `test_gx_scene --copy-to-memory`, scene_copy_to_memory.cpp, run only with that
switch so the default scenes' pictures and summary stay as vk_guard has them): the capture's frame copied and read back
at 4:3, 16:9, 21:9 and 32:9 (every texel checked against the frame: the edge bars cut above 16:9, the middle column at
x = 160, the rows not upside down), a second read-back / no copy / nullptr / memory written after the copy answer
`GX_FALSE` without writing, the buffer afterwards decoded from memory, a copy repeated to the same address, an RGB565
copy written up to the size given, and a read-back while frame interpolation records a picture that samples the copy.

## Copies to RGB5A3 (0.8.1)

A copy to `GX_TF_RGB5A3` (the pilots' faces of face.c, 64 x 64 box-filtered from 128 x 128 EFB pixels every race frame;
the screen effects' images, screen_effect.c `screfc_copy_image` (main_rel 0x76448) with the format of
`s_screfc_formats[6]` for effect kinds 1-15, 17-27, 29, 34 and 35: among them Sand Ocean's heat haze, effect 29 of
bg_san.c, the top 640 x 300 of every frame on Sand Ocean, and the Casino Palace dice, effect 35 of bg_cas.c, a 640 x 480
copy shown on the dice; the machine views of the selection screens, car.c `car_view_init` with `g_sel_half_size_views`, which
the game only ever clears) keeps a texel in one of two forms: opaque with 5-bit colour (top bit set; it samples as alpha
255), or 4-bit colour with a 3-bit alpha. The console's rule (followed since 0.8.1): the opaque form when the 3-bit
alpha would be 7, i.e. an EFB alpha of 0xE0..0xFF (Dolphin's encoder: `alpha > 0.878`, 224 / 255); below, 4-bit colour
and the 3-bit alpha. `copy.frag` (both backends) makes the copy's GPU texture so, from the copy's alpha rounded to 8
bits (after the 2x2 box of a mipmap copy). Before 0.8.1 only alpha 255 was opaque: an alpha of 0xE0..0xEC came out
translucent (219), 0xED..0xFE opaque but with 4-bit colour. In the game this changes the faces on the rims of their
round pictures (the 2x2 box of the copy averages the face with the cleared corner: about 150-260 texels a frame, at most
12 levels of one colour channel), Sand Ocean's heat haze at the top of the screen (up to about 3600 pixels a frame, at
most 12 levels: Surface Slide, practice, measured against a build without the rule) and the Casino Palace dice (20-53
pixels in the pictures that show them, at most 13 levels); every other picture of vk_guard stays the same (0.8.1). The
colour and the 3-bit alpha are still rounded to the nearest level, where the console's encoder takes the top bits
(Dolphin: `floor`): at most one level apart, kept so (every copy format rounds alike). The read-back path
(`tex::encode`) had the console's threshold already. Test: `render_gx_scene_alpha_rules` (+ `_gl`, `_gl_plain41`;
tests/render/scene_alpha_rules.cpp).

## Anti-aliasing

(0.3.0.) Two settings that work together (docs/SETTINGS.md "Anti-aliasing"; both Off by default, both live: render.h
`set_edge_smoothing`, `set_post_smoothing`): edge smoothing renders the EFB with several samples per pixel, post-process
smoothing filters every display copy. Frame dumps, problem reports and readbacks show both; the frame-rate counter's
details line names what runs ("3x · MSAA 4x · Vulkan"). On Vulkan at scale 2 a headless race's frame time follows the
graphics card's clock, which goes up under the heavier modes, so lighter modes can show longer frames than heavier ones:
only the GPU time is a cost there ("Cost" in both parts below).

### Edge smoothing (MSAA, supersampling)

**What.** MSAA 2x / 4x / 8x: the EFB has 2, 4 or 8 samples per pixel, the rasteriser decides per sample which samples a
triangle, line or point covers, and the pixel shader runs once per pixel; the edges of shapes come out smoothed.
Supersampling 2x / 4x / 8x: the same EFB with *sample shading* (Vulkan `sampleShadingEnable` with `minSampleShading`
1, which needs the device feature `sampleRateShading`, else it is MSAA; OpenGL `GL_SAMPLE_SHADING` with
`glMinSampleShading(1)`, core since 4.0): the pixel shader runs for every sample, so that also the edges an alpha test
cuts out of a texture with see-through parts (fences, grids, plants) are smoothed, at a higher cost. The shader's
`gl_FragCoord` is then the sample's position (the fog's range adjustment reads its x: the same within a pixel).

**The EFB.** With more than one sample, draws and clears write multisampled images: Vulkan `efb_ms_color_` (RGBA8) and
`efb_ms_depth_` (D32F) (`vulkan/vk_msaa.cpp`), OpenGL two multisampled renderbuffers attached to the EFB's framebuffer
objects in place of its textures (`gl/gl_msaa.cpp`). The single-sample EFB images stay, and everything that reads the
EFB reads them: they receive the *resolve* of the multisampled ones. Like the console's EFB the multisampled images keep
their contents across frames and copies (load and store, never an undefined layout after their first clear). Clears
(`clear_efb`) write every sample: Vulkan's clear pipelines are made for the EFB's sample count, `glClear` clears all
samples. The frame interpolation's replay target (`set_replay_target`, docs/FRAMERATE.md) is a second EFB of the same
kind: its multisampled images are swapped with the game's.

**Resolve points.** Before every read of the EFB, of the part read: texture copies (`GXCopyTex`, also the Z formats and
the 2x2 box of mipmap copies) and display copies (`GXCopyDisp`) resolve their source rectangle plus one native pixel
and one EFB pixel around it (the vertical filter's lines above and below, the box, bilinear filtering;
`efb_resolve.h copy_source_rect`); peeks (`GXPeekZ` / `GXPeekARGB`: the snapshot of the whole EFB, `snapshot_efb`) and
`read_efb_rgba` resolve all of it. Only once per change: `efb_resolve.h ResolvedArea` keeps the rectangle resolved
since the last draw or clear, and a read inside it resolves nothing (two copies of the same picture, peeks after a
copy). Depth is resolved only for its readers (copies of a Z format, peeks), with a `ResolvedArea` of its own: the
game's copies are nearly all of colour, and the depth samples were the larger half of a resolve's work (1.0.1: at 2x
with 4 samples on a MacBook Neo, Vulkan, a Grand Prix's frame takes 14.6 ms instead of 17.1; OpenGL there shows no
measurable change). `--perf` prints the count ("[perf] EFB resolves N"; `Timing::efb_resolves`): about 1.7 per frame
in a race (the display copy and the game's texture copies).
- *Colour*: the average of the samples. Vulkan: an empty dynamic-rendering pass over the rectangle that loads the
  multisampled images and resolves them at its end (`VK_RESOLVE_MODE_AVERAGE_BIT` into `efb_color_`); OpenGL:
  `glBlitFramebuffer` of the rectangle from the multisampled framebuffer to one with the EFB's textures.
- *Depth*: one sample, not a mix. Vulkan resolves sample 0 (`VK_RESOLVE_MODE_SAMPLE_ZERO_BIT`, the depth resolve every
  device offers): a depth that a surface covering the pixel really has there. An average would be a depth of nothing
  at the edge between a near machine and the far background - a depth copy or `GXPeekZ` would see something in
  between. OpenGL blits the depth with `GL_NEAREST`, and the OpenGL specification leaves it to the driver which of the
  pixel's samples it takes. On a flat area both equal the value without edge smoothing (render test below); on a
  slanted one sample 0 is up to half a pixel away from the pixel's centre.

**Pipelines (Vulkan).** The sample count and the sample shading are pipeline state, so every *sample mode* (one
sample; MSAA 2x / 4x / 8x; supersampling 2x / 4x / 8x: `vk_pipelines.h kSampleModes`, `sample_mode()`) has its own
table of pipelines, made when the mode is first used ("Pipelines" above: a pipeline is its key and the sample mode in
use). The key lists hold keys without the sample mode, since every mode needs the same keys: `kPipelineKeyLayout`
stays 1, `pipeline_keys.inc` and the learned lists stay valid. The worker makes the lists' keys for the sample mode the
EFB starts with, and for a new mode as soon as it is set ("pipelines: 24 pre-built in 3.3 ms on a worker thread for
MSAA 4x (...)"): `set_edge_smoothing` calls `Backend::prepare_samples`, which has the worker start on the mode the
next EFB will get (the GPU's limits as in `set_samples`) unless it made or is making its keys, also when the EFB itself
is made again only after the next display copy (the in-game menu pauses the game in the middle of a frame); a pass
stops early when another mode is asked for first. A pipeline the game needs before the worker came to it is made on the
game thread as always. Supersampling pipelines that the driver's shader cache does not have yet took about 40 ms each
here (900-1000 ms for a mode's 24 on the worker; the MSAA ones a few milliseconds for all 24), so the in-game menu,
where players switch, waits before the game goes on until the worker has the mode's keys (render.h
`pipelines_pending` / `wait_pipelines_ready`, game_menu.cpp `wait_for_graphics`: at most 2 s, "Preparing graphics..."
over the menu after 150 ms; the post-process smoothing's pipelines too, below): app_ingame_menu's switch to
supersampling 4x and SMAA leaves the game thread no pipeline to make ("[perf] pipelines created 0" with
`FZGX_PIPELINES=wait`; 6 before the menu waited). `!edge-smoothing` during a race (development) does not wait.

**A switch** (`set_edge_smoothing`, live from the in-game menu; development: the input-script command
`!edge-smoothing=MODE`, src/app/main.cpp) makes the EFB again like a change of the internal resolution, contents lost:
at once between two frames, else right after the next display copy (render.cpp `apply_efb_size`). Backend::set_samples
only records the request; the following `set_scale` makes the EFB with it, once for a change of both. render.cpp gives
the request again at every remake of the EFB, also one for another internal resolution or window size only, and logs
what runs when that changes ("render: edge smoothing: MSAA 4x" / "supersampling 4x" / "off").

**Limits.** The sample count is clamped to what the GPU offers (Vulkan: `framebufferColorSampleCounts` and
`framebufferDepthSampleCounts` and the two formats' sample counts; OpenGL: `GL_MAX_SAMPLES`, halved until the driver
accepts the framebuffer); the log says so, and `render::edge_samples()` / `edge_sample_shading()` (the frame-rate
counter) tell what runs. MSAA smooths the edges of shapes only; supersampling also textures' alpha-tested edges;
neither smooths the inside of a texture or the shading (the post-process smoothing does). The 2D HUD is drawn into
the same EFB and gets smoothed edges too. With more than one sample Vulkan draws wide lines as rectangles with their
own coverage, so line ends can differ by a pixel from the single-sample picture. The console's own anti-aliased EFB
mode (the sample pattern of `GXSetCopyFilter`) stays unused. When the multisampled EFB cannot be made (video memory),
edge smoothing goes off with a log line ("render: edge smoothing (N samples) is off: its EFB could not be made") and
is tried again at the next remake of the EFB (another size: the request is given again, "A switch" above), which may
fit; the setting keeps the mode chosen, the frame-rate counter shows what runs. Development:
`FZGX_FORCE_EDGE_FAIL=N` (Vulkan) makes the next N multisampled EFBs fail so (ctest app_aa_fallbacks).

**OpenGL: a few edge pixels vary.** Two identical OpenGL runs with edge smoothing can give pictures that differ a little
in a few pixels: in edge_race.txt's pictures (1280x896) with MSAA 4x up to 44 pixels by one level (of 255; the plain 4.1
path up to 18 pixels), with supersampling 4x up to 655 pixels by up to 3 levels (2026-11-09 and -10, more than 40 pairs
of runs in all; FXAA or SMAA on top spread such a
difference over a few neighbours). Vulkan, and OpenGL without edge smoothing, give the same pictures every time. The
cause is the GPU's multisampled *blending* under OpenGL (seen on the test PC's graphics card): where an alpha-blended
triangle covers only some samples of a pixel (its edges; with supersampling every fragment covers one sample), the
blended result of those samples varies by a level with the GPU's timing - between draws and within one draw. Found by
elimination (2026-11-09, edge_race.txt run in pairs; the name entry screen already differs): the pictures are identical
when the blended draws do not blend (or blend with ONE / ZERO) or are rasterised without multisampling, and nearly so
when every draw is followed by `glFinish` (a full race still differs in a few pixels: the part within a draw); they
still differ with `glFinish` around every resolve, clear and copy, with the whole EFB resolved at every read, with
clears drawn as Vulkan does, with other depth formats or depth test off, with multisampled textures in place of
renderbuffers, with fp16 colour, sample mask and dither changes, on the plain 4.1 path and without the presenter thread
(no other thread calls the renderer in these runs). So the backend's calls, their order and the contexts are not the
cause, and no OpenGL setting found makes that blending reproducible. A texture barrier between blended draws removes
most of it (not the part within a draw) for +2 ms of GPU time a frame at scale 2 - not done. The difference cannot be
seen; tests that run OpenGL edge smoothing twice (`scenario_edge_*_gl_same`) therefore allow a picture to differ in at
most 0.05 % of its pixels by 3 levels with MSAA, 0.3 % by 6 levels with supersampling (`compare_edge_runs.cmake`,
`tests/scenarios/compare_pictures.cpp`), and require everything else - memory cards, audio, the pictures' number and
size - to be identical. The development switch `FZGX_GL_EDGE_ALIASED_BLENDS=1` rasterises the blended draws without
multisampling (their edges are not smoothed then): OpenGL runs are identical to the bit
(`scenario_edge_ssaa4_gl_exact_same`; by hand also with interpolated pictures and edge_switch.txt), which shows that the
rest of OpenGL's edge smoothing (resolves, copies, peeks, clears, opaque shapes, supersampling) is deterministic. The
same blending is where OpenGL's supersampling costs so much more than Vulkan's (Cost below): at scale 3 with
supersampling 8x (race, headless; an experiment of 2026-11-09) the frame took 11.7 ms against 2.0 ms without edge
smoothing, and 2.2 ms when only the
blended draws were shaded once per pixel (Vulkan: 3.4 ms of GPU time against 0.4 ms) - the per-sample shading of
alpha-blended draws is nearly all of it. Shading them once per pixel would change their pictures, so it stays
(2026-11-09).

**Memory.** 8 bytes per sample (RGBA8 + D32F) for every EFB pixel, besides the single-sample EFB: at 2x (1280x1056)
MSAA 4x adds 43 MB, 8x 87 MB; at 3x in a 21:9 window (an EFB of 3840x1584 with the ultrawide option) 8x adds
389 MB. The frame interpolation's second EFB (unlocked frame rate) doubles it while it is used: both backends give it
back when the EFB changes size or samples (`set_scale`; the next replay makes a new one) and when the interpolation is
switched off (fixed 60: `Backend::drop_replay_target`, called by `render::set_interpolation(false)`; the
`render_interp_tags*` tests check it), so it does not stay for the rest of the session (up to about 370 MB with
supersampling 8x at a 3840x1344 EFB, 330 MB of it the multisampled images). The resources report (`--mem-log`, problem
reports) counts every image in its GPU bytes (Vulkan: VMA's totals, multisampled ones included; OpenGL: its textures
and renderbuffers).

**Cost** (measured on the test PC, with nothing else on the graphics card, as vk_guard's
perf: grand_prix.txt, race frames 5000..7500, headless, virtual time, `--perf-csv`, a RelWithDebInfo build; every scale,
API and mode once per round, 2 interleaved rounds, medians):

| | Vulkan: GPU time a frame (frame time) | OpenGL: frame time |
|---|---|---|
| off, scale 2 (EFB 1280x1056) | 0.53 ms (4.54 ms) | 3.41 ms |
| MSAA 2x / 4x / 8x | +0.16 / +0.02 / +0.10 ms | +0.03 / +0.12 / +0.04 ms |
| supersampling 2x / 4x / 8x | +0.21 / +0.64 / +1.53 ms | +0.28 / +1.59 / +5.41 ms |
| FXAA / SMAA (post-process smoothing, below) | +0.03 / +0.11 ms | -0.12 / -0.04 ms |
| off, scale 3 (EFB 1920x1584) | 0.72 ms (3.65 ms) | 3.66 ms |
| MSAA 2x / 4x / 8x | +0.13 / +0.16 / +0.20 ms (frame +0.11 / +0.14 / +0.06 ms) | +0.18 / +0.20 / +0.25 ms |
| supersampling 2x / 4x / 8x | +0.55 / +1.49 / +3.54 ms (frame +0.07 / +0.27 / +1.28 ms) | +1.64 / +5.69 / +13.87 ms |
| FXAA / SMAA | +0.06 / +0.11 ms (frame -0.02 / +0.03 ms) | +0.00 / +0.06 ms |

At scale 2 Vulkan's frame times are left out: they follow the graphics card's clock, not the mode. With off, MSAA 2x,
FXAA or SMAA the graphics card stayed at a low clock there, with MSAA 4x and more it clocked up, and the frames
then took about 0.9 ms *less* than with off (3.6-3.7 against 4.5-4.8 ms; the card's clocks read in alternating
runs); the GPU times of the light modes are muddied the same way (MSAA 2x +0.16 ms, 4x +0.02
ms). On Vulkan the GPU work runs beside the CPU's (headless runs in virtual time are bound by the game's and the
renderer's CPU work), so the frame time grows only once the GPU's share passes it. OpenGL's own GPU timer spans a
frame's whole command stream (about the frame time), so its column is the frame time; its MSAA costs about as much
as Vulkan's, its supersampling several times as much on this driver, and with supersampling 8x at scale 3 a frame
(17.5 ms) no longer fits in the 16.7 ms of a 60 Hz frame. MSAA costs little at any of these scales; the cost grows with
the pixels times the samples, and supersampling's also with the shading of every sample. (Against the build before
0.3.0, 3f1beb6, both settings off cost nothing: Vulkan's GPU time a frame 0.561 against 0.565 ms, scale 2, frames
5000..11200, 3 interleaved rounds.)

**Tests.** `render_gx_scene_{msaa,ssaa}{2,4,8}` with `_gl` and `_gl_plain41` twins (test_gx_scene `--msaa N` /
`--ssaa N`: every scene with the multisampled EFB - copies of every format, mipmap and Z copies, peeks, readbacks, the
2x internal resolution -, then the edge scenes: the diagonal edge of a triangle has partly covered pixels, an
alpha-tested texture edge has them with supersampling only, `GXPeekZ` / `GXPeekARGB` on a flat area return the values
without edge smoothing, a live switch off and on again); `render_gx_scene_msaa4_smaa` / `_ssaa4_fxaa` (+ `_gl`,
`_gl_plain41`: the post-process smoothing scenes on the multisampled EFB - the edge smoothing must be in use, the
unsmoothed picture's diagonal must have partly covered pixels, and the post-process smoothing must still change at least
one pixel per row of the diagonal); `render_interp_tags_msaa4` (+ `_gl`: the replays' second EFB multisampled,
`render::edge_samples()` 4 before and after the replays); `render_pipelines_prebuilt_msaa4` (the worker makes the MSAA
4x pipelines and its line names the mode, the game thread makes none); `scenario_edge_msaa4` + `_again` + `_same` (the
start of a time attack race, scenarios/edge_race.txt, twice with identical pictures), `scenario_edge_ssaa4`,
`scenario_edge_msaa4_gl`, `scenario_edge_ssaa4_gl`, `scenario_edge_msaa4_gl_plain41` (each checks with the input
script's `!expect-edge` that the renderer runs the mode of `--edge-smoothing`, run_scenario.cmake `-DEDGE`; the three
OpenGL ones each + `_again` + `_same`: twice, the pictures within the tolerance above, the rest identical),
`scenario_edge_ssaa4_gl_exact` + `_again` + `_same` (`FZGX_GL_EDGE_ALIASED_BLENDS=1`: identical); `scenario_edge_switch`
(+ `_gl`; full tier: scenarios/edge_switch.txt switches every 100 frames of the race through MSAA 4x, supersampling 8x,
MSAA 2x, off, supersampling 4x, MSAA 8x, from the second switch on with FXAA / SMAA / off too, and checks five frames
after every switch with `!expect-edge=MODE` / `!expect-post=MODE` that the renderer runs them; docs/SETTINGS.md
"Development commands of input scripts"); `app_fps_counter_msaa` (the counter names it; a window's presents; its
OpenGL twin `app_fps_counter_ssaa_gl` with `FZGX_GL_EDGE_ALIASED_BLENDS=1`, so that its two runs' pictures are identical);
`app_ingame_menu` (the menu's switch to supersampling 4x leaves the game thread no pipeline to make); `app_aa_fallbacks`
(the fallback to off and the mode back at the next remake; `!expect-post=smaa` fails while SMAA cannot run). With
both settings Off nothing changes: vk_guard against the references of 3f1beb6 (Vulkan and OpenGL).

### Post-process smoothing (FXAA, SMAA)

- **Where it runs.** On every display copy, right after it is made (`copy_to_display`): with a mode on, the copy
  shader writes the display copy into a picture of its own of the same size (`post_src_`), and the passes draw the
  smoothed picture from there into the display image. So everything that shows a display copy shows it smoothed: the
  window, frame dumps (`--dump`), `read_last_frame_rgba`, the problem report's screenshot and thumbnails, the in-game
  menu's paused picture and the interpolated pictures of unlocked frame rates (each is a display copy), at the display
  copy's resolution (the internal one). EFB copies to textures (`GXCopyTex`), peeks and the EFB itself are untouched,
  so the game sees nothing of it (`scenario_post_smoothing_check`: memory cards, settings and sound equal the run
  without it). The game's own 2D is part of the picture and gets smoothed too: the HUD's and menus' text gets slightly
  softer edges (FXAA more than SMAA). The UI overlay (launcher, in-game menu, frame-rate counter) is drawn over the
  picture at the present, after the smoothing, and stays sharp.
- **Off** (the default) runs nothing extra and makes nothing (no pipeline, program, image or texture): the pictures
  are byte for byte those without the feature (vk_guard against the references recorded before it, both APIs).
- **Switching**: `render::set_post_smoothing` (any thread; the launcher and the in-game menu, `apply_live`) or
  `Config::post_aa` at the start (render.cpp gives it to the backend after `init`); backend.h `set_post_aa` stores it,
  the next display copy takes it. What a mode needs is made once. Vulkan: FXAA's pipeline, or SMAA's three pipelines
  and its two textures, are made by the pipeline worker thread ("Pipelines" above) as soon as the mode is set
  (`set_post_aa` -> `request_post_aa`; between two keys of a pass of the worker), not by the game thread at the mode's
  first display copy - with a cold driver shader cache that took 271 ms, a freeze when a player turned FXAA or SMAA on
  ("post-process smoothing: SMAA's 3 pipelines and 2 textures made in 1.5 ms on the pipeline worker thread"). Until
  the worker has them, a window's display copies stay unsmoothed (the game never waits for them; the in-game menu waits
  for them before the game goes on, render.h `wait_pipelines_ready`); a headless run's display copy waits for them, or
  makes them itself when the worker has not started on them ("... on the game thread"), so that its pictures are the
  same in every run - also a window's in virtual time (`--virtual-time`: `Config::deterministic`). The game thread
  uploads SMAA's textures (recorded with its first display copy). OpenGL: the four programs and SMAA's textures are
  made at the first display copy of a mode, or when the in-game menu closes after
  the change (`gl_prepare_post_aa`: a GL program is made on the context of the thread that uses it, so not on a
  worker thread); a few milliseconds, "Cost" below, logged as "post-process smoothing: 4 programs made in". The
  passes' pictures are made at the first display copy that needs them, again when the display copy changes size
  (internal resolution, ultrawide), and given back at the first display copy that no longer needs them (off: all
  three, FXAA: SMAA's two).
- **When a mode cannot run**: pipelines (OpenGL: programs) or textures that cannot be made are reported once
  ("render: post-process smoothing: SMAA is not available (its textures could not be made)") and that mode's pictures
  stay unsmoothed; each mode fails on its own (`Backend::mark_post_aa_failed`): SMAA's textures failing leaves FXAA
  usable (OpenGL's four programs are made together, so a program failure turns both off).
  `render::post_smoothing_in_use` (the frame-rate counter and the problem report's counter line) is the mode set unless
  it failed. Development:
  `FZGX_FORCE_SMAA_FAIL=1` (both APIs: SMAA's textures are not made; ctest app_aa_fallbacks(_gl),
  app_fps_counter_smaa_fail).
- **FXAA**: NVIDIA's FXAA 3.11, quality preset 39 (12 search steps; the preset of Falcor 4.4's FXAA pass), with FXAA
  3.11's default settings (sub-pixel 0.75, edge threshold 0.166, its minimum 0.0833, early exit): one pass
  (`shaders/post.vert` + `fxaa.frag`, which `#include`s `third_party/fxaa/fxaa.glsl`, the GLSL port of Falcor 4.4's
  `FXAA.slang`: third_party/README.md). Its luma: Rec. 709 weights of the gamma-encoded colour (as Falcor's own
  `luminance()`); the picture's alpha is kept.
- **SMAA**: SMAA 1x (Jimenez, Echevarria, Masia, Navarro, Gutierrez) with luma edge detection and the preset **HIGH**
  (threshold 0.1, 16 search steps, 8 diagonal search steps, corner rounding 25 %): SMAA's own recommendation, "95 % of
  the quality"; ULTRA (threshold 0.05, 32 / 16 steps) finds more low-contrast edges, which in this game are mostly
  texture detail it would soften. Three passes (`shaders/smaa.vert` / `smaa.frag` with `SMAA_PASS` 0, 1, 2 around
  `third_party/smaa/SMAA.hlsl`, used unchanged through its `SMAA_GLSL_4` porting macros, `SMAA_RT_METRICS` a push
  constant / uniform): edges into an RG8 picture (cleared to 0: the pass discards pixels without an edge), blending
  weights into an RGBA8 picture (with SMAA's precomputed area texture, 160x560 RG8, and search texture, 64x16 R8,
  uploaded once from `third_party/smaa/Textures`), and the neighbourhood blending into the display image. No stencil
  buffer: the weights pass runs on every pixel (it ends at once where there is no edge).
- **Colours**: display copies are UNORM RGBA8 with gamma-encoded colours, as on the console; both methods work on them
  as they are (SMAA then blends in gamma space, which its notes allow when the last pass cannot read sRGB). Every
  texture of the passes is sampled linear and clamped (`linear_clamp_`).
- **Orientation**: every image of the renderer has its top row first (OpenGL as Vulkan, "OpenGL backend"), as
  Direct3D's, which SMAA's area and search textures are made for, and the full-picture triangle's clip y -1 is row 0
  in both APIs; FXAA reads its pixel from `gl_FragCoord`, which counts from row 0 in both. The same shader code gives
  the same pictures: the render test's OpenGL pictures (also on the plain 4.1 path) are byte-identical to Vulkan's.
- **Vulkan** (`vulkan/vk_postaa.cpp`): the pipelines use dynamic rendering, push descriptors (three combined image
  samplers) and a 16-byte push constant (1 / width, 1 / height, width, height), as the copy pipeline; barriers as
  `run_copy`'s. Hooks: `copy_to_display` (vk_draw.cpp), `shutdown` (vk_device.cpp).
- **OpenGL** (`gl/gl_postaa.cpp`): GLSL 410 copies in `gl/shaders` (`post.vert`, `fxaa.frag`, `smaa.vert`,
  `smaa.frag`; adapted_from.txt): a uniform `u_metrics` instead of the push constant, samplers set to units 0..2. Their
  `#include` is expanded when they are embedded (`embed_glsl.cmake` with `INCLUDE_DIRS`), which also drops the
  `GL_GOOGLE_include_directive` line glslc wants, turns SMAA.hlsl's two non-ASCII comment characters into '?' and puts
  a space after the backslashes that end lines of its ASCII-art title (GLSL before 4.20 has no line continuation);
  glslangValidator checks the expanded shaders (`gl_shaders/expanded`), once per SMAA pass. `SMAA_GLSL_4` is fine on
  4.1 (`textureGather` and `fma` are core since 4.00). The passes draw through the context's copy framebuffer and
  empty vertex array with the state cache, so they work from either context and on the plain 4.1 path (which flushes
  its batch at every display copy anyway). Hooks: `copy_to_display` (gl_draw.cpp), `shutdown` (gl_device.cpp).
- **Tests**: `render_gx_scene_fxaa` / `_smaa` (+ `_gl`, `_gl_plain41`; `test_gx_scene --post fxaa|smaa`, quick): a
  white triangle with a hard diagonal edge on the clear colour: no pixel farther than 3 picture pixels from an edge
  changes, the diagonal has in-between pixels in at least 80 % of its rows; the mode from `Config::post_aa`, switched
  off (the unsmoothed picture byte for byte), on again (the same smoothed picture), at internal scale 2 (the passes'
  pictures made again) and back; `render_gx_scene_<mode>_gl_same` (+ `_plain41`): OpenGL's pictures equal Vulkan's.
  `scenario_post_smoothing_<off|fxaa|smaa|live>` (+ `_gl`, `_gl_plain41`; full tier, 13-20 s each alone):
  `tests/scenarios/post_smoothing.txt` (the practice race of practice_lateral_shift) with `--post-smoothing`, and
  `post_smoothing_live.txt`, which switches the mode during the race with the development command
  `!post-smoothing=MODE` (src/app/main.cpp: as the in-game menu does; the renderer only, not the settings);
  `scenario_post_smoothing_check` (+ `_gl`, `_gl_plain41`; check_post_smoothing.cmake): the game's files equal the run
  without smoothing, FXAA and SMAA change every dumped race picture (differently), and every picture of the live run
  is byte for byte that of the run with the mode in use when it was made.

**Cost** (on the test PC, while it was busy with other builds and game runs). The
CPU only records the passes: the renderer's copy stage grew by 0.003 ms a frame with FXAA and 0.01 ms with SMAA. The
GPU time of the passes, from `test_gx_scene --post fxaa|smaa --post-bench` (no ctest: blocks of 60 frames, off and on
alternating, the median of 8 blocks each; a scene with few edges / one with edges everywhere; OpenGL's GPU time is the
span from a frame's first command to its present, idle gaps included, so less exact):

| more GPU time a picture | 1280x960 (internal scale 2) | 2560x1920 (scale 4) |
|---|---|---|
| FXAA, Vulkan | +0.027 / +0.035 ms | +0.086 / +0.086 ms |
| FXAA, OpenGL | +0.002 / +0.016 ms | +0.059 / +0.080 ms |
| SMAA, Vulkan | +0.113 / +0.087 ms | +0.213 / +0.245 ms |
| SMAA, OpenGL | +0.039 / +0.080 ms | +0.211 / +0.215 ms |

In a race the difference is below what this busy machine can measure. vk_guard's perf run (grand_prix.txt race frames
5000..11200, headless, virtual time, `--perf-csv`) with each mode, off / FXAA / SMAA interleaved so that each is
compared with off measured in the same minutes, medians of 3 runs at the default scale 2 and of 2 at scale 4:

| | scale 2: frame mean | p99 | GPU | scale 4: frame mean | p99 | GPU |
|---|---|---|---|---|---|---|
| Vulkan, off | 4.050 ms | 10.19 ms | 1.887 ms | 3.636 ms | 6.84 ms | 1.201 ms |
| Vulkan, FXAA | -0.112 | -1.44 | -0.034 | +0.171 | +0.83 | +0.141 |
| Vulkan, SMAA | -0.266 | -2.87 | -0.123 | -0.010 | +1.10 | +0.170 |
| OpenGL, off | 3.736 ms | 9.74 ms | 3.642 ms | 4.900 ms | 9.64 ms | 4.866 ms |
| OpenGL, FXAA | +0.087 | +0.71 | +0.096 | +0.202 | -0.48 | +0.194 |
| OpenGL, SMAA | -0.210 | -0.56 | -0.176 | +0.043 | -0.75 | +0.048 |

(The quiet machine's frame mean is 2.7 ms; the other runs on the same GPU made it 3.6-4.9 ms and moved single runs of
the same mode by up to 0.3 ms, and the GPU times by more: Vulkan's off at scale 2 took more GPU time than at scale 4.)
The quieter measurement of 2026-11-10 (Edge smoothing's "Cost" above: scales 2 and 3, nothing else on the graphics
card) agrees: on Vulkan FXAA +0.03 / +0.06 ms and SMAA +0.11 ms of GPU time a frame, frame times unchanged; on OpenGL
SMAA +0.06 ms a frame at scale 3, nothing measurable otherwise.
A mode's pipelines take 1.5-3.6 ms (Vulkan, on the pipeline worker thread; 271 ms once with a cold driver shader
cache) and its programs 3 ms (OpenGL) with the driver's shader cache warm (the session log's "post-process smoothing:
... made in" lines); a graphics card
slower than this one pays more for the passes, about in proportion to the picture's pixels.

## Texture options

(0.4.0; docs/SETTINGS.md "Graphics": texture filtering, texture sharpness, anisotropic filtering; render.h
`set_texture_options`.) Three options for the textures of the 3D world; at their defaults every sampler is the game's
own, so the pictures are those of 0.3.0 byte for byte (vk_guard).

**Where they apply.** The GX front end folds them into each draw's `SamplerDesc` (gx_texture.cpp
`apply_texture_options`), so both backends apply them the same way:
- *Filter* and *anisotropic filtering*: only decoded game textures in perspective draws (`g.proj_type`): the HUD, menus,
  text, movies (orthographic) and EFB copies (shadows, reflections, effects) keep what the game asks for. A batch keeps
  the projection type of its draws: `GXSetProjectionv` ends the pending batch before it changes the type (changing the
  type first would resolve the last 3D batch before a 2D projection without the options; found by
  `render_gx_scene_v040_all`, "Every 0.4.0 option at once").
- *Sharpness*: every decoded texture with detail levels, in any projection (only the game's models have them:
  avload.c is the one place the game makes textures with mipmaps); never EFB copies.

**Filter.** "As the game asks" (`game`): the game's filters; it already asks for trilinear (linear, the detail levels
blended) on every texture with levels, so there is no separate trilinear choice. "Bilinear": linear within the
nearest level (`GX_LIN_MIP_NEAR`, a visible band where the level changes); textures the game point-samples in either
direction (the 102 `GMA_TEX_NEAREST` course textures, lookup ramps such as bg_cas.c's) keep their filters. "Nearest":
the nearest texel (`GX_NEAR`, pixelated up close) with the levels still blended (`GX_NEAR_MIP_LIN`, as the game's own
point-sampled textures).

**Sharpness.** A quarter detail level a step, -8 (2 levels softer) .. +8 (2 levels sharper): the sampler's bias is the
game's minus the value / 4, within -4 .. +4. The GPU chooses the level at the internal resolution (gx.frag samples with
implicit derivatives), so at 2x / 3x the textures already use 1 / 1.58 levels finer detail than the console at 480
lines; the game's own bias (mostly 0, -1 and -2) comes on top. The game's bias is clamped to the GX range when the game
sets it (`GXInitTexObjLOD`: -4 .. 3.99); 0.4.0 also clamps every bias to what the device offers (Vulkan
`maxSamplerLodBias`, which Vulkan guarantees only up to 2; OpenGL `GL_MAX_TEXTURE_LOD_BIAS`; 15 on the test PC, so nothing
changes there).

**Anisotropic filtering.** "As the game asks": 4x on the textures the game marks so (`GX_ANISO_4`: the track surfaces
and most course textures, 7,844 of the disc's 27,890 model textures), none on the others. A forced value (1x = off, 2x,
4x, 8x, 16x) applies exactly to every texture in scope, also to 3D textures without detail levels
(`SamplerDesc::aniso_any_level`), and never to point-sampled ones (both filters nearest). With any option set, a
point-sampled 3D texture gets no anisotropic filtering at all, also not the game's own 4x ("Nearest" with "As the game
asks" on the track surfaces: the drivers would filter a nearest sampler anisotropically each their own way, so Vulkan
and OpenGL would differ there; "As the game asks" then gives the picture of 16x forced). `SamplerDesc::max_aniso` is
the log2 of the count (0..4: the game's `GX_ANISO_1/2/4` are 0/1/2, so the default descs are unchanged); the backends
use `1 << max_aniso` samples, at most what the device offers (Vulkan `maxSamplerAnisotropy` with the `samplerAnisotropy`
feature, OpenGL `GL_MAX_TEXTURE_MAX_ANISOTROPY` with 4.6 or ARB/EXT_texture_filter_anisotropic; 16 on the test PC). The
plain OpenGL 4.1 path has none (the setting runs as "1x", render.h `anisotropy_in_use` is 0, the Graphics page says so).
Vulkan and OpenGL filter anisotropically in their own ways on the test PC (see "No-regression check for Vulkan" below), so
16x pictures differ more between the two APIs than the default ones. That includes the detail level of a texture seen
head-on, where there is nothing to filter anisotropically: forced 16x moved a quad at level 0.4 to about 0.8 on
Vulkan (a little softer) and to about 0.3 on OpenGL (the test PC's driver; the level quads of `render_gx_scene_v040_all` are
checked at 1x for that reason).

**Live.** The options are read once per draw (an atomic word and a generation, render.cpp); when the generation changes
the front end calls `Backend::drop_samplers()` once before the next draw. Vulkan moves every sampler to the frame's dead
list (destroyed when the GPU has finished that frame) and clears its caches (`last_sampler_`, `pushed_samplers_`);
OpenGL issues the batch whose draws hold the old samplers, deletes them and forgets them in both contexts' binding
caches. The new descs make new samplers at their first use, so the cache only holds the samplers of the options in use
(a session makes about 90; Vulkan guarantees 4000). No pipelines are involved: nothing waits ("Preparing graphics"
never shows).

**Tests.** `render_gx_scene_textures` (+ `_gl`, `_gl_plain41`; tests/render/scene_textures.cpp) and the race scenarios
`scenario_texture_options_*` (tests/cmake/v040_textures.cmake): each option changes what it must and nothing else, the
game never notices, 16x is deterministic, the live switches give the pictures of the single-option runs.

**Cost.** See "Cost of the texture options and the shadow pass" below.

## Shadow pass

(0.4.0; docs/SETTINGS.md "Graphics": shadow quality; render.h `set_shadow_quality`, gx.h `GXPortPassBegin` /
`GXPortPassEnd`.) The machines' shadows are a texture the game draws once per race (shadowmap.c
`car_shadow_prerender`): the machine's silhouette in a 128 x 128 corner of the EFB, copied 2x2 box-filtered into a
64 x 64 I4 texture, drawn as a flat quad under the machine with an alpha test. Story chapter 2's boulder shadows are a
320 x 224 view with shadow volumes (logic op INV) drawn every frame and laid over the screen at twice its size
(phys.c `phys_shadow_pre_render`). In the port both copies have the internal resolution's pixels (64 x scale), so the
shadows' blockiness on the screen is the console's at every resolution.

**What.** Normal (the default): unchanged; `GXPortPassBegin` / `End` return at once. High (2x) and Very high (4x): the
machines' shadow textures get 2 / 4 times the pixels a side, with detail levels made by the renderer (a far shadow does
not flicker); both also draw the boulders' view at full instead of half resolution (2x). The shadows stay the game's
flat top-view silhouettes with hard edges: no new shadows, no soft edges, no light direction.

**How.** The game code marks the two passes (`GXPortPassBegin(GX_PORT_PASS_CAR_SHADOW / _ROCK_SHADOW)` ...
`GXPortPassEnd()`, port extensions that change no game state). In the GX front end (gx_state.cpp) a mark at a higher
quality asks for a pass, which starts at the next draw or texture copy, when the rectangle it draws in is known (the
scissor box, with the copy's source rectangle). The backend (`begin_pass(mult, rect)`, vk_shadowpass.cpp and
gl_draw.cpp) swaps the images of a single-sample target of the rectangle (from the EFB's corner on) times the internal
resolution times `mult` in for the EFB's - colour RGBA8, depth D32F, the multisampled images of edge smoothing put aside
- so every draw, clear and copy until `end_pass()` goes there at the pass's pixels per native pixel (`tsx()` / `tsy()`).
A copy made in the pass gets the pass's pixels (64 x scale x mult); a mipmap copy (the game's 2x2 box copy: the
machines' shadows) gets the rest of its detail levels from linear 2:1 blits, and the front end samples it trilinear
(gx_texture.cpp `copy_sampler`). The clears of the pass (the game's copies clear the corner they read) are done on the
EFB too when the pass ends, so the EFB holds exactly what it holds at Normal and nothing outside the shadows changes.
`mult`: the quality for the machines (2 or 4), capped so that the target is at most 2048 pixels a side (the shadow
texture at most 1024: Very high at scale 5 and more is less than 4x); 2 for the boulders at both High and Very high.
A log line names each new pass size ("render: shadow pass (a machine's shadow) at 4x the internal resolution: a
1536x1536 target").

**Edge smoothing.** The pass draws single-sampled (no multisampled blending differences between runs on OpenGL, and
no resolve; OpenGL has no pipelines, so nothing more is needed there). On Vulkan its draws use the pipelines of sample
mode 0; while the EFB is multisampled the pipeline worker makes them too as soon as a higher quality is set
(vk_pipelines.cpp `ask_mode0_for_shadows`: at the start when both are set, once a frame at the display copy, when the
in-game menu closes, and at a pass), and none is ever made on the game thread (0.2.1's rule):
- a change in the in-game menu: the menu waits for them before the game goes on, as for a new edge smoothing
  (`pipelines_pending`; "Preparing graphics..." when it takes longer than a moment);
- a pass that comes before the worker has made them anyway (a change without the menu, e.g. the input script's
  `!shadow-quality=`): a headless or virtual-time run waits for the worker at the pass (the same pictures in every
  run, as the post-process smoothing does); a player's window does not wait: `begin_pass` declines the pass, so that
  shadow is drawn at normal quality into the EFB (as when the pass is unsupported), and once the worker has made them
  (24 pipelines: a few milliseconds while the driver's shader cache has them) `take_pass_redraw` / render.h
  `take_shadow_redraw` has main.cpp `shadows_follow_efb` ask the game to draw the shadows again. Log lines: "render:
  shadow pass: drawn at normal quality until the worker thread has made its single-sample pipelines" and "render:
  shadow pass: its pipelines are made: the shadows are drawn again"; the worker's own line "pipelines: the shadow
  pass's single-sample ones: 24 made in X ms on the worker thread". Development: `FZGX_SHADOW_PASS_WAIT=0` makes a
  headless run decline as a player's window does.

Tests: `render_pipelines_prebuilt_msaa4_shadow` (MSAA 4x and High from the start), `render_pipelines_msaa4_shadow_live`
(+ `_decline` with `FZGX_SHADOW_PASS_WAIT=0` and a slow worker; MSAA 4x and Normal from the start, High switched on in
the race: no pipeline on the game thread, the pass at 2x appears) and `app_ingame_menu_shadow_wait` (the menu waits).

**Frame interpolation.** The passes are recorded with the picture (an `OpKind::Pass`) and replayed into a second target
while the replays draw into the second EFB; a replay that comes in the middle of the game's pass (the pacing hook runs
after any batch) puts the game's pass aside and takes it up again afterwards with its target as it was.

**Live.** The game draws a machine's shadow once per race, so a change of the quality asks it to draw them again
(car.c `car_port_shadows_redraw`: the top view is forgotten in `CarShadow.tex_view`, the game's own prerender draws it
at the next frame; counted as "shadows drawn again: N"). The state log of every frame stays that of a run without the
change (`scenario_shadow_quality_check`). The boulders' view is drawn every frame anyway. The same happens at every
quality when the internal resolution or the edge smoothing changes during a race (since 0.4.0; before,
the shadows kept the old sharpness until the next race): src/app/main.cpp `shadows_follow_efb` compares the EFB's
vertical scale and samples after each game picture - so it also follows the automatic internal resolution of a new
window size, and a change asked in the middle of a frame counts once the renderer has made it; the ultrawide option's
wider EFB columns are not a new resolution. `app_ingame_menu` (its menu sets 2x -> 3x, and supersampling 4x) checks
that the game state stays as without the menu; vk_guard's `menu_overlay` race pictures after the switch differ from
the 0.3.0 references on purpose ("No-regression check for Vulkan").

**Memory.** At the internal resolution 3 the 30 machines' shadow textures take 4.4 MB at Normal, about 23.6 MB at High
(384 x 384 with levels) and 94 MB at Very high (768 x 768); the boulders' target 1920 x 1344 colour + depth (21 MB) and
its texture (10 MB). The targets are kept between passes (made again when their size changes).

**Tests.** `render_gx_scene_shadow` (+ `_gl`, `_gl_plain41`, `_msaa4` on each, `_wide`; tests/render/scene_shadow.cpp:
Normal equals no marks, High / Very high change only the shadow textures - 2x / 4x texels, renderer-made levels,
the INV pass, the cap at scale 6), `scenario_shadow_quality_*` (the race, its state log, the live redraw) and
`scenario_story_chapter2_shadow_*` (the boulders).

### Cost of the texture options and the shadow pass

Measured on the test PC (nothing else on the graphics card), a RelWithDebInfo build,
headless in virtual time with `--perf-csv`: in one run the option is switched on and off every 50 frames by
input-script commands (as the in-game menu does) and the "on" blocks are compared with the "off" blocks, the first 5
frames after each switch left out (they carry the switch: the samplers made again, the shadows drawn again). A run that
switches nothing (the same value both ways) shows the blocks' own difference, which every other line has too: on the
Grand Prix race +0.095 ms frame / +0.013 ms GPU (Vulkan) and +0.10 / +0.10 ms (OpenGL, whose GPU column is the frame's
span). The numbers below are after taking it away (race frames 5000..7500 of grand_prix.txt with 30 machines; the
boulders: story chapter 2's race, frames 9100..12100). These are the texture work's own runs; the 0.4.0 check
measured them again the same way and got the same within the noise (Vulkan GPU within +-0.006 ms, the boulders
+0.35 ms GPU at scale 3 and +0.15 at 2, OpenGL +0.65 ms at scale 2 and +1.47 .. +1.52 ms at 3).

| option | Vulkan (frame / GPU a frame) | OpenGL (frame) |
|---|---|---|
| Nearest, Bilinear, sharpness +8 / -8, anisotropic 1x / 8x / 16x (scale 3; 16x and Nearest also at 2) | within +-0.05 ms / +-0.003 ms: nothing measurable | -0.02 .. +0.08 ms: nothing measurable (Nearest at scale 3 the most) |
| shadow High / Very high on the Grand Prix race (scale 3; Very high also at 2) | nothing measurable | nothing measurable |
| the switch itself (samplers dropped, 30 shadows drawn again) | no slower frame than the race's mean | no slower frame than the race's mean |
| the boulders at High / Very high (story chapter 2, their pass at 2x every frame) | scale 3: +0.1 ms frame, +0.34 ms GPU | scale 1: none; scale 2: +0.64 ms; scale 3: +1.46 ms |
| plain OpenGL 4.1 (scale 3): Nearest; 16x (none on that path) | | within the blocks' difference |

The boulders' pass costs OpenGL about four times what it costs Vulkan. It grows with its pixels (about 0.75 ms per
million pixels the pass adds: at 3x 1920 x 1344 instead of 960 x 672): probably its logic-op draws (the shadow
volumes) or the full-size texture copy the game makes again every frame. At 3x the frame still takes 5 ms. Video
memory: "Memory" above.

## The window's picture (0.4.0)

Three options of the Graphics page shape the picture in the window (docs/SETTINGS.md "Graphics"; render.h
`set_presentation`): **Scaling into the window** - Smooth (bilinear, the default), Smooth and even (area), Sharp
(nearest pixel) -, **Sharpening** (Off, 5..100 %) and **Brightness** (-50..+50, 0 = as the game). They work at the
window's resolution, after the picture is fitted into it, so their strength is the same at every internal resolution,
and they apply from the next present - also to the in-game menu's paused picture (`present_paused` goes through the
same code), which turns mostly see-through while the Sharpening or Brightness slider is held.
They never change a display copy: frame dumps, `read_last_frame_rgba`, thumbnails and the problem report's screenshot
show the picture without them (its `state.txt` names them). Order: display copy (with FXAA / SMAA) -> scaling ->
sharpening -> brightness -> indicator square -> UI overlay -> swap.

- **Defaults**: smooth or sharp scaling with sharpening 0 and brightness 0 is the blit of before 0.4.0
  (`vkCmdBlitImage` / `glBlitFramebuffer` with the linear or nearest filter), command for command; nothing new runs,
  no pipeline, program or image is made. Headless runs never present to a window, so vk_guard sees none of this.
- **The passes** (`shaders/present.frag` with `post.vert`'s full-picture triangle; written from scratch:
  no CAS / RCAS / FSR code; every value in the picture's gamma-encoded 0..1 range, as the blit):
  - *scaling* (pass 0): smooth = the sampler's bilinear filtering at the window pixel's place in the display copy;
    **area** = every window pixel the average of the display copy's pixels it covers, each weighted by the part of it
    that is covered (the overlap of the two spans along x times along y, read with `texelFetch`: up to
    (ceil(ratio) + 1)^2 pixels, 3 x 3 for a 3840x1344 race picture in a 21:9 window 1080 lines high) - every pixel the
    game drew counts the same, so thin far details keep their brightness as they move where bilinear weighs them 0.75
    / 0.5 / 0.75 (ratio 1.5) or skips pixels (above 2), and an upscale gives even pixels with at most one mixed pixel
    at each boundary; sharp = the display copy's pixel under the window pixel's centre.
  - *sharpening* (pass 1, on the scaled picture read 1:1): a luma unsharp mask over the 4 direct neighbours, kept
    inside their luma range: Rec. 709 luma `Y` of the pixel and its neighbours, `detail = Y - mean(4 neighbours)`,
    `Y' = clamp(Y + 1.5 s detail, min - o, max + o)` with `s` = strength 0..1, `min` / `max` of the 5 lumas and the
    overshoot `o = 0.1 s (max - min)`, then the colour moved by `Y' - Y` (no colour fringes). Flat areas stay exactly
    as they are; an edge gets steeper and at most `o` brighter or darker than its neighbourhood (no halos). A 1-pixel
    line of 200 on 100: contrast 100 -> 105 / 110 / 120 at 25 / 50 / 100 %.
  - *brightness* (in the last pass): `out = in ^ e` per channel, `e = 1 / 1.5^(b / 50)`: black and white stay, the
    middle grey 128 becomes 142 at +20, 161 at +50, 113 at -20, 91 at -50 (about -8 looks like a CRT TV's 2.35 gamma
    on a 2.2 monitor).
  - Without sharpening one pass draws the scaled picture (and the brightness) into the window; with it the scaling
    pass draws into an image of the picture's size (`win_mid_`, RGBA8, made again when the window's size changes) and
    the sharpening pass (and the brightness) draws from there into the window. Movies are part of the game's picture
    and get the options too; the black bars stay black (they are the clear, not the passes).
- **Vulkan** (`vulkan/vk_present.cpp`): `record_window_picture` (called by `present_to_window`, vk_device.cpp, and by
  `read_window_rgba`) records the blit or the passes. The passes render into the swapchain image's view with dynamic
  rendering (its usage has always included colour attachment: the UI overlay renders there), `loadOp` LOAD after the
  transfer clear that makes the bars, viewport and scissor = the picture's rectangle, push descriptors (the display
  image or `win_mid_` with `linear_clamp_`) and 64 bytes of push constants; the indicator square is a
  `vkCmdClearAttachments` in the same rendering; the UI overlay follows as before. Their pipelines - one per target
  colour format: RGBA8 (`win_mid_` and `read_window_rgba`'s image), BGRA8, or the swapchain's other format - are made
  by the pipeline worker thread (`run_present_jobs`, asked by the first present that needs them; "Pipelines"), never on
  the game thread (0.2.1); until they are there the window keeps the blit (area: smooth) for a picture or two
  ("render: window picture: the pipeline for BGRA8 targets made in 61.0 ms on the pipeline worker thread" with a cold
  driver shader cache, 0.1-0.5 ms warm). One that cannot be made is reported once and the window keeps the blit.
- **OpenGL** (`gl/gl_present.cpp`): `compose_window` (called by `present_to_window` for the window's back buffer or
  the presenter's image, and by `read_window_rgba`) does the same, drawing through the context's copy framebuffer and
  empty vertex array with the state cache; the program (`gl/shaders/present.frag`, core GLSL 410: also the plain 4.1
  path) is made on the game thread's context at the first present that needs it ("render: OpenGL: window picture: its
  program made in 20.4 ms"). The window's rows grow upwards: the shader gets the picture's top edge (`wh - dy`) and
  `pc.rect.z = -1`; the intermediate image is written top-down, as Vulkan's.
- **Reading it** (development): render.h `read_window_rgba(ww, wh)` composes the last present's picture for a window
  of that size as the present does (no UI overlay, no indicator square) into an image of its own and reads it back -
  headless too, waiting for the passes' pipelines; the input scripts' `!window-dump=NAME` uses it.
  `FZGX_VK_WINDOW_DUMP=<file.png>` (0.4.0; the swapchain then gets TRANSFER_SRC usage and each present waits for the
  GPU) and `FZGX_GL_WINDOW_DUMP=<file.png>` write what each present put into the window (a name with `%d`: only the
  presents with the UI overlay, numbered): the window's last picture equals `read_window_rgba`'s, byte for byte, on
  both APIs (`app_window_passes_real`, `_real_gl`).
- **Same on both APIs**: the passes' pictures are byte-identical on Vulkan, OpenGL and plain OpenGL 4.1
  (`render_gx_scene_window_gl_same`, `_plain41`; the test PC); the blit of the defaults differs by one level
  in a few per cent of the pixels between the APIs (the drivers' own blit filtering, as in every version before).
- **Tests**: `render_gx_scene_window` (+ `_gl`, `_gl_plain41`, `_gl_same`, `_gl_same_plain41`; tests/render/
  scene_window.cpp, quick): the defaults' picture at its place with black bars in a 21:9, a 1280x720 and an
  800x600 window; every option changes it, switched off gives the defaults' bytes again; area keeps 30 one-pixel lines
  at every place of a 1.5x downscale at the same brightness (163..164 levels, bilinear 122..184) and gives at most one
  mixed pixel per boundary in a 2.25x upscale (bilinear 3); sharpening's contrast grows with its strength, flat areas
  stay byte for byte, no pixel leaves its neighbourhood's luma range plus the overshoot; brightness keeps 0 and 255,
  keeps the order of a grey ramp and is within one level of the formula. `app_ingame_menu_picture` (+ `_gl`, quick):
  the in-game menu's Sharpening (50 %) and Brightness (+20) sliders are saved and give exactly the picture of those
  values. `app_window_passes` (+ `_gl`, quick; `_real`, `_real_gl`, full): the passes in a hidden window.
  `scenario_picture_live` (+ `_gl`, `_gl_plain41`, full): every option switched during a race changes the window's
  picture and comes back byte for byte when switched off, while the game's files, its sound and every race picture
  stay those of the run without.
- **Cost**: "The window's picture and console colours: cost" below.

## Console colours (0.4.0)

The game asks for the 6-bit frame buffer with dithering once at boot and keeps it (`GXSetPixelFmt(GX_PF_RGBA6_Z24)`,
`GXSetDither(GX_TRUE)`: avsystem.c via main.c `boot_init`); the renderer's EFB holds 8 bits a channel. The option
**Console colours** ("6-bit with dithering, as the console"; Off by default; render.h `set_console_colour`) brings the
console's colours back where the EFB is read by a copy: in `color_at` of the copy shader (`shaders/copy.frag`, flags bit
5; bit 6: the game's dithering, `GXSetDither`), each colour channel `c8` (8 bits) of native (console) pixel `n` becomes
`q = (c8 - (c8 >> 6) + d) >> 2` with the console's 2x2 ordered dither `d = ((n.x ^ n.y) & 1) * 2 + (n.y & 1)` - 0 at
(even, even), 2 at (odd, even), 3 at (even, odd), 1 at (odd, odd) - (without the game's dithering `q = c8 >> 2`), alpha
`a8 >> 2` when the EFB has alpha, and is read back as the console's copies expand it, `(q << 2) | (q >> 4)`: 64 values
a channel, a flat 129 becomes 125 / 130 / 130 / 130. Behaviour reference: Dolphin's pixel shader for RGBA6 with
dithering (no code taken). One dither cell per console pixel (3 x 3 screen pixels at internal resolution 3x; with the
ultrawide option's wider EFB 3 or more columns per cell): what a progressive (480p) console picture showed - an
interlaced TV's deflicker filter blurred it away. The pattern never moves.

- **Where**: display copies and texture copies (`GXCopyDisp`, `GXCopyTex`; not depth copies), only while the game's
  EFB has the RGBA6 format (gx_state.cpp sets `EfbCopy::six_bit` and `dither`; an RGB8 EFB is untouched). So the
  picture, the mipmap boxes and the effects' screen copies see 6-bit values. Peeks (the game's only reads of EFB
  colour: the sun flare's, whose result decides nothing) stay 8-bit. With edge smoothing the copies read the resolve;
  the frame interpolation's replays keep the copy's `EfbCopy`, so their pictures have it too. From the next copy (the
  in-game menu's paused picture keeps the last display copy until the game goes on).
- **An approximation** (see "Known approximations"): the 6 bits are taken once, when the picture is copied, not at
  every pixel the console writes (its blender works on the 6-bit values), so see-through layers and fog band a little
  less than on a GameCube.
- **Off** (the default): the copy shader's expression of before (vk_guard identical, both APIs).
- **Tests**: `render_gx_scene_console_colour` (+ `_gl`, `_gl_plain41`, `_gl_same`, `_gl_same_plain41`, `_wide`,
  `_msaa4`, `_msaa4_gl`; tests/render/scene_colour.cpp, quick): the flat 129 pattern per native pixel (also every EFB
  pixel of a native pixel at scale 3, and with the ultrawide EFB), a gradient only on the 64 values, without the
  game's dithering, an RGB8 EFB untouched, RGBA8 and IA8 texture copies with the pattern, the multisampled EFB's
  resolve, and off byte-identical. `scenario_console_colour_live` (+ `_gl`, full): switched on during a race, every
  channel of the race pictures is on the 64 values (tests/scenarios/check_six_bit.py) and they are the same in two
  runs; the pictures before and after it and the game's files are those of the run without.

### The window's picture and console colours: cost

Measured on the test PC, nothing else on the graphics card. With the defaults nothing of
it runs (the blit as before; the copy shader's branch not taken).

**Per picture shown** (`test_gx_scene --present-bench`, no ctest: `read_window_rgba` composes the picture for the
window as a present does and reads it back; blocks of 12 pictures with the option and 12 with the defaults'
blit alternate, the medians of 6 blocks each compared; Vulkan's GPU timestamps):

| more GPU time a picture, Vulkan | 21:9 window, 1080 lines | 3840x2160 window |
|---|---|---|
| area (from a 1920x1440 / 3840x1440 picture) | +0.014 / +0.018 ms | +0.036 / +0.042 ms |
| sharpening 50 % | +0.010 / +0.013 ms | +0.033 / +0.028 ms |
| brightness +20 | not measurable (-0.005..+0.000) | +0.056 / +0.000 ms |
| all three | +0.026 / +0.041 ms | +0.108 / +0.091 ms |

(OpenGL has no GPU timestamps for these pictures; their wall time, mostly the readback of the picture, varies by
0.5 ms between blocks and hides the passes.) The passes are paid for every picture shown, so at an unlocked frame
rate for every in-between picture too: all three at 144 pictures a second in a 21:9 window are about 6 ms of GPU
time a second. A graphics card slower than this one pays more, about in proportion to the window's pixels. Memory:
the sharpening's intermediate image is the picture's rectangle in RGBA8 (11 MB for a 21:9 race picture filling a
window 1080 lines high, 6.2 MB for a 4:3 one, 33 MB for a 16:9 picture at 4K); area and brightness need none.

**In a race** (A/B blocks of 50 frames in one run, options switched by the input script as the in-game menu does,
grand_prix.txt race frames 5000..7500 with 30 machines, internal resolution 2x and 3x, the first 5 frames after each
switch left out; the frames' GPU time - OpenGL's is the span from a frame's first command to its present, idle gaps
included, so less exact). As in "Cost of the texture options and the shadow pass" above, each number is the on-minus-off
difference minus that of a run that switches nothing (the blocks' own difference: Vulkan +0.008..+0.013 ms GPU,
OpenGL +0.05..+0.10 ms; measured again by the 0.4.0 check on the test PC with nothing else on the graphics card, a
RelWithDebInfo build; the first numbers in this table had not taken it away):

| more GPU time a frame, net | Vulkan, scale 2 / 3 | OpenGL, scale 2 / 3 | plain OpenGL 4.1, scale 3 |
|---|---|---|---|
| window, all three options (a hidden 1280x960 window) | +0.016 / +0.024 ms | not measurable (-0.047 / -0.025) | +0.08 ms before taking anything away (no run without a switch; OpenGL's own difference is +0.05..+0.07) |
| window, area / sharpening 50 % / brightness +20 | +0.002 / +0.004, +0.012 / +0.011, -0.002 / -0.002 ms | not measurable (-0.038..+0.004) | |
| console colours (headless) | +0.002 / +0.006 ms | not measurable (-0.011 / +0.014) | not measurable (-0.017) |

On OpenGL the blocks still differ by about +-0.05 ms after taking the null run away, so nothing of the window's options
or console colours shows there. The frames' CPU time does not change with the window's options (they are recorded once
per present, about the cost of the blit they replace), nor with console colours (the copy shader's arithmetic is GPU
work): net -0.04..+0.02 ms a frame on both APIs, within the runs' noise.

## Every 0.4.0 option at once

(tests/cmake/v040_all.cmake.) The options above are made in different files but meet in the
same frames: the texture options' samplers next to the shadow pass's mipmap copies, console colours in the pass's
texture copies, the pass's single-sample draws under an MSAA EFB, the window passes after SMAA.
- `render_gx_scene_v040_all` (+ `_gl`, `_gl_plain41`; tests/render/scene_v040_all.cpp, `test_gx_scene --v040-all
  --msaa 4 --post smaa`, quick): one scene with the texture scene's quads, the shadow scene's passes (a machine's at 4x,
  the boulders' at 2x) and textures, a flat grey and a grazing ground plane, and the window's picture, with two sets of
  options (Nearest + sharper + 16x + very high + console colours + area, sharpening 60 %, brightness +20; Bilinear +
  softer + 16x + high + console colours + sharp, sharpening 100 %, brightness -20). Each option still does what it does
  alone (whole texels, one detail level, the level moved, more of the finest levels at 16x than 1x on the plane, the
  shadow pass changing only the shadow textures and its stripes even, the console's pattern on the flat grey, another
  window picture with black bars); the same options twice give the same pictures; everything back at its default gives
  the picture of before, game and window, byte for byte.
- `scenario_v040_all_options` (+ `_gl`, `_gl_plain41`; full): post_smoothing.txt's race with `--texture-filter nearest
  --texture-sharpness 4 --anisotropic 16x --shadow-quality very_high --console-colour on --scaling area --sharpening 60
  --brightness 20` and `--state-log`: the game state of every frame (`tools/test/state_log.py compare`) and the game's
  files (cards, settings, sound) equal the run without them - every option only draws -, every race picture differs,
  and on Vulkan a second run is identical picture for picture (`tests/scenarios/check_v040_all.cmake`; 14 race
  pictures, 469 frames of state, about 30 s a run).

## Rules the implementation follows

- Byte order: vertex arrays and display lists are host order, texture/palette images are the
  original big-endian GX texel formats (see the contract at the top of gx.h).
- GX front faces are clockwise on the (y down) screen; Vulkan uses `VK_FRONT_FACE_CLOCKWISE`.
- GX clip space has z in [-w, 0]; the vertex shader maps it to Vulkan's [0, w] and flips y. z is pulled towards 0
  by a relative 1e-7 first (as Dolphin does): the console keeps geometry that its clipper sees on the near plane,
  such as the movie picture of the movie module (z 0.0001 with near 0 / far 1000, clip z = -1.0000001 w; render
  test scene movie_yuv).
- Lighting is per vertex like the console (tests use fine grids to check spot cones).
- `GXSetIndTexMtx` with a dynamic id (`GX_ITM_S*` / `GX_ITM_T*`) writes the static slot it shares
  its scale with, as the console library does; dynamic offsets are `texcoord * s (or t) * 2^scale / 256` texels.

## Constant destination alpha

(0.8.1, P-860.) `GXSetDstAlpha(GX_TRUE, a)`: every pixel a draw writes gets the alpha `a` in the EFB, whatever the
draw's own alpha and blending; the TEV's alpha still drives the colour's blend factors and the alpha test (the GX
hardware's rule; Dolphin's `BlendingState::Generate` does the same with dual-source blending). The game draws the
machines with `objput_set_dst_alpha(1, 0xFF)` (car.c) and the courses with 0xFF or 0x80 (background.c, bg_cas.c), and
the machines' shadows (shadowmap.c `car_shadow_sprite_draw`) are blended with the EFB's alpha (`GX_BL_INVDSTALPHA`,
`GX_BL_DSTALPHA`): where a machine was drawn, alpha 0xFF keeps its shadow off it. Both backends make it with
dual-source blending: the shader variant `gx.frag -DDUAL_SRC` (and `-DZTEX -DDUAL_SRC`) writes the constant as its
alpha and the TEV's alpha as a second output, and the colour's factors `SRCALPHA` / `INVSRCALPHA` become
`SRC1_ALPHA` / `ONE_MINUS_SRC1_ALPHA` (alpha factors ONE / ZERO). Not when a logic op is performed: OpenGL always
performs it, Vulkan only with the `logicOp` feature (without it the logic op is dropped and the draw gets the constant
like a plain draw); see "Known approximations". Vulkan without the `dualSrcBlend` feature (rare; every OpenGL 3.3+ has
it) keeps the old approximation, the TEV's alpha times the constant (blend factor `CONSTANT_ALPHA`): the pictures of
0.8.0. The session log then has the line `render: no dual-source blending: constant destination alpha is approximated
...`, and `render::device_info().dual_source_blend` is false. The development switch `FZGX_VK_NO_DUAL_SRC=1`
(docs/SETTINGS.md) makes the Vulkan device without the feature on any GPU, so the fallback can be tested
(`render_gx_scene_alpha_rules_no_dual_src`: the scene's expectations of the approximation, with the validation layer).

Before 0.8.1 both backends wrote that product: a translucent pixel (a decal's transparent texels, cockpit glass) left
the EFB alpha below 0xFF, so a machine's shadow drawn over the machine (nearer than 6.1 units it is drawn over
everything, car_shadow_draw) darkened it there - Golden Fox's right-side decals on black squares in a FINISH close-up
(P-860; docs/PROBLEMS.md), the lower edge of cockpit glass darker.

**Draw trace** (development, gx_vertex.cpp; found P-860): `FZGX_DRAW_TRACE=<first>-<last>` writes one line per draw of
the renderer's pictures `first`..`last` (`frame_number()`: the draws of a run's frame F are picture F there, one more
or less around loading pauses) to `FZGX_DRAW_TRACE_OUT` (default standard error): the fixed-function state (cull,
blend, `dsta`, z, alpha test), the TEV stage words, every texture (format, size, address, wrap, filters, TLUT,
`EFBCOPY`) and the konst / register colours; `FZGX_DRAW_PROBE="x,y;x,y"` (native EFB pixels, up to 8) adds the EFB
colour and alpha at those pixels after each draw (a peek per draw: slow, one picture is enough), so the draws that
make a wrong pixel stand out; `FZGX_DRAW_TRACE_TEX=<folder>` writes level 0 of each traced texture decoded on the CPU
(`tex_<id>_fmt<f>_<w>x<h>.png` and the raw `.bin`). Unset, it costs one test per draw.

## Known approximations (deliberate)

- The console's anti-aliased EFB mode is not reproduced (the AA sample pattern of `GXSetCopyFilter` is ignored; edge
  smoothing is our own, "Anti-aliasing"); the vertical filter only with `--deflicker` ("Display copies: the deflicker
  filter").
- The EFB is always RGBA8 + D32F: RGB565 / RGBA6 quantisation and dithering are not
  reproduced (pictures are slightly smoother than on the console); `GXSetPixelFmt` only decides
  whether alpha exists. Z compression formats (`GX_ZC_*`) are linear depth. The option Console colours (0.4.0, Off
  by default) brings the RGBA6 colours and their dithering back as an approximation: once, when the picture is copied,
  not at every pixel the console writes, so see-through layers band less than on a GameCube ("Console colours").
- TEV arithmetic is integer like the console but its lerp rounding is approximated
  (`(a*(256-c) + b*c + 128) >> 8`).
- GP performance metrics read zero; bounding boxes are not tracked.
- A logic-op draw with constant destination alpha applies the logic op to the TEV's alpha, where the hardware writes
  the constant (Dolphin's NoOp case; Dolphin does not support the other logic modes with it either). F-Zero GX draws
  none: its only logic op, `GX_LO_INV` in phys.c's rock shadow view, runs with destination alpha off.
- Vulkan without the `dualSrcBlend` feature (or `FZGX_VK_NO_DUAL_SRC=1`): constant destination alpha is the TEV's
  alpha times the constant ("Constant destination alpha").

## Integration with the program

- The program (`src/app/main.cpp`) calls `render::init` and `vi::set_presenter`, hands the draw-sync callbacks to the
  game's event queue (`render::set_interrupt_dispatcher`, `fzgx::port::post_event`: they run at the game's safe
  points), and calls `render::on_window_resized()` from its event pumps (main.cpp, the launcher and the in-game menu;
  swapchain errors are detected as well).
- The OpenGL 4.1 backend (the same `Backend` interface; "OpenGL backend" below) follows the same EFB rules as the
  Vulkan one: `scale_x()` / `scale_y()` and `set_scale(sx, sy)` (render.cpp chooses them, backend.h `efb_scale_x`),
  every native coordinate scaled per axis, the copy shader's 2x2 box with `sx/2, sy/2`, `PixelUniforms::efb =
  (sx, sy)`, display images keeping `EfbCopy::aspect` for `present()` and `shown_aspect()`; `render_gx_scene_wide`
  checks it.

## GX library in main.dol (for the decompilation track)

The SDK GX library occupies 0x800307CC (`__GXDefaultTexRegionCallback`) .. 0x80039C40 (end of
`GXReadXfRasMetric`). Names: `tools/decomp/names/dol_sdk.csv` plus `dol_gx.csv` (new names,
corrections of two wrong funcdb names, confirmation of the `?` entries). The functions from
0x80039C40 on are not GX: 0x80039C40 parses a JPEG SOF0 segment (precision 8, height, width,
1 or 3 components), i.e. a baseline JPEG decoder that calls into the 0x8003A760.. region.

## Pipelines

(Vulkan; since 0.2.1.) A draw's fixed-function state that Vulkan bakes into a pipeline (topology, blend mode and
factors, logic op, colour / alpha write masks, constant destination alpha, the z-texture shader variant) is packed into
an 18-bit *pipeline key* (`vulkan/vk_pipelines.h` has the bit layout); everything else is dynamic state (viewport,
scissor, cull mode, front face, depth test / write / compare, line width, blend constants), and the shaders are one
vertex shader and the four variants of the TEV uber shader (z texture; constant destination alpha since 0.8.1:
"Constant destination alpha"). Creating a `VkPipeline` makes the driver compile the shaders for its state: about 0.07 ms when the driver's own disk cache has them, but once 188.7 ms in the players' logs
(the first race after a driver update; v021 stutter investigation). Made while the game draws, that is a late picture,
so the backend makes them before the game needs them - all of them: besides the GX draws' pipelines, the EFB clears
(`clear_efb`, vk_draw.cpp: a full-screen triangle with one pipeline per write mask, colour 1 | alpha 2 | depth 4; masks
1..7, mask 0 clears nothing) have 7 pipelines, which until 0.2.1 were made untimed on the game thread at their first
use. No pipeline is made during play any more (the copy pipeline is made with the device, the UI overlay's when it
starts):

- **The table.** `pipe_table_` holds one atomic `VkPipeline` per possible key (2^18 entries, 2 MB; one such table per
  sample mode of edge smoothing, made when the mode is first used: "Anti-aliasing"), followed by the 8
  slots of the clear pipelines (`kPipelineSlots`, `clear_pipeline_slot(mask)` in vk_pipelines.h): a draw whose key
  differs from the previous draw's, or a clear, looks its pipeline up with one atomic load. `pipe_state_` (none / being
  made / made) decides who makes a slot: the worker or the game thread claims it with a compare-exchange, so nothing is
  made twice, and every pipeline made is in the table, which `destroy_pipelines` empties at shutdown. A creation that
  failed stays null and is not tried again (as before).
- **The worker thread** starts at the end of `create_pipeline_objects` (the device, the pipeline layouts and the shader
  modules exist) and makes, one after the other, the 7 clear pipelines (every display copy of the game clears), the
  keys of the game's list `vulkan/pipeline_keys.inc` (in the order the recorded runs first needed them), then the keys
  of the learned list that the game's list does not have. Then it
  stays as the writer of the learned list. It runs at the normal priority: below the game thread, a busy machine
  could hold it back in the middle of a key the game thread then waits for. `destroy_pipeline_objects` stops and joins
  it (render::shutdown: the launcher's switch of the graphics API, or the launcher left without starting the game),
  and so does the first display copy after the device was lost (a creation that returns `VK_ERROR_DEVICE_LOST` also
  ends the worker's list). Every end of the program while the game runs - the window closed, Quit or "Restart now" in
  the in-game menu (vi.cpp: `exit()` when the event pump says so), the end of a `--frames` run, headless or not - goes
  through `exit()` without render::shutdown: an atexit handler stops the worker and gives it up to a second to write
  what it has queued.
- **The game thread.** A key (or clear mask) the worker has not come to yet is made at once on the game thread, as
  before (`Timing::pipelines` / `pipeline_ns` count only these, so the slow-frame line of docs/DIAGNOSTICS.md and
  `--perf`'s "[perf] pipelines created" still mean "made while the game drew"; since the clears joined the table they
  count too, and only with `FZGX_PIPELINES=off` do they show up there); one the worker is making at that moment is
  waited for (`Timing::pipeline_waits` / `pipeline_wait_ns`, at most the time of one pipeline). The worker's pipelines
  are `Timing::prebuilt_pipelines` / `prebuilt_ns` once it has finished. A key that no list has is made on the game
  thread, logged ("pipelines: 0x0c2c4 was in no list: made on the game thread in 0.4 ms (added to
  vulkan_pipelines.txt)") and queued for the learned list; the worker appends it to the file, so the game thread never
  waits for the disk.
- **The game's list** `src/render/vulkan/pipeline_keys.inc`: 17 keys (renderer state numbers, our own data, nothing
  from the disc), recorded with `python -I tools/render/pipeline_keys.py record <build dir>` from every game scenario of
  vk_guard (boot, menus, time attack, Grand Prix, VS 2 and 4 players, story, movies, the game's wide screen, ultrawide
  32:9 and 21:9 split screen, the in-game menu, 240 pictures a second) and every ctest that runs the game with Vulkan,
  each with `FZGX_PIPELINE_KEYS_OUT` (below). Record it again when the key changes (count `kPipelineKeyLayout` up: the
  .inc then no longer compiles, learned lists of the old layout are dropped) or when the game draws something new;
  ctest `render_pipelines_prebuilt` fails when the game thread has to make a pipeline in its run.
- **The learned list** `<save>/vulkan_pipelines.txt` (render::Config::save_dir; main.cpp passes the save folder): the
  first line "Project Zero Vulkan pipelines, key layout 1", comment lines starting with `#`, then one key per line
  ("0x0c2c4"). A file whose first line is not this header (another key layout, or not such a file) is dropped and
  written anew at the first new key; lines that are not a key are skipped (and counted in the log), and so is a last
  line without its newline: the program ended while it was written, and "0x0c2c4" cut to "0x0c2" would be another key
  (0x000c2) made at every start; the file is written again without that line when the next key is added. Deleting it
  is safe.
- **The log line**: "pipelines: 24 pre-built in 3.1 ms on a worker thread (7 for clears, 17 from the list, 0 learned)"
  when the worker
  has finished (printed by the game thread at the next display copy, or at render::shutdown; "; stopped after A of B"
  when the launcher's switch stopped it early, "; the game thread needed J of them first and made them itself" when the
  game was quicker; a program that ends while the worker still runs - the atexit handler above - writes no line). It is
  in the session log, and on the standard output of headless runs: nothing compares that output as a whole (vk_guard
  reads only its statistics line, which has no pipeline count, and test_gx_scene's summary line).
- **No `VkPipelineCache`**: each key is made once per device, and the drivers keep caches of their own (on disk;
  some also in memory when no cache is given), so a cache of ours, in memory or in a file, adds nothing.
- **Headless and `--virtual-time` runs** pre-build too (the tests run the code the players run): a pipeline is the same
  whoever makes it, and virtual time never sees how long the host took, so pictures, sound, saves and state logs stay
  identical (vk_guard). The worker's few milliseconds do not change test timing.
- **Development switches**: `FZGX_PIPELINES=off` (no pre-building: every pipeline is made when the game first needs it,
  as in 0.2.0), `FZGX_PIPELINES=wait` (render::init waits until the worker has made every key: the game thread needs
  none for listed keys; render_pipelines_prebuilt uses it), `FZGX_PIPELINE_KEYS_OUT=FILE` (records the keys the game
  uses: no pre-building, every key made is appended to FILE as "0x<key> <display copies so far>"; `%p` in FILE becomes
  the process id), `FZGX_PIPELINE_DELAY_MS=N` (the worker waits N ms more for each pipeline, as with a cold driver
  shader cache: app_ingame_menu's "wait" run, where the in-game menu waits about a second for a switch to supersampling
  4x and SMAA, draws "Preparing graphics..." and the game thread still makes none), `FZGX_SHADOW_PASS_WAIT=0` (0.4.0:
  a headless or virtual-time run declines a shadow pass whose single-sample pipelines the worker has not made yet, as
  a player's window does, instead of waiting for them: "Shadow pass", `render_pipelines_msaa4_shadow_live_decline`).
- **Start-up** is not slower: the worker makes the 7 clear pipelines and the 17 keys in about 3 ms (40 ms once on a
  fully loaded machine; 110 ms the first time with a driver cache that did not have the clear pipelines yet) while the
  renderer and the game start. Measured (on the test PC, 10 alternating runs each): process
  start to the end of frame 30, headless `--virtual-time` median 777 ms (0.2.0: 790 ms), in a hidden window in real
  time median 1798 ms (0.2.0: 1800 ms). A time attack session (title_to_race.txt to frame 4700, `--perf`) made 11
  pipelines on the game thread in 0.2.0 (1.9 ms, the driver's cache warm) and 0 now, also without
  `FZGX_PIPELINES=wait`: the worker is done before the game draws.
- **OpenGL** has nothing of this and needs none: nothing is compiled while the game plays. `create_programs`
  (gl_draw.cpp) compiles the shaders and links the four GX programs (z texture x wide lines) and the copy program when
  the renderer starts, the UI overlay's program is linked at `overlay_init`; blending, depth, masks and topology are
  plain GL state set per draw. (A GL driver may still recompile a program internally for a state it bakes in; we
  cannot see that, and the logs show no sign of it.)
- **Tests**: `render_pipeline_list` (the key keeps every pipeline state; the clear slots; the learned list: load, add,
  another key layout, a damaged file, a cut-off last line, a folder in its place, a non-ASCII folder; no GPU),
  `render_pipelines_prebuilt` (title_to_race.txt to frame 4400, the start of its time attack race at about frame 4195,
  headless with `FZGX_PIPELINES=wait`: the worker's line and "[perf] pipelines created 0" - no draw's and no clear's
  pipeline made on the game thread -, no learned key; about 5 s alone). Comparisons of two runs' save folders
  (tests/scenarios/compare_runs.cmake: the `*_gl_same` tests) leave `vulkan_pipelines.txt` out: only Vulkan runs write
  it.

## No-regression check for Vulkan

The OpenGL backend must leave Vulkan (the default) exactly as it was: the same pictures byte for byte, the same game,
the same speed, and no change under `src/render/vulkan/`, `src/render/shaders/`, `src/render/gx/` and `src/game/`.
`tools/render/vk_guard.py` checks this against a reference recorded from a build of an earlier commit. **The
references** are recorded from the clean-copy build of the last release on the test PC and kept outside the
repository: one for Vulkan and one for OpenGL (recorded and compared with `--exe-args="--renderer opengl"`; the tool
then requires OpenGL instead of Vulkan in the runs' `gpu:` lines); 18 scenarios, 1832 pictures. A driver update can
change race pictures (one update changed 7 pictures of time_attack, grand_prix and unlocked_240 for the same
program): after one, record the references again from the base commit's build before comparing. A version that
changes pictures or sound on purpose lists them in a known file (`--known-file`) and gets new references once the
change is accepted. The program is `ProjectZero.exe` since 0.1.9 and `fzgx.exe` before: vk_guard finds either.

```
python -I tools/render/vk_guard.py protected <base>       # git diff --stat of the four paths (+ new untracked files): must be empty
FZGX_DATA=<data> python -I tools/render/vk_guard.py compare <reference.json> \
    <build> [--only A,B] [--no-perf] [--keep] [--known-file F] [--write-differences F]
FZGX_DATA=<data> python -I tools/render/vk_guard.py compare <reference_gl.json> \
    <build> --exe-args="--renderer opengl"      # the same on OpenGL
python -I tools/render/vk_guard.py diff <reference.json> <candidate.json> [--known-file F] [--write-differences F]
FZGX_DATA=<data> python -I tools/render/vk_guard.py record <base build> <new reference.json> [--exe-args=...]   # re-record
python -I tools/render/vk_guard.py list                   # the scenarios;  pixdiff A.png B.png: how two frame dumps differ
```

- **What runs** (`list`; about 10-12 minutes with 4 runs at a time - `gp_cup_end` alone takes 5-8 - then 2 minutes
  of perf runs alone): 20 headless virtual-time sessions with the command lines of their ctests and frame dumps - boot /
  title / attract race, the boot's first 24 frames each dumped (`boot_logo`, 0.5.0: the Nintendo / SEGA start-up logo;
  no other scenario dumps a frame before 50), garage and emblem editor, pilot profiles and machine viewer, time attack,
  Grand Prix (30 machines), VS 2 and 4 players, story chapters 1 and 8 with their movies, a pilot's ending movie, the
  game's Wide Screen, ultrawide 32:9 (Grand Prix, HUD at the edges) and 21:9 (4 players), the in-game menu over a race
  (internal scale 2x -> 3x) and at the title (21:9), unlocked 240 pictures a second (the interpolated `frame_<F>_<i>`
  pictures), the end of a whole Grand Prix cup (`gp_cup_end`, 0.7.0: grand_prix_cup.txt from its fifth finish, every 150
  frames - the total ranking, the winning ceremony, the interview, the reward notices; 5-8 minutes alone), the ending
  and credit screens (0.8.0: `story_ending`, story_chapter9.txt from its last lap, every 200 frames - MISSION CLEAR,
  the movie story09B, the staff credits; `gp_master_ending`, gp_ending_captures.txt from frame 67500, every 100 frames -
  the Master staff roll's six photos CAP01..CAP06 and the notices; new in 0.8.0, so recorded and compared from the
  first references that hold them) - plus
  `test_gx_scene` and `test_gx_scene --wide` (`FZGX_TEST_DUMP`): 1832 pictures in the 0.4.0 references (without
  `boot_logo`). Each scenario records the SHA-256 of every picture, of the audio output, of the memory card files, the
  renderer's statistics line of the last frame, whether the script reached its end, and the SHA-256 of its input scripts
  (a changed script needs a new reference from the base build).
- **A new scenario** (one the reference does not hold, such as `boot_logo` against the 0.4.0 references): `compare` runs
  and records it, prints "not in the reference (a new scenario: recorded, not compared)" and compares it once a
  reference holds it; only a failed run of it counts.
- **Perf**: `grand_prix.txt` race frames 5000..11200 with `--perf-csv`, headless in virtual time (the frame's wall time
  = game + renderer CPU + GPU waits), three runs, the median of frame time mean / p50 / p99, renderer CPU and GPU time.
- **Result**: exit 0 = no regression; 1 = a picture / sound / save / statistics difference, a failed run or a run that
  did not use the reference's graphics API (against a Vulkan reference: a `gpu:` / `rendering:` line naming OpenGL;
  against an OpenGL reference: one that does not), with the first differing pictures of each scenario
  (its run folder is kept; `--keep` keeps the dumps; the base build's dumps: `record ... --only NAME --keep`); 2 = only
  perf slower than the noise band. Since headless and scripted runs never fall back to OpenGL (docs/SETTINGS.md
  "Graphics API"), a build whose Vulkan cannot start fails every scenario instead of passing on OpenGL.
- **Known differences** (`KNOWN_DIFFERENCES` in the tool: scenario, picture or pattern, reason): pictures that differ
  from the reference on purpose. The picture is a file name or a compiled pattern (`re.compile`, matched against the
  whole name); the names `[stats]` and `[audio]` stand for the renderer's statistics line and the audio output (only
  an entry naming them exactly matches, never a pattern). `compare` / `diff` print each as "known: <picture>:
  <reason>" under its scenario (more than three with the same reason: their number, the first three names and the
  reason once), count it as no regression, and end with "N known difference(s) skipped" (per scenario: the page, or
  the number of pictures and `[stats]` / `[audio]`); everything else stays strict (every other picture of the
  scenario, its sound, cards, statistics line and script end; a known picture that is missing or new is still a
  difference); `--no-known` compares them too. Only UI pages belong in the tool's list (0.2.0 also had the
  interpolated pictures of the unlocked scenario, which the v0.2.1 references hold) - never a game picture.
- **A version's intended differences** (since 0.5.0) go in a **known file** of the work folder, never in the tool's
  list: `--known-file FILE` (compare, diff; record keeps the file's entries in the record as `known_file`, what a
  reference was recorded with) is a JSON list of `{"scenario": NAME, "picture": P, "reason": TEXT}` with P a picture's
  file name, `re:PATTERN`, `[audio]` or `[stats]`, added to the tool's list for that run only. Every entry needs a
  reason (an empty one stops the tool); entries that matched no difference are printed as information.
  `--write-differences FILE` (compare, diff) writes every difference the tool's list does not hold - each differing
  picture by its name, `[audio]`, `[stats]` - per scenario in that format, one entry a line, with the known file's
  reason or an empty one: fill in the reasons (picture by picture, no blanket pattern) and the file is the known file.
  The memory cards, the script's end, a test's summary, missing or added pictures and failed runs can never be known.
  0.5.0: `intended_v050.json` (the console's sprite order and random detune of race sound effects against the 0.4.0
  references). The tool's list now:
  - the in-game menu's Graphics page dumps `menu_overlay/menu_graphics.png` and `menu_ultrawide/menu_wide_graphics.png`
    (the line "In use: Vulkan on <GPU>" under the graphics API, c306816, moves the rows below it down; and the version
    text names the build, so an uncommitted or later build always differs there; since 0.1.9 also the page header
    "Project Zero", the frame-rate counter's rows and with them the page's scroll bar; 0.4.0 adds its new rows).
  - Gone in 0.5.0: 0.4.0's one exception to "never a game picture": `menu_overlay`'s race
    pictures after its menu's 2x -> 3x (`frame_004450` .. `frame_005000`) and its renderer statistics line (`[stats]`):
    the machines' shadows drawn again at 3x ("Shadow pass", "Live"), checked then against the 0.3.0 references. The
    0.4.0 references hold them, and the entries hid real changes of those pictures (0.5.0's sprite order).
- **0.3.0, the sharp picture** (2026-11-09): the display copies lose the deflicker filter ("Display copies: the
  deflicker filter"), so every game picture differs from the v0.2.1 references on purpose. Checked by comparing with
  `--exe-args="--deflicker"` (the console look again): Vulkan and OpenGL exit 0, every hash identical but the 2 known
  pages - the change touches nothing but the filter. The anti-aliasing work compares with references recorded from
  that commit (the sharp default), where the options switched off must be
  identical.
- **0.2.0**: from 0.2.0 on `src/render/gx/` (interp.cpp) and `src/game/` change on purpose (the tags); `protected`
  lists them. What must stay unchanged is `src/render/vulkan/` and `src/render/shaders/` (and `src/render/gl/` but for
  a GL-specific need).
- **0.1.9 check**: the 0.1.9 tree against both a797cd5 references: Vulkan
  exit 0 (18 scenarios / 1758 pictures, sound, cards and statistics identical but the 2 known pages; perf frame mean
  3.020 -> 3.084 ms +2.1 %, p50 +2.0 %, p99 +8.5 %, renderer +0.8 %, GPU +2.4 %), OpenGL exit 0 (every hash identical
  but the same 2 pages; frame mean 2.713 -> 2.680 ms, renderer +0.3 %). The 2 known pages looked at on both APIs: only
  the header, the version text, the counter's rows and the scroll bar differ.
- **Stability**: the base build against its own reference twice: every hash identical in all
  18 scenarios (no scenario had to be dropped). Perf medians of the three sets up to 5.0 % apart (frame mean 2.73-2.87
  ms; p50 3.7 %, renderer 5.7 %, GPU 2.3 %) and 14.9 % for p99 (5.04-5.79 ms), single runs up to 32 % slower while
  other builds ran: the band is 10 % (25 % for p99, at least 0.05 ms; `--perf-band`, `--perf-ms`); only slower
  counts. A perf-only failure: run `--only perf` again on a quiet machine.

## OpenGL backend

`src/render/gl` implements the same `Backend` with OpenGL 4.1 core (the fallback for older drivers; the code is portable:
context and window through SDL3, no WGL / GLX / CGL calls). `render::Config::backend = BackendKind::OpenGL` selects it
(`ProjectZero --renderer opengl`, or `[graphics] backend = opengl` for a player at the screen; headless and scripted runs use
Vulkan unless `--renderer` says otherwise); `render::backend_name()` names the running API. Vulkan stays the default and
its code path is unchanged: nothing under `vulkan/`, `shaders/`, `gx/` or `src/game` changed for OpenGL.

| file | what |
|---|---|
| `gl_loader.h/.cpp` | our own loader: one pointer per GL function the backend calls (X-macro lists, required and optional), loaded with `SDL_GL_GetProcAddress`; types and constants from `<GL/glcorearb.h>` (no GL library is linked) |
| `gl_internal.h` | `GlBackend`, the streaming `Ring`, the per-context `Ctx` (its VAOs / FBOs and `State` cache), the thread model |
| `gl_device.cpp` | contexts, feature detection, the EFB, present / commit, readbacks, peeks, thumbnails, GPU timing, device info |
| `gl_present.cpp` | presents to the window: the composed picture (0.4.0: with the window passes, "The window's picture"), the presenter thread that swaps the buffers, `present_ready`, `read_window_rgba` |
| `gl_draw.cpp` | programs, samplers, textures, streaming rings, draws, clears, copies, the state cache |
| `gl_overlay.cpp` | the UI overlay (launcher, in-game menu, frame-rate counter): Dear ImGui's draw data drawn by the backend's own small renderer (ImGui's GLSL 410 program, no GL state reads; `imgui_impl_opengl3` only registers it), `present_paused`, `render_overlay_rgba` |
| `gl_interp.cpp` | frame interpolation (docs/FRAMERATE.md): the second EFB (`set_replay_target`), static buffers |
| `gl_msaa.cpp` | edge smoothing ("Anti-aliasing"): the multisampled renderbuffers, their resolve (`glBlitFramebuffer`), the sample count the driver accepts |
| `shaders/` | `gx.vert`, `gx.frag` (+ `ZTEX`), `copy.vert`, `copy.frag`: GLSL 410 copies of `src/render/shaders`; `gx_line.geom` (OpenGL only: wide lines); `adapted_from.txt` |
| `CMakeLists.txt`, `embed_glsl.cmake`, `check_shader_sync.cmake`, `check_embed_glsl.cmake` | glslangValidator checks every linked program variant at build time (plain GLSL rules: no `-V`), the sources are embedded as raw string literals (post-process smoothing's with their `#include` lines expanded); ctests `render_gl_shader_sync`, `render_gl_embed_includes` (every `#include` line expanded, also two on consecutive lines) |

**Linux: the two drivers may round differently.** On Windows (NVIDIA) the OpenGL pictures are byte-identical to
Vulkan's. Mesa's drivers compile the same math along two paths (GLSL for OpenGL, SPIR-V for Vulkan) and may round some
of it differently in the last bit. On the Steam Deck (AMD, radeonsi and RADV) the last picture of the time attack
session (the Select Game Mode menu) differs in 0.97 % of its pixels: 1 level along soft 2D edges, and 10 single pixels
at panel corners by up to 69; the memory cards, settings and audio are identical. On Mesa's CPU drivers (llvmpipe,
lavapipe) a few scene test pictures differ by 1 to 4 levels. So on Linux `scenario_title_to_race_gl_same` compares the
pictures within rounding (`tests/scenarios/compare_gl_runs.cmake`: at most 0.01 % of a picture's pixels by more than 8
levels), the rest exactly; the scene tests' `*_gl_same` stay exact (the Steam Deck passes them).

**Two versions of the shaders.** A change to `src/render/shaders/X` needs the same change in `src/render/gl/shaders/X`,
then the Vulkan file's new SHA-256 in `src/render/gl/shaders/adapted_from.txt`: ctest `render_gl_shader_sync` fails
until then (it prints the hash). `clear.frag` has no GL copy (OpenGL clears with `glClear`), its entry still makes a
change to it fail the test. The GL copies differ only in declarations: `#version 410 core`; the uniform blocks `VU` /
`PU` (gx/uniforms.h, std140, unchanged) bound to 0 / 1 with `glUniformBlockBinding`; the sampler array `tex[8]` set to
units 0..7 (`glProgramUniform1iv`); the varyings as one interface block `Varyings` without instance name (the
geometry shader passes it on); `gl_VertexID`; plain uniforms instead of push constants (`copy.frag` `pc`); the clip
space z and `u_ysign` below.

**Linux: `gx_linux.frag`.** The Linux build compiles `gl/shaders/gx_linux.frag` instead of `gx.frag` (gl_draw.cpp
`kGxFrag`; embedded and checked only there, gl/CMakeLists.txt). It is `gx.frag` with the TEV combiners' inputs chosen
by two functions (`tev_color_input`, `tev_alpha_input`) instead of the arrays `ci[16]` / `ai[8]` indexed with the
stage's selectors: NVIDIA's Linux OpenGL compiler keeps such arrays in local memory, and the scene cost the GPU four to
five times what Vulkan needs (title_to_race.txt headless, race frames 1741-2100, an NVIDIA card: 12.2 ms a frame at
8x against Vulkan's 2.7 ms; 3.5 ms with the functions; at 4x 3.8 ms, then 1.5 ms like Vulkan's 1.4 ms). In a window at
4x with MSAA 2x, the unlocked frame rate and a 3440x1440 display at 175 Hz the GPU went from always busy (the game at
35-40 frames a second) to about a fifth busy (60). The pictures are the same (every 50th frame of title_to_race.txt to
frame 6000, 120 dumps at 2x: identical files; the tiers' OpenGL tests pass). `adapted_from.txt` lists it under the
Vulkan `gx.frag` too, so a change there makes `render_gl_shader_sync` ask for both copies. Windows keeps `gx.frag`.
macOS uses `gx_linux.frag` as well.

**How Vulkan's rules map to OpenGL**
- *EFB orientation*: the EFB (RGBA8 + `GL_DEPTH_COMPONENT32F` textures on an FBO, `scale_x` x `scale_y` times 640x528,
  `set_scale` makes it again) is stored top row first exactly like the Vulkan image: the vertex shader flips y as for
  Vulkan and viewports / scissors get Vulkan's numbers (GL's window y counts rows from row 0 as Vulkan's framebuffer y
  does). EFB copies, peeks, readbacks (`glReadPixels` rows come out top-down) and thumbnails need no flip; only the
  present to the window flips (`glBlitFramebuffer` into the default framebuffer, whose row 0 is its bottom row).
- *Front faces*: GX clockwise on the y-down screen = Vulkan `FRONT_FACE_CLOCKWISE` = `glFrontFace(GL_CCW)` for the same
  rows (GL's polygon area has the opposite sign of Vulkan's).
- *Clip space*: with clip control (4.5 / ARB_clip_control) `glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE)` and Vulkan's z
  (`FZGX_CLIP_ZERO_ONE`, with the same 1e-7 near pull); plain 4.1: z' = 2 z - w, the same depth after the viewport
  transform up to rounding. Viewports are float (`glViewportIndexedf`), depth range clamped to [0, 1] as Vulkan's; a
  negative viewport height (Vulkan allows it) becomes a positive one with `u_ysign = -1` in the vertex shader.
- *Raster state*: blend factors / equations (subtract = reverse subtract), constant destination alpha by dual-source
  blending (`gx.frag -DDUAL_SRC`: the constant as the alpha, the TEV's alpha as the second output; "Constant
  destination alpha"; no GL blend uses the blend constant), logic ops (`glLogicOp` on the unsigned-normalized EFB;
  blending is off then), colour / alpha / depth masks, depth function (GXCompare = GL's order), cull; a state cache per
  context skips redundant calls. Shader variants as in Vulkan: z texture (`gx.frag -DZTEX`), constant destination alpha
  (`-DDUAL_SRC`) and, OpenGL only, wide lines; the alpha test is always in
  `gx.frag` (`RasterState::alpha_test` selects no variant in either backend).
- *Lines and points*: forward-compatible core contexts have no lines wider than one pixel, so lines wider than that go
  through `gx_line.geom` (rectangles centred on the segment; on the test PC they match Vulkan's wide lines best - minor
  axis parallelograms and capped rectangles differed more); points use `gl_PointSize` (`GL_PROGRAM_POINT_SIZE`). As
  Vulkan clips a line before it widens it, the geometry shader cuts a segment that crosses the near plane there first
  (with its varyings): the end behind the eye turned the rectangle around before (part 2: the speed and lightning lines
  around the machine in a race differed in up to 0.6 % of a picture's pixels; now as Vulkan's).
- *Clears*: `glClear` inside a scissor rectangle with the channel masks: the exact colour and depth values (Vulkan draws
  a triangle with the same values).
- *Copies*: the copy shader into the destination texture on an FBO (EFB colour sampled linear, depth nearest); a copy
  repeated to its destination overwrites the texture (GL orders it after the draws before it). Display copies stay as
  textures keyed by the XFB pointer (at most 6) with their `EfbCopy::aspect`; present letterboxes / stretches them into
  the window (linear or nearest blit) with the diagnostics square, then `SDL_GL_SwapWindow`.
- *Samplers*: sampler objects with Vulkan's parameters (always a mipmap mode; without mipmaps LOD range [0, 0];
  anisotropy 2 / 4 - up to 16 with the texture options, "Texture options" - with 4.6 or
  ARB/EXT_texture_filter_anisotropic, none on the plain 4.1 path; the LOD bias within `GL_MAX_TEXTURE_LOD_BIAS`);
  textures have `GL_TEXTURE_MAX_LEVEL = levels - 1` (immutable storage when ARB_texture_storage exists).
- *Streaming*: vertices + indices share a 64 MB ring (base vertex addressing), uniform blocks a 16 MB ring (both blocks
  of a draw in one write), re-uploaded only when `DrawCall::vu_version` / `pu_version` change or the ring moved on to
  another quarter. Each ring has four fenced quarters: an allocation never spans two, a quarter is written again only
  after the GPU passed the fence of its previous lap, and a quarter is fenced only after the last draw that reads it
  (moving on to another quarter makes the next draws write their uniform blocks again, `Ring::epoch`). With
  ARB_buffer_storage the rings stay mapped (persistent, coherent), the CPU copies into them and each draw is issued at
  once. The plain 4.1 path (no persistent mapping) draws in *batches*: `draw` works out the draw (`DrawCmd`: program,
  offsets, viewport, scissor, raster state, textures and samplers) and copies its vertices, indices and uniform blocks
  into a CPU staging copy of each ring's range (`Ring::stage`); `flush_batch` writes each ring's range with one
  `glBufferSubData`, then issues the recorded draws in order (`issue_draw`, the same GL calls as the persistent path's
  draws) and fences the quarters left behind meanwhile. A batch ends after 64 draws (the driver gets the frame's work as
  it is drawn) and before everything that must see the draws in order: clears, copies, peeks, readbacks, presents and
  commits, `set_replay_target`, `set_scale`, an upload to or destruction of a texture a pending draw samples
  (`Tex::batch_mark`), the destruction of a static buffer, the UI overlay's own pictures, a ring leaving its quarter,
  the end of a call from another thread (on that context), shutdown. Measured before the batches (9000 frames of
  title_to_race.txt, headless, virtual time): persistent 14 s, unsynchronized maps per draw 33 s, `glBufferSubData` per
  draw 46 s (also with orphaning instead of fences), maps without invalidation 68 s; Vulkan 12 s. For the batches (Grand
  Prix race, ~720 draws a frame, headless): one unsynchronized map per batch, written directly, cost 0.1-0.5 ms per map
  (the driver maps a big range slowly), the staging copied through a map 2.5 ms a frame, `glBufferSubData` of the
  staging 0.4-0.7 ms a frame (kept); batches cut only by copies and presents made the frame's last batch large (frame
  4.8 ms), at most 256 draws a batch 3.42 ms, 128 3.19 ms, 64 3.12 ms, 32 3.10 ms (kept: 64).
- *Frames in flight*: at most two (a fence per present, waited for two presents later), as the Vulkan backend's two
  frame contexts: a headless run has no buffer swap that would hold the CPU back (a first plain path that orphaned its
  rings grew the video memory by 3 GB in a headless run without it).
- *Presents* (`gl_present.cpp`): with vertical sync `SDL_GL_SwapWindow` can wait - for the display, for the driver's
  queue of shown pictures, for the GPU to finish the picture - and did so on the game's thread (3.0 ms a frame at fixed
  60, 4.9 ms per interpolated picture at a 60 Hz display; at a faster display unlocked the game itself fell to ~39 game frames a
  second on the full path and to a crawl on the plain path: **Speed** below). Vulkan's present only queues the image (`vkAcquireNextImageKHR` waits only
  when every swapchain image is queued, and `present_ready` asks without waiting). So the swap runs on a thread of its
  own, the *presenter*, with a third context of the share group (made with the others, a window only): the game's
  thread composes the window's picture (black bars, the display image letterboxed and flipped, the indicator square,
  the UI overlay; the window dump is read from it) into one of three window-sized images, fences it and, at the end of
  the present (after the frame's last GL calls), queues it; the presenter waits for the fence on the GPU
  (`glWaitSync`), blits the image into the window's back buffer and swaps, then fences its blit (the game's thread waits
  for that fence on the GPU before it composes into the image again). At most one picture waits in the queue while the
  presenter swaps the one before (Vulkan's FIFO with three images: one shown, one queued, one drawn): `present_ready()`
  is false while one waits (the frame pacer tries again 0.25 ms later or drops the deadline, as with Vulkan), and a
  present then waits until the presenter takes it - the vertical sync's rate limit of loops that present on their own
  (the in-game menu's `present_paused`). The swap interval is set on the presenter's context. `shutdown` (and an
  `atexit` handler for programs that end through `std::exit`, such as `ProjectZero --frames`) lets the presenter show what is
  queued and stops it before the contexts go; without a window, or when its context cannot be made, the game's thread
  swaps as before (also with `FZGX_GL_NO_PRESENTER=1`, for measurements). The context's *health* is asked once a second
  (every 60 presents): `glGetError` (without KHR_debug) and `glGetGraphicsResetStatus` wait for the driver's own
  thread to catch up with the frame's commands, ~0.2 ms each at every present (most of what was left of the present's
  time at fixed 60 once the swap had moved to the presenter).
- *Peeks*: the first peek after a draw or clear reads the whole colour and depth EFB back (`glReadPixels` into a pixel
  pack buffer: colour RGBA8, then depth as floats), which stays mapped for reading; later peeks read single pixels of the
  mapping until the next draw or clear (as Vulkan's host-visible copy; no copy of the whole picture into CPU memory, ~10
  MB at scale 2). The depth float becomes the 24-bit value with Vulkan's formula (`z * 16777215 + 0.5`, clamped), from
  the same 32-bit float depth buffer: the same values for the same pixel. *Thumbnails*: blit + `glReadPixels` into a
  pixel buffer with a fence, collected at a later present without waiting. *GPU time* (`--perf`): `GL_TIMESTAMP`
  queries at the frame's first command and at its present (the time span on the GPU, idle gaps included: not the same
  measure as Vulkan's command buffer times).
- *EFB copies*: every format and conversion of the Vulkan copy shader (the same `copy.frag` code: intensity, Z formats,
  the 2x2 box of mipmap copies with `sx/2, sy/2`, `efb_alpha`); `reuse`: a copy of the size of the old texture
  overwrites it in place - GL executes commands in order, so draws issued before still read the old picture, as after
  Vulkan's barrier (render test scenes: every copy picture byte-identical to Vulkan's).
- *UI overlay* (`gl_overlay.cpp`): `present` / `present_paused` draw the UI (launcher, in-game menu, frame-rate
  counter) into the window's picture after the game picture and the indicator, before the swap (never into dumps or
  readbacks); `render_overlay_rgba` draws it into a texture (rows flipped: ImGui draws y up). The draw data is drawn by
  the backend itself, not by `ImGui_ImplOpenGL3_RenderDrawData` (2026-11-02): that one reads about 25 pieces of GL state
  (`glGetIntegerv` / `glIsEnabled`, to restore them) and makes and deletes a vertex array object at every call, and with
  the test PC's driver each of the two makes the driver catch up with all the work queued before it (0.6 ms a call; the
  frame-rate counter cost about 1.5 ms a present in races, docs/SETTINGS.md). The own renderer reads no GL state: it sets
  what it needs through the state cache (blending source-alpha-over with alpha one-minus-source-alpha, no culling, depth
  test, logic op, all colour channels, the scissor per command, the viewport over the target, unit 0's texture with the
  sampler `linear_clamp_` - ImGui's sampler parameters - and its program and vertex array), so the cache stays right and
  needs no reset; state the backend never changes (stencil, primitive restart, polygon mode, sRGB, dithering off) is as
  ImGui sets it. It draws exactly what ImGui's renderer drew: ImGui's GLSL 410 program text, the `ImDrawVert` attributes,
  ImGui's orthographic projection (clip origin lower left), its scissor rectangles, one `glDrawElementsBaseVertex` per
  command (ImGui's sampler callbacks map to `linear_clamp_` / `nearest_clamp_` / the texture's own; a callback of the
  program's own would reset the cache). Objects: the program once (shared by the contexts); per context
  (`Ctx::ui_vao`, `ui_vbo`, `ui_ibo`) a vertex array and a vertex and an index buffer made at the first draw there, both
  buffers orphaned (`glBufferData`) at every draw and all draw lists written into them one after another (one draw call
  per command, base vertex / first index offset by the lists before); the same on the plain 4.1 path. ImGui's textures
  (the font atlas and the glyphs ImGui 1.92 adds while the UI runs) are created / updated / destroyed by the backend too
  (`ui_update_texture`: RGBA8, linear, clamped - `ImGui_ImplOpenGL3_UpdateTexture`'s format and parameters, without its
  three state reads; deleted names are forgotten by both contexts' caches). `imgui_impl_opengl3` still registers the
  renderer with ImGui (`Init`: the backend flags, the largest texture size; `Shutdown`); its own objects (made by its
  `NewFrame`) are never made. Pictures: the launcher's 8 pages (`--ui-dump`), the in-game menu's 8 pages over a race
  (`render_overlay_rgba` dumps and the window picture) and the frame-rate counter in the window (181 window pictures of
  `tests/app/fps_counter.txt`) are byte-identical to ImGui's renderer's (`FZGX_GL_IMGUI_DRAW=1`), with and without
  `FZGX_GL_PLAIN41` (counter pictures whose numbers differ between two runs differ only inside the counter's box). Cost:
  below ("Speed"). The app starts ImGui's SDL3 platform side for OpenGL (src/app/ui).
  Tests: `render_ui_overlay` (Vulkan) / `render_ui_overlay_gl` (+ `_plain41`): a UI frame with rectangles, text and a
  line, checked pixel by pixel; `render_ui_overlay_compare`: Vulkan's and OpenGL's UI pictures are byte-identical;
  `render_ui_overlay_gl_window`: the UI over presented pictures and `present_paused` in a hidden window, the GX pictures
  drawn after it unchanged (42 checks).
- *Frame interpolation* (`gl_interp.cpp`, docs/FRAMERATE.md): `set_replay_target` swaps in a second colour + depth
  texture pair of the same size (with edge smoothing also a second pair of multisampled renderbuffers; given back
  outside a replay by `drop_replay_target` when the interpolation is switched off - a switch to the fixed 60 frame
  rate, `render::set_interpolation(false)` - and by `set_scale` when the internal resolution or edge smoothing changes;
  made again by the next replay), as Vulkan swaps its images;
  each context has two EFB framebuffers (`efb_fbo`: one per texture pair, recognised by `Tex::serial` because GL reuses
  deleted texture names), so switching is a framebuffer bind. Static buffers: a `GL_STATIC_DRAW` buffer mapped
  (`GL_MAP_INVALIDATE_BUFFER_BIT`) while the recorder writes it, unmapped by `finish_static_buffer` (the driver moves it
  to video memory), drawn through a vertex array of its own (`Ctx::vao_static`, its attributes re-pointed only when
  another buffer is drawn from: once per replay), deleted at once by `destroy_static_buffer` (GL keeps it until the
  draws issued before are done); the plain 4.1 path uses the same calls. `commit` = present without the buffer swap;
  `present_ready`: false while a picture waits for the presenter thread (*Presents*).
- *Context loss*: the contexts ask for reset notification (`SDL_GL_CONTEXT_RESET_NOTIFICATION` = lose context; made
  without it when the driver refuses), and every 60th present asks `glGetGraphicsResetStatus` (4.5 / KHR /
  ARB_robustness; without it a `GL_CONTEXT_LOST` from `glGetError` counts): a lost context is reported once in the
  session log ("the OpenGL context was lost ... the picture stops", with the cause when the driver says it) and every
  later renderer call does nothing, as the Vulkan backend after `VK_ERROR_DEVICE_LOST`. GL errors: below.
- *Threads*: a GL context is current on one thread at a time and cannot be taken from a thread that blocks. The renderer
  is called from the thread that runs game code (the baton): the main thread, which owns the main context, or - for the
  VI's retrace (present, frame dumps) - a game thread such as the background JPEG decoder of `bg_common.c` while the main
  thread waits. Such calls make a second context (created with the main one, sharing its objects; FBOs and VAOs are per
  context) current for the call and release it afterwards (`GlBackend::Scope`); the main context fences + flushes after
  every display copy and present, the second waits for that fence; its own work is fenced when it is released and the
  main context waits for it at its next call. The first such call writes one line to the session log. Limitation: from
  another thread only work up to the main thread's last display copy / present is guaranteed visible (all the game does
  there). Linux: EGL (Wayland, and SDL's other EGL video drivers) binds a window's surface to one thread at a time, so
  the second context is made current with a hidden 1x1 window of its own, and while the presenter thread runs the main
  context gives it the game's window and is current with another hidden window (the game's thread then only composes
  into the presenter's images); on X11 (GLX) and Windows every context uses the game's window.
- *Headless*: the backend starts SDL's video subsystem itself and owns a hidden 1x1 window that carries the context.
- *Optional features*: clip control, buffer storage, texture storage, KHR_debug, anisotropic filtering, reset status
  (robustness) - used when the
  driver offers them; `FZGX_GL_PLAIN41=1` turns every one off (the plain OpenGL 4.1 path: the fallback for older drivers);
  the GL tests run both ways (the plain path's whole time attack session, `scenario_title_to_race_gl_plain41`,
  in the full test tier only: docs/TESTING.md). *Errors*: with KHR_debug the driver's errors go to stderr (the session log; `FZGX_GL_DEBUG=1`: a debug
  context, synchronous output, every warning); without it `glGetError` at every 60th present (*Presents*: health).
- Development variables: `FZGX_GL_PLAIN41`, `FZGX_GL_DEBUG`, `FZGX_GL_VERBOSE=1` (version, features; the number of calls
  from other threads at shutdown), `FZGX_GL_WINDOW_DUMP=<file.png>` (what each present put into the window, the last one
  stays: checks of the window picture with `FZGX_HIDDEN_WINDOW=1`; a name with `%d`, e.g. `ui_%d.png`: only the presents
  with the UI overlay, numbered - the in-game menu over the paused game), `FZGX_GL_FAIL_AT=<stage>` (`init` fails right
  after its `context`, `features`, `buffers`, `programs` or `efb` stage, as a driver refusing something there would:
  the failed start's clean-up and the fallback to the other API in the same process, `render_gl_init_failure`),
  `FZGX_GL_NO_PRESENTER=1` (the game's thread swaps the window's buffers itself, as before the presenter thread:
  measurements); `FZGX_GL_VERBOSE=1` also prints the plain path's draws per batch and the presenter's time in the swaps
  at shutdown; `FZGX_GL_IMGUI_DRAW=1` (the UI overlay drawn by `ImGui_ImplOpenGL3_RenderDrawData` as before 2026-11-02,
  the state cache reset after each use: pictures and times to compare with), `FZGX_GL_UI_TIMING=1` (the CPU time of
  every overlay draw, printed for every 600 draws and at the UI's shutdown: "render: OpenGL: ui: N overlay draws (own
  renderer), ms a draw: mean, median, p90, p99, max"), `FZGX_GL_EDGE_ALIASED_BLENDS=1` (with edge smoothing: the
  blended draws rasterised without multisampling, so that runs are identical to the bit: "Edge smoothing", "OpenGL: one
  level at a few edges").
- *Resources* (render.h `resources()`, `--mem-log`): textures, display images, programs ("pipelines"), samplers and
  their bytes as Vulkan counts them; OpenGL has no memory blocks of its own (the driver allocates every object), so the
  "GPU memory blocks" are the backend's long-lived objects (EFBs, white and thumbnail textures, the two rings, the
  pixel buffers, static buffers, edge smoothing's renderbuffers): their number stays flat over a session (counting
  every texture there made `tools/perf/longplay_report.py` flag the attract loop's course changes as growth). GL keeps a
  deleted texture or renderbuffer alive while a framebuffer object that is not bound still holds it, in either
  context: when an EFB is destroyed, the framebuffer objects that hold its images (the EFB's two, the resolve's) let
  them go - at once on the current context, the other context at its next call (`forget_efb`,
  `release_attachments`); before, the last multisampled EFB's resolve textures stayed allocated after edge smoothing
  was switched off.
- *Host threads* (0.8.1): the test PC's OpenGL driver with its threaded optimization keeps about 60-70 KB for every
  host thread that ever ran in the process, also after the thread has ended. The game starts a thread for every frame
  of a race start (the gate panel's picture decoder), so the scheduler runs game threads on host threads used again
  (docs/ARCHITECTURE.md "Execution model: one game context at a time", docs/PROBLEMS.md P-921; before, OpenGL grew
  about 30 MB a race start, about 26 MB of it in the countdown).
  Code that starts a host thread per frame or per event would bring the growth back: ctest `app_gl_countdown_memory`
  (OpenGL in a hidden window, four race starts) and `sched` (the host threads counted) check it.

**Tests** (on the test PC; skipped with exit 77 / "no usable OpenGL 4.1 core context" without
OpenGL 4.1):
- `render_gx_scene_gl`, `render_gx_scene_gl_wide` and their `_plain41` twins (`FZGX_GL_PLAIN41=1`): Vulkan's 81 / 83
  checks plus 4 of an OpenGL-only scene that presents and reads back from another thread; the 31 pictures of the scenes
  both backends draw are byte-identical to Vulkan's, with and without the optional features (no tolerance needed):
  `render_gx_scene_gl_same`, `render_gx_scene_gl_wide_same` (+ `_plain41`) compare them file by file
  (tests/render/compare_scene_dumps.cmake).
- `render_ui_overlay_gl` (+ `_plain41`), `render_ui_overlay_gl_window`, `render_ui_overlay_compare` (the UI overlay,
  above; `render_ui_overlay` is the same frame with Vulkan).
- `render_gl_shader_sync`: a Vulkan shader changed without its OpenGL copy.
- `render_gl_init_failure` (+ `_plain41`; tests/render/test_ui_overlay.cpp `--gl-init-failure`): OpenGL made to fail
  after each stage of its start (`FZGX_GL_FAIL_AT`): `render::init` returns false and leaves nothing behind (no renderer,
  SDL's video subsystem stopped again), then Vulkan and OpenGL both start in the same process and draw (45 checks).
- `scenario_problem_report_gl`: the problem report (F12) on OpenGL - its screenshot and the thumbnails of the last 30 s
  (pixel buffers read without waiting), checked as `scenario_problem_report` checks Vulkan's.
- Scenarios with `--renderer opengl` (run_scenario.cmake `-DRENDERER=opengl`; the same input scripts and `# expect:`
  lines as the Vulkan ctests): `scenario_title_to_race_gl` (+ `_plain41`), `scenario_grand_prix_gl`,
  `scenario_versus_4p_gl`, `scenario_story_chapter1_gl` (prologue and chapter movies), `scenario_wide_screen_gl` (last
  frame 1707x896); each with a `_same` test: memory cards, settings and audio output identical to the Vulkan run's
  (title_to_race also its last frame, a 2D screen; the others' last frames are 3D pictures: compare_runs.cmake
  `-DEXCLUDE=^dump/`). The game does not notice the graphics API.
- Parity with `--renderer opengl` (tests/parity/*.cmake `-DRENDERER=opengl`): `parity_state_log_gl` (the time attack
  race is the original's, bit for bit: 601 of 601 frames against the original's digests), `parity_framerate_unlocked_gl`
  (the same at 240 pictures a second: 6367 interpolated pictures, every race frame still the original's),
  `interp_replay_identity_gl` (1591 replayed recordings, each equal to the game's own picture pixel for pixel, on
  OpenGL), `parity_ultrawide_gl` (a 32:9 Grand Prix race keeps the 16:9 run's game state, frame by frame).
- OpenGL runs are deterministic: the same frame dumps, sound and cards twice (unlocked_240 below, 211 pictures).

**OpenGL against Vulkan, frame by frame** (every scenario of `tools/render/vk_guard.py list`, the same command lines,
`vk_guard.py record <build> <out.json> --keep --no-perf` with and without `--exe-args "--renderer opengl"`, then
`python -I tools/render/compare_dumps.py <vulkan>/<name>/dump <opengl>/<name>/dump`; scale 2; "> 8" = the share of
pixels differing by more than 8 of 255 in a channel; the in-game menu's own UI page dumps are left out):

| scenario | pictures | identical | pixels differing (mean) | > 8 (mean) | > 8 (worst picture) | largest |
|---|---|---|---|---|---|---|
| boot_title (logos, title, attract race) | 90 | 27 | 3.67 % | 0.085 % | 1.93 % | 124 |
| menus_garage (garage, emblem editor) | 116 | 105 | 0.29 % | 0.003 % | 0.21 % | 22 |
| menus_profiles (profiles, machine viewer) | 110 | 84 | 0.58 % | 0.008 % | 0.23 % | 55 |
| time_attack | 125 | 30 | 5.16 % | 0.539 % | 2.40 % | 155 |
| grand_prix (30 machines) | 137 | 26 | 4.38 % | 0.160 % | 3.31 % | 122 |
| versus_2p | 86 | 23 | 4.66 % | 0.030 % | 0.48 % | 118 |
| versus_4p | 104 | 23 | 7.08 % | 1.207 % | 19.36 % | 107 |
| story_chapter1 (movies, mission) | 189 | 135 | 1.91 % | 0.051 % | 0.63 % | 103 |
| story_chapter8 | 107 | 59 | 3.90 % | 0.017 % | 0.86 % | 124 |
| movie_ending (Sofdec) | 134 | 119 | 0.48 % | 0.007 % | 0.23 % | 55 |
| wide_screen (16:9) | 112 | 36 | 3.56 % | 0.014 % | 0.23 % | 119 |
| ultrawide_gp (32:9, HUD at the edges) | 90 | 33 | 2.31 % | 0.011 % | 0.13 % | 124 |
| ultrawide_vs4p (21:9, 4 players) | 78 | 19 | 4.91 % | 0.688 % | 10.78 % | 101 |
| menu_overlay (in-game menu, 2x -> 3x) | 15 | 0 | 6.48 % | 0.879 % | 2.06 % | 122 |
| menu_ultrawide (21:9 from the menu) | 64 | 40 | 1.87 % | 0.162 % | 1.77 % | 103 |
| unlocked_240 (interpolated pictures) | 211 | 0 | 7.95 % | 0.974 % | 2.09 % | 155 |

What still differs, and why it is left: textures minified at grazing angles or with anisotropic filtering (track
surfaces in the distance, guard rails seen from above, Phantom Road's translucent cubes, whose additive faces sample
4x-anisotropic textures: 76 in Vulkan, 90 in OpenGL, 45 without anisotropy for the same pixel). The GPU and the
sampler parameters are the same (filters, LOD range and bias, anisotropy 2 / 4); the test PC's driver filters differently in
its OpenGL and Vulkan paths (no anisotropy value of OpenGL gives Vulkan's results; the same scenes without anisotropy
differ more), which an application cannot select. 2D pictures, menus, movies, copies, peeks and the UI are identical.
(0.4.0: the texture options' forced anisotropic filtering, up to 16x, widens this difference where it applies; their
tests check properties on each API, "Texture options".)
Fixed after this comparison: wide lines crossing the near plane (`gx_line.geom`, above). The UI page dumps of
the in-game menu were identical too (one pixel value differing by 1) until the app's Graphics page changed text.

**Speed** (`--perf-csv`, race frames 5000..11200 of grand_prix.txt with 30 machines, headless, virtual time: the
frame's wall time = game + renderer CPU + GPU waits; vk_guard's perf run, median of 3; the Vulkan row and the first two
OpenGL rows are the measurements of c306816, the "now" rows 2026-10-28 after the batches and the presenter, alone on
the machine, with the build before them measured again in the same session: full 2.58 ms, plain 6.03 ms):

| | frame mean | p50 | p99 | renderer CPU | of it: vertices / draws / textures / copies / present | GPU |
|---|---|---|---|---|---|---|
| Vulkan | 2.74 ms | 2.73 ms | 4.75 ms | 2.13 ms | 1.11 / 0.71 / 0.19 / 0.09 / 0.04 ms | 0.43 ms (command buffers) |
| OpenGL (c306816) | 2.58 ms | 2.53 ms | 4.79 ms | 1.98 ms | 1.13 / 0.45 / 0.20 / 0.02 / 0.18 ms | 2.55 ms (span, idle included) |
| OpenGL, plain 4.1 (c306816) | 6.01 ms | 5.85 ms | 12.5 ms | 5.33 ms | 1.13 / 3.12 / 0.29 / 0.29 / 0.51 ms | 6.0 ms (span) |
| OpenGL now | 2.46 ms | 2.41 ms | 4.65 ms | 1.85 ms | 1.11 / 0.46 / 0.20 / 0.02 / 0.06 ms | 2.44 ms (span) |
| OpenGL, plain 4.1 now | 2.73 ms | 2.69 ms | 5.14 ms | 2.10 ms | 1.12 / 0.69 / 0.21 / 0.03 / 0.05 ms | 2.72 ms (span) |

OpenGL with the optional features is as fast as Vulkan (draws 0.45 ms for ~785 draws: the state cache, persistent
rings, uniform blocks written only when they change, no glGet in a draw); its present lost the 0.12 ms of the health
queries at every frame. The plain 4.1 path (the fallback for older drivers) paid for two unsynchronized maps per draw (~4 us each; draws 3.1 ms);
with the batches (*Streaming*) it is 0.27 ms a frame behind the persistent path (draws 0.69 ms: the staging copy and
one `glBufferSubData` per ring and batch). Interpolated pictures (title_to_race.txt at 240 a second, headless, c306816):
OpenGL 1.17 ms per picture (replay 0.27, present 0.91), Vulkan 0.94 ms (0.21 / 0.73); the replays draw from static
buffers (no vertex uploads) in both (measured again, alone on the machine: OpenGL 1.56 ms, replay 0.36 /
present 1.21; Vulkan 0.87 ms, 0.24 / 0.63).

*In a window with vertical sync* (real time, a hidden window, title_to_race.txt to frame 6000, race frames 4400..5900,
`--perf --perf-csv`; the display at 59.97 Hz, so unlocked = 59.97 pictures a second, each an interpolated one; the
build before the presenter and after it one after the other, alone on the machine; "present" = the present's time on
the game's thread per frame, "interval" = between two presents to the window):

| | present | renderer CPU | frame p99 | interval sd / p1 / p99 | per interpolated picture (replay / present) |
|---|---|---|---|---|---|
| fixed 60, OpenGL before | 3.03 ms | 4.32 ms | 19.40 ms | 1.26 / 14.09 / 19.42 ms | |
| fixed 60, OpenGL now | 0.07 ms | 1.38 ms | 17.39 ms | 0.75 / 15.93 / 17.39 ms | |
| fixed 60, plain 4.1 before | 1.66 ms | 4.31 ms | 18.00 ms | 0.80 / 15.44 / 18.00 ms | |
| fixed 60, plain 4.1 now | 0.08 ms | 1.97 ms | 17.31 ms | 0.25 / 16.05 / 17.25 ms | |
| fixed 60, Vulkan | 0.15 ms | 3.12 ms | 17.27 ms | 0.25 / 16.14 / 17.25 ms | |
| unlocked, OpenGL before | | 3.25 ms | 18.83 ms | 0.91 / 14.70 / 18.62 ms | 5.68 ms (0.75 / 4.94) |
| unlocked, OpenGL now | | 2.88 ms | 17.67 ms | 0.81 / 14.53 / 18.90 ms | 1.07 ms (0.64 / 0.43) |
| unlocked, plain 4.1 before | | 4.80 ms | 18.39 ms | 0.84 / 15.14 / 18.29 ms | 6.20 ms (2.78 / 3.42) |
| unlocked, plain 4.1 now | | 3.40 ms | 18.21 ms | 0.76 / 14.60 / 18.64 ms | 1.56 ms (1.22 / 0.34) |
| unlocked, Vulkan | | 2.78 ms | 17.33 ms | 0.60 / 13.80 / 19.50 ms | 0.49 ms (0.28 / 0.21) |

The presenter's swaps took 4.5-4.6 ms each at fixed 60 and 6.0-6.2 ms unlocked (FZGX_GL_VERBOSE): the time the game's
thread waited before. No deadline was missed or dropped after the change (before: 4 and 7 missed unlocked); unlocked
on the plain path `present_ready` was false 34624 times (each a retry 0.25 ms later; none dropped). Earlier the same
day at the test PC's fast display (the presenter without the health change): unlocked the game itself fell to 25.7 ms a frame
on OpenGL before (4.7 ms per interpolated picture, 39 game frames a second) and to 154 ms a frame on the plain path
(p99 1.1 s), and ran at full speed with the presenter (16.70 / 16.68 ms a frame; 2.0 / 2.3 ms per interpolated
picture), at even present intervals on the display's refresh grid (mean 5.716 ms; sd 1.7-1.9 ms: the CPU's present times,
the display takes the queued pictures at its own vertical blanks).

*The UI overlay* (2026-11-02, the own renderer of `gl_overlay.cpp` against `ImGui_ImplOpenGL3_RenderDrawData`, which
`FZGX_GL_IMGUI_DRAW=1` still selects; a hidden 1920x1080 window, alone on the machine; "draw" = the CPU time of one
overlay draw with its texture uploads, `FZGX_GL_UI_TIMING=1`, mean / median of 600 draws):

| | ImGui's renderer | own renderer | plain 4.1: ImGui's | plain 4.1: own |
|---|---|---|---|---|
| in-game menu over a race (virtual time) | 3.40 / 3.64 ms | 0.013 / 0.009 ms | 3.36 / 3.66 ms | 0.013 / 0.008 ms |
| launcher (600 frames) | 2.11 / 1.57 ms | 0.011 / 0.008 ms | 2.26 / 1.64 ms | 0.010 / 0.008 ms |
| frame-rate counter in a race (unlocked, real time) | 1.40 / 1.69 ms | 0.003 / 0.003 ms | 1.42 / 1.60 ms | 0.002 / 0.002 ms |

ImGui's renderer's time was the driver catching up with the work queued before it (the menu's: the paused game's
picture redrawn behind it), not its own work. The frame-rate counter's cost per present to the window (on - off, F10
every 100 frames in the time attack race, docs/SETTINGS.md "The frame-rate counter's code"): +1.3 to +1.6 ms mean
(+1.8 to +1.95 ms median) with ImGui's renderer, within +-0.1 ms of nothing with the own one (vertical sync off:
OpenGL -0.08 / -0.01 ms mean / median, plain 4.1 -0.10 / +0.01 ms).

Vulkan unchanged: `tools/render/vk_guard.py protected 073d090` is empty, and `vk_guard.py compare` against the base
commit's reference (docs: "No-regression check for Vulkan") checks pictures, sound, saves, statistics and speed.

**Left**
- `FZGX_GL_NO_PRESENTER=1` is the way back if a driver refuses the presenter thread.
- Windowed real-time play on OpenGL at the screen (the tests and measurements use hidden windows).

## macOS: MoltenVK

macOS has no Vulkan driver. The Vulkan backend runs on Metal through **MoltenVK** (1.4.2, from the Vulkan SDK), a
library that comes with the program: `vk_moltenvk.cpp` gives it to volk from the program's run path (`lib/` next to a
build's program, `Contents/Frameworks` in ProjectZero.app), never a Vulkan loader installed on the Mac. SDL makes the
window's surface with the same copy (`SDL_HINT_VULKAN_LIBRARY`, main.cpp). All of it is behind `#ifdef __APPLE__`.

Metal lacks three things the game's pictures need. Each is done in the shaders, which only the Mac build compiles with
these parts (the SPIR-V of the other systems is byte-identical to the one before the Mac port):

| GX draws | What Metal lacks | What the Mac build does |
|---|---|---|
| lines of 1/6 to 42 pixels (GXSetLineWidth) | lines wider than one pixel | `vk_wide_lines.cpp` sends each line as two triangles; `gx.vert -DWIDE_LINES` moves their corners to the line's sides, the shape Vulkan gives a wide line |
| textures with a level-of-detail bias | a sampler's LOD bias | `gx.frag -DMETAL` adds the bias, a push constant per texture map |
| the logic op `GX_LO_INV` | logic ops | `gx.frag -DMETAL` draws white and the blend factor is one minus the destination's colour: the same inverted picture |

The raster viewport is in internal pixels, as a Metal point and line have no other unit. Supersampling interpolates
the inputs at each sample with the shaders Linux uses (`-DPER_SAMPLE`). The instance and the device are made with the
portability extensions when they are offered.

OpenGL is Apple's 4.1 core driver, itself a layer on Metal, so the plain 4.1 path runs. `gl_apple.h` has the function
types Apple's `gl3.h` does not declare. The presenter thread works with SDL's Cocoa window when the context's updates
after a window change do not wait for the main thread (`SDL_HINT_MAC_OPENGL_ASYNC_DISPATCH`, gl_device.cpp).

**Draws without discard.** Apple's GPUs sort out the hidden surfaces of a tile before they shade it, so that only the
visible one costs time, but not for a shader that can drop pixels (`discard`), and `gx.frag` has the alpha test's. Most
draws' alpha test keeps every pixel (`RasterState::alpha_test` false): on the Mac their pipelines are made with the
specialization constant `kAlphaTest` false, which removes the discard. The pipeline key has a bit for it there (bit 18,
`kKeepsAllPixels`); `pipeline_keys.inc` stays the other systems' and the worker makes each of its keys with and without
the bit. The TEV inputs are chosen without arrays, as in OpenGL's `gx_linux.frag`. OpenGL on the Mac does the same with a second
set of draw programs, compiled with `discard` defined as nothing (`fs_keeps_all_`, gl_draw.cpp). On Vulkan, together the start of a 30-machine
Grand Prix (grand_prix.txt, headless, frames 5700-6390) went from 14.8 to 6.8 ms a frame at 2x and from 30.5 to 13.3 ms
at 3x. The pictures are not bit-identical to the ones with the discard: at 2x some tens to some hundreds of pixels of
a picture differ, mostly by one level (with MSAA 4x 7,833 in the one measured, at edges and by more levels for a few). The
version with the discard also differed from itself between two runs (14 of 80 pictures), the one without did not (80 of
80 the same).

Measured on a MacBook Neo (A18 Pro), 2026-12-18: the same start and the first lap (frames 5700-7300), headless, milliseconds
a frame (60 pictures a second need at most 16.7):

| Setting | Mean | 95 % of the frames within | Frames over 16.7 ms |
|---|---|---|---|
| Vulkan 1x | 3.1 | 4.7 | 0.0 % |
| 2x | 6.4 | 7.7 | 0.0 % |
| 2x, SMAA | 7.0 | 8.4 | 0.0 % |
| 2x, MSAA 2x | 10.7 | 12.3 | 0.1 % |
| 2x, 21:9 | 11.4 | 14.1 | 0.2 % |
| 2x, MSAA 4x (the most this GPU has: 8x is the same) | 14.7 | 16.6 | 3.4 % |
| 2x, SSAA 2x | 17.8 | 21.0 | 63.9 % |
| 3x | 12.7 | 15.7 | 2.0 % |
| 3x, SMAA | 13.9 | 17.2 | 6.7 % |
| 3x, MSAA 2x | 22.2 | 26.5 | 99.9 % |
| 4x | 21.2 | 27.2 | 100.0 % |
| OpenGL 1x | 6.3 | 9.9 | 0.0 % |
| 2x | 8.3 | 10.9 | 0.0 % |
| 2x, SMAA | 9.2 | 11.7 | 0.0 % |
| 2x, MSAA 2x | 10.2 | 12.9 | 0.0 % |
| 2x, MSAA 4x | 11.9 | 15.7 | 1.6 % |
| 3x | 13.9 | 17.3 | 8.2 % |

Anisotropic filtering 16x and the very high shadow quality changed the 3x row by less than 0.2 ms. The OpenGL rows are
of 2026-12-21, with OpenGL's draws without discard too (before them: 1x 6.7, 2x 10.7, 3x 18.1 ms, 2x MSAA 4x 14.9);
Vulkan 2x measured again then: 6.2 ms.

In a window with the real clock and sound (grand_prix.txt to frame 8500, 1280x960 window, a 60 Hz display) 2x with MSAA
2x and 2x with SMAA kept the console's 59.94 frames a second from the menus to the race, apart from the pauses while a
scene loads (and 6 and 1 short gaps in the sound as the title screen's demo race started). 3x kept it in the race, but
not before it: the menus ran at 45 to 53, the machine selection and the machine settings screen at 35 (28 ms a frame on
the GPU in the settings screen) and the course intro at 48. So 2x, the default, with MSAA 2x or SMAA is the setting for this Mac.
