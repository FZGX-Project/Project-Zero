# Frame rates: fixed 60 and unlocked

The aim: unlocked frame rates up to a limit, after making sure that no game code is tied to 60 frames per second, with
a toggle between unlocked and fixed 60 if it is. This document has the findings (what is tied to 60 Hz, which
approaches work), the design, and its implementation: the settings, the frame pacer,
the measurements and the tests.

**Short answer.** The whole game is a fixed 60 Hz step (59.94 Hz, one game update per video retrace): physics, timers,
the computer drivers, replays and ghosts count frames, and even the drawing code advances state. It must stay one - the
port is bit-exact with the original (docs/TESTING.md) and replays and ghosts depend on it. "Unlocked" therefore means
**more pictures than game frames**: the renderer draws extra pictures between two game frames by replaying the newest
game picture with the camera and the moving objects placed where they are at that moment in between (interpolation).
The game's code never runs for these pictures, so the game state is the same in both modes (checked: state logs, the
original's digests and the game's own pictures identical in every scene tried). The setting is **Fixed 60** (default,
the console's behaviour) / **Unlocked** up to a limit (the display's refresh rate by default); scenes without camera
tags (menus, movies, loading) are shown at 60 automatically.

## For players

- **Graphics > Frame rate** (launcher and in-game menu, applies at once): "60 (as the console)" or "Unlocked, up to the
  limit"; the limit: the display's refresh rate (default), 120, 144, 165, 240, 360 (`settings.ini` `[graphics]`
  `frame_rate = fixed60 | unlocked`, `frame_rate_limit = 0` (the display's rate) or 30..1000).
- With **vertical sync** on (default) the pictures follow the display: the limit is at most its refresh rate, and the
  smoothest choice is the display's own rate. Vertical sync off: the limit is kept by the program (a variable refresh
  rate display - G-Sync / FreeSync - then shows every picture as it comes).
- **60 on a display faster than 60 Hz without G-Sync / FreeSync** (worked out, not measured): the display shows each of
  the game's 59.94 pictures a second for a whole number of its refreshes, so they cannot all stay equally long - at
  144 Hz 2 or 3 refreshes (13.9 or 20.8 ms), at 165 Hz 3 or 2 (18.2 or 12.1 ms): a slight, regular unevenness of
  motion. G-Sync / FreeSync, or Unlocked up to the display's rate in races, avoid it.
