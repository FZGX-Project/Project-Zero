# Machines

The machines of a race: their records, display models, controls, where each one is on the course, the ranking, and the
parts drawn with them (jet flames, the markers over other machines). Their physics (contact with the course, drive,
walls, collisions between machines) is in [collision](collision.md); the computer drivers that steer the computer
machines are in [drivers](drivers.md); their effects (sparks, boost flames, smoke) in [effects](effects.md); the pilots
sitting in them in [pilots](pilots.md).

## What it does

`main/car.c` holds the display models of the machines (loading, colours, levels of detail, drawing body and parts), the
race's machines (`cars_create`, the per-machine events), the start grid, placing a machine on the track, where each
machine is on the course (`car_course_update`), the ranking (`car_rank_update`), the getters other modules use
(`car_get_*`), the machine views of the menus (`car_view_*`) and the story mode's extra models.

## Main structures

- `Car` (main/car.h): one machine of the race (car.c's array `s_cars`): flags (`flags`, `flags2`, `flags3`), its index
  and controller port (`player`), position, momentum, orientation and the drawn transform (`body_mtx`), speed, energy,
  the camera that follows it (`camera_index`), its four contact points (`CarContactPoint`) and four wall corners
  (`CarWallCorner`), its track queries, and pointers to its course record (`course`) and, for a computer machine, its
  driving state (`cpu`).
- `CarCourse`: where a machine is on the course - its track node, the lap distance, the start / goal line crossings
  and laps, the lap and race times (`CarTime`) and the last safe position, kept up to date by `car_course_update`;
  also its rank, which the ranking (`car_rank_update`) sets.
- `CarCpu`: the driving state of a computer-driven machine, filled by enemy_ctrl.c or by the scripted drivers
  ([drivers](drivers.md)).
- `CarModelParams`: what to load for a machine (machine id, model slots `gma_mask`, colours `color_mask`, custom parts);
  `SelMachineModel` (main/archive.h) is the loaded display model.
- `CarView`: a view rendered into a texture (`car_view_render`), for example the machine views of the menus.
- `CarRaceInfo` (`g_car_race_info`): race information the winning and interview modules read.

## Entry points and the flow of a race

1. game.c's `game_create_cars` calls `cars_create`: the machines' records and parameters (`coli_car_init`), the
   controller port of each player's machine, a "CarCalc" event per machine, and for the computer machines their driving
   state and the "EnemyControlMain" event.
2. `car_models_create` loads the machines' display models (`car_models_load_race`), creates the burners and the kind-1
   effect of each machine, its shadow, and the emblem views of the modes that show emblems, and adds the events
   "CarShadowCalc", "CarShadowPreRend" and, per model, "CarDisp". `car_events_init` adds "CarUpdate". game.c calls both
   in `game_setup_racers` for the title's race and a Grand Prix race, and in `game_course_view_exit` (the end of the
   race state "course_view") for the races that are not Grand Prix races; the winning module calls them for its own
   race.
3. "CarCalc" (`car_calc_event`): the machine's controls (a player's from its controller, a computer machine's through
   `enemy_car_apply_input`, none with `CAR_FLAG_NO_INPUT`), the side and spin attack requests, the machine hook
   (`car_set_hook`; game.c installs `game_car_hook`), then the physics (`coli_car_update`).
4. "CarUpdate" (`car_update_event`): the collisions between the machines, the walls, then `car_course_update` for every
   machine (track node, off-course and wrong-way tests, lap distance, line crossings, lap times, last safe position),
   the goal check, and - unless the race set-up has `GAME_SETTINGS_FLAG_NO_CARS` - the ranking (`car_rank_update`,
   after `car_rank_init` the first time) and the positions of the players' machines and of the best-ranked other
   machine in `GameSettings.car_pos`; finally the update function passed to `car_events_init` (game.c:
   `game_car_update`).
5. In a race of game.c the events "CarCalc", "CarUpdate" and "Burner" are on the race's event list, which `game_draw`
   does not run while the race is paused or over; the winning module runs its own race with its own event lists.
6. "CarDisp" (`car_disp_event`): the ambient light (darker in dark areas of the course), the machine with its model slot
   and alpha, its pilot (driver.c), the crash model of a destroyed machine, and its shadow (shadowmap.c).
7. Levels of detail: `car_models_measure_lod` measures the draw time of every loaded model slot when game.c sets the
   machines' models up; game.c's "SetAllCarLOD" event (`car_models_budget_lod`) picks each machine's slot and, while
   the sum of the measured times is above a budget (or emblem views are shown), hides small machines or steps machines
   down to other loaded slots.
8. Placing: game.c's `game_start_race` puts the machines on the start grid (`car_grid_place_all_still`, or with a
   rolling start `car_grid_place_all_speed`); during the respawn of a machine that left the course stcoli.c finds its
   place on the middle of the track with `car_place_on_track_center` ([collision](collision.md)).

## Burners and markers

- `main/burner.c`: the jet flames at the back of the machines. `car_models_create` creates one `Burner` per burner
  record of the machine's .fmi data (`burner_create_car`; ghost.c uses it for the ghosts' machines too). game.c adds
  the events "Burner" (`burner_update_all`) and "BurnerDisp" (`burner_draw_all`) with the models: the flames follow
  their machine, glow up while it boosts or flashes, and are drawn through the ordering table.
- `main/car_marker.c`: the markers of the race screens, added by game.c outside the title and replay modes (events
  "Check" and "CheckDisp"): an arrow at the bottom of a screen pointing at the nearest machine behind (the "chaser"),
  plates over the other players' machines and - when ranks are shown (in the story mode only with
  `g_race_mode.show_ranks`) - over the first three, and the ghosts' names. The winning module draws plates with
  `car_marker_draw_plate`.

## Steering wheels (main.dol)

`dol/steering.c` and `dol/steer_force.c` are the steering wheel library: wheel channels that are read and calibrated,
and force feedback effects (constant, ramp, periodic waves, spring and damper). Its users: dol/main.c starts it
(`steer_init`) and reads it (`steer_read`); main/_prolog.c opens and reads the wheels (`pad_read`, `pad_poll_buttons`);
main/ranking.c creates, starts, stops and destroys its force effects; main/reset.c shuts it down. Natively no wheel
is ever connected, so `steer_open` fails and `steer_read` reports every port as empty
([INPUT_AND_SAVES](../INPUT_AND_SAVES.md) "PAD and SI").

## The port's differences

- A machine's .fmi data is converted into the native `MachineFmi` (`fmi_file_read`) instead of being read as bytes
  ([files](files.md)).
- The measured model draw times are stored as 0 unless a development switch asks for the measured ones, so the levels of
  detail, and the race with them, do not differ from PC to PC ([TESTING](../TESTING.md)).
- Ultrawide pictures draw race machines that are outside the game's view but inside the widened picture
  ([WIDESCREEN](../WIDESCREEN.md)).
- The machines, their shadows, their body's texture scroll, the burners and the markers are tagged for the frame
  interpolation of unlocked frame rates ([FRAMERATE](../FRAMERATE.md) "Tags (0.2.0)").
- When every burner slot is in use, a new burner is not created (the original copies it to address 0); a few values the
  original leaves unset get a defined value.

See also [program start](program.md) (event lists), [ARCHITECTURE](../ARCHITECTURE.md) (execution model) and
[RENDERER](../RENDERER.md) (the shadow pass).
