# Sound front end

The game side of the sound: main.rel's sound front end (`main/sound.c`), which starts the audio libraries, plays the
music, loads the sound effect banks of each mode and turns race events into sound effects, and main.dol's sound effect
driver "sasnd" (`dol/sasnd*.c`), which plays those banks on AX voices. The audio libraries themselves (AX, AXFX, MIX,
AXART, AR / ARQ, the CRI ADX player) are the port's, described in [AUDIO](../AUDIO.md).

## What it does

- Music: ADX streams on two CRI players (`g_sound_streams->adxt[0]` and `[1]`), with fades and the switch to the
  final-lap music.
- Sound effects: four of the sasnd driver's 16 bank slots, picked by the mode when the sound is opened
  (`sound_se_pack_load`): slot 0 for the title and the arcade set-up mode, slot 1 for the race, movie, story and
  replay modes, slot 2 for the menus before a race, the garage and the pilot points, slot 3 for the test (not its
  sound test), winning and interview modes; other modes load none. Closing the sound unloads slots 1-3 again
  (`sound_se_pack_unload`); the front end unloads slot 0 only at the reset (`sound_quit`).
- Race sounds: machine noises, hits and scrapes, boost and brakes, landings, the countdown, the announcer and the
  pilots' cheers. The camera code works out how the machines are heard from the camera (`sound_car_position`), and
  `sound_se_play_at` plays an effect at a point of the course, heard from the camera.

## Main structures

- `SasndWork` (`g_sasnd_work`, dol/sasnd.h): the driver's main state - bank slots, MIDI channels, voices, the
  sequencer's tracks, and the queue of 64 messages from the game (`msg_queue`).
- A driver message is a 32-bit MIDI-like word (status, two data bytes, a part number; dol/sasnd.h): note on / off,
  control and program change, pitch bend, and the driver commands 0xA0-0xAF (for example part levels, pause and
  resume, aux effects, sequences and the sound effect slots).
- dol/sasnd_se.h: the 16 sound effect slots (`s_se_slots`), each playing one sound effect of a bank, driven by the
  commands `sasnd_se_command` builds.
- `SoundStreams` (`g_sound_streams`): the two music players and their work areas; `g_sound_players`: the machines the
  race sounds follow.

## Entry points and the per-frame flow

1. Start-up (`main_prolog`): `sound_aram_init` sets up the sound memory (ARAM) and its DMA queue; later `sound_init`
   starts AI, AX, AXART, MIX and the ADX library, registers the AX frame callback (`sound_ax_frame`), starts the
   driver (`sasnd_init`, its memory from the resident heap and ARAM) and creates the two music players.
2. Every AX frame (5 ms): `sound_ax_frame` runs the driver (`sasnd_update`: the messages queued by the game, the
   voices that ended, the sequencer), the articulators and the mixer while the driver runs (from the first
   `sound_open`; a restart stops it until the next one).
3. Every frame (main loop): `sound_update` runs the fades (`sound_fade_update`), mutes the race effects while
   `game_race_ended` says so (the race's paused flag, `GAME_SETTINGS_FLAG_PAUSED`), and runs the ADX server
   (`ADXM_ExecMain`). It does nothing while the audio is being restarted.
4. A mode or scene opens the sound with `sound_open` (its bank, new music players where needed, the race sound state)
   and closes it with `sound_close` (bank unloaded; the music players are destroyed unless a reset is pending or the
   machine select of the menus is shown, where the music goes on). The race (`game_init` / `game_exit`) and the
   prologs, epilogs or scene set-ups and clean-ups of the customize, interview, movie, pilotpoint, profile, replay,
   sel, story and winning modules call them, the reset calls `sound_close` (item 9); the title logos and the arcade
   set-up mode use `sound_title_open` / `sound_title_close` (a call of `sound_open`, a copy of `sound_close`).
5. In a race: game.c's "sound_init" event sets the driver up for the race in its first run, then calls
   `sound_race_update` at each run (`game_event_sound_update`) (the hit and scrape timers, the pit area and brake
   effects, landings, the delayed announcer line, the final-lap music switch). Outside the replay mode that work is
   skipped while the race runs inside a menu module and in a race's machine settings and result screens, which take
   the race's own-scene flag away (`game_is_own_scene_or_replay`). `sound_race_reset` starts a race's sound state;
   `sound_race_se_stop` silences the race effects (for example when the pause menu or the result screens open) and
   `sound_race_se_resume` turns them back on.
6. Effects are posted with `sound_se_play` (not while the race effects are muted) or `sound_se_play_unmuted` (also
   then); neither posts while AX plays more than 45 voices. Both put a message into the driver's queue
   (`sasnd_queue_put`). The camera code places the machines' sounds (`sound_car_position`, `sound_car_slot_update`,
   `sound_car_doppler`).
