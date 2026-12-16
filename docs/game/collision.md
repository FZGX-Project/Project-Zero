# Collision and physics

The course collision (what a machine, a camera or a particle runs into), the physics of the machines, and the
physics objects of some courses. The machines themselves (their records, models and race progress) are in
[machines](machines.md); the course's drawing and its moving parts in [courses](courses.md); the computer drivers'
racing lines (main/get_line.c) in [drivers](drivers.md); the conversion of the course collision file in
[files](files.md).

## What it does

`main/stcoli.c` is most of the original's coli.c (the rest is `main/coli.c`). It loads the course collision data,
runs the track search ("m_search": which track segments are under a position) and answers the collision queries
against the course. It also holds the physics of the machines, for example the grip (`coli_car_point_grip`), the
drive (`coli_car_apply_drive`), gravity and air drag, the walls (`coli_car_wall_response`), machine against machine
(`coli_car_collide_cars`), damage (`coli_car_damage`) and the respawn after a fall (`coli_car_update_respawn`).

## Main structures

- `ColiCourse` (main/stcoli.h): the loaded course collision data - the track nodes, the collision meshes, the scene
  objects and their templates, boxes (`boxes`, `bg_boxes`), the lap gates (`gates`), points where some objects are
  placed (`points`, `anim_points`), a grid of track node lists on the x/z plane (`node_grid`), the course fog, its
  length and whether it is a closed circuit (`is_loop`). The loaded one is `g_coli_course`.
- `ColiTrackNode`: one node of the course - its checkpoints (`ColiCheckpoint`, one per parallel branch: the part of the
  course between a start and an end plane, with its distances along the course and its links to the neighbouring nodes)
  and a tree of track segments (`ColiTrackSeg`). A segment is a transform, constant or animated, applied to its
  children; the leaves with a cross-section kind (`COLI_SEG_FLAG_*`: two flat kinds, a stadium, open round and closed
  round) are the track surface.
- `ColiMesh`: a collision mesh (the static one and the moving ones): triangles and quads sorted into a grid of cells on
  the x/z plane, a polygon list per cell and surface kind. `ColiMeshInst` is its run-time state.
- `ColiObject`: a scene object of the course (its template, position, animation, and flags such as
  `COLI_OBJECT_FLAG_DAMAGING`).
- `ColiWork`: the work area of one query (the found segments `segs`, the walls, the hits `ColiHit`), kept in the
  locked-cache scratch area (`coli_get_work`).
