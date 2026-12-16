# Wide and ultrawide screens (21:9, 32:9, any aspect)

How the port shows F-Zero GX on screens wider than 16:9: what in the game depends on the picture's shape, the design
chosen, how it is implemented in the game code, the renderer and the settings, and how it is tested.

## Status

| part | state |
|---|---|
| investigation: projections, 2D layers, culling, EFB copies, peeks, game state | done (this file) |
| game side (`/* port: */` code behind `k != 1`: nothing at all happens with the option off) | done: every race scene widened "Hor+" to 21:9 / 32:9 / any aspect (1 player, split screens of 2, 3 and 4 players, story missions, replays, the title's attract race); HUD in the 16:9 layout or moved to the screen's (the views') edges; split-screen HUDs around their own view; menus, movies and 2D art screens at 16:9 with bars; machines and course objects in the extra width drawn; game state bit-identical to 16:9 (ctests `parity_ultrawide*`) |
| renderer (backend-neutral GX layer + Vulkan) | done: separate horizontal and vertical EFB scale (sharp at any width), the aspect carried by each display copy, frame dumps / problem reports in the screen's shape; the OpenGL backend follows the same `Backend` interface (`scale_x` / `scale_y`, `EfbCopy::aspect`, `shown_aspect`) |
| settings | done (docs/SETTINGS.md): `[graphics] aspect_ratio` (game, auto, 21:9, 32:9, W:H, a number) and `hud_position` (centered / edges; was `hud_spread` 0..100 %, migrated) in the launcher and the in-game menu, live; command line `--aspect A`, `--hud-position P`, `--hud-spread N` (also for headless / scripted runs); development variables `FZGX_ASPECT`, `FZGX_HUD_SPREAD` still work when neither is given |
| the game's Wide Screen option | done: choosing an aspect ratio wider than 16:9 switches the game's own Wide Screen option on, through the game's own path, at the game's next safe point; the game's own setting wins: only the choice asks (not every start, not a window change), and with the game in Normal (4:3) races are the game's 4:3 picture with black bars; the request is kept in settings.ini until the game has saved Wide Screen on, so a choice made at the first start on a new memory card is not lost (section "The game's Wide Screen option") |
| open | see "Known limitations" (the OpenGL backend widens the same way: `render_gx_scene_gl_wide`) |

Try it (development build, Git Bash):

    build/<dir>/src/app/ProjectZero.exe --aspect 21:9 ...                       # or 32:9, 64:27, 2.37, auto (the window's shape)
    build/<dir>/src/app/ProjectZero.exe --aspect 32:9 --hud-position edges ...  # HUD groups at the screen's edges

The widening extends the game's own Wide Screen mode (OPTIONS > Screen Mode > Wide Screen). In a player's run the port
switches that option on by itself (section "The game's Wide Screen option"); headless and scripted runs never do: in
input scripts `!wide-screen` (src/app/dev_commands.c) sets it at the title without the menu (for tests).

## How the game does 16:9

The console's video has no aspect setting. In Wide Screen mode (screen mode 1, `g_prog_screen_mode`, saved in the game
data) the game renders an *anamorphic* picture into its usual 640 x 448 frame and a 16:9 TV stretches it by 4/3:

- 3D: every camera projection uses `prog_get_aspect()` = 16/9 (prog.c), split screens 16/9 x 2 or x 0.5; the view
  frustum used for culling (`view_frustum_set`, font.c) takes the same aspect.
- 2D: sprites of the race HUD and of most menus carry `SPRITE_FLAG_WIDE` and are squeezed by 0.75 around a group
  centre (`sprite_set_wide_center`: 96 = left group, 320 = middle, 544 = right group; also 0, 16, 160, 624, 640), so
  that they keep their shape on the stretched screen and stay at the same fraction of the screen width. Full-screen
  2D (fades, backgrounds) is simply stretched. A few places use 16:9-only constants instead (screen_effect.c
  `stage_draw_sel` 427/854, phys.c 1.2705883, option module `4/3`, live_camera.c 940/650, movie.c 640x360, story
  `1.7777778`).
- It also changes the game itself: the chase camera is lower (camera.c `camera_get_zoom_keys`: 0.3 / 1.1 lower), and the
  machine model detail is chosen with a 0.75 size factor (car.c `car_model_select_lod`). So on the console the Wide
  Screen option changes the race state (measured natively: a Grand Prix race in 4:3 and in 16:9 differ in the
  cameras from the first frame on). That is the game's own option and stays as it is.
- The port presents the frame at `VISetDisplayAspect` (4:3 or 16:9, docs/RENDERER.md "Display aspect").

## What in the game depends on the picture's shape

The rule for every new option is "the picture may change, the game state never". The aspect reaches game state through
the *view frustum* (the four side planes of the camera's view): many update functions and some draw functions ask
whether something is on the screen and act on the answer. Found (main.rel):

| where | what the answer changes |
|---|---|
| effect.c kinds 13, 20, 26, 27, 29, spark (update) | `camera_test_sphere` (camera.c): effects outside every camera's view die at once |
| effect_car.c `effect_car_update`, boost arcs, boost flame, hold flares, bomb glows (update) | no effects spawned for machines / points outside the view (they draw effect.c's random numbers; some effects then draw from `g_rand_seed`) |
| bg_lig.c flash points, bolts, smoke; bg_san.c dust (update) | respawn / spawn when not seen (random numbers) |
| bg_common.c rain (`bg_rain_update`, runs in the view loop) | drops not seen are respawned with `g_rand_seed` numbers; the spawn spreads over `aspect` x the view width (`prog_get_perspective`) |
| bg_common.c `bg_compo_update` (countdown screens), bg_aur.c sparks, bg_cas.c dice capture skip | hidden flags, spawns, screen-effect skip |
| phys.c `phys_obj_draw` (draw!) | sets `PHYS_FLAG_OUTOF_CLIP`; `phys_obj_stand_up` (update) turns such objects onto a random axis (`g_rand_seed`) |
| car.c `car_model_select_lod` (event "SetAllCarLOD", in the view loop) | the machines' model detail (`SelMachineModel.model_slot`, in the parity state log as `car_lod`) and its hints; effect_car_update draws random numbers by that detail |
| shadowmap.c `car_shadow_calc` | whether a machine's shadow map is made |
| draw functions that draw random numbers while drawing: effect_arc_draw, effect kind 16 / 28 / 33 nodes, burner_flame_draw_node (all effect.c's own seed) | how many numbers are drawn depends on how many are drawn |
| s_perspective (prog.c: fovy, aspect, tan) read by update code: bg_rain_spawn_body, bg_lig_flash_point_spawn, bg_san_dust_spawn, bg_aur sparks | spawn positions (random numbers) |
| car.c `car_models_measure_lod` | (time of each model's draw, not the aspect; held at 0 by the parity checks) |

`g_rand_seed` is also used by gameplay outside the race's machines (story mode physics objects such as the chapter
capsules and coins: phys.c, the random pilots / courses of game.c, menus), and the parity checks log both seeds, so
any of the chains above would break "the same game state". Nothing found reads the projection matrix or the frustum
for the machines' physics or the computer drivers directly; the computer drivers use their own seed (enemy_ctrl.c).

Conclusion: **everything the game computes must keep seeing the game's own 16:9 aspect and frustum**; only what is
purely drawn may use the wider picture.

## Design (chosen)

"Hor+ on top of the game's 16:9 mode, in the game's own 640-pixel frame": the frame stays anamorphic exactly as in the
game's Wide Screen mode, it is only stretched further. For a target aspect `A` (> 16:9) the widening of a frame is
`k = A / (16/9)` (21:9: 1.3125, 32:9: 2).

1. **Per frame policy** (`prog_port_wide_frame`, called first in the main loop, _prolog.c): `k = A / (16/9)` while
   the option is on, the game's screen mode is Wide Screen and a race scene is shown (`game_port_wide_scene`, game.c:
   a race is set up and in its course intro, course view, start, race or result state; this includes the title's
   attract race, replays, story missions, versus); else 1. With the option on the presentation aspect is set every
   frame (`VISetDisplayAspect(16/9 x k)`), so menus, movies, the machine settings before a race, the winner's
   ceremony and the 4:3 mode are shown at their own aspect with black bars on the wider screen. With the option off
   nothing at all happens (bit-identical to the original; every port branch tests `k != 1`).
2. **3D views** (`prog_set_perspective`, prog.c): the projection handed to GX uses `aspect x k` (same vertical field
   of view, more to the sides); the game's own record of the projection (`prog_get_perspective`, tan of the half
   field of view) and every camera's aspect and frustum keep 16:9. Split screens follow automatically (each view's
   aspect x k). Render-to-texture passes (shadow maps, pilot faces, emblem projector) build their own matrices and are
   not touched.
3. **2D layer** (`prog_port_display_projection`): the 640 x 480 projections of the sprites (font.c
   `sprite_set_projection`, both the orthographic and the 55-degree perspective sprites), of `draw2d_begin` (driver.c)
   and of the name plates (car_marker.c) get their x row divided by `k`: the game's whole 2D screen keeps its 16:9 look
   in the middle of the wider picture. Because Hor+ keeps the vertical field of view, the middle of the widened 3D
   picture *is* the 16:9 picture, so 2D placed by projecting 3D points with the game's 16:9 projection (the "1st",
   "2nd" markers over the machines, name plates, the map markers) lands on the right spot without change. Exceptions:
   - the fades (`screen2d`, main.dol) keep the full-width projection: they cover the whole screen;
   - the screen effects (screen_effect.c `screfc_draw`: Sand Ocean's heat haze, Casino Palace's dice picture, the
     game capture) copy a part of the frame and draw it back in frame coordinates: `prog_port_set_raw_2d` turns the
     transform off while they draw.