7. Music: `sound_bgm_play` starts a music on one player; `sound_bgm_play_course` the course music,
   `sound_bgm_prepare_final_lap` / `sound_bgm_final_lap_update` the final-lap switch: from the race start the
   final-lap music waits paused on player 1, and it replaces the course music when a sequence marker of the driver
   arrives while the best placed player is on the last lap (with conditions, for example not in a replay and not with
   the alternative music picked in the course select).
8. While the drive error screen is shown (`main_dvderr_begin` / `_end`) the music, and in a race the driver parts, are
   paused (`sound_dvd_error_pause`) and then resumed (`sound_dvd_error_resume`); in a race player 1 stays paused when
   the driver's sequence marker has arrived and the final-lap switch has not used it yet.
9. When AX did not call back within 100 ms of a wait, the front end restarts the audio libraries
   (`sound_wait_ax_frame` -> `sound_restart`); the reset stops everything (`sound_close`, `sound_quit`).

## The sasnd driver

- `dol/sasnd.c`: start and shut-down (`sasnd_init`, `sasnd_quit`), the bank loader (`sasnd_bank_load` from a file in
  memory, `sasnd_bank_unload`), the aux effects (`sasnd_fx_setup`), the message queue (`sasnd_queue_put`,
  `sasnd_send_command`, `sasnd_send_control`), the update and the sequencer (`sasnd_seq_*`).
- `dol/sasnd_voice.c`: the key-on of a channel's tone on one or two AX voices (`sasnd_key_on`), the levels, pan, pitch
  and aux sends of playing voices, and the message dispatcher `sasnd_execute_message`.
- `dol/sasnd_se.c`: the sound effect slots (`sasnd_se_command` builds a slot command, `sasnd_se_execute_message` runs
  it; a key-on of an active slot keys the tracks of its sound effect whose key range holds the key and stops the
  others).

The bank layout and the synthesized waves are described in [AUDIO](../AUDIO.md) "sasnd sound-effect banks".

## Files

- `main/sound.c`, `sound.h`: the front end; `main/sound_ahx_files.inc`: the initial value of `g_sound_ahx_files`, the
  names of the pilots' voice files (no code reads the table).
- `dol/sasnd.c`, `sasnd.h`: the driver's system part and its structures.
- `dol/sasnd_voice.c`, `sasnd_voice.h`: the voices and the message dispatcher.
- `dol/sasnd_se.c`, `sasnd_se.h`: the sound effect slots.

Other users, for example: the race (`main/game.c`), the cameras (`main/camera.c`, the machines' sounds), the effects
(`main/effect_car.c`), the physics objects and the collisions (`main/phys.c`, `main/stcoli.c`), the memory card
(`main/memcard.c`), the backgrounds and the menu modules post effects and music through the front end;
`main/camera.c`, `main/game.c` and `winning.c` also send a few driver messages directly.

## The port's differences

- The bank data stays in memory in the console's byte order and is read through big-endian readers; a bank's wave
  entries are converted to native order when a voice is keyed on.
- The waits for an AX frame are safe points: the AX frame callback runs on the audio side of the port
  ([ARCHITECTURE](../ARCHITECTURE.md) "Execution model").
- Where the original reads past a table (for example an empty machine slot of the race sounds, the voice tables of a
  few announcer and pilot calls, custom machines in the cheer table, an index past the driver's fader and pan tables),
  the port gives the value the console reads there where it is known, and no effect or zero otherwise.
- The random detune of some sound effects uses main.dol's own `rand` (`msl_rand`), so the pitches follow the console's
  ([AUDIO](../AUDIO.md)).
- Integer divisions and logarithms of zero in the level code are done as the console does them.
