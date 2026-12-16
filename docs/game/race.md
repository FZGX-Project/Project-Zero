# The race

The race scene of main.rel: setting a race up, running it state by state, its pause and result menus, the results
of a Grand Prix, the ghosts of the time attack and the replays. Machines, computer drivers, courses and effects
have their own documents ([machines](machines.md), [computer drivers](drivers.md), [courses](courses.md),
[effects](effects.md)); this one is about what ties them into a race.

## What it does

A race is described by one set-up block, `GameSettings` (`g_game_settings`, `main/game_c.h`): the laps, the race kind
(`GAME_RACE_KIND_*`: VS battle, Grand Prix, time attack, free run, story, plain, and a survival kind the game
never sets), the course or cup, the players and racers, the rank order, the per-racer results (`GameRacerResult`),
the flags (`GAME_SETTINGS_FLAG_*`) and the race hooks. The menu modules fill it (`game_setup_race`,
`game_set_players`, `game_set_cpu_racers`) before the race starts.

The race hooks are how a menu module or the story mode changes a race without changing game.c: `frame_hook`,
`race_start_hook`, `countdown_hook`, `racing_hook`, `result_hook`, `fail_result_hook`, `leave_hook`, `pause_hook`,
`start_grid_hook`, `race_end_hook` and the per-machine `car_hook`. Each of them except `car_hook` (no return value) and
`race_end_hook` returns `GAME_HOOK_*` bits (skip the rest of the frame, end the race, stop); the value of
`race_end_hook` says whether the race goes on, was finished, was lost (retired or failed) or goes back to the title.
`game_init` installs `game_hook_check_race_end` as the default end test.

## Entry points and the per-frame flow

The race is the scene `MD_GAME` (see [program start and modes](program.md)) with four functions:

- `game_init` sets up the race: the game heap or the main heap, three event lists, two sub-heaps cut from blocks of
  the main heap (the second one is `game_get_sub_heap`), the players, machines and events, and the course - except
  in a Grand Prix with players, which starts with the course intro and the machine settings; there
  `game_customize_exit` sets the course up.
- `game_update` runs one frame: the `frame_hook` (which can skip the rest of the frame), the pause menu (opened with
  START while the race runs), leaving the scene after the fade-out, and the race state.
- `game_draw` runs the event lists (the race's own events not while the race is paused or over; a replay that has to
  catch up runs them several times in one frame), counts the race clock (from the state "race" on, not while paused
  or over), and draws each view.
- `game_exit` tears all of it down again.

A menu module runs a race inside its own scene instead: `game_sub_start` registers a set-up function, and
`game_sub_update` calls `game_init` on the first frame, then `game_update`, and `game_draw` unless the race is set
up without drawing (`GAME_SETTINGS_FLAG_NO_DRAW`), and `game_exit` at the end. The users are the title module (its
attract demo in title.c and the arcade information screens of title/operation.c), the replay module and the story
mode.

The race states (`SMD_GAME_*`, table `s_game_states`, each with an init, update and exit function) are:

| state | what happens |
|---|---|
| `course_intro` | the course's intro: its name, the overview camera and the course's mini stage |
| `customize` | the machine settings screen of the sel module (balance slider, colour) |
| `course_view` | the fly-over of the course with its music; A or START shortens it |
| `race_start` | start grid, HUD, countdown events (none with `GAME_SETTINGS_FLAG_NO_COUNTDOWN`), replay record / play |
| `race` | the race itself, the time limit, the end test of `race_end_hook` |
| `race_result` | the result menu ("Retry", "Settings", "Quit", "Replay", "Save Replay", ...) |
| `fail_result` | a lost race, e.g. no spare machine left |
| `pilotpoint`, `over`, `ticket` | the hand-over to the pilot point scene; the game-over screen; a held state A ends |