4. **HUD placement** (`prog_port_hud_shift`, `VIGetHudSpread`; font.c's two squeeze sites and the course map in
   screen_effect.c `stage_draw_map`): by default the whole HUD keeps the 16:9 layout in the middle (it is where the
   eyes are on a big ultrawide screen). The setting has two positions (`hud_position`: centered `s = 0`, edges
   `s = 1`; scripts may give values between with `--hud-spread`). With a spread `s` the groups the game squeezes
   around a centre left of 320 (faces, spare machines, the story mission panel) move left and the ones right of 320
   (laps, energy, times, speed, map) move right by `320 (k - 1) s` in the game's 2D units: at `s = 1` they are as far
   from the screen edges as on a 16:9 screen. The middle group (position, messages) stays. In split screens the
   same happens within each view (point 9).
5. **Culling**: the game's frustum is never changed. `view_frustum_port_set_display(k)` (font.c, called by
   `camera_set_view`) keeps a widened copy of the current frustum's two horizontal side planes, and
   `view_frustum_test_sphere_display` / `_scaled_display` test against it while that frustum is the current one (else,
   and at `k = 1`, they are the game's tests). Only draw sites that were checked to change nothing but the picture use
   them (audit table below). Everything else keeps the game's answer, so things the game itself decides from
   visibility (effects that die when unseen, effects spawned only for seen machines, rain respawns) keep happening
   exactly as at 16:9 - in the extra width they simply do not exist.
6. **Machines in the extra width** (car.c `car_port_disp_display_only`): a machine the game does not draw because
   its own frustum does not see it (`model_slot == CAR_LOD_NONE`) but that the widened picture shows is drawn with the
   detail `car_model_select_lod` would pick from its screen size, without anything the game's draw changes (the
   detail hints, the pilot animation update, the dark-area fade) and without its shadow (the game only computes
   shadow maps for machines in its view). The model slot is lent to `SelMachineModel.model_slot` for the draw and given
   back. A machine the game left out for its draw-time budget (in its view) stays out.
7. **Menus, movies, 2D art screens**: pillarboxed at 16:9 (policy above). Their art is a 640-wide layout (frames,
   pipes, panels) that would end in the middle of an ultrawide screen.
8. **Renderer**: the EFB gets more horizontal pixels per native pixel than vertical ones (`sx` / `sy`), so the
   widened picture is as sharp as a 16:9 one; each display copy carries the aspect it is shown at ("Implementation").
9. **Split screens**: each view is widened by its own projection (its aspect x `k`); its HUD is widened around the
   middle of its own view, and the HUD spread moves groups to the view's edges ("Implementation").

### Why not the alternatives