- `ColiTrackQuery`, `ColiTrackInfo` and `ColiCurveCache` (main/stcoli_types.h): the track records of a machine's queries
  (car.h's `CarTrackQuery` holds a query and two infos; `Car.curve_cache` is a curve key cache), kept apart so that
  car.h does not need the whole collision header.
- `PhysObj` (main/phys.h): one physics object; six kinds (`PHYS_KIND_*`: pylons, story-mode pods, rocks, small rocks,
  Casino Palace coins, Lightning energy balls), each kind a group of its own.

## Entry points and the flow of a race

1. Course load: screen_effect.c's `stage_load` calls `coli_course_load` for a course not loaded yet; it reads and
   decompresses the course's collision file, builds the `ColiCourse` (natively through `coli_file_to_native`, see the
   port's differences), creates the meshes' run-time state, lets background.c set up the scene objects
   (`bg_motion_load`) and links the checkpoints. `stage_free` calls `coli_course_free`; `stage_request_files` queues the
   file (`coli_course_prefetch`).
2. Queries: `coli_course_hit` tests a move from a previous to a new position against the parts of the course its flags
   ask for - the track (flags & 5: the track search `coli_track_search` over the given track nodes), the collision
   meshes by surface kind (the kinds of `COLI_HIT_SWEPT_KINDS` with the swept sphere, the others as a ray) and the
   objects by object kind (`COLI_HIT_OBJECT_KINDS`). It returns TRUE on a hit, with the hit's position, normal and
   time. It is called from stcoli.c (the machines' physics), car.c, phys.c, camera.c, live_camera.c, effect.c and
   background.c.
   `coli_course_box_flags` / `coli_course_bg_box_flags` give the flags of the course's boxes that contain a point (read
   for example by the background files, car.c, effect_car.c and screen_effect.c).
3. Machines: car.c's `cars_create` sets each machine up with `coli_car_init`. Each machine's "CarCalc" event
   (`car_calc_event`) takes its controls and calls `coli_car_update`. That function first runs the respawn; while
   `coli_car_update_respawn` returns TRUE (from the frame it finds the machine's place on the course until the frame
   before it puts the machine down there) the rest is skipped. Otherwise it runs the start of the machine's frame
   (`coli_car_pre_update`), the ground below it, the steering torque, the sliding, the grip of its contact points (when
   `Car.drive_frames` is not 0), the drive, gravity and air drag, the move, the mines, and its new orientation.
4. Then car.c's "CarUpdate" event (`car_update_event`) collides every pair of machines (`coli_car_collide_cars`), runs
   the walls of the machines whose physics ran (`CAR_FLAG2_PHYSICS_RAN`, `coli_car_wall_response`), then
   `coli_car_post_update` for every machine (a machine too far below the course falls off, `coli_car_fall_off`), then
   car.c's `car_course_update` (it also counts the lap gates with `coli_course_cross_gate`). A machine that has driven
   the race's laps gets its goal score there (`coli_car_goal_score`), but only while the race runs and its settings
   allow a goal.
5. Damage: `coli_car_damage` is called by the machine collisions and the post update, by phys.c (an object hitting a
   machine) and by the story scripts (story_mode.c).
6. In a race of game.c the events "CarCalc", "CarUpdate" and "PhysObjCalc" are on the race's event list, which
   `game_draw` does not run while the race is paused or over. The winning module creates the machines of its own race
   with its own event lists.

## Physics objects (main/phys.c)

game.c's `game_setup_course` calls `phys_init` (count, allocate, reset and place the objects of the course,
`phys_place_from_course` from the course collision points) and adds the events "PhysObjCalc" (`phys_update`),
"PhysObjDisp" (`phys_draw`), "PhysObjPostDisp" (`phys_draw_post_bg`) and "PhysShadowPreRend" (the rocks' shadow view,
`phys_shadow_pre_render`). `phys_update` runs every group: forces (gravity, air drag, ground friction), velocity,
collisions with the course, the other objects and the machines, and the matrices. `phys_reset` puts the objects back;
game.c calls it in `game_gap_leave_race`, which runs when the count-down of a "setting_gap", "next_stage_gap" or
"GameRestart_gap" event has run out. `phys_free` frees them (`game_leave_course`, `game_exit`). phys.c also holds a
physics test scene (`phys_test_*`) that nothing in the game code starts.

## The other files

- `main/coli.c`: points on the surface of a track segment (`coli_seg_get_surface_pos`, used by enemy_ctrl.c and
  story_mode.c; get_line.c uses `coli_seg_get_surface_width`).
- `main/spline.c`: the natural cubic spline and quaternion (squad) helpers the ghosts use (ghost.c). The same unit holds
  code of other subsystems: the ember particles of two background types ([courses](courses.md)), controller rumble
  requests, loading light lists into GX lights, and the game progress and shop items ([saves](saves.md)).
- `main/cloth.c`: a mass-spring cloth debug scene; nothing in the game calls `cloth_test_init`.

## The port's differences

- On the console the decompressed course file is used in place and its 32-bit file offsets are turned into pointers;
  natively main/coli_file.c converts it into the same structures in host byte order with real pointers
  (`coli_file_to_native`), so `coli_track_seg_relocate` is not called.
- The track query that `coli_car_probe_ground` leaves in the work area is static natively; on the console it is a dead
  stack frame that later wall tests still read on two courses.
- The physics objects' draws are tagged for the frame interpolation of unlocked frame rates
  ([FRAMERATE](../FRAMERATE.md) "Tags (0.2.0)"); the rocks' shadow view is drawn inside the shadow quality option's pass
  (`GXPortPassBegin`, [RENDERER](../RENDERER.md) "Shadow pass").
- A few reads the original makes through NULL or of unset values (for example a missing course object in phys.c) get a
  guard or a defined value.

See also [program start](program.md) (event lists), [ARCHITECTURE](../ARCHITECTURE.md) (execution model) and
[TESTING](../TESTING.md).
