# Cameras

The cameras of a scene: the game cameras that follow the machines, the "live" TV-style camera of replays and demo races,
and a fixed camera; the split of the screen into views for two to four players; and the look-at camera the menu modules
drive. The course and background drawing that runs once per view is in [courses](courses.md); the machines in
[machines](machines.md).

## What it does

`main/camera.c` is the camera manager. It owns up to four game cameras (one per player view), the live camera and the
fixed camera, picks the screen layout from the camera type and the number of players, and sets a view's viewport, view
matrix and projection before it is drawn (`camera_set_view`, step 6 below). It also shakes the cameras and works out
the positional sound of the machines as heard from the camera of the view. `main/live_camera.c` chooses and moves the
shots of the live camera and draws the replay HUD around it: the camera mode or view name, the speed meter and the music
list.

## Main structures

- `CameraManager` (main/camera.h): the camera type (`CAMERA_TYPE_*`: game cameras of the players, live camera, live
  camera with a small game-camera window, fixed camera, or the live camera playing a scripted table), the screen mode
  (`CAMERA_MODE_*`: one view, two views top/bottom or left/right, three-view layouts, four quarters, live, fixed), the
  view being drawn and the size of each view.
- `Camera`: one game camera - the machine it follows (`target`), eye, point looked at, view matrix and the one of the
  previous frame, field of view, the row of its zoom table, and its kind (`CAMERA_KIND_*`: chase behind the machine,
  fixed views around it, scripted moves, the machine being put back, holding still, a fall off the course, or a blend
  along the course).
- `LiveCamera` (main/live_camera.h): a mode (how shots are chosen, `LIVE_CAMERA_MODE_*`, for example automatic, course
  cameras or the scripted table) and a shot type (`LIVE_CAMERA_TYPE_*`: chase, onboard, side, rival, course camera,
  scripted table); each type has an init and an update function.
- `CameraState`: the look-at camera of the menu modules (eye, point looked at, field of view, roll).

## Entry points and the flow of a scene

1. `camera_create` allocates the manager, the four game cameras and the live camera on the main heap and adds the events
   "CameraExec" (to the first event list it is given) and "CameraDisp" (to the second). Its callers are game.c
   (`game_setup_racers`), sel.c, customize.c, car_colchg.c and winning.c; `camera_destroy` frees them again.
2. `camera_set_type` first kills the camera events it added before. It then sets the mode: with the player type from the
   number of machines with a camera and the two- and three-player layouts (`camera_set_layout_2p` / `_3p`); the fixed
   type gets the fixed camera of bg_for.c and its event "FixCameraExec". It starts one game camera per game view of the
   mode (`game_camera_init`, event "GameCameraExec") and the live camera when the mode has one (`live_camera_init`,
   event "LiveCameraExec"). It is called from game.c, live_camera.c, story_mode.c, title.c, operation.c and winning.c;
   game.c for example sets the player cameras when the course view before a race ends (`game_course_view_exit`), the
   fixed camera in the course intro (`game_course_intro_init`) and the live camera when a replay is played back
   (`game_start_race`).
3. The events "CameraExec", "GameCameraExec", "LiveCameraExec" and "FixCameraExec" go to the first event list given to
   `camera_create`. In a race of game.c that is the race's event list, which `game_draw` does not run while the race is
   paused or over.
4. "GameCameraExec" (`game_camera_exec`) updates a game camera's kind and zoom row from its machine, moves it, and
   builds the view matrix and the view frustum. Shakes come from `game_camera_set_shake` (called by effect_car.c's
   `effect_car_explode`).
5. "CameraExec" (`camera_exec`) runs the live camera's controls: follow another machine (`live_camera_switch_target`)
   and the next camera mode (`live_camera_cycle_view`), both only when the replay controls are allowed
   (`live_camera_replay_input_allowed`), and its music (`live_camera_bgm_update`). "CameraDisp" (`camera_disp`) draws
   the replay HUD (`live_camera_draw_hud`, which draws nothing when no replay is playing).
6. Drawing: `camera_set_view` makes a view the current one. In the fixed camera's mode (`CAMERA_MODE_FIX`) it returns at
   once; with `CAMERA_MGR_FLAG_STATE` (no code of the game sets it) it uses the menu camera instead. Otherwise it sets
   the view's viewport and scissor, takes the view matrix of the view's camera, sets the perspective and updates the
   machines' positional sound (`camera_sound_update`). Its callers: game.c's `game_draw` (once per view),
   story_mode.c's `story_run_tasks`, winning.c's `winning_run_tasks`, and background code in bg_aur.c, bg_cas.c,
   bg_common.c, bg_for.c, bg_lig.c, bg_por.c, bg_san.c, bg_tow.c and ranking.c (for example the backgrounds'
   pre-update and update functions).
7. The live camera's course cameras and scripted table come from per-course tables: `stage_load` calls
   `live_camera_load_tables` and `stage_request_files` queues them ([courses](courses.md)).
8. The menu camera (`camera_state_*`) is used for example by interview.c, winning.c and emb_paste_editor.c; its debug
   controls and a camera editor are in camera.c as well.

## The port's differences

- `camera_set_view` tags each view for the frame interpolation of unlocked frame rates, and a camera cut
  (`camera_set_cut`) stops the interpolation across it ([FRAMERATE](../FRAMERATE.md)).
- Ultrawide pictures: the culling of objects that are only drawn sees the widened picture, while the game's own view
  frustum stays as it is ([WIDESCREEN](../WIDESCREEN.md)).
- The live camera's tables are converted from big-endian records in place after the read ([files](files.md)).
- The live camera's update runs through a small adapter event, and a few reads the original makes before a NULL test or
  of unset values are guarded or given a defined value.

See also [program start](program.md) (event lists) and [AUDIO](../AUDIO.md) (sound of the machines).