- *A wider frame for the game* (the game draws into 840 x 480): every 640 in the game (2D layouts, EFB copies,
  viewports, scissors, frame buffer sizes, the 2D projections, `mathutil_set_screen_size`, the menus) would change;
  the game's logic would see a different screen. Rejected.
- *Vert-* (crop the 16:9 picture top and bottom): loses picture, no gain.
- *Widening in the renderer alone* (scale clip x of every draw): the renderer cannot tell render-to-texture passes,
  full-screen quads and HUD draws apart; it would also widen the frustum-free 2D. Rejected; the game-side opt-in sites
  are few (one 3D site, three 2D sites, two exceptions).
- *Widening the game's frustum*: changes game state (table above). Rejected.

## The game's Wide Screen option

Question: "Should choosing 21:9 switch on the game's own Wide Screen option automatically?" - answer: **yes**. The
widening only works on top of the game's Wide Screen mode (screen mode 1, `g_prog_screen_mode`), so a player who picks
an ultrawide aspect ratio gets that mode without visiting OPTIONS > Screen Mode.

- **When it is asked for** (the application, `ui::apply_aspect` -> `vi::request_wide_screen`): only when the player
  *chooses* an aspect ratio wider than 16:9 (the game's own setting wins): in the
  launcher before the game starts (the setting after the launcher differs from the one it opened with: the file's or
  `--aspect`), or in the in-game menu (also 21:9 -> 32:9). `auto` chosen while the window is not wider than 16:9 asks
  once, the first time the window becomes wider (resized, fullscreen on a 21:9 display; in a player's run also in a
  later start, next point). Nothing else asks: not the start of a run with the setting unchanged (also with
  `--aspect` on the command line), not "Restart now", not a window resize or fullscreen toggle later - unless a
  request is still pending (next point). So, with no request pending, a player's Normal stays Normal at the next
  start.
- **Kept until the game has saved it** (0.2.1; ui/settings_ui.cpp `wide_screen_request_*`,
  settings.h `WideScreenWatch`, wide_screen_game.c): the game switches its option in memory and saves it with its game
  data at its next save - and a new memory card saves its game data (in Normal) at the name entry, before the end of
  the card check where the game takes the request. So a player who chose 21:9 at the first start and quit before the
  game saved again got 4:3 with bars at the next start, without having chosen Normal. Now the choice also writes
  `[graphics] wide_screen_request = pending` into settings.ini (in a player's run; headless and scripted runs never
  read or write it), and a player's start with it pending asks again, as a choice would (session log: "aspect: the
  Wide Screen request of an earlier start is still pending ..."). After every presented frame the application reads
  four things of the game, read only: the game data's screen mode (`g_save_data.screen_mode`), its save time, the
  mode the game shows (`g_prog_screen_mode`) and whether the scene is OPTIONS > Screen Mode (`SMD_OPTION_WIDE`). The
  game sets the save time (to the minute) only when it loads game data from the card and when it makes a new game
  file with a name (the name entry; OPTIONS > Memory Card > Manage Game Data > Save on a card without game data) -
  not at its other saves (the Screen Mode page's "Save changes?", the saves after races, records and unlocks). The
  note is cleared when
  - the game data has Wide Screen on in a frame whose save time changed: game data saved with Wide Screen (by an
    earlier start, or by this one) and loaded from the card, or a new game file made with Wide Screen on: "aspect: the
    game data has its Wide Screen option on (loaded from the card, or a new game file made with it): the request is
    done". A save of Wide Screen in the same session does not change the save time, so the request ends at the next
    start's load; until then a start asks once more and the game answers "is on already" (harmless);
  - the player leaves OPTIONS > Screen Mode with Normal: on the page the mode shown was set to
    Normal (A on Normal, or "Save changes?" NO after Wide Screen was set) and, when the page is left, both the game
    data's mode and the mode shown are Normal ("Save changes?" YES, or no question because the game data said Normal
    already). The game's own setting wins: "aspect: the player left OPTIONS > Screen Mode with Normal (4:3): the
    request is dropped (the game's own setting wins)". A visit of the page without a choice, or one that ends with
    Wide Screen, is no Normal;
  - an aspect ratio not wider than 16:9 is chosen (16:9, 4:3, `game`): nothing to ask any more.
  A memory card load is **no choice** of the player, whatever screen mode it brings and whatever its save time: the
  start's load, OPTIONS > Memory Card > Manage Game Data > Load (the same card again or another one) and the mode
  select's load from a card in slot B (sel.c `SMD_SEL_GAMEDATA_LOAD`, which does not apply the screen mode: the
  picture stays Wide Screen while the game data says Normal). The request stays and the next start asks again
  (session log, when the game data went from Wide Screen back to Normal that way: "aspect: the game data's screen mode
  went back to Normal outside OPTIONS > Screen Mode (game data loaded from a memory card): no choice of the player,
  the request stays (asked again at the next start)"). The save time alone cannot tell a load from the player's
  Normal: it would misread a reload of the same card (same save time) as the player's Normal and miss the player's
  Normal after another card's load.
  `auto` chosen while the window is not wider than 16:9 is part of the request: it
  is noted as pending and stays armed across starts - each start arms it again - until the window becomes wider
  (then it asks), the request ends (game data with Wide Screen loaded, the player's Normal on the Screen Mode page,
  which also cancels the arm in that session) or another aspect ratio is chosen.
  A request the game has not taken when the program ends (Restart now right after a choice in the in-game menu during
  a race) is carried over the same way. The note is the program's own: `settings::save` (the launcher, the in-game
  menu) keeps the file's value, only `settings::save_wide_screen_request` changes it.
- **Where the game takes it** (prog.c `prog_port_screen_mode_request`, called by the main loop right before
  `mode_update`, the place where the options page switches the mode inside its update): only at a safe point
  (`prog_port_screen_mode_can_switch`). Never in the start-up (the boot logos, the progressive-scan prompt and the
  memory card check, which applies the screen mode of the game data it loads: `g_title_prog_done`, `SMD_TITLE_MEMCARD`),
  never while a card operation runs (`memcard_get_busy`), while a race of any kind is set up (its cameras took their
  aspect at its start; the title's attract race too) or on the options' Screen Mode page (it keeps its own copy of the
  mode until the player leaves it; the boundary right after it neither: the player's choice there stands). Without a
  request the frame's call reads one flag and asks nothing of the game (default runs are unchanged). Then: at every
  scene boundary (the scene left has exited, the next one's init comes
  after the switch, e.g. the end of the start-up's card check before the attract race: the attract race is already
  widened) and inside the menu scenes where the game itself offers the option (the title's logo, warning, rating, main,
  menu and ranking scenes, the mode select's menus except its card loads and the race start, the options except the
  Screen Mode page and the card scenes). Other scenes (the controls demo, movies, the garage, ceremonies) show 3D that
  took its aspect when they began: the switch waits for their end. A request whose aspect ratio is no longer wider than
  16:9 by then is dropped.
- **How**: as the Screen Mode page does it when the player chooses Wide Screen and keeps it: `prog_set_screen_mode(1)`
  (init_system: video, display copies, projection, the wide-screen flag kept across resets) and
  `g_save_data.screen_mode = 1` (the page shows it; the game saves it with its game data at its next save of it: the
  options' save, the saves after races, records and unlocks). The session log gets one line: `port: ultrawide aspect
  ratio: the game's Wide Screen option switched on (screen mode 0 -> 1, the game data's 0 -> 1)` (or "... is on
  already").
- **Going back** to 16:9 or 4:3 (or "game") in the port's setting does **not** switch the game's mode back: after the
  switch it is the player's game option again, saved in their game data, and it changes the game itself (the chase
  camera's height, the machines' detail levels, as on the console); a 16:9 screen shows the Wide Screen mode exactly as
  the console does with a 16:9 TV. Switching it back silently could undo a choice the player made in OPTIONS >
  Screen Mode, and the setting cannot tell which. A player on a 4:3 screen sets Normal in OPTIONS > Screen Mode.
- **The game's own setting wins**: with the game in Normal (4:3) - set by the
  player in OPTIONS > Screen Mode after the switch, or never switched (the setting unchanged since a start, `--aspect`,
  a script) - a race is the game's normal 4:3 picture with big black bars left and right, whatever the aspect ratio
  setting (21:9, 32:9, `auto` on a wide window): no Hor+ widening, the HUD where the game puts it (`hud_position`
  has nothing to move: `prog_port_wide_frame` gives the factor 1 outside the Wide Screen mode, and with it every
  `/* port: */` branch is off), menus and movies as the game shows them in Normal. The game's option changes at once:
  on the Screen Mode page the picture follows each choice (4:3 <-> 16:9 pillarboxed on a wider screen), and the next
  race is widened or not by the mode it is set up in. The EFB keeps the wider horizontal scale chosen from the setting
  (as for the 16:9 menus: the copy is narrowed when shown; making it square in 4:3 would re-make it at every switch and
  change the pictures of the existing checks).
- **Scripted and headless runs** (`--headless`, `--input`, `--frames`): `--aspect` never switches the game's option
  (the game's option is part of what a script plays: `!wide-screen`), so the parity checks (`parity_ultrawide*`)
  compare the same game; the in-game menu of an input script (`!menu=FILE`) is the player's path and does (ctest
  `app_ingame_menu_wide`).
- **Game state**: the switch itself changes the game exactly as the game's own option does (it is that option); the
  widening on top of it still changes nothing (parity tests).

Checked (pictures looked at one by one, `--dump-screen`): a time attack race (title_to_race.txt,
Split Oval) with the game in Normal at `--aspect 21:9` and `32:9`, HUD at the edges, Vulkan and OpenGL: 4:3 in the
middle, black bars, the HUD as at 4:3; VS 2 players (21:9, Vulkan) and VS 4 players (32:9, OpenGL): the 4:3 split
screens with bars; the machine select: 4:3 with bars; the in-game menu over a paused 4:3 race in a 2240 x 960 OpenGL
window (`FZGX_GL_WINDOW_DUMP`): the race 4:3 with bars behind the menu; the real OpenGL window of the title's attract
race in Normal at 21:9: 4:3 with bars; OPTIONS > Screen Mode toggled Normal -> Wide -> Normal -> Wide (frames 3150 ..
3350 of a variant of wide_screen.txt): the picture 4:3 / 16:9 / 4:3 / 16:9 at once, the Grand Prix race after it
widened to 21:9; Wide saved, then Normal saved, then the Grand Prix race: 4:3 with bars; a player-style start with
`aspect_ratio = 21:9` unchanged and game data in Normal: no switch, the attract race 4:3 (ctest
`app_launcher_aspect_normal`, after the player set Normal in the game's options: with the
request still pending the start asks again, `app_launcher_aspect`).
The report that a 21:9 run with the game in 4:3 showed "the 4:3 race on the left and a second, partial copy of the
scene on the right" (time_attack_ghost.txt frame 16062) was the checking tool, not the program: the dump
was a correct 1280 x 896 (4:3) picture, and a crop of 2240 columns read past the end of each 1280-pixel row into the
next one. Frame dumps have the picture's own shape (below); `--dump-screen A` shows them as a screen of aspect A does.

Checked: a player's start in a hidden window with `aspect_ratio = 21:9` and a memory card with game data
in Normal mode: the switch at the end of the start-up's card check (session log frame 369), the attract race at 21:9
(the game's own setting wins: only when 21:9 was chosen in the launcher before that start);
the in-game menu at the title (`tests/app/ingame_menu_wide.txt`): the switch at the first frame of the mode select
(the title showed its attract race), OPTIONS > Screen Mode shows Wide Screen, a time attack race at 21:9 with the HUD
at the edges; the same at 21:9 centered, 32:9 centered and 32:9 edges (dumps looked at); a scripted run with `--aspect
21:9`: no switch.

## What it looks like (frame dumps looked at one by one, 2026-10-27, `--scale 2`)

| scene | 21:9 (2240 x 896 dumps) | 32:9 (3413 x 896) |
|---|---|---|
| Grand Prix race (MUTE CITY Twist Road, 30 machines), start grid, countdown, race, lap 2..3 | wider view, HUD in the 16:9 middle, "1st/2nd/3rd" markers exactly over their machines, map and speed right; sharp (EFB 2560 wide) | very wide view, machines and course objects at the far sides drawn, sharp (EFB 3840 wide) |
| race result panels, the post-race menu over the replay | panels in the middle, the 3D behind widened (since 0.2.1 also the machine model behind the pilot and the place numbers of the rankings: section "Result screens") | the same (0.2.1) |
| machine settings, cup select, menus, story chapter select and mission briefing | 16:9 with bars (as designed), as sharp as before (the wider EFB is narrowed to the picture) | - |
| VS 2 players (vertical split) | each view widened; each player's HUD laid out in his own half; markers over the machines | HUD spread 100: each HUD at its view's edges |
| VS 4 players (quarters) | each view widened, each HUD in its own quarter, the dividers through the middle and from edge to edge | HUD spread 100: each HUD at its quarter's edges |
| Practice SAND OCEAN (heat haze screen effect, dust) | effect in place, no seams | HUD at the edges |
| Time attack CASINO PALACE Split Oval (dice screen effect) | fine | - |
| story chapter 1 (capsules, MD_STORY race) and its movies | race widened, mission panel and capsule counter in place; movies 16:9 with bars | - |
| replay (live cameras, course flyby) | widened; replay menus 16:9 | - |
| title attract race with "PRESS START" | widened; with the HUD spread the copyright lines go to the left edge | - |

Game state: the parity state log (`--state-log`, tools/test/state_log.py compare: machines, course records, computer
drivers, model detail levels, cameras, the three random seeds, the frame counter, every frame) of each widened run
against the same run at 16:9: **0 frames with differences** - ctests `parity_ultrawide` (Grand Prix, 32:9, HUD at the
edges, 3335 race frames), `parity_ultrawide_versus_4p` (the whole `versus_4p.txt`, 21:9, HUD spread 50: 9297 frames),
`parity_ultrawide_story` (`story_chapter1.txt` with its movies, 21:9: 3801 frames); by hand with the same script
(`tests/parity/check_ultrawide.cmake -DSCRIPT=...`): `title_to_race.txt` (Casino Palace, 32:9: 8702 frames) and
`practice_sand_ocean.txt` (32:9: 3168 frames); earlier (prototype) also Grand Prix 14885 frames, VS 2 players 6518,
replay 13489. The default (option off) passes the whole ctest suite unchanged.

Cost (`--perf`, headless, `--scale 2`, the last 600 frames of the Grand Prix race, the test PC): 16:9 1.29 ms CPU and
0.38 ms GPU per frame; 32:9 1.82 ms CPU (more objects and machines drawn) and 0.64 ms GPU (EFB 3840 x 1056).

### Known limitations

1. **Particles and sparks in the extra width**: effects die or are never spawned outside the game's 16:9 view (game
   logic, cannot change): machines at the sides have no sparks, boost flames of side machines are culled
   (burner_flame_draw draws random numbers per drawn flame, so it keeps the game's test), rain covers about 1.25 x the
   16:9 width (enough for 21:9, not for 32:9). Spot light beams (bg_common.c) and Casino Palace's meteors and sparks
   start only where the game sees them (their first test writes state or draws effect.c random numbers).
2. **Machines at the sides**: no shadow, no pilot animation update (the pilot is drawn in its last pose; only near
   machines show one).
3. **Captures** (done in 0.6.0): the race picture the game captures for the staff roll (game.c
   `game_event_capture_store`) is read back with only the middle `640 / k` native columns of a widened frame, the
   console's 16:9 view (gx.h `GXPortCopyToMemory`; docs/RENDERER.md "Copies read by the CPU"), so the photo shows what
   the console would have captured. Still a limitation: the Casino dice show the whole widened frame on their faces
   (squeezed; a copy only the GPU samples).
4. **4:3 mode**: not widened (the 4:3 HUD has no squeeze to build on; the game's 4:3 setting
   wins); the picture stays 4:3 with bars (section "The game's Wide Screen option").
5. **Points and lines** (GX point sprites, wide lines): square in vertical EFB pixels, so with the wider EFB they are
   as wide as tall on the screen instead of 4/3 wider as the anamorphic 16:9 picture shows them.
6. Scenes the policy does not know (a race inside a menu module, test modes) fall back to 16:9 with bars.
7. **HUD spread in split screens**: HUD pieces the game draws as sprite objects without the wide-screen squeeze (the
   orange "CHECK" sign of a view) stay where the 16:9 layout has them instead of moving with their group.
8. **A wider aspect ratio chosen in the in-game menu while the game shows OPTIONS > Screen Mode** (left as it
   is): the game does not take the request on that page (it keeps its own copy of the mode),
   so if the player then leaves the page with Normal, the request still switches Wide Screen on at the next options
   frame (the settings file's note is dropped by that Normal, the request already sent to the game is not). Fixing it
   needs prog.c to drop a request taken on that page; choosing Normal again afterwards keeps it.

## Implementation

### Renderer (backend-neutral GX layer + Vulkan; OpenGL follows the same interface)

- **Separate horizontal and vertical EFB scale.** The EFB is `640 sx x 528 sy` (backend.h `efb_scale_x`): `sy` is
  the internal resolution setting (`Config::internal_scale`, 0 = from the window's height), `sx = ceil(sy A / (4/3))`
  for the option's target aspect `A` above 16:9 (21:9: `sx = 2 sy`, rounded up from 1.75; 32:9: `3 sy` rounded up from
  2.67), else `sx = sy` (everything as before: the render tests, dumps and parity unchanged). `sx` is chosen from the
  *setting*, not per frame: menus shown at 16:9 then render with more columns than shown (narrowed when presented),
  but the EFB is never re-made at scene changes. Every native coordinate is scaled per axis: viewport, scissor,
  clears, EFB copy rectangles and the sizes of their textures (`w sx x h sy`; the 2x2 mipmap box filter uses
  `sx/2, sy/2`), display copies, peeks (`x sx + sx/2`, `y sy + sy/2`), the shaders' EFB-scale uniform
  (`PixelUniforms::efb = (sx, sy)`; the fog range adjustment reads x), `read_last_frame_rgba` of a black frame. Line
  widths and point sizes use `sy`. The device's `maxImageDimension2D` limits `sx` (and `kMaxScaleX` = 24, `4 sy`).
  `render::set_wide_aspect(A)` and `render::set_internal_scale` re-make the EFB at once when nothing was drawn since
  the last display copy, else right after the next display copy (before its clear, so the new EFB gets the game's
  clear colour): a change in the middle of a frame does not spoil it. The game's thread calls `set_wide_aspect`
  through the VI layer: `VIGetTargetAspect` (asked by prog.c once per frame) hands the target to the renderer when
  it changes, so every settings path (launcher, in-game menu, command line, `FZGX_ASPECT`) reaches the EFB without
  calling the renderer itself. `internal_scale_x100` / `internal_scale_y_x100` report both.
- **The aspect travels with the picture.** `VISetDisplayAspect` also calls `render::set_display_aspect` (an atomic;
  any thread); `GXCopyDisp` stamps it onto the display copy (`EfbCopy::aspect`), `present()` shows each copy at its
  own aspect (fixes the prototype's one-frame lag at scene changes: the aspect was read when presenting) and
  `render::last_frame_aspect()` returns the shown copy's. The frame interpolation replays the recorded `EfbCopy`, so
  interpolated pictures keep their aspect too.
- **Frame dumps and problem reports** resize the display copy to the screen's shape: width
  `w x A / (4/3) x sy / sx` (diag_util.h `fit_to_aspect`: the linear widening as before, averaging when narrower; 16.16
  fixed point, byte-identical between runs). With `sx = sy` exactly the old widening (1280 x 896 at 4:3, 1707 x 896 at
  16:9); 2240 x 896 at 21:9, 3413 x 896 at 32:9, 1707 x 896 for a 16:9 menu with the wider EFB, 1280 x 896 for a 4:3
  picture (the game in Normal) with the wider EFB. A dump has the *picture's* shape, not the screen's: the bars of the
  window are not in it. `--dump-screen A` (W:H or a number) puts each dumped picture on a black canvas of the shape of
  a screen of aspect A, unscaled and centred (diag_util.h `letterbox_to_screen`: bars left and right, or above and
  below for a picture wider than the screen), as a window of that shape shows it: a 4:3 race at 21:9 is 2240 x 896
  with 480 black columns on each side.
- **Window**: the picture is fitted at its aspect with black bars; a window of the picture's shape (`auto`, or a
  21:9 / 32:9 fullscreen with the matching setting) has none. `stretch` keeps its meaning.
- Test: ctest `render_gx_scene_wide` (`test_gx_scene --wide`): all 22 scenes again with 3 EFB columns per native
  column (and 6 at scale 2) - copies and their textures, mipmap copies, peeks, scissor, viewports, clears, fog,
  display copies - must give the same pixels at native coordinates; Vulkan validation clean.

### Game (src/game, every change a `/* port: */` behind `k != 1`)

- The prototype's pieces (design above): prog.c (`prog_port_wide_frame`, the projections), game.c
  `game_port_wide_scene`, font.c display frustum and HUD shift, camera.c, car.c display-only machines, background.c,
  effect.c / ptclput.c pure draw sites, screen_effect.c raw 2D, driver.c / car_marker.c 2D projections.
- **Split screens** (prog.h `ProgPort2dView`): a view's HUD is put while that view's viewport is set (enemy_ctrl.c,
  positions mapped into it by `sprite_viewport_x`) and drawn later over the whole screen by `sprite_queue_draw`.
  `sprite_put` / `sprite_put_pixels` record the current viewport per queue entry (a port-only array beside the
  queue, `prog_port_2d_view_current`); `sprite_queue_draw` selects each entry's view before drawing it
  (`prog_port_2d_view_select`), which loads the 2D projection again around that view's middle `c`:
  `x' = c + (x - c) / k`, in clip space the x row divided by `k` plus `d` times the w row, `d = (c - 320) / 320
  (1 - 1/k)` (works for the orthographic and the 55-degree perspective sprites). Only a projection made by
  `prog_port_display_projection` that is still loaded is replaced (compared with `GXGetProjectionv`). The HUD spread
  moves groups to the edges of their view (`half_width (k - 1) s`). The dividers are the screen's:
  `prog_port_2d_put_as(PROG_PORT_2D_SCREEN)` for the vertical one (stays in the middle), `PROG_PORT_2D_FULL_WIDTH`
  for the horizontal one (`half_width` 0: not widened, it goes from edge to edge). 2D drawn while a view's viewport is
  set (the machines' name plates) is widened around the viewport's own middle by the viewport itself.
- Culling: three more pure-draw sites use the display test (bg_cas.c dust, bg_san.c splash and dust queues,
  bg_common.c spot light segments, glow and flares after the spot's own test); the others stay (audit table).

### Result screens (0.2.1)

A player's report (0.1.9 - 0.2.1, a 21:9 window): after a Grand Prix race at an ultrawide aspect the panels of the
result screens were in the 16:9 layout in the middle, but the machine model behind the pilot ("time" result) was drawn
stretched to the left of its panel and cut, and the rankings (RESULTS, TOTAL RANKING, the time attack, VS and practice
rankings) lacked the place numbers and the strip of each row between its left end cap and the machine circle. At 16:9
both were right. The HUD position made no difference.

Cause (sel_static_disp.c): both are clipped by a scissor box given in the frame buffer's coordinates of the game's
640-wide screen (`sel_set_scissor_screen`: the row parts' vertex functions `sel_ranking_vertex_clip_left` / `_right` /
`_rows` / `_split`, and the machine panel's inner box), and the machine model is drawn with its own 640 x 480
orthographic projection (`sel_time_disp_machine`: `C_MTXOrtho` + `gxutil_set_projection`). Neither went through the
2D display transform of point 3 of the design: the sprites moved into the middle (x' = 320 + (x - 320) / k), their
scissor boxes stayed where the 16:9 layout has them on the widened picture, so the box of a row's left part (number,
strip) lay left of where that part is drawn and cut it away; the model was spread over the whole wide picture (k times
wider, further left) and cut by its box. The 3D behind (the live camera) is widened as designed and was never wrong.

Fix (`/* port: */`, nothing at factor 1): `prog_port_display_scissor` (prog.c) moves a scissor box's left edge and
width like the 2D it clips, x' = c + (x - c) / k around the middle c of the current 2D view (the split screens' views,
`prog_port_2d_view_select`), each edge rounded to the nearest whole frame buffer pixel by the same function, so that
boxes that touch in the game's layout (a row's left and right parts) touch exactly, with no column drawn twice and
none left out; `sel_set_scissor_screen` calls it. `sel_time_disp_machine` hands its orthographic projection to
`prog_port_display_projection_unrecorded` before loading it: the same transform, but not recorded as the 2D
projection made last, because the projection saved before the model is loaded again after it (a later
`prog_port_2d_view_select` must find and re-centre that one). The other scissor boxes of race scenes are 3D views
(camera.c, the split screens), render-to-texture passes (face.c, shadowmap.c, car.c `car_view_render*`, bg_cas.c) or
raw 2D (screen_effect.c), and stay as they are.

Why whole frame buffer pixels: GX takes the scissor box in whole pixels of the game's 640-wide frame buffer
(`GXSetScissor`), and both renderers multiply it by their whole EFB scale, so a box edge cannot fall inside a frame
buffer pixel (one is about 4 screen pixels at 2560 wide). Rounded to the nearest, an edge is at most half of one
(about 2 screen pixels) from where the 2D it clips has it. That is safe: at 16:9 the game itself truncates its boxes
from the sprites' fractional positions (`sprite_wide_x`) to whole pixels, so its own edges are up to a pixel off too;
the rows' left and right parts meet under the machine circle, which is drawn over both; the time result's pictures
are the same with both roundings below (the machine panel's box edges lie under its frame or beside the model). A
shared edge is the same pixel for both boxes, and a box that is empty at 16:9 stays empty.
The first version (0.2.1 part 2) rounded each box outwards: two boxes that touch overlapped by a pixel, and an empty
box became one pixel wide, which showed a thin line of the rows' right parts while the rows slide in (frame 9078 of
`ultrawide_results`: 3-4 screen pixels wide at 2.37 and 32:9, gone with the rounding to the nearest; every other frame
of that run is the same with both roundings).

Checked by eye (frame dumps, Vulkan): the Grand Prix "time" result, RESULTS (also while its rows scroll) and TOTAL
RANKING at 2.37 (the report's ultrawide window) and 32:9; the time attack result and ranking with the name entry; the
VS RESULTS and VS TOTAL RANKING (2 and 4 players); the story mission's MISSION CLEAR (2D only, unchanged) and the story
screens after it (16:9 with bars); the practice result and ranking. vk_guard: the three VS result screens of
`ultrawide_vs4p` change on purpose (KNOWN_DIFFERENCES), everything else is identical. ctests `ultrawide_results`,
`ultrawide_results_gl` (section "Tests").

### Settings (docs/SETTINGS.md; the launcher's page Graphics and the in-game menu)

- `[graphics] aspect_ratio`: `game` (default: 4:3 / 16:9 as the game says, no widening), `auto` (the window's shape
  when wider than 16:9; follows window resizes and fullscreen), `21:9`, `32:9`, `W:H` or a number (1..8). Live:
  `vi::set_target_aspect()` (any thread; the game picks it up at its next frame, the renderer's EFB follows).
- `[graphics] hud_position` (`centered` = the 16:9 layout in the middle, the default; `edges` = the side groups at
  the screen's edges): `vi::set_hud_spread(0 / 1)`, live. Until 2026-10-28 it was `hud_spread` (0..100 %); a file of
  version 1 is migrated (0 -> centered, anything else -> edges, the old key dropped; settings.cpp `migrate`).
- Choosing an aspect ratio wider than 16:9 switches the game's own Wide Screen option on (section "The game's Wide
  Screen option"; only the choice); the page says so next to the aspect ratio ("turns the game's Wide Screen
  on"), its tooltip that the game's Normal (4:3) wins. `[graphics] wide_screen_request` (none / pending) keeps the
  request until the game has saved Wide Screen on; no page shows it.
- Command line (any run, also headless / scripted ones, which never read the settings file): `--aspect A`,
  `--hud-position centered|edges`, `--hud-spread N` (scripts: 0..100, values between move the groups part of the way;
  in the settings shown as edges when above 0).

### Tests

- `render_gx_scene_wide` (above), `diag` (`fit_to_aspect` narrowing).
- `parity_ultrawide` (Grand Prix at 32:9, HUD at the edges), `parity_ultrawide_versus_4p` (21:9, spread 50),
  `parity_ultrawide_story` (21:9): tests/parity/check_ultrawide.cmake plays a scenario (with `!wide-screen` put in at
  the title when it has none) at 16:9 and widened with `--aspect` / `--hud-spread`, compares the state logs field by
  field and checks the last frames' sizes.
- `app_ingame_menu_wide` (tests/app/ingame_menu_wide.txt, about 20 s): the in-game menu at the title sets 21:9 and the
  HUD at the edges (menu_wide.txt); the game's switch is logged, OPTIONS > Screen Mode has Wide Screen as the game
  data's mode (LEFT RIGHT A B leaves the page without "Save changes?"), the time attack race after it is 2240 x 896.
- `app_settings` (the file's `hud_position`, the migration of `hud_spread`), `app_launcher_script` (the Graphics
  page: 21:9 and Screen edges clicked, saved).
- `ultrawide_game_4_3`, `ultrawide_game_4_3_gl` (tests/scenarios/check_game_4_3.cmake + check_game_4_3.py,
  about 10 s each alone on an idle PC, 25-40 s in the whole suite at -j 4): title_to_race.txt to frame 4260 of its
  race with the game in Normal, once with `--aspect 21:9 --hud-position edges --dump-screen 21:9` and once without
  the option, at `--scale 1`: the 21:9 screen
  picture must have black bands left and right and the plain run's race in the middle (mean difference 1.7 - 1.8,
  0.23 % of the pixels far off from the narrowed wider EFB; a shifted or doubled picture: 20 - 60 %), so not widened,
  stretched, doubled or with a moved HUD.
- `ultrawide_results` (Vulkan, 21:9), `ultrawide_results_gl` (OpenGL, 32:9) (0.2.1, section "Result screens";
  tests/scenarios/check_ultrawide_results.cmake + check_ultrawide_results.py, about 50 s each alone): the practice race
  of tests/scenarios/ultrawide_results.txt (the game's Wide Screen mode set at the title) to its "time" result (frame
  8900: the machine model turning behind the pilot), its ranking's rows sliding in (frame 9078: the boxes of their
  right parts still empty at 16:9) and its ranking (frame 9256: the place numbers), once at the game's 16:9 and once
  with `--aspect`, at `--scale 1`: the widened screens must be wider by the widening and their middle 16:9 area must
  be the 16:9 screens (mean difference about 1.1 - 1.2, every 16 x 16 block under 40, measured at most 13; without the
  fix blocks of 84 - 109 where the model or the rows' left parts were), also in narrow 4 x 32 blocks against thin lines
  such as a box edge a pixel off (under 40, measured at most 17; the outward rounding's line at frame 9078: 54 at 21:9,
  77 at 32:9).
- `app_launcher_aspect`, `app_launcher_aspect_normal`, `app_launcher_aspect_saved`, `app_launcher_aspect_reload`,
  `app_launcher_aspect_other_card` (tests/app/run_launcher.cmake, about 10-40 s each alone, up to
  60 s in the whole suite at -j 4: player-style starts in a hidden window on one save folder, each booting to the
  title's attract race; the launcher's test mode applies the player's aspect setting at start as a player's run
  does): `aspect`: on a new memory card the launcher's script
  chooses 21:9: the switch is logged, the attract race is 2240 x 896 and settings.ini has `wide_screen_request =
  pending` (the game data was saved in Normal before the switch); the next start with 21:9 unchanged asks again:
  switched on again, 2240 x 896, still pending.
  `aspect_normal`: the same choice, then tests/app/aspect_normal.txt sets Normal in OPTIONS > Screen Mode and saves:
  the request is dropped; the next start with 21:9 unchanged: no switch, 1280 x 896 (4:3 with bars on the screen).
  `aspect_saved`: game data saved with Wide Screen on by the player's own options (a headless run of
  tests/scenarios/wide_screen.txt), then a start with 21:9 and the request pending: "the request is done" at the
  load, the game's option "is on already", 2240 x 896.
  `aspect_reload`: the same choice, then tests/app/aspect_reload.txt loads the same card's game data
  again in OPTIONS > Memory Card > Manage Game Data (Normal, the same save time): the request stays (session log:
  "... no choice of the player, the request stays"), the picture is the game's 4:3 again (1280 x 896); the next start
  asks again: switched on, 2240 x 896, still pending.
  `aspect_other_card`: another card with game data in Normal saved a minute later (tests/app/card_later.txt)
  is in the folder card_a while the run starts on a new card (card_x); tests/app/aspect_other_card.txt plays the first
  start, the in-game menu puts card_a into slot A (tests/app/menu_card_a.txt), its game data is loaded: the request
  stays; then on OPTIONS > Screen Mode (Normal) RIGHT A LEFT A B leaves the page with Normal without "Save changes?":
  dropped; the next start: no switch, 1280 x 896. `app_settings`: the key, `save` keeping the file's value,
  `save_wide_screen_request`, and every case of `WideScreenWatch` (new card, card with Wide Screen, the same card
  loaded again, the slot B load, the player's Normal with YES / NO / no question, visits without a choice, another card,
  no card).
- `diag`: `letterbox_to_screen` (bars left and right, above and below, unchanged for the same shape).

## Risks

- Draw-time state: the game draws random numbers and sets flags in draw code; a draw site switched to the wider test
  without checking can change the game. Mitigation: the opt-in audit, and the state-log comparison tests above (they
  check the random seeds every frame).
- Interplay with the unlocked frame rate (docs/FRAMERATE.md): interpolated frames replay the recorded GX stream, so
  they use the same widened projections, 2D transforms and copy aspect as the game frame they come from (checked:
  `--aspect 21:9 --interp 1` on the Grand Prix race, 3146 replayed pictures identical to the game's; the second EFB of
  the replays is made with the same `sx` / `sy`).
- Performance: more objects and machines drawn (32:9 roughly doubles the visible course), wider EFB (measured above).

## Audit of the culling sites (main.rel, 75 sites)

`D` = only drawn, uses the widened test; `d` = only drawn, could switch after a second look; `K` = keeps the game's
test (its answer changes state or random numbers).

| site | class | note |
|---|---|---|
| background.c `bg_objects_draw` (2) | D | course objects |
| font.c `objput_draw_model_if_visible`, `_sorted_if_visible`, `_direct_if_visible`, `_direct_if_visible_mtxa` | D | |
| ptclput.c `ptclput_draw_point_list`, `_draw_point`, `_draw_quad`, `_batch_draw_quad`, `_batch_draw_point` | D | the culled flag is read only by ptclput's own drawing |
| effect.c glow, kinds 7, 8, 9, spark, 18, 24, 25 mask, 29, 32, 36 draws | D | no random numbers in them or in their queued nodes |
| car.c `car_disp_event` | K + display-only path | `driver_update_machine`, dark fade |
| car.c `car_model_select_lod` | K | detail level = state |
| effect.c `effect_arc_draw` (2), kinds 16, 28, 33 (queue nodes that draw effect.c numbers), kind 28 node | K | random numbers while drawing |
| burner.c `burner_flame_draw`, `burner_flame_draw_node` (3) | K | flame nodes draw effect.c numbers |
| effect.c / effect_car.c / bg_lig.c / bg_san.c `camera_test_sphere` (16) | K | update code |
| phys.c `phys_obj_draw` | K | OUTOF_CLIP flag |
| phys.c `phys_shadow_draw`, `phys_shadow_draw_scene_model` | d | shadows of physics objects |
| shadowmap.c `car_shadow_calc` | K | the shadow map is made only for machines in the game's view |
| shadowmap.c `car_shadow_draw` | d | pure drawing, but useless while `car_shadow_calc` keeps the game's view |
| bg_common.c `bg_rain_update`, `bg_compo_update` | K | respawn / hidden flag |
| bg_common.c `bg_spot_draw`: the spot's own test | K | writes the spot's brightness |
| bg_common.c `bg_spot_draw`: beam segments, source glow, camera glow, flare (4) | D | `objput_queue_model` only |
| bg_aur.c `bg_aur_spark_spawn` | K | spawns |
| bg_cas.c `bg_cas_dice_draw` | K | screen effect skip |
| bg_cas.c meteors, sparks draws | K | each drawn one takes effect.c random numbers (`bg_met_randf`) |
| bg_cas.c dust draw | D | |
| bg_por.c `bg_por_ships_draw` | d | after a look at `s_bg_por_last_car` |
| bg_san.c splash / dust queues | D | the queued draws take no random numbers |
| spline.c `ember_draw`, accessory.c, rob.c `rob_draw_ex` | d | menus mostly |
