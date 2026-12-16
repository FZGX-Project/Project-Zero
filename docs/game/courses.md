# Courses and backgrounds

What is drawn around the machines: the course models and their moving parts, the backgrounds of each venue with their
scene objects and special effects, the fog, the course map, the lights, the machines' shadows, and the screen effects
that copy and redraw parts of the frame. The course collision data and its search are in [collision](collision.md); the
particles of the race in [effects](effects.md); the cameras in [cameras](cameras.md).

## What it does

The "stage" part of `main/screen_effect.c` loads a course (its models, its collision data through stcoli.c, the live
camera tables and its background), animates the course's collision meshes and the course fog, draws the objects of the
meshes, and draws the course map. `main/background.c` runs the background of the course's venue: each background id has
a table of functions (`BgFuncs`, `s_bg_funcs`), most of them in the `bg_*.c` files. background.c also animates and draws
those scene objects (`ColiObject`), the skeleton-animated ones, and the start boards, and holds the animation curves
(`AnimCurveKey`, `anim_curve_eval`).

## Main structures

- `BgFuncs` (main/background.h): the functions of one background - load, init, pre_update, update, free, draw, an unused
  slot, and the callbacks for the background's models (`model_func`) and the course's scene objects (`object_func`) that
  match its name lists (`BgNamePattern`).
- `BackgroundWork` (`g_bg_work`): the loaded background (`bg_id`), its clear colour, four animation groups, the material
  callbacks the backgrounds set, the background's own work block (`work`), the screen count, the areas the camera sees
  (`area_mask`) and the start boards.
- `ColiObject` / `ColiMesh` (main/stcoli.h): the scene objects and the collision meshes of the course
  ([collision](collision.md)).
- `CarShadow` (main/car.h): a machine's shadow, handled by `main/shadowmap.c`.

## Entry points and the per-frame flow

1. game.c's `game_setup_course` calls `stage_load`: for a course not loaded yet it loads the course models, the
   collision data (`coli_course_load`) and the live camera tables; then the background (`bg_load`, unless it is kept),
   links the collision objects to the models (`coli_course_link_models`) and restarts the stage (`stage_restart`, which
   also starts the background with `bg_init`). `bg_load` loads the background's model files, allocates its work block
   and runs its `model_func` and load function.
2. game_setup_course also adds the events "StageCalc" (`stage_update`), "BackGroundCalc" (`bg_update`), "FogMain",
   "StageDisp" (`stage_draw_mesh_objects`) and "BackGroundDisp" (`bg_draw`), and the light events "GameCalcLight" and
   "CarCalcLight" with the light lists of the venue (`g_bg_game_light_lists`, `g_bg_car_light_lists`; two courses use a
   special list for "GameCalcLight").
3. `bg_pre_update` runs the background's pre-update; it is called by game.c's `game_setup_racers` and `game_reset_race`
   and by the winning module's set-up.
4. In a race the events "StageCalc" and "BackGroundCalc" run with the race's other events, which `game_draw` does not
   run while the race is paused or over. `stage_update` advances the stage time, animates the meshes and the course fog,
   and blends the fog of every screen towards the one wanted at its camera. `bg_update` advances the animation groups
   and, with one or two screens, runs the background's update; with three or four screens (or no background) it only
   animates the course's scene objects. `bg_draw` does the same with the background's draw.
5. The main loop (`main_prolog`) draws the course map (`stage_draw_map_screens`, races with a course map) and the screen
   effects (`screfc_capture` / `screfc_draw`) after the scene.
6. `stage_free` frees the background, the stage models, the collision data and the live camera tables.
   `bg_request_files` and `stage_request_files` queue the course's files for loading into ARAM ahead of time (callers
   game.c, sel.c and title.c).
7. The selection menus show a small preview stage (`stage_load_sel`, `stage_draw_sel`; for example sel.c, customize.c,
   archive.c).

## The backgrounds

The background id is the venue of the course (`g_course_venue`). Entries of `s_bg_funcs`: 1, 17 and 18 the functions
named after Mute City (in bg_cas.c), 2-3 Port Town (bg_por.c), 4-5 Big Blue (bg_big.c), 6-7 Lightning (bg_lig.c), 8-9
Sand Ocean (bg_san.c), 10 Green Plant (bg_for.c), 11-12 the ember particles (in spline.c), 13 Casino Palace (bg_cas.c),
14 Outer Space (in bg_cas.c), 15 Aeropolis (bg_tow.c), 16 bg_aur.c, 19 in ranking.c, and 20 the stage of the winning
ceremony and the interview (bg_win.c). `main/bg_common.c` holds what they share: spot lights, the sun and its lens
flare, rain, the lap panels of the start gate and the video screen of the start countdown. Some files hold code of other
subsystems as well (named in their headers): bg_aur.c JPEG decoding and the machine maps of the selection screens,
bg_cas.c the animated texture layers and the emblems of custom machines, bg_for.c the fixed camera
([cameras](cameras.md)), bg_lig.c the stubs of the arcade link.

## The other files

- `main/shadowmap.c`: each machine's shadow is a small texture of its silhouette, rendered by the "CarShadowPreRend"
  event (`car_shadow_prerender`), placed by "CarShadowCalc" (`car_shadow_calc`) and drawn under the machine through the
  2D ordering table (`car_shadow_draw`, from car.c's `car_disp_event`).
- `main/light.c`: a registry of GX light objects, specular light directions and light sets; game.c and other modules
  (for example sel.c, title.c, story_mode.c and winning.c) give it a buffer with `light_init`.
- `main/ptclput.c`: textured squares for the effects, drawn at once or queued during the frame and drawn together with
  additive blending (`ptclput_draw`, called by font.c).
- `main/objput.c`: the allocation hooks of main.dol's model loader and a few drawing helpers.
- `main/bg_interp.h`: the port's helpers of the frame interpolation tags of the course objects (no original
  counterpart).

## The port's differences

- The course objects, the meshes' objects and many background effects are tagged for the frame interpolation of unlocked
  frame rates ([FRAMERATE](../FRAMERATE.md) "Tags (0.2.0)").
- Ultrawide pictures: scene objects are culled against the displayed picture, the screen effects follow the wider frame,
  and the course map can move with the right HUD group ([WIDESCREEN](../WIDESCREEN.md)).
- The machines' shadows are drawn inside the shadow quality option's pass and drawn again after that option changes
  ([RENDERER](../RENDERER.md) "Shadow pass").
- The skeleton-animated objects use native motion lists built from the motion files (main/mta_file.c,
  [files](files.md)).
- Reads the original makes one entry past a level-of-detail list are checked first, and a few values it leaves unset get
  a defined value.

See also [program start](program.md) (event lists) and [ARCHITECTURE](../ARCHITECTURE.md) (execution model).
