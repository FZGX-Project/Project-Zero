# Computer drivers

How the machines without a player are driven, how their driving lines are recorded, and the race HUD that shares
their source file. The race around them is in [the race](race.md); the machines themselves, their physics and the
course data they read are in [machines](machines.md), [collision and physics](collision.md) and
[courses](courses.md).

## What it does

A computer machine follows one of the course's driving lines, boosts, drives into the pit areas when it is low on
energy and onto dash plates it chose, overtakes and attacks the machines around it, and speeds up or slows down by
where it is against the players' machines. How strongly it does each of these comes from two tables:

- the level parameters (`s_enemy_level_params`, `ENEMY_PARAM_*`: the acceleration in its three cases, the margin,
  steering, strafing, boosting and attacking), one row per level. The level is the race class
  (`RaceSetup.race_class`); the story mode has levels of its own and the title module's demo races always use the
  Expert level.
- the personality of each machine (`EnemyPersonality`, `s_enemy_personalities`, by machine id): its line, how often
  it boosts, takes dash plates and attacks, and the energy below which it goes to the pits.

## Main structures

- `EnemyCtrl` (`s_enemy_ctrl`, enemy_ctrl.c): the course-wide state - the driving lines (`lines`: a lateral offset
  per course point, `ENEMY_LINE_NUM` lines of `ENEMY_LINE_POINT_NUM` points), their points on the course surface
  (`line_pos`), the course marks (dash plate areas), the relations between the machines (`EnemyRelations`), the level
  and its parameters, and whether the machines are driven at all (`active`).
- `CarCpu` (`Car.cpu`, main/car.h): the driving state of one machine - its controls for the frame (steering, pitch,
  acceleration, brake, strafe), the lateral position it drives to, its state (`CAR_CPU_STATE_*`: the rank states
  leading, racing and chasing, then avoid, recover, overtake, attack), its line, its target machine and its flags
  (`CAR_CPU_FLAG_*`).

## Entry points and the per-frame flow

1. `game_setup_course` (race) calls `enemy_ctrl_init`: it loads the course's driving lines (four straight lines when
   there is no line file), places them on the course surface, picks the level and the course marks, then resets the
   machines (`enemy_ctrl_reset`). The winning scene does the same for its own race.
2. game.c adds the event "EnemyTotalControlMain" (`enemy_ctrl_update`): while the drivers are active and the race is
   not paused or over, it works out which machines are near each other, the computer machines' timers, a line change
   when a machine is on another course branch than its line, and the players' best and worst ranks and distances.
3. car.c adds the event "EnemyControlMain" (`enemy_control_main`) for every computer machine (`enemy_car_init` turns
   a machine into one; also when a player's machine is handed to the computer at the goal). Under the same two
   conditions it waits for the start, then picks the state, the lateral position to drive to (the line ahead, a pit
   or dash plate area, beside the machine it overtakes) and the boosts, and steers and strafes towards that position.
4. `enemy_car_apply_input` hands the controls to the machine (car.c's `car_calc_event`).
5. `enemy_ctrl_set_active` starts and stops all of it: game.c turns it on at `game_start_race` and off when the
   course is left and at `game_exit`; car.c's `cars_create` turns it off, and the winning scene switches it for its
   own race.

Scripted drivers: with `CAR_CPU_FLAG_SCRIPT_DRIVE` (set by the story mode) or `CAR_CPU_FLAG_SCRIPT_FOLLOW` (set by
the winning scene) `enemy_control_main` hands the machine to `cpu_script_drive` / `cpu_script_follow`
(main/archive.c), which work through the same `CarCpu` fields; some modes of `cpu_script_drive` still call the normal
driver and then change its controls.

The random numbers of the drivers start from a seed the replay code keeps (`enemy_ctrl_reset`, `replay_get_tick`),
so a replay repeats the computer machines' decisions.

## Recording driving lines

`main/get_line.c` is a development tool: with the debug keys on, `get_line_record` (called by game.c and the winning
module) takes the driving lines on its first call; then, unless the first machine is driven by the computer, it
writes that machine's lateral position into a driving line at every course point it reaches and prints the values.
`get_line_get_frame` lets a camera mode follow the recorded line, and `enemy_ctrl_update` can write the lines to the
host's file system of a development system.

## The race HUD

The second half of enemy_ctrl.c is the race HUD (a separate source file on the console; its name is not known):

- `hud_draw_screen` draws once per frame over all screens (the faces of the first placings, the time limit; the
  course panels during the course view); `hud_draw_view` draws the HUD of each camera view and picks
  `hud_draw_single_view`, `hud_draw_split_view` (2 to 4 players) or `hud_draw_link_view` (a linked race). Neither
  draws anything during the course intro and the machine settings of a race.
- The elements: energy meter (`hud_draw_energy`), placing, speed, lap counter, race time and lap times, spare
  machines, destroyed machines, the wrong-way sign, the story mode's mission displays and messages, the course map
  markers (`hud_draw_map_markers`).
- The race (`game_draw`) and the story module draw the HUD; `hud_reset` (`game_init`, `game_race_start_init`) sets
  the default elements, and several modules hide it (`hud_hide_all`).

The 2D drawing it builds on (sprites, bitmaps, the digit images) is in [2D text, sprites and bitmaps](twod.md).

## The port's differences

- enemy_control_main reads one point past the end of the last driving line in the last fraction of a lap (the
  other lines read the next line's first point there, as on the console). On the console that read gives the header
  of the next heap block; natively that header holds host pointers that change from run to run, so the port gives
  the byte the console read there on Dragon Slope, the only course measured, and for the point the origin, which the
  machine's maths absorb like the console's tiny values; the race stays the same every run
  ([PROBLEMS](../PROBLEMS.md) P-301, found by the [sweep](../TESTING.md); the other courses are an open question
  there).
- `enemy_set_rand_seed` is a port helper for the frame-by-frame comparison with the original (the state log); the
  original takes the seed from the console's clock.
- On ultrawide screens the horizontal split-screen divider goes from edge to edge of the widened picture, and the
  vertical one is placed as the screen's 2D, not the view's ([WIDESCREEN](../WIDESCREEN.md)).
- Two split-screen HUD elements (the energy and the lap counter) return early when there are no machines
  (`car_get_course` gives NULL), where the console reads through a NULL pointer; the split-view HUD calls them only
  for views that follow a machine.
- `get_line_record`'s float to integer conversions round toward minus infinity (`floorf`), as the original's do
  with its rounding mode.

See also [program start](program.md) (event lists), [ARCHITECTURE](../ARCHITECTURE.md) (execution model) and
[RENDERER](../RENDERER.md).