- What moves smoothly: the camera, the machines (also the opponents, ghosts, the machines of split screens and
  replays), their jet flames, shadows, sparks, boost arcs and smoke, the name plates and names over the machines, the
  chaser arrow, the course with its moving objects and obstacles, the start countdown, lens flares and scrolling
  textures (0.2.0). What still changes 60 times a second: the HUD (speed meter, energy, map, times, ranks, pilot faces,
  messages), menus, movies and the screens before and after a race (shown exactly as with fixed 60), the heat-haze
  ring of a boost, full-screen effects, flip-book texture animations (such as Lightning's rain ripples) and the shapes
  of the electric arcs, which the game draws anew at each step.
- Cost: about 0.35-0.5 ms of processor time and 0.4-0.6 ms of graphics time per extra picture (a race with 30
  machines at 240 pictures a second: 6 ms of processor time per game frame instead of 4.5); on a slow computer choose a
  lower limit.

## What is tied to 60 Hz

| part | how it depends on the frame rate | evidence |
|---|---|---|
| main loop | `main_prolog` (main.rel `_prolog.c`): one pass = one frame: `av_end_frame` (copy of the previous picture), pads, `mode_update` (update **and** draw of the mode), sound, 2D, `av_swap_buffers` = `VIWaitForRetrace`. `g_main_frame_interval` is 1 (main.dol's frame wait could wait 2 retraces; the game never asks) | `_prolog.c` 0x0, avsystem.c |
| video timing | the port's VI raises 59.94 retraces per second (host timer, `vi.cpp kRetracePeriod`); the game waits for each one | src/port/vi |
| physics | speeds are units (metres) per frame (km/h = speed x 216), drag 1/60 per frame (`phys.c obj->drag = 0.016666668f`), integration once per frame without a time step | car.c, phys.c |
| timers | race clock `GameSettings.race_clock++` once per frame - **in `game_draw`**; times in frames converted with /60 (`car.c` `msec = 1000 * (frames + frac) / 60`), countdown 420 frames, ghost gaps, menu fades and every animation counter (`g_frame_counter`, `g_submode_frame_count`, per-object frame counters) | game.c, car.c, ghost.c, bg_win.c |
| animations | from `g_frame_counter` at draw time (rotating course objects `bg_common.c` `g_frame_counter % 300`, the machines' hover bob `stcoli.c`), UV scrolling and texture animations through texture matrices updated per frame (`bg_cas.c` scroll / warp matrices), effects and particles moved once per frame in the calc event list | bg_common.c, stcoli.c, bg_cas.c, effect.c |
| draw-time state | the drawing itself advances state (see the experiment below): `car_disp_event` counts the dark-area fade and updates the pilot animation (`driver_update_machine`) - once per view, so faster in split screen even on the console; `camera_set_view` updates the 3D sound and the camera's previous view matrix; effect draw functions draw numbers from effect.c's random generator; the HUD toggles flags and fills the sprite queue | car.c, camera.c, effect.c, enemy_ctrl.c |
| computer drivers | `enemy_ctrl.c` once per frame from the calc list, seeded random numbers | enemy_ctrl.c |
| replays | the controller input of every frame is recorded (`replay_record_update`, `work->frame++`) and played back by re-simulating the race: only a bit-exact 60 Hz step reproduces it | replay.c |
| ghosts | position, rotation and lap of every frame (`GhostFrame`), packed to at most 1000 key frames; played back per frame | ghost.c |
| audio | independent: the AX mixer runs in 5 ms frames on the 48 kHz output clock (docs/AUDIO.md); `sound_update` (the game's sound requests) runs with the game frame, which stays at 60 | src/port/audio |
| movies | the Sofdec player picks the movie frame for the audio heard at the next retrace (`vi::next_retrace_time`); movies run at their own rate inside the 60 Hz game loop | src/port/cri |

Nothing in the game reads the host's frame rate: the only clock it sees is the console time base, and the port keeps
the retrace at 59.94 Hz in every mode. So the game logic is safe as long as the game loop is untouched; the question
is only how to make the extra pictures.

### The experiment: can the port re-run the drawing for an extra picture?

A private build (git worktree, not in the repository) ran the race's draw pass (`game_draw`'s view loop: camera views,
the display event list `s_game_event_list2`, optionally the HUD) a second time at the end of every `game_draw`, with
the renderer muted (no draws, clears or copies reach the GPU), and compared with the normal run (`--state-log`,
state_log.py `compare`, frame dumps):

| race | frames | result |
|---|---|---|
| time attack, Split Oval (`ta_split_oval` + `race_short.txt`) | 600 | `effect_rand_seed` differs from race frame 182 on; `draw_time` (clock reads) differs; pictures identical up to frame 4000, different afterwards |
| Grand Prix, 30 machines, Mute City (the Grand Prix comparison scenario, the computer driving) | 3600 | the same seed from race frame 182; machines, courses, drivers, cameras identical over 3600 frames; the title's attract race already looks different (8 % of the pixels: the track reflections, from the camera's previous-view matrix that `camera_set_view` overwrites) |
| + HUD in the second pass | | pictures differ at once (the HUD queues its sprites twice) |

effect.c's generator is used by both the effect updates (calc list) and the effect drawing
(`effect_front_thunder_draw`, `effect_front_thunder_out_draw`, `effect_flare_draw`, `effect_bolt_draw`,
`effect_hitmark_draw`, `effect_arc_draw`, `effect_orbit_arc_draw_node`, `effect_spin_atk_draw_node`,
`effect_break_ball_bomb_draw_node`, `draw2d_end`, `bg_noise_mat_callback`), and some effects decide with it when
to draw numbers from the game's own `g_rand_seed` (docs/TESTING.md). An extra draw pass therefore changes the effects
and can change the race. **Conclusion: the game's drawing code must not run for extra pictures.**

## Approaches

| | (a) re-run the draw code with interpolated transforms | (b) replay the recorded picture with tagged, interpolated transforms (chosen) | (b') renderer-only interpolation of matched draws | (c) extrapolation |
|---|---|---|---|---|
| idea | set camera / machine matrices to in-between values, run the display lists again (SoH-style tags in game code) | record the GX output of each game picture; draw it again with the matrices of tagged draws moved | match draw calls of two recorded pictures by heuristics, interpolate their matrices | like (b), but predict past the newest picture from velocities |
| game state | **changed** (experiment above) unless everything is snapshotted | untouched by construction (game code never runs) | untouched | untouched |
| game code to instrument | the draw-state snapshot/restore (unknown, large) + transforms | tags: camera views (camera.c) and objects (car.c, burner.c, ghost.c) | none | as (b) + velocities |
| artefacts | effects re-randomised, animations faster | untagged moving things keep their newest position (drawn with the camera's motion only); 2D / HUD, texture animations and particles step at 60 Hz | wrong matches (repeated models, culling changes) give jumps | overshoot at turns, collisions, cuts |
| latency | none added | none added (below) | none added | could save up to a frame |

Ship of Harkinian's interpolation is a mix of (a)'s tags and (b)'s replay: the game code tags matrix operations with
identities while it builds its display lists once, and the renderer replays the display lists with interpolated
matrices. Our renderer works on the GX API, so the same idea fits naturally.

### Latency

The console shows a picture one retrace after it was drawn: iteration k draws picture k into the EFB, iteration k+1
copies it to the frame buffer at its start (`av_end_frame`), and the retrace that ends iteration k+1 (time R(k+1))
shows it. So during [R(k), R(k+1)) the screen shows picture k-1 while the recordings of k-1 and k both exist. The
interpolated presentation shows lerp(k-1, k, (time - R(k)) / frame) in that interval: at every moment it is between
what fixed 60 shows and the next picture, i.e. never later than fixed 60 (on average half a frame earlier).

## Design

### Recording (src/render/gx/interp.cpp, backend-neutral)

While interpolation is on (`render::set_interpolation(true)`), the GX front end hands every backend operation of a
picture to the recorder as well: draws (`flush`: the decoded vertices, indices, a copy of the vertex and pixel
uniform blocks whenever their version changes, textures, samplers, viewport, scissor, raster state, the current tags),
EFB clears, EFB copies (`GXCopyTex`, with the texture they produced) and the display copy (`GXCopyDisp`), which ends
the picture. Three recordings rotate: the one being recorded, the newest finished picture (replayed) and the one
before it (only its tags are used). When a picture is finished its vertices and indices go into a **static buffer** of
the backend (`Backend::create_static_buffer`, written once in host memory and copied by the GPU into device memory,
`finish_static_buffer`), so that its replays only upload their uniform blocks. Textures the game frees while a
recording may still draw them are destroyed when that recording is retired (`interp::defer_destroy`). Off (the
default): one flag test per hook, nothing recorded.

### Tags (gx.h port extension, game code)

```
GXPortInterpView(view, view_mtx)   camera.c camera_set_view: view 0..3 with its world->view matrix (the current
                                   projection is the camera's)
GXPortInterpViewEnd()              camera.c camera_reset_viewport
GXPortInterpCut(view)              camera.c camera_set_cut: the camera jumped, do not interpolate
GXPortInterpObject(id, world_mtx)  car.c car_disp_event (the machine, its pilot, its shadow) and the ultrawide option's
                                   car_port_disp_display_only: 0x10000 + machine index; burner.c burner_flame_draw_node
                                   (the jet flames, drawn later from the sorted list): the same id, Car.body_mtx;
                                   ghost.c ghost_draw_race / ghost_draw: 0x20000 + ghost; bg_cas.c emblem_draw_view
                                   (the emblems on a race machine): its machine's id; id 0 = the object is the address
                                   of world_mtx (a ghost's flames: its Car's matrix)
GXPortInterpObjectEnd()
```

They only read the matrices; with interpolation off they return at once. A tag call flushes the pending batch while
recording when the tags change (so that a batch never mixes two tags; off, batching is unchanged). Version 0.2.0 adds
keyed objects, queued draws, 2D anchors and texture scrolls: "Tags (0.2.0)" below.

### Replay (`render::present_interpolated(t)`)

The newest picture B is drawn again into a second EFB (`Backend::set_replay_target`: the Vulkan backend swaps in a
second colour + depth target of the same size; the game's EFB keeps the picture the game is drawing), its display copy
goes to a display image of its own and is presented; then the game's EFB and display image are restored. For each view
v tagged in both pictures A (the one before) and B:

- interpolated view Vt: camera position (`-R^T T`) linear, orientation by quaternion slerp; correction
  C = Vt * inverse(V_B);
- a cut (game tag, or the eye moved more than 60 m or the view turned more than 60 degrees in one frame) disables
  the view's interpolation (B is drawn as it is);
- for an object tagged in A and B (by view, id and key), its world matrix is interpolated (rotation slerp, scale and
  position linear) and its draws get L = Vt * Mt * inverse(M_B) * inverse(V_B); not if it moved more than 60 m or
  turned by more than 90 degrees in one game frame (a respawn, a reused identity, a pop of its orientation such as the
  countdown rings': the newest picture is shown, as the console shows it). The turn is the angle of Ra^T Rb, with Ra /
  Rb the rotations of the two 3x3 parts (columns made orthonormal, so a scale per axis or a mirror does not matter; a
  part that changed between mirrored and not, a scale through 0, stays interpolated linearly). Measured largest turns
  per game frame in normal play (title_to_race, grand_prix, practice_fall_rescue with its spin and side attacks,
  practice_big_blue, versus_4p, story chapters 3, 5, 6): machines 25 degrees (the spin attack: 22-25 per frame for
  about 20 frames), 37 (a versus collision), 45 (practice_fall_rescue, the most); their shadows 37; course scene
  objects 33 (in place, versus_4p; 0-10 in races); the lens flare's sprites 41 (they face the camera); physics
  objects 6, the dice 2, the countdown's other parts 7. The countdown rings 2 and 3 pop by 164 / 133 degrees (every 100
  / 300 frames); billboards turn by up to 177 degrees at camera cuts (no interpolation there anyway);
- a draw is corrected only if it uses the view's camera projection (bit for bit: render-to-texture passes inside a view,
  such as the pilot faces of the HUD, use cameras of their own); orthographic (2D) draws only when anchored to a 3D
  point (`GXPortInterpAnchor2D`: the change of the point's projection in its view - camera and object correction,
  interpolated projection - turned into the 2D draw's own eye units through the two viewports and its orthographic
  projection, added as a translation to its ten position matrices);
- texture matrices tagged as scrolling (`GXPortInterpTexScroll`) get (1 - t) times their change per game frame
  subtracted from their translation (any draw, also untagged and 2D ones);
- objects are matched between the two pictures by (view, id, key) once per recorded picture (hash maps), and their
  corrections are computed only when a draw uses them;
- the correction multiplies the ten position matrices (`GX_PNMTX0..9`) and their normal matrices, moves the lights
  (view space) by C, and interpolates the camera projection (zoom when boosting);
- EFB copies of the replayed picture go to replay-private textures (`copy_to_texture` with the replay's own texture),
  and the picture's later draws sample those; the game's copies are untouched;
- copy-on-write while recording: when the game copies again to a place whose old copy texture a recorded picture
  samples (the newest finished one, or the one being recorded), the new copy goes to another texture
  (`interp::copy_reuse`): one of the same size the game freed earlier (a pool of up to 16), else a new one - so the
  replays still see what the picture saw, and an effect that copies every frame ping-pongs between two images.

Runs of draws with the same uniform snapshot and tags share one corrected uniform block. An object without a
correction (not in the picture before, not moved - the same matrix in both pictures - or jumped) is drawn with the
camera's correction and shares the camera draws' run.

## Tags (0.2.0)

Version 0.2.0 moves the **second group** of moving things smoothly: effects, name plates and markers, physics
objects, animated course objects, story objects, the 2D texts over the plates, lens flares and the chaser arrow, and
scrolling textures. The renderer side (gx.h, interp.cpp)
gives the game code these calls; the full reference is the comment above them in `include/dolphin/gx.h`.

| call | what |
|---|---|
| `GXPortInterpActive()` | GX_TRUE while the current game picture is recorded for interpolation (unlocked), GX_FALSE with fixed 60: game code may skip building the matrices and points of its tags then. Independent of `FZGX_INTERP_NO_NEW_TAGS` (that switch only makes the 0.2.0 calls ignore what they get), so a guarded block does the same with or without the guard. Normally changes between game pictures; a frame-rate change that the frame pacer applies at a safe point inside a game picture (`frame_pacer::service`) switches it there, which costs at most that one picture's in-between smoothness |
| `GXPortInterpObjectEx(id, key, mtx, prev_mtx, flags)` | the draws until `GXPortInterpObjectEnd` belong to the object (current view, `id`, `key`) placed by `mtx` (model -> world). `key` (may be NULL) tells objects of one id apart (the course object's work struct, ...). Flags: `GX_PORT_INTERP_IN_VIEW`, `GX_PORT_INTERP_PREV` (below) |
| `GXPortInterpObject(id, world_mtx)` | the 0.1.x tag, kept by the tags of 0.1.x (car.c, burner.c, ghost.c, bg_cas.c): `Ex(id, id ? NULL : world_mtx, world_mtx, NULL, 0)`. New tags use `Ex` |
| `GXPortInterpObjectEnd()` | no object from here on; also ends an anchor and every texture scroll |
| `GXPortInterpQueue(item)` / `GXPortInterpDequeue(item)` | an item queued to be drawn later keeps the object, texture scrolls and 2D anchor current when it was queued; `Dequeue(NULL)` after the last item restores what was current before. Already called by font.c `sprite_order_insert` / `sprite_order_draw_chain` (every ordering-table node: `objput_draw_model_sorted`, effect order nodes, `CarMarkerName`, line objects) and `sprite_put` / `sprite_put_pixels` -> `sprite_queue_draw` (the 2D sprite queue: the glyphs of `font_print`, HUD sprites), ptclput.c (`ptclput_put_quad` / `put_point` -> `ptclput_draw`) and avline.c (`avline_list_add` -> `avline_list_draw`): **a tag or anchor around the code that queues is enough** |
| `GXPortInterpAnchor2D(x, y, z)` / `GXPortInterpAnchor2DEnd()` | the following orthographic (2D) draws show something at (x, y, z) of the current view's **view space** (of the current object, if any): the replay moves them on the screen as that point's projection moves (camera and object), per split-screen view and at any aspect ratio. Perspective draws are not affected |
| `GXPortInterpAnchor2DEx(x, y, z, weight)` | the same, but the draws move by `weight` times the point's screen motion: 2D things on a line through a fixed screen point (lens flare sprites at centre + k (sun - centre): weight k each) keep their line |
| `GXPortInterpAnchor2DExXY(x, y, z, wx, wy)` | the same with a weight per screen axis (`Anchor2DEx` = wx = wy): the chaser arrow (x = centre + k * the chaser's projected x, y fixed) uses wx = k / half the screen area's width, wy = 0 |
| `GXPortInterpTexScroll(texmtx, du, dv)` / `GXPortInterpTexScrollEnd()` | texture matrix `texmtx` (`GX_TEXMTX0..9`) of the following draws scrolls by (du, dv) per game frame = the change since the previous game frame of entries [0][3] / [1][3] of the matrix the game loads; the replay at t subtracts (1 - t) (du, dv). du = dv = 0 ends that matrix's scroll. The scrolling matrices form a set that stays current until `TexScrollEnd`, ObjectEnd, View / ViewEnd or the picture's end; a new object tag and Anchor2D / Anchor2DEnd keep it, a Dequeue replaces it (with the set noted at the item's Queue - none if it had none - or the set current at the run's first Dequeue) |

**Identity ranges** (`id`; reserved here - a new kind of object takes a free range and is added to this table):

| id | objects | key | who |
|---|---|---|---|
| 0 | 0.1.x: a matrix that lives as long as the object (a ghost's jet flames: its Car's matrix) | the matrix address | burner.c |
| `0x10000 + machine index` | the machines (`Car.body_mtx`) and everything attached to them: jet flames, emblems, effects of kind "car" (sparks, boost arcs, damage smoke ...), the story models on a machine, the chaser arrow's anchor | NULL | car.c, burner.c, bg_cas.c, effect.c, car_marker.c |
| `0x10000 + machine index` | the machine's name / rank plate and its name (`car_marker_port_plate_tag`: T(the machine's point in view space) * Rz(the plate's turn), IN_VIEW, so it keeps facing the camera while the machine spins) | the `Car` | car_marker.c |
| `0x10000 + machine index` | the machine's shadow on the ground (the machine's rotation at the shadow's ground point: it stays on the ground in a jump) | the `CarShadow` | car.c |
| `0x20000 + ghost index` | ghosts (ghost.c), the story ghost at the start (ghost 0: it is ghost 0 once the race runs) | NULL | ghost.c |
| `0x20000 + ghost index` | the ghost's plate and name (`car_marker_port_plate_tag`: T(the translation of `g_ghost_mtx[g]`, view space), no turn, IN_VIEW) | `g_ghost_mtx[g]` | car_marker.c |
| `0x30000 + (u16)Effect.serial` | free effects (particles in the world, `T(pos)`, PREV where prev_pos is the previous drawn position) | NULL | effect.c |
| `0x40000 + (kind << 12) + (index << 3) + part` (0x40000..0x4FFFF) | physics objects (`PhysObjDisp`: pylons, capsules, rocks, coins, energy balls; kind < 16, index < 512, part 0..7) | NULL | phys.c |
| `0x50000` | course scene objects animated over time (`bg_objects_draw`), and Port Town's ships with their contrails (`bg_por.c`: the ship's placement matrix, key = the ship's ColiObject) | the ColiObject | background.c, bg_por.c |
| `0x50001` | animated course meshes (`ColiMeshInst.mtx`; no PREV: the meshes are drawn in every picture, and `prev_mtx` is not the previous `mtx` - stage_animate_meshes builds it from the pivot-relative offset) | the instance | screen_effect.c |
| `0x50010..0x500FF` | the bg_*.c draw sites, one id per site (countdown rings, beams, meteors, dice, searchlights, spots ...) | the item's work struct | bg_*.c |
| `0x60000..` | free (not used yet) | | |

**Rules**

- Presentation only: a tag only **reads** game state - no game struct change (parity_layout_lint), never the mathutil
  matrix A/B or the matrix stack, `effect_rand`, `g_rand_seed` or anything else with side effects. Build matrices in
  local variables, or pass `g_mtxa` read-only with `GX_PORT_INTERP_IN_VIEW`.
- `GX_PORT_INTERP_IN_VIEW`: `mtx` is model -> **view** (matrix A = view * world, e.g. `g_mtxa` right after the game
  composed it); the renderer takes world = inverse(the current view's `view_mtx`, camera.c's tag) * mtx. Only inside a
  view's draws (between `GXPortInterpView` and `ViewEnd`; elsewhere the call means "no object"); `prev_mtx` stays
  model -> world.
- `GX_PORT_INTERP_PREV`: `prev_mtx` is where the object was in the previous game picture; used only when that picture
  has no tag of the same identity (an effect born in this frame), with the same jump tests as every object (60 m, 90
  degrees).
- One object at a time: a tag replaces the current one (tags never nest); end each with `GXPortInterpObjectEnd`.
  Tagging the same identity twice in one picture keeps the first matrix.
- The identity includes the camera view: per-screen animations of split screens stay apart; the same machine in two
  views is two objects.
- **Anchors: end each one** (`GXPortInterpAnchor2DEnd`, or a new object tag / ObjectEnd / the next anchor / a Dequeue
  / View / ViewEnd) right after its item, otherwise the next item's 2D draws move with it. Outside a view's draws the last tagged view
  is used. An anchor behind the camera (in either picture) is not moved.
- Texture scrolls end at `GXPortInterpTexScrollEnd`, ObjectEnd, View / ViewEnd, the end of the picture, or
  `TexScroll(texmtx, 0, 0)` (that matrix only). A new object tag and an anchor keep them; a Dequeue replaces them with
  the item's (or the run's base set). Give the change before a wrap-around of the game's scroll value (only the change
  is used).
- With interpolation off (fixed 60, the default) every call returns after one flag test: the GX stream, batching and
  every picture stay as they are. Code that builds a tag's matrix or point (more than reading one) does it only when
  `GXPortInterpActive()`, so fixed 60 does no new work. While recording, a tag call flushes the pending batch only when the current tags
  change.
- Check every new tag by eye with `--interp 4 --dump DIR --dump-every 1 --dump-from F` (frame_<F>_<NN>.png): a wrong
  tag looks worse than no tag (an effect that slides with the wrong machine, a text that jumps).

**Development aids**

- `FZGX_INTERP_NO_NEW_TAGS=1`: every `GXPortInterpObjectEx`, Queue / Dequeue, Anchor2D and TexScroll call is ignored
  (the 0.1.x tags stay): the A/B comparison of the new tags.
- `--interp-residual` (not with `--interp`): each game picture from `--dump-from` on is replayed at t = 0 and compared
  with the game picture before it; prints `[residual] frame F: N pixels` (N = pixels differing by more than 40 levels
  in a colour channel) and at exit `[residual] mean M pixels over K pictures (WxH, differing by more than 40)`. The
  lower, the better the tags follow the motion; a large attached effect born in a frame raises it although it is right
  (picture A has no effect at all): look at such frames.
- ctests `render_interp_tags` (+ `_gl`, `_off` with the switch): `tests/render/test_interp.cpp`, two synthetic
  recorded pictures with an Ex object, an anchored 2D draw, a weighted anchor, a scrolling texture matrix, a queued draw,
  a second view in a quarter of the screen (split screen) with a 2D sprite anchored to its object, a bar turning by 40
  degrees with a sprite anchored to it along x only (`Anchor2DExXY`, wy = 0) and a mirrored, scaled bar popping by 160
  degrees (not interpolated: every replay shows it as the newest picture), replayed at t = 0.5 (each halfway), 0 (as the
  older picture) and 1 (byte-identical to the newest).

**Measured** (the final 0.2.0 tree: `--interp-residual`,
mean pixels per in-between picture that differ by more than 40 levels at 1280x896; "without" =
`FZGX_INTERP_NO_NEW_TAGS=1`, the 0.1.x tags only):

| window | without the new tags | with them | change |
|---|---|---|---|
| Grand Prix (grand_prix.txt 6090-7320, ctest `interp_residual_effects`) | 47,070 | 18,415 | -60.9 % |
| Casino Palace (title_to_race.txt 4300-6000) | 35,571 | 18,556 | -47.8 % |
| versus_4p.txt 6900-8500 | 17,935 | 7,857 | -56.2 % |
| Big Blue (gp_sapphire.txt 7300-7700) | 32,872 | 14,884 | -54.7 % |
| story chapter 9 start (story_chapter9.txt 9163-9701) | 28,660 | 18,391 | -35.8 % |

The worst remaining pictures are effects born in that game frame (boost arcs on dash plates, collision sparks: the
older picture has no effect at all), camera cuts (the newest picture by design) and a chaser arrow that appears or
changes its chaser (it shows the newest picture's place in between instead of sweeping in: scored worse than the
sweep of the build before the fixes, but right).

Cost (grand_prix.txt race frames >= 6100, unlocked, a hidden 1920x1080 window, vertical sync on, real time, 8 runs per
build and API alternated with v0.1.9 and an earlier 0.2.0 build; the display ran at 59.97 Hz during
these runs): ms per in-between picture, median of the runs' medians (p95):

| | v0.1.9 | 0.2.0 before the fixes | 0.2.0 |
|---|---|---|---|
| Vulkan | 0.634 (0.92) | 0.657 (0.97) | 0.633 (1.00) |
| OpenGL | 3.60 (4.91) | 2.93 (3.97) | 2.95 (4.07) |

59.96-59.97 pictures a second in every run, 0-6 deadlines missed per whole run (20 / 27 in two runs while another
build compiled). OpenGL's medians are bimodal from run to run in every build (about 2.9 or 3.9 ms; at the test PC's
display rate the check of 0.2.0 saw 0.47-0.79 ms), the likely cause of that check's 0.2.0-vs-0.1.9 difference from
two runs each; with 8 runs each there is none (not measured again at that rate: the display was not in that mode). Headless
(`--interp 2`, grand_prix.txt to frame 6800, same input): 885.8 / 886.5 GX batches per frame (0.1.9 / 0.2.0), corrected
runs 757k / 767k, of them object runs 137k / 221k before the fixes and 189k after (an object without a correction now
shares the camera's run), replay 0.73-0.76 ms per in-between picture in all three builds.

**Measured** (2026-11-02, the core alone - queue capture, before the tags of the effects, plates and world objects):

- The queue capture alone changes the in-between pictures of every race: a machine's shadow and translucent parts are
  ordering-table draws, which lost the machine's tag; before, a dark copy of the machine's outline floated ahead of /
  above the interpolated machine (up to 13,000 pixels at 1280x896 in the vk_guard `unlocked_240` pictures), now it
  stays under it. With `FZGX_INTERP_NO_NEW_TAGS=1` the in-between pictures are byte-identical to 0.1.9's (grand_prix.txt
  `--interp 4`, frames 7290-7310: 81 of 81).
- `--interp-residual`, grand_prix.txt frames 6090-7320 (1231 pictures, 30 machines): mean 47,082 pixels with the switch,
  42,169 without (-10.4 %).
- Cost (Grand Prix race, 30 machines, unlocked, a hidden 1920x1080 window at the display's rate, real time, two
  runs each): 0.495 / 0.511 ms per interpolated picture against 0.495 / 0.512 ms in 0.1.9; the game frame's CPU time
  while recording 5.00 / 5.16 against 5.03 / 5.19 ms. Fixed 60: a call and one flag test per new call (per queued and
  drawn item of the ordering table, the particle and the line lists), nothing else.

## Pacing (src/app/frame_pacer.cpp, backend-neutral)

The pacer decides when pictures reach the window. Fixed 60: the VI's retrace presents the game's picture
(`render::present`), exactly as before. Unlocked:

- **The VI's retrace commits** the game's picture (`render::commit`: everything present() does for the renderer - the
  GPU frame ends, frame dumps, readbacks and problem-report thumbnails show the game's picture - but nothing goes to
  the window) and notes the retrace's time R and the newest recording's number.
- **The pacer presents** on an even grid of `1 / rate` (rate = the limit, or the display's refresh rate for 0; with
  vertical sync at most the refresh rate; 30..1000). A deadline T shows the newest recording replayed at
  t = (T - R) / retrace period between the committed picture and it (`present_interpolated`), or the newest picture
  itself (`present_latest`: a blit) when there is no newer one yet (the game copies the next picture out right after
  the retrace) or t reaches 1. A deadline more than one interval late is dropped (a stall); content times stay on the
  grid, so the motion is even even when a present comes late.
- **Where the presents run**: the pacer is a scheduler service (`port::add_service`: at the safe points and in the
  idle loop while the game waits for the retrace) and a hook after every draw batch of the game
  (`render::set_pacing_hook`, the time is read at every 4th batch): the game's own drawing has few safe points, and a
  deadline that passed during it was presented up to 2.5 ms late before the hook (one present in four per game frame).
  The scheduler wakes for the pacer's next deadline (`port::set_service_deadline`): the idle sleep ends then, and the
  last 0.7 ms are waited for without sleeping (Windows' high-resolution timer wakes up to 0.5 ms late); at most 0.7 ms
  of yielding per present.
- **Vertical sync**: the present mode stays FIFO with vertical sync, but a paced present first asks the swapchain for an
  image without waiting (`render::present_ready`: Vulkan `vkAcquireNextImageKHR` with timeout 0; the acquired image is
  used by the present). When every image is still queued for the display the pacer tries again 0.25 ms later (until
  the deadline is half an interval late: then it is dropped), so the game's thread never blocks inside a present. A
  minimised window has no swapchain: no replays are drawn then. Without vertical sync the backend uses mailbox /
  immediate presentation as before; the pacer's grid is the only clock.
- **Scenes the renderer cannot interpolate** (no tagged camera view in the newest picture: menus, movies, loading,
  the screen black) are shown by the VI at its retrace exactly as with fixed 60 (the pacer then presents nothing):
  this is the automatic fallback to fixed 60. No scene with tags was found where the design does not work.
- **The in-game menu** pauses the game and presents its own pictures (at the display's rate): it suspends the pacer
  through `ui::game_menu_set_pause_hook(&pacer::suspend)`; the launcher runs before the game (its own loop, vsync or
  ~120 a second).
- **Live switch** (`pacer::configure` / `apply_settings`, called by the launcher's settings code at every change of
  frame rate, limit or vsync): applied at the pacer's next service; switching on starts the recording (the first
  interpolated picture follows two game pictures later), switching off drops the recordings and the next retrace
  presents again. The display's refresh rate is read again on SDL's display / window-display change events
  (`pacer::on_display_changed`; `display_refresh()` for the UI).
- **Virtual time** (`--virtual-time`, the tests): the clock only jumps from retrace to retrace (the services must not
  change the game's timeline - a first version let the clock stop at the pacer's deadlines, which ran the sound
  service at other moments and changed the title's attract demo), so the deadlines that passed since the last retrace
  are presented in order at the retrace, just before it commits the next picture: the same pictures, deterministic.
- `--headless`, `--virtual-time` and `--input` runs never read the settings: they are fixed 60 unless the command line
  says `--frame-rate unlocked` (the tests below).
- The session log gets a line at every change ("frame rate: unlocked, 143.98 pictures a second (limit 0, the
  display's refresh rate 143.98 Hz, vertical sync on)"). A second kind of `frame rate:` line (0.9.1,
  docs/DIAGNOSTICS.md) says when the game itself ran slower than the console for 2 s or more while it was working:
  `frame rate: the game ran at N game frames a second for N s (...)`; it counts game frames, in fixed 60 and unlocked
  alike.

### Command line and development options (`ProjectZero --help`)

| option | what |
|---|---|
| `--frame-rate fixed60 / unlocked`, `--frame-limit N` | win over the settings for this run, also in headless and scripted runs (0 = the display's rate; headless: 120) |
| `--frame-stress K` | an interpolated picture at every K-th scheduler service (mostly safe points inside the game's own work; deterministic in virtual time) |
| `--frame-switch N` | unlocked <-> fixed 60 every N game frames (the live switch) |
| `--perf-csv FILE` | also writes `FILE` with `.presents.csv`: every picture shown (time, interval, kind game / interpolated / latest, t, index after the retrace, cost, lateness, frame); `--perf` (or `--frame-rate`) prints the summary at exit: presents by kind, interval statistics, cost per interpolated picture (replay / present, uploads), missed and dropped deadlines |
| `--dump DIR` | the pacer's pictures after game frame F are written as `frame_<F>_<i>.png` next to `frame_<F>.png` (best in virtual time: a dump stalls a real-time run) |
| `--interp N` | prototype: N-1 pictures at t = i/N right after each game picture (`--interp 1`: every picture replayed at t = 1 and compared with the game's, pixel for pixel; differing ones from `--dump-from` on are printed with their largest channel difference and dumped) |
| `FZGX_INTERP_CORRECT=1` | the corrections are made at t = 1 too (identity up to rounding): `--interp 1` then checks the correction code (differences of a few levels are rounding) |

## Results (on the test PC, shared with other test runs)

### The game is unchanged

| check | result |
|---|---|
| time attack, 600 race frames, against the original's digests (ctests `parity_framerate_unlocked` 240 a second, `_stress` a picture at every 7th service, `_switch` switched every 97 frames) | 601 frames, 0 differ in all three |
| Grand Prix with 30 machines (the Grand Prix comparison scenario, the computer driving), versus 2 players, replay recording and viewing, story chapter 1, a pilot's ending movie: fixed 60 against unlocked 240 (virtual time, state logs and the game's own frame dumps) | state logs identical (10801, 6518, 13457, 3801 frames compared, 0 differences); 68 / 54 / 72 / 79 / 28 game frames pixel-identical; the replay scenario ends on the same frame |
| every recorded picture replayed at t = 1 (`--interp 1`; ctest `interp_replay_identity`) | time attack 1591, story chapter 1 4153 pictures: 0 differ |
| the same on macOS: an Apple GPU varies single pixels along triangle edges when it draws a picture again (which pictures, changes from run to run), so there a picture counts as differing from 1/500 of its pixels on | time attack 1591: Vulkan 4 pictures vary, by up to 15 pixels, OpenGL 698, by up to 977 of 1,146,880; story chapter 2 6344: Vulkan 62, by up to 114, OpenGL 1740, by up to 385 |
| the in-game menu opened in the middle of a race at 240 a second (tests/app's `ingame_menu_race.txt` + `menu_scale.txt`: every page drawn, the internal resolution 2x -> 3x, closed again) | state log identical to the fixed 60 run without the menu (1168 frames), the last picture (3x) pixel-identical to fixed 60's |

### Pictures

Frame dumps of the interpolated pictures (`frame_<F>_<i>.png`) viewed one by one: Grand Prix with 30 machines, split
screen (both views move evenly), replay viewing (live camera pans), story chapter 1, time attack against two ghosts
(the ghosts move with their tags): no jumps, no doubled objects. The story HUD's pilot face looked pale in some
interpolated pictures: the game itself flashes it every other frame (the pictures show the newest game picture's HUD).

### Pacing (present intervals, `--perf-csv`)

| run | interval mean / sd | p1 / p99 / max | longer than 1.5x | presents late (p99) |
|---|---|---|---|---|
| time attack, a hidden window (Vulkan swapchain, FIFO, vertical sync), at the display's rate | 5.715 / 0.198 ms (expected 5.716) | 5.41 / 6.06 / 9.01 ms | 2 of 2732 | 0.15 ms |
| time attack, headless, 240 a second | 4.166 / 0.267 ms | 3.69 / 4.64 / 8.83 ms | 11 of 3748 | 0.17 ms |
| Grand Prix 30 machines, headless, 240 a second | 4.167 / 0.242 ms | 3.59 / 4.77 / 7.82 ms | 18 of 12757 | 0.14 ms |

(Before the draw-batch hook, the time attack had sd 1.46 ms and a 6.4 ms interval every game frame.)

### Cost per extra picture

| race at 240 a second (3 extra pictures per game frame) | CPU per extra picture | game frame CPU (p50, fixed 60 -> unlocked) | GPU per game frame |
|---|---|---|---|
| time attack (1 machine) | 0.35 ms (replay 0.31 + present 0.06; 1.0 MB uniform uploads) | 4.2 -> 5.6 ms | 0.3 -> 1.5 ms |
| Grand Prix (30 machines) | 0.46 ms (replay 0.41 + present 0.06; 1.56 MB uniform uploads) | 4.5 -> 6.0 ms (p99 7.6 -> 10.7) | 0.6 -> 2.3 ms |

Recording costs a copy of each picture's vertices (std::vector, ~0.2 ms) and the static buffer copy (~0.3-0.5 ms per
game frame for 30 machines). History of the replay's cost for 30 machines at 240 a second: 3.0 ms per picture when
every replay copied its 6.9 MB of vertices into the frame's ring (the copy from memory written 10 ms earlier ran at
~2.5 GB/s; the game frame took 14.9 ms of CPU and frames were missed), 0.81 ms with static buffers in write-combined
device memory (but ~2 ms to fill them), 0.42 ms with host-cached static buffers (but GPU 5.2 ms per game frame: vertex
fetches over the bus), and with those copied by the GPU into device memory 0.46 ms and GPU 2.3 ms (time attack GPU
4.6 -> 1.5 ms per game frame).

## Tests

- `parity_framerate_unlocked`, `parity_framerate_stress`, `parity_framerate_switch`, `interp_replay_identity`
  (tests/parity/check_framerate.cmake, ~2 min each): above.
- Every existing ctest runs in the default settings (fixed 60): the pacer is inactive, the VI presents as before, the
  scheduler's idle sleep is unchanged without a service deadline, the recording hooks are a flag test each.

## Problems met and fixed

- Virtual-time runs with the clock stopping at the pacer's deadlines changed the game's timeline (the attract demo at
  the title differed): the deadlines are now presented at the retrace in virtual time (above).
- Presents during the game's own CPU work came up to 2.5 ms late (no safe points while it draws): the draw-batch hook.
- A 30-machine replay cost 3 ms (vertex copies at every replay): static buffers (above).
- Frame dumps of the paced pictures never appeared in real-time runs: a dump (PNG write) stalls the game, and the frame
  after a dump had no interpolated pictures; dump in virtual time.
- `--interp 1`'s compare only showed the first 20 differences of the whole run: from `--dump-from` on, with the largest
  channel difference.
- A ghost's jet flames: every ghost car has machine index -2, so all of them had the same tag id: id 0 = keyed by the
  matrix address.

## OpenGL backend

`set_replay_target` = a second framebuffer object; `commit` = present without the buffer swap; the buffer swap runs on
a presenter thread of the backend, and `present_ready` is false while a picture waits for it (it still swaps the one
before: vertical sync), as Vulkan's when every swapchain image is queued (docs/RENDERER.md "OpenGL backend",
*Presents*); static buffers as Vulkan's (a `GL_STATIC_DRAW` buffer written once). Nothing else is backend-specific.

## Left / ideas

- Tags for what still changes 60 times a second in a race ("For players" above): the heat-haze ring of a boost,
  full-screen effects, flip-book texture animations and the shapes of the electric arcs. (The machines' effects, the
  markers and name plates, physics and course objects, the story mode's objects and scrolling textures got their tags
  in 0.2.0: "Tags (0.2.0)" above.)
- The uniform blocks of the replays (1-1.5 MB per picture) could also live in the static buffer (only the corrected
  ones uploaded per replay); the recording could write the vertices straight into the static buffer.
- VK_KHR_present_wait / present_id would give the true display times (exact phase with the display's refresh).

## Risks

- Moving things without a tag keep the newest picture's position and move only with the camera: they look up to one
  game frame ahead of the tagged machines (a few metres at race speed).
- 2D / HUD and texture animations step at 60 Hz (by design: they are the game's state).
- Effects placed from EFB peeks of the previous frame keep the newest picture's result. The lens flares move with
  their anchor (`GXPortInterpAnchor2DEx`, "Tags (0.2.0)" above).
- CPU and GPU cost grow with the limit; the limit protects slow machines.