Inside the race, `game_car_hook` runs for every machine before its controls are used (holding the machines at the
start, rolling starts, the players' controller kinds), and `game_car_update` is game.c's per-machine race function
(the goal, the checkpoint time bonus, a new lap and its HUD messages). The start countdown is the event
"start_countdown" (`game_event_start_countdown`).

## Results, rewards and records

- `game_calc_pilot_points` computes a racer's pilot points: the placing, the time against the target time (time attack),
  the machines destroyed and, for a machine at the goal, also the booster, the top speed (time attack), the win, the
  specials, a beaten target time and safe driving. `game_calc_total_ranking` ranks the racers by their points (in a VS
  battle the players by their VS points).
- `game_cup_rewards` runs after the last race of a Grand Prix: a win clears the cup at its class and can make the
  Diamond cup or the Master class available, and player 1's place gives tickets, pilots or custom parts.
- A Grand Prix has spare machines by class (`game_get_spare_machines`); choosing "Retry" or "Settings" in the race's
  menu costs one.
- `game_record_time_attack` enters player 1's time attack into the course's record of the 10 fastest times.
- `game_event_car_status_check` checks a time attack while the race runs (not in a replay): before the goal the
  machine's parameters must still be those of its machine and slider; at the goal the time must be at least 20
  seconds and agree with the frames counted. Otherwise the race becomes a plain race (kind 6) and no longer counts as
  a time attack.
- `game_notice_start` shows the "new item unlocked" notice, when there is something new, after a time attack (the result
  screens, through `game_notice_start_in_race`), a story chapter, an interview or the winning scene.

## Ghosts and replays

The ghosts run only in time attack races (race kind 2; the code also accepts a kind 10 that has no name) and in story
races that have a story ghost (`ghost_race_init`). `main/ghost.c` records the player's machine frame by frame
(`GhostFrame`: a packed position, the rotation, the lap) up to a maximum length. When "Retry", "Replay", "Settings"
or "Proceed to Next" is picked in the race's menu, a finished race can become the player's ghost (the session's first,
or one faster than it): it is packed into a ghost of at most 1000 key frames (frames around jumps, spins and crashes
are kept). Up to four card ghosts and the course's staff ghost are chosen on the sel module's course menu
(`ghost_list_*`); in the race the events "GhostCalc" and "GhostDisp" run a state table (`GHOST_STATE_*`) that replays
and draws them as transparent machines. The story mode has a ghost of its own (`ghost_story_draw`).

`main/replay.c` records a race as controller events: while a replay is recorded or played back (and not paused),
`pad_update` hands the frame's controls to `replay_pad_update`, which keeps one event per change when recording and
puts the recorded controls back during playback. `replay_record_update` keeps the race's highlights ("racer"
records) for the replay cameras, and `replay_save` writes everything into a bit stream for the memory card
([saves](saves.md)).

## Also in these files

- `main/driver.c`: the pilots sitting in the machines (`driver_create`, `driver_update`, `driver_draw`; see
  [pilots, models and motion](pilots.md)), the retrace callbacks, the debug text list (`print_*`), the module modes
  that load the menu modules (`module_mode_init`) and a small 2D drawing helper (`draw2d_*`).
- `main/car_test.c`: the CAR TEST machine viewer (a debug mode nothing calls), the fog of the screens
  (`screen_fog_set`, `screen_fog_off`) and the emblems drawn on the machines (`car_emblem_draw_*`).

## The port's differences

- Each of the two race heaps gets 8 MB more than on the console (`GAME_BLOCK_PORT_EXTRA`): the native collision
  data and model headers with 64-bit pointers need more room than the console's structures.
- The interview capture and the replay stream get buffers of their own; on the console both reuse the start-up
  logo image's memory.
- The story and staff ghost files are big-endian; the port parses them into native structures
  (`ghost_load_file_data`). Ghosts saved to a card use the port's own save format (see
  [INPUT_AND_SAVES](../INPUT_AND_SAVES.md)), while a replay stream keeps the console's byte layout, so a replay is the
  same bytes on every host.
- The ghosts are tagged for the frame interpolation of unlocked frame rates ([FRAMERATE](../FRAMERATE.md)), and the
  2D helper of driver.c follows the ultrawide projection ([WIDESCREEN](../WIDESCREEN.md)).
- Where the original reads in front of its arrays (the time gap to a ghost before its first key frame), the port
  uses the segment from the first key frame instead (`ghost_get_frame_gap`).

See also [ARCHITECTURE](../ARCHITECTURE.md) (execution model, menu modules).
