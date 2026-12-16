# Controllers and memory cards

Native implementation of the GameCube controller (PAD), serial-interface (SI) and memory-card (CARD)
APIs the game calls. Contracts: [include/dolphin/pad.h](../include/dolphin/pad.h),
[si.h](../include/dolphin/si.h), [card.h](../include/dolphin/card.h). Code: `src/port/pad`,
`src/port/card`. Tests: `tests/port/test_pad.cpp`, `tests/port/test_card.cpp`.

## Status

| part | state |
|---|---|
| PAD on SDL3 (4 ports, gamepads + keyboard, origin/reset rules, analog modes, PADClamp/PADClampCircle, rumble, error codes) | done, unit-tested (clamp math checked against hand-computed console results) |
| input settings file `input.ini` (keys, gamepad inputs, dead zone, rumble per port) | done, round-trip tested |
| the input thread: SDL's gamepad detection, updates, reads and rumble off the game thread (0.2.1) | done, tested with SDL virtual gamepads (`pad_host`: buttons, axes, rumble, hot-plug, the menu combination, a slow update, the time to PADRead, the ids kept across a restart of SDL's gamepads, a thread stuck inside SDL; `app_input_thread`: a real-time session; `app_launcher_gamepad`: two gamepads navigating the launcher); real gamepads checked by the player |
| SI: `SIProbe`, steering-wheel library (never a wheel) | done, tested |
| CARD: card folders of `.gci` files, every call the game's memcard code uses, async completion, result codes, crash-safe writes, repair, encodings, slot removal | done, tested (round trips, restart persistence, on-disk layout, error paths) |
| save backups (last 3 versions of every save and card.ini), damage checks with the game's own checksum, automatic restore, crash mark, finishing interrupted saves | done, tested (rotation, dedup, restore, all backups damaged, crash mark, interrupted saves); checked with the real game (a damaged `f_zero.dat` is restored at the next boot) |
| damaged-save messages for the player, choosing another backup, `ProjectZero --restore-saves` | done, tested with a scripted dialog interface (repaired / not repaired notices, the choice inside the game's mount, the walk, deleted saves, refusals, the paths a box shows); the message boxes are Windows task dialogs (the program's manifest asks for Common Controls 6, `src/app/ProjectZero.manifest`): a test shows one on a desktop of its own and checks that its buttons are wider than their texts and that it shows the backups folder from the save folder's name on (`app_message_box_buttons`); their look is checked by hand |
| importing saves of a GameCube or Dolphin (`.gci` files of the US version; experimental, 0.10.0): the launcher's Saves page, `ProjectZero --import-save`; a console save copied straight into a card folder is told apart from a damaged one | done, tested (`save_import`: every kind both ways against the test's own console writer, the refusals, wrong sizes, 2000 changed files; `save_import_layout`: every converted field against the console layout of the game's structures; `card`: the console-file cases; `app_import_saves`: the program's message boxes; `scenario_import_game_data`: the game loads an imported game data); a completed GameCube save checked against the original game; a console-made ghost or replay not tried yet (below, "Importing GameCube / Dolphin saves") |
| app integration (SDL init on the main thread, event pump, settings UI using `pad::save_settings` / `card::save_slot_settings`) | done: the launcher's Controls and Saves pages (docs/SETTINGS.md); live changes while the game runs: the in-game menu (docs/SETTINGS.md "The in-game menu") |
| the game's memory card code (`memcard.c`, main.rel 0xAB45C..0xAD264) | decompiled (`src/game/main/memcard.c`) and run against this layer by every test that loads or saves; no separate line-by-line comparison of the two was made |

## Files in the save folder (`fzgx::port::options().save_dir`)

```
<save_dir>/input.ini            controller settings (written with defaults on first run)
<save_dir>/memcard.ini          which folder is in slot A / slot B, size of new cards
<save_dir>/card_a/              memory card in slot A (default)
    card.ini                    the card: serial number, font encoding, size, directory slots
    8P-GFZE-<file name>.gci     one standard GCI file per save
<save_dir>/card_b/              memory card in slot B (default; created when the game mounts it)
<save_dir>/backups/             earlier versions of the saves (see "Backups and recovery")
    card_a/<file>/<seq>-<hash>.gci   the last versions of one save of card_a (complete GCI files)
    card_a/card.ini/<seq>-<hash>.ini the last versions of card_a's card.ini
    recovery.log                what the automatic recovery and the player's restores did (also printed to the log)
<save_dir>/card_a/<file>.gci.bad   a damaged save kept aside (never deleted; .bad2, ... for more)
<save_dir>/session.lock         exists while the program runs (held with an operating-system lock); still there,
                                unlocked, at a start = the last run crashed
```

### input.ini

One `[portN]` section per controller port (1-4):

| key | meaning |
|---|---|
| `enabled` | the port can have a controller at all |
| `keyboard` | the keyboard feeds this port (default: port 1 only) |
| `gamepad` | `auto` (next free gamepad in connection order), `none`, or a gamepad id: SDL GUID, `GUID/2` for a second identical pad |
| `deadzone` | radial dead zone of host sticks in % (before the console's own clamp) |
| `keyboard_stick` | stick deflection of the stick keys in % |
| `trigger_click` | analog travel in % where the digital L/R click happens |
| `rumble`, `rumble_strength` | rumble on/off, strength in % |
| `<action>.key`, `<action>.key2` | keyboard keys (SDL scancode names, `none`) |
| `<action>.pad` | gamepad input: SDL button name (`a`, `dpup`, `rightshoulder`, ...) or axis direction (`+leftx`, `-lefty`, `+lefttrigger`, ...) |

Actions: `a b x y z start l r dpad_up dpad_down dpad_left dpad_right stick_up stick_down
stick_left stick_right cstick_up cstick_down cstick_left cstick_right`.

Defaults. Gamepad (GameCube button positions): A = south, B = west, X = east, Y = north, Z = right
shoulder, Start = start, L/R = analog triggers, control stick = left stick, C-stick = right stick,
D-pad = D-pad. Keyboard (port 1): A = X / Space, B = Z, X = C, Y = S, Z = D, Start = Enter,
L = Q, R = W, control stick = arrow keys, C-stick = I/J/K/L, D-pad = T/F/G/H.

### memcard.ini

```
slot_a = card_a            ; folder (relative to the save folder, or absolute), or none
slot_b = card_b
new_card_size_mbit = 16    ; 4 (59 blocks), 8 (123), 16 (251), 32 (507), 64 (1019), 128 (2043)
backup_count = 3           ; earlier versions kept per save and per card.ini (0 = none, at most 100)
```

A `memcard.ini` written before backups existed has no `backup_count` line: the default 3 applies.

A folder that does not exist yet is a new, formatted card: it is created at the first mount. A
folder of `.gci` files without `card.ini` (e.g. saves exported from another tool) is adopted as a
formatted card with those files on it.

### GCI files

Each save is a standard GCI file: the file's 64-byte directory entry in the console's big-endian
layout, followed by `length * 8192` bytes of data. Directory entry fields: game code (4), maker
code (2), 0xFF, banner format, file name (32), modification time (u32, seconds since 2000-01-01
local time), icon address (u32), icon formats (u16), icon speeds (u16), permission (u8), copy
counter (u8), first block (u16), length in blocks (u16), 0xFFFF, comment address (u32). The header is
authoritative; the host file name (`<maker>-<game>-<file name>.gci`, unsafe characters replaced by
`_`, `~2` appended on collisions) is only a handle, so GCI files from other tools work as they are.

## PAD and SI

- **Ports.** Each port is fed by its assigned gamepad and, if enabled, the keyboard (the stronger
  stick value and any pressed button win). Gamepads are assigned stickily: a port keeps its pad while
  it stays connected; ports naming a pad get it; `auto` ports get the remaining pads in connection
  order. A port is *connected* when it is enabled and has a pad, the keyboard, or injected input.
- **Console rules kept.** A port reports `PAD_ERR_NO_CONTROLLER` (all values 0) until a `PADReset` /
  `PADRecalibrate` finds a controller in it - `PADInit` resets all four; the game resets every port
  that reports no controller (main.rel `fn_1_1304`), so hot-plugging works as on the console. A
  controller that disappears reports `NO_CONTROLLER` again and needs a new reset. Values are
  relative to the origin taken at the reset (natively within a small tolerance, so a stick held during
  a reset does not skew the centre). `PADRead` does not clamp; the game calls `PADClamp`
  (main.dol 0x8001C1F0, the octagonal gate: dead zone 15, axis 72/59, diagonal 40/31, triggers
  30..180), implemented exactly as the console's integer math; `PADClampCircle` likewise (radius
  56/44). Both skip ports with an error. `PADSetAnalogMode` reduces precision like the controller's
  report modes (the game uses mode 3 = everything at 8 bits).
- **Ranges.** Full host deflection maps to +-87 (stick) and +-74 (C-stick) = the clamp limits plus the
  dead zone, so a fully deflected host stick gives exactly the console's maximum after `PADClamp`.
  Triggers 0..255; the digital L/R bit clicks at `trigger_click` %.
- **Rumble.** `PADRead` returns the mask of ports whose gamepad has a rumble motor;
  `PADControlMotor(RUMBLE)` runs both host motors at `rumble_strength` (refreshed while it runs, so a
  stalled game does not rumble forever); `STOP`/`STOP_HARD` stop it.
- **SIProbe** returns `SI_GC_CONTROLLER` (0x09000000) for connected ports and
  `SI_ERROR_NO_RESPONSE` otherwise. The steering-wheel library (main.dol 0x80013428..0x80013A88,
  names in tools/decomp/names/dol_sdk.csv) behaves as with no wheel attached: resets complete at the
  next safe point with `SI_STEERING_ERR_NO_CONTROLLER`, reads report it.
- **Deviations.** Resets complete immediately (no `PAD_ERR_NOT_READY` phase); `PAD_ERR_TRANSFER`
  never occurs; analog A/B are always 0 (the game's mode does not report them anyway).
- **Threads / SDL.** The PAD API runs on the game context only. The keyboard's state comes from SDL's
  keyboard state array, which the app's event pump on the main thread keeps. The gamepads are read by
  **the input thread** (`src/port/pad/host_gamepads.{h,cpp}`, since 0.2.1): the only thread that makes the
  SDL calls that read, detect, open or close joysticks and gamepads. Up to 1000 times a second (800-960
  measured with a gamepad open; every 10 ms while none is open) it runs `SDL_UpdateJoysticks` (SDL's
  gamepad update and device detection), opens the gamepads that came and closes those that went (the
  list is checked every 8th update, at each one while none is open), reads every open gamepad's buttons
  and axes into a snapshot and carries out rumble requests. The game thread (`PADRead`, `SIProbe`), the
  in-game menu's gamepad combination, the settings screens' controls test and the launcher's and in-game
  menu's gamepad navigation read the snapshot and the list (atomic loads, no lock, no SDL call) and queue
  rumble requests (the last one wins; carried out within about a millisecond). SDL's own gamepad update
  inside the event pump is switched off (`SDL_HINT_AUTO_UPDATE_JOYSTICKS` = 0), so `SDL_PollEvent` never
  runs the detection; SDL's gamepad events (a button pressed, a pad added or removed) still reach the main
  thread's event queue, pushed by the input thread's updates. Dear ImGui's SDL3 backend runs in its manual
  gamepad mode with no gamepads (`src/app/ui/ui.cpp`: it would open the gamepads and read them on the main
  thread, which waited for SDL's joystick lock during a slow detection: the launcher and the in-game menu
  froze); `ui::begin_frame` feeds ImGui's gamepad keys from the snapshot instead (the same keys, values
  and dead zone as the backend), every connected gamepad merged as the backend's "all gamepads" mode
  (`ImGui_ImplSDL3_GamepadMode_AutoAll`): a button is down when it is down on any gamepad, an analog value
  is the largest of theirs, so every player can move in the launcher and the in-game menu (player 2 opens
  the menu with Back + Start on their gamepad and moves in it with the same one; before 0.2.1 only one
  gamepad navigated). Every SDL
  joystick / gamepad call in `src/` (checked with a grep): `host_gamepads.cpp` (the input thread; the
  direct way; the main thread only starts and stops SDL's gamepad subsystem, with the input thread
  stopped), `pad_settings.cpp` and the launcher's UI script (button and axis names: SDL's string tables,
  no lock), `pad.cpp` and `main.cpp` (`SDL_Init` / `SDL_InitSubSystem`).
  - The in-game menu's gamepad combination (hold Back and press Start, `src/app/ui/menu_combo.h`): a
    button counts as held when the event pump saw it go down and not up yet, or when the snapshot has
    it. Back and Start pressed within one SDL update reach the event pump before the snapshot shows
    either; a button held since before the pump looked shows only in the
    snapshot. Every event of the game's pump and of the menu's own loop goes through it, so a release is
    never missed (ctest `app_menu_combo`).
  - **The controls stood still.** While SDL's update runs (a slow device detection holds SDL's joystick
    lock) no gamepad is read: the snapshot keeps its last state and the game runs on with it (before
    0.2.1 the game froze instead). The input thread publishes the time its last update finished; when
    the game read the gamepads (`PADRead`) while that time was 250 ms old or older, the input thread logs
    it once the update has ended: `gamepads: no update for N ms (SDL's device scan) - the controls kept
    their last state` (at most 10 lines a minute; the reason is "opening or closing a gamepad" or "the
    input thread did not get to run" when those took the time). An update that has not ended after 5 s
    is logged by the game thread at once (`gamepads: no update for N ms so far (...)`). A slow update
    while nothing read the gamepads (the launcher, the in-game menu) gets its own line: `gamepads: SDL's
    gamepad update took N ms on the input thread (...) - the gamepads' state stood still meanwhile`
    (at most one line in 5 s). Problem and crash reports' `state.txt` have a `gamepads:` line: the way
    they are read, DirectInput, the time since the last update (`NO UPDATE FOR N ms so far` while they
    stand still) and the counts. At the end the log says what the thread cost (`pad: the input thread
    ran N s: ... CPU time ...`; about 1 % of one core).
  - Why: SDL's update holds SDL's joystick lock, and after Windows reports a device change its detection
    re-enumerates DirectInput, which asks every HID device for its name; one slow device made that take
    150 ms to over 1 s on the test PC (with a few gamepads, sound devices and other programs' virtual devices
    connected), and it ran inside the game thread's event pump: the game froze, usually three times within
    2 s (SDL looks again 300 ms and 2 s after a change), and the sound broke up (stall lines "the game
    thread is in window event pump (SDL_PollEvent)" with `SDL_DINPUT_JoystickDetect` in the stack). Now
    the game keeps running; only the gamepads' state stands still while such a detection runs (above),
    and DirectInput's detection is off unless the player asks for it ("Older gamepads" below).
  - Latency: a gamepad change reaches `PADRead` about 9 ms after it happened on average (16-17 ms at most)
    in a loop shaped like the game's frame, against about 20 ms (28-29 ms) before: SDL used to read the
    gamepads only in the event pump, which runs before the wait for the display, so a change waited for
    that wait as well (`pad_host` measures both ways).
  - The thread is started by the app right after `SDL_Init` (before the launcher) and stopped before
    `SDL_Quit` and at the program's end (atexit). `PADInit` starts it when the app did not (tools,
    tests); if nobody initialised SDL's gamepad subsystem, `PADInit` initialises it itself.
  - The end: the thread gets 2 s to end. When it is stuck inside SDL (a device that does not answer),
    `stop()` gives up, logs `pad: the input thread did not end within 2 s (left to the system: it is
    inside SDL's gamepad update, for N ms so far)` and returns false - and so does every later `stop()`
    until that thread has ended: the app then skips `SDL_Quit` (it would wait for SDL's joystick lock,
    forever if the thread never returns), and nothing the thread may still touch is destroyed (its
    lists and the direct way's tables are made with `*new` and never freed; the rest are atomics). The
    thread checks its stop flag after every SDL update and after opening or closing gamepads, and
    before it publishes a list, so it publishes and logs nothing after a stop; an update that was still
    running when the thread was stopped is counted in the end line (`pad: the input thread ran N s: ...
    (slow ones: N, the longest N ms; times the controls stood still: N, the longest N ms)`). A start
    after such a stop waits up to 2 s more for that thread to end and reads no gamepads when it has not
    (never two input threads; `pad_host` checks all of it with an update stuck for 5 s). Problem
    reports' `state.txt` line makes no SDL call (the report writer's thread; a thread stuck inside SDL may
    hold SDL's locks): DirectInput and the way the gamepads are read are kept in atomics for it.
  - A gamepad's id: SDL's id of its connection (`SDL_JoystickID`, never reused). When SDL's gamepads
    start again ("Older gamepads" below) SDL gives every gamepad a new id; the gamepads found again keep
    the id they had (`keep_id`, in the first 3 s after the start: the same SDL GUID and the same device
    path from `SDL_GetGamepadPath`, else the same serial number, else - where a path is missing, as for
    SDL's virtual gamepads - the next one of that GUID in the earlier order; the log says
    `pad: gamepad NAME is the one from before SDL's gamepads started again: it keeps its id N (and its
    controller)`). So the controller layer keeps every gamepad on the controller it had, "Automatic"
    ports and identical gamepads (`GUID/2`) included, without a `PADReset`: a VS race paused in the
    in-game menu goes on with its players' controllers. SDL's events carry SDL's new id then;
    `pad::host` takes either (`listed_id` gives the list's, for the Controls page's "press a button").
    Two identical gamepads without a path or serial number that SDL finds in another order than before
    would swap (real gamepads have a path).
  - Development: `FZGX_INPUT_THREAD=0` restores the way before 0.2.1 (SDL updates the gamepads inside the
    event pump; `PADRead` opens, closes, reads and rumbles them on the game thread, inside the stall
    markers `gamepad check (SDL)`, `gamepad rumble (SDL)`, `gamepad rumble off (SDL)`). The log's first
    `pad:` line says which way runs. `FZGX_TEST_VIRTUAL_PAD=1` attaches an SDL virtual gamepad ("Project
    Zero test gamepad"); `FZGX_TEST_VIRTUAL_PAD=slow:<ms>[@<period ms>]` also makes its update sleep
    `<ms>` once every period (default 1000 ms) inside `SDL_UpdateJoysticks` with SDL's joystick lock held,
    as a slow device detection does (ctest `app_input_thread`: with the input thread no stall line finds
    the game thread in the event pump and the log says the controls stood still; with
    `FZGX_INPUT_THREAD=0` the stall catcher finds it there; `app_launcher_gamepad`: the launcher keeps
    drawing); `FZGX_TEST_VIRTUAL_PAD=2` (up to 4, or `slow:...,pads:<n>`: the first one is the slow one)
    attaches that many identical ones; `FZGX_TEST_VIRTUAL_PAD=none` attaches none. With
    `FZGX_TEST_VIRTUAL_PAD` set (any value) only SDL's virtual gamepads are opened, whatever SDL's drivers
    find. The launcher's UI scripts press the virtual gamepads' buttons (`pad NAME [P]`,
    src/app/ui/launcher.h; the input thread sets them). Tests can attach their own virtual gamepads when
    SDL's gamepads start again (`host::set_restart_hook`), as SDL's detection finds real ones. SDL's
    real gamepad drivers can be switched off with SDL's hints as environment variables
    (`SDL_JOYSTICK_HIDAPI=0`, `SDL_JOYSTICK_DIRECTINPUT=0`, `SDL_XINPUT_ENABLED=0`, ...), as the tests do
    so that the PC's own gamepads are left alone. A window without keyboard focus (the tests' hidden
    windows) gets no gamepad changes from SDL unless `SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS=1`.
- **Older gamepads (DirectInput).** The setting "Older gamepads (DirectInput)" (`settings.ini`
  `[controls] older_gamepads`, the Controls page of the launcher and the in-game menu; since 0.2.1) is
  **off by default**: SDL's DirectInput detection is what made the slow
  scans above (0.15 s to over 1 s on a player's PC after every device change). Xbox gamepads (XInput),
  DualSense, DualShock and Switch Pro gamepads (HIDAPI) never need it; generic PC gamepads in D-input
  mode, many arcade sticks, wheels and GameCube-to-USB adapters in PC mode do. With the setting off and
  no gamepad connected the Controls page says "No gamepad found? Older gamepads need 'Older gamepads
  (DirectInput)'"; while it is off a caption under it says "Off: Xbox, PlayStation 4 / 5 and Switch Pro
  gamepads work; other gamepads may need this.", and a controller whose chosen gamepad (input.ini `gamepad = GUID`)
  is not connected and is a DirectInput gamepad says on its tab that it may need the setting
  (`host::directinput_device`: on Windows SDL's GUID of a DirectInput device has the driver byte 14 = 0
  next to a USB or Bluetooth vendor id; XInput's is `x`, HIDAPI's `h`, Raw Input's `r`, WGI's `w`, a
  virtual gamepad's `v` - checked on a virtual gamepad's GUID in `pad_host`). Old settings are not
  migrated (no public release had the setting yet).
  - SDL reads its hint `SDL_JOYSTICK_DIRECTINPUT` only when its joystick subsystem starts, so the app sets
    it before `SDL_Init` (`host::set_directinput_at_start`; a player's run takes the setting, scripted runs
    the default, off) and logs `gamepads: DirectInput off (the setting Older gamepads (DirectInput))`. An
    environment variable `SDL_JOYSTICK_DIRECTINPUT` wins over both (development, tests; the line says so).
  - A change applies at once (`apply_live` -> `host::set_directinput`), on the main thread, which
    initialised SDL (`SDL_InitSubSystem` may only run there, so the input thread cannot do it): the input
    thread is stopped (its gamepads closed), SDL's gamepad subsystem is quit and started again with the
    new hint, the input thread starts again (`gamepads: DirectInput on (the setting changed: SDL's
    gamepads started again in N ms)`: a few ms off, about 0.4 s on with DirectInput's first detection).
    The gamepads come back with their ids ("A gamepad's id" above; the in-game menu pauses the game
    meanwhile). `set_directinput` returns what happened and the Controls page's status line says it:
    done ("DirectInput is on: older gamepads are found now." / "DirectInput is off."); later - the
    input thread did not end within 2 s (stuck in SDL; the main thread's window gets no messages
    meanwhile, and Windows calls a window "Not Responding" after about 5 s), or a thread an earlier stop
    left inside SDL is still there (SDL's gamepads are then not touched at all), or somebody else keeps
    SDL's joysticks running ("The gamepads are busy: this applies at the next start."; after a stuck
    thread the gamepads are read again, with DirectInput unchanged, as soon as it has ended: `refresh` on
    the main thread starts the input thread again); failed - SDL's gamepads did not start with the new
    hint and were started again with the old one (or not at all: "The gamepads could not start again:
    none until the next start."). "Restart now" was not needed: nothing else holds SDL's gamepads
    (ImGui's backend has none of its own).

  Headless runs use no SDL devices (no input thread); `pad::set_injected_input()` feeds a port instead
  (tests, scripted input, replays).

## CARD

- **Model.** A mount loads the whole card folder into memory (at most 16 MB for the largest card).
  Every change (create, write, set status/attributes, rename, delete, format) is written through
  immediately (in real-time play the flush to the disk and the final rename of each crash-safe
  replacement run on a background thread, `storage::set_deferred_durability`: an fsync took up to
  90 ms and froze the picture while the game saved; mounting, deleting, renaming and formatting
  wait for the queue, and so does the exit); asynchronous calls do their host I/O at once and
  complete at the next safe point via `post_event` (the EXI interrupt's place), where the result
  becomes visible and the callback runs.
  Synchronous variants run pending events first, then complete before returning. Progress bars see
  `CARDGetXferredBytes` jump to 100 % at once.
- **Console rules kept.** One operation per slot: a slot whose result is `CARD_RESULT_BUSY` refuses
  other calls with `BUSY`; synchronous calls leave their own result as `CARDGetResultCode`. Mount
  results: `READY`, `NOCARD` (empty slot), `BROKEN` (damaged `card.ini`, damaged `.gci` files, more
  files or blocks than fit), `ENCODING` (card formatted with the other font encoding),
  `IOERROR`. After `BROKEN`/`ENCODING` the card stays attached so `CARDCheck`/`CARDFormat` work;
  file calls answer `BROKEN` until then. Access: files of the current disk ID (game code + maker code,
  the game sets maker "8P") are fully accessible; other games' files are invisible to open/create/
  delete/rename and readable only with `CARD_ATTR_PUBLIC`. File names compare over 32 characters;
  creates check `NAMETOOLONG`, size (multiple of 8 KB), `EXIST`, `NOENT` (127 files), `INSSPACE`;
  reads use 512-byte units, writes whole blocks, both check `LIMIT`. `CARDGetStatus` computes the
  banner/icon/palette/data offsets from the formats; `CARDSetStatus` checks icon (first 512 bytes) and
  comment (must not cross a block) addresses and updates the time stamp, like `CARDWrite`. Directory
  slots (file numbers) persist across runs through `card.ini`.
- **Crash safety.** Every file is replaced by writing `<name>.tmp`, flushing it to the disk, and
  renaming it over the old file (atomic on NTFS/POSIX). A crash leaves the old or the new version;
  a complete `.tmp` file left by a crash is finished at the next mount, an incomplete one is
  deleted (see "Backups and recovery"). A save is created before it is listed in
  `card.ini` and deleted before it is unlisted, so an interruption at worst leaves a save in another
  directory slot. Rename renames the host file first and then rewrites the header.
- **Repair.** `CARDCheck` on a `BROKEN` card renames damaged or surplus `.gci` files to `*.bad`
  (never deletes them) and rewrites `card.ini`. `CARDFormat` deletes the card's `.gci` files and
  gives the card a new serial number and the current font encoding.
- **Removal.** `card::set_slot_folder(chan, folder)` swaps or pulls a card at run time (for a
  settings UI): a mounted card is unmounted, the game's detach callback runs at the next safe point
  with `NOCARD`, an operation still completing reports `NOCARD`.
- **Time stamps.** Seconds since 2000-01-01 local time (the console clock, `OSGetTime`); with
  virtual time (tests, replays) the clock starts at a fixed date and new cards get fixed serial
  numbers, so results are reproducible.
- **Font encoding.** `__CARDGetFontEncode` starts at ANSI (US console); the game can switch it
  (`__CARDSetFontEncode`, main.rel `fn_1_B7FDC`) and format a card for the other encoding.

## Backups and recovery

This is a port of one game, not a console emulator, so the save layer does more than a memory card:
it keeps earlier versions of every save, recognises damaged saves with the game's own check and
repairs them automatically. Code: `src/port/card/backup.cpp` (the version store), `card.cpp`
(`keep_gci`, `recover`, `begin_session`), the game's check in `src/app/save_check.c`. Tests: the
"backups" part of `tests/port/test_card.cpp`.

- **Rotating backups.** Whenever a save's data is replaced (`CARDWrite` with different data) or a
  save is deleted (`CARDDelete`, `CARDFastDelete`, `CARDFormat`), the version that goes away is copied
  to `<save_dir>/backups/<card folder>/<host file name>/<seq>-<hash>.gci` first; likewise every
  replaced `card.ini` (its serial number ties the game data to the card) to
  `.../card.ini/<seq>-<hash>.ini`. `seq` grows with every version (the highest is the newest), `hash`
  is FNV-1a 64 of the content (for a save: the data without the 64-byte directory entry, whose time
  stamp changes with every write). The last `backup_count` versions (memcard.ini, default 3) are kept;
  older ones are removed only by this rotation (versions of a deleted save stay until a new file with
  the same name rotates them out). A card folder outside the save folder gets a store
  `backups/<folder name>-<hash of its path>`.
- **What is a version.** Not stored: identical content (the newest version already has it; an older
  version with the same content is removed and the new copy becomes the newest), changes of the
  directory entry only (`CARDSetStatus`, `CARDSetAttributes`, `CARDRename`, a write of the same data:
  the data stays in the live file), a version the game's check calls damaged (it could not be used to
  recover and would push intact versions out of the rotation), and a file that was created but never
  written (all data zero). So for the game data, which the game saves as "write `f_zero.000`, delete
  `f_zero.dat`, rename `f_zero.000` to `f_zero.dat`" (memcard.c), every save keeps exactly one
  version: the previous `f_zero.dat`. With the default count the backups hold the three saves before
  the current one. Version files are complete GCI files: to go back to one by hand, copy it into the
  card folder under the save's file name while the game is not running.
- **Damage detection.** A save is damaged when it cannot be read, is truncated, its GCI directory
  entry is inconsistent with its size or has no valid file name, or the game's own check fails. The
  card layer knows only the GCI format; the game's knowledge comes through a hook,
  `card::set_save_check(fn)` (`card_internal.h`), which the app installs before the game starts.
  F-Zero GX's check (`save_check.c`): every file of the game (the disc's game code with maker code
  "8P", name `*.dat`: game data `f_zero.dat`, ghosts `fzg*.dat`, garage `fzc.dat`, emblems
  `fze*.dat`, replays `fzr*.dat`, the debug word `f_zero_debug.dat`) starts with a
  `MemcardFileHeader` whose `checksum` is `crc16_calc` (ranking.c, main_rel 0x1563E8) over the rest
  of the file, bytes 2 to the end of its last block; the game computes it when saving
  (`memcard_file_set_stat`) and rejects a file whose sum does not match when loading or listing it
  ("The F-ZERO GX Game Data ... is corrupted and must be deleted"). Not part of the check, as in the
  game: the header's version (another version is rewritten or shown as another file), the card serial
  number stored in the game data (game data of another card is not damage), and `*.000` files (the
  leftover of an interrupted save, which the game deletes at its next save). Files of other games are
  only checked for their GCI structure. A game file whose checksum matches only when it is read in the
  console's byte order is no damage but a save of a GameCube or Dolphin copied straight into the card folder
  (`save_check_game_file` returns 2, `SaveCheck::kConsoleFile`): see "Importing GameCube / Dolphin saves".
- **Recovery.** At every mount (the game mounts the card for each load and save), every `.gci` file
  and `card.ini` of the card folder is checked. A damaged file is replaced by its newest intact
  backup (for a save whose directory entry is still readable: a version of the same file), the damaged
  file is kept as `<name>.bad` (`.bad2`, ... if that exists), and the restore is logged: in the
  session log, in `<save_dir>/backups/recovery.log` (with the date) and in
  `card::recovery_messages()`, and the player is told ("Damaged saves: what the player sees").
  Without an intact backup the card behaves as before: a save the game's check rejects is loaded and
  the game reports it (and offers to delete it: a copy is kept as `<name>.bad` first, once per
  content), a structurally damaged save makes the mount `BROKEN` until `CARDCheck` moves it aside, a
  damaged `card.ini` is rewritten by `CARDCheck` with a new serial number; the player is told that too.
- **Interrupted saves.** In real-time play the flush and rename of a replacement happen on a
  background thread after the game was told the save is done (deferred durability). A crash in those
  milliseconds leaves the new version complete in `<name>.<n>.tmp`. The next mount finishes it: the
  newest complete temporary file (by modification time, then `n`) becomes the file, the version it
  replaces and the other complete ones become backups (if their data differs), incomplete ones (a
  power loss before the data reached the disk) are deleted, which leaves the old version. Before,
  every temporary file was deleted, which lost the newest save.
- **Crash detection.** `card::begin_session()` (called by the app after `init`) writes
  `<save_dir>/session.lock` and registers `card::end_session()` with `atexit`, which waits for the
  pending replacements and removes the mark at a normal exit (`std::exit` from the window close,
  `OSResetSystem`, `--frames`). If the mark is already there at the start, the last run crashed
  (also an `OSPanic`, which aborts) or was killed: the card folders of `memcard.ini` are checked and repaired at once, before
  the game starts, as at a mount (cards the game would not mount in this run included). The running
  program holds the mark with an operating-system lock (Windows: an open handle that denies writing;
  POSIX: `flock`), which the system releases also when the program dies: a mark that is still locked
  belongs to a program that runs now (`card::session_running_elsewhere()`), never to a crash. A second
  start of the game on the same save folder says so and ends; `ProjectZero --restore-saves` refuses.
- **Not covered.** A crash between the game's "delete `f_zero.dat`" and "rename `f_zero.000`" (two
  synchronous file operations, microseconds apart): the game then finds no game data. The data is not
  lost: the game deletes the leftover `f_zero.000` at its next save, which keeps it as a backup
  (`backups/<card>/8P-GFZE-f_zero.000.gci/`), and the previous save is in the `f_zero.dat` backups.
- **Determinism.** Version names contain no time, so two `--virtual-time` runs write the same backups;
  the card folders are byte-identical to runs without backups. `tests/scenarios/compare_runs.cmake`
  does not compare `save/backups`.

## Damaged saves: what the player sees

The player is told about every damaged save and can go back to any backup. Code: `src/port/card/notice.h/.cpp` (what
is said and asked, behind a small dialog interface `notice::Ui`), the events and backup functions in `card_internal.h`
(`RecoveryEvent`, `take_recovery_events`, `set_recovery_hook`, `backups_of`, `saves_with_backups`,
`restore_version`), the SDL message boxes in `src/app/save_notices.cpp`, the player's words for a save in
`src/app/save_check.c` (`save_describe_game_file`). Tests: the "notices" part of `tests/port/test_card.cpp`, with a
scripted `Ui` instead of message boxes.

- **A message per damaged save.** Each damaged file the recovery finds makes one `card::RecoveryEvent` (a file that
  stays damaged is reported once per run and content; a finished interrupted save is no damage). The app shows one
  message box per event:
  - *repaired*: "Your game data (records, unlocks and options) on memory card A was damaged (the game's checksum does
    not match). It was repaired automatically from its backup of 2026-10-27 14:03, which the game uses now. The
    damaged file is kept as: save\card_a\8P-GFZE-f_zero.dat.gci.bad" with [OK] [Choose another backup...]
    [Saves Folder] (the middle button only when the save has another intact backup);
  - *not repaired* (no intact backup): that it could not be repaired, that the game will report the save as damaged
    and offer to delete it and where a copy of the damaged file is kept, or, for a structurally broken file, that the
    game reports the whole card and its check moves the file aside (to the predicted `<name>.bad`), the other saves
    being unaffected; and where the backups are. [OK] [Saves Folder] (and [Choose another backup...] when an
    intact backup of another version exists).
  - The words come from the game's knowledge in `src/app` (`card::set_save_describer`; the card layer knows no
    game): "your game data (records, unlocks and options)", "the ghost of Casino Palace - Split Oval (1'24"354)"
    (course id and time from the ghost record; venue `g_course_venue` + `g_bg_venue_names`, course `g_course_names`),
    "a replay", "your garage (custom machines)", "an emblem", "the game's debug settings", "an unfinished save of
    ..." (`*.000`); a file whose directory entry is unreadable is described from its newest backup or its host file
    name; another game's file as `the save "<file name>"`.
- **When.** Found at the start after a crash: shown before the game starts, after a line saying that the game did not
  end normally and all saves were checked. Found during play: the game mounts the card for every load and save, the
  recovery runs inside the mount, and the app's hook (`card::set_recovery_hook`) shows the message right there,
  before the mount reads the card folder. The decision: the game thread waits while a message is open (it is waiting
  for its mount anyway; F-Zero GX mounts on its main thread, which owns the window; a mount on another thread would
  show the message at the main thread's next event pump instead); the sound device plays out its ~50 ms buffer and
  then silence until the game continues (no repeated or garbled sound); a fullscreen window leaves fullscreen while
  messages are open and goes back afterwards (a message box is not visible over a fullscreen picture on every
  system). Because the game has not read the card yet, a backup the player chooses in the message is what the game
  reads, also for the game data, which the game loads only once.
- **The message boxes** are Windows task dialogs (the program's application manifest asks for Common Controls 6):
  every button is as wide as its text, Enter chooses the default button, Escape and the close button in the title
  bar the cancel button. A path inside the save folder is shown from the save folder's own name on, so that a long
  path is not cut off in the box (`card::notice::box_text`; in a play folder "save\backups\card_a" and
  "save\card_a\8P-GFZE-f_zero.dat.gci.bad"); the save folder itself and a path outside it are shown in full.
  [Saves Folder] opens the folder in the file manager (the card's folder in a damaged-save message, the save folder
  in the walk below), and the message comes back. The log keeps every path in full.
- **Choose another backup...** lists the intact backups that differ from the save in use, newest first, with the
  date and time of the save (the GCI time stamp the game wrote) and the size, 4 per message ([Older...] /
  [Newer...] / [Cancel]). `card::restore_version` restores the chosen one: the file there now is kept first, as the
  newest backup (forced: also with `backup_count = 0`, and no version is rotated out by it), or a damaged one as
  `<name>.bad`; nothing is ever lost. Refused (with a message) while the game has the card mounted (except inside the
  hook of its mount), for a damaged backup, when the save would not fit on the card (blocks, 127 files) and when
  another file has its name.
- **Without a damaged save: `ProjectZero --restore-saves`** (the play folder has `Restore a save backup.bat` for it:
  `ProjectZero.exe --restore-saves --console`, so its messages show in the batch file's own window). It starts no
  game: after a first message that says where the backups are ([Start] [Saves Folder] [Quit]; with no backups yet
  [OK] [Saves Folder]) it walks through the saves of both cards that have backups (deleted ones included: a deleted
  ghost or replay comes back), says for each what it is, what is on the card now and how many backups there are, and
  asks [Choose a backup...] [Next save] [Quit]. It refuses while the game runs on these saves (the locked session mark);
  a crash mark left by the game is handled first, as at a game start. It never runs headless or in a window that is
  never shown (`FZGX_HIDDEN_WINDOW` or the launcher's test mode `FZGX_LAUNCHER_TEST`: it is all questions).
- **Logs.** Every message's title, text and the button chosen are printed (`[saves] ...`, in the session log); every
  restore also goes to `backups/recovery.log`. Headless, hidden-window and scripted runs (`--headless`,
  `FZGX_HIDDEN_WINDOW`, `--input`, `--frames`) show no message box: the same text goes to the log, answered with the
  default button (OK), so they stay unattended and deterministic.

## Importing GameCube / Dolphin saves (experimental)

Saves of the US version of F-Zero GX made on a GameCube or in Dolphin can be imported onto the memory card in Slot A.
The import is experimental. Code: `src/app/save_import.c/.h` (what a file is and its conversion; no game globals),
`src/app/save_import_walk.cpp/.h` (the question, the result and the output lines), the card layer's `card_serial`,
`card_file_like` and `import_file` (`src/port/card/card.cpp`, `card_internal.h`), `run_import_saves` in
`src/app/save_notices.cpp` and the launcher's Saves page (`src/app/ui/settings_ui.cpp`). Tests: `save_import`,
`save_import_layout`, the console-file cases of `card`, `app_import_saves`, `scenario_import_game_data` (below).

- **How.** The launcher's Saves page, section "GameCube / Dolphin saves": **Import .gci files... (experimental)**
  opens the system's file dialog (several files at once). The launcher saves its settings first (`memcard.ini` says
  which folder is Slot A) and starts `ProjectZero --import-save F1 --import-save F2 ... --save <save folder> --data
  <data folder>` as its own process, as "Restore an earlier version..."; afterwards its status line says "The save
  import has finished." The button is greyed out while the game runs, while another job of the launcher runs, and
  when Slot A has "No card". From a command line: `ProjectZero --import-save F [--import-save F2 ...] [--save DIR]
  [--data DIR]`; no game starts. Before the import the save folder's crash check runs, as for `--restore-saves`.
- **What is accepted.** Single save files in the `.gci` format of the US game (game code `GFZE`, maker `8P`): the game
  data (`f_zero.dat`: records, unlocks, options; one per card), the garage (`fzc.dat`: the 4 custom machines),
  ghosts (`fzg...`), emblems (`fze...`) and replays (`fzr...`). A whole memory card file (`.raw`, `.gcp`), a GameShark
  (`.gcs`) or MaxDrive (`.sav`) file is refused: export the saves as `.gci` files first (for example with Dolphin's
  Memory Card Manager).
- **The conversion.** The console writes its structures as big-endian memory images, the port as host-order ones
  ("Byte order" below). Every multi-byte field is swapped by a field table (`save_import.c`); the game data's progress
  is decrypted with the console's key, swapped and encrypted again with the same key; the ghost's record and its
  1000 frames, the garage's machine flags and emblem fields are swapped as the game's own readers do. Emblems and
  replays are the same bytes on both sides (the emblem image is GX texels, the replay a bit stream). Then the file
  header's checksum (the game's `crc16_calc`) is computed over the new bytes and stored in host order. The GCI
  directory entry is the same standard on both sides.
- **The card's serial number.** The game data holds the serial number of the card it was saved on, and the game does
  not take game data of another card (it stays at its memory card question). The import writes the serial number of
  the card in Slot A into it; a card folder that does not exist yet becomes a card first (`card.ini` with a new serial
  number; an existing `card.ini` whose serial number can be read keeps it).
- **The stick calibration.** The control stick's calibration and dead zones (the game data's `pad_gate`,
  `pad_deadzone`) are not taken from the console: they stay as they are in the game data on this card that the import
  replaces, or are the game's defaults (dead zone 8) when there is none. Everything else comes with the save: the
  button assignments, rumble, the screen mode (Wide Screen), the name, the records and the unlocks.
- **Replacing and backups.** A save that the import would replace (the game data, the garage, a save with the same
  name and other contents) is named in one question first: [Import] [Cancel]; Cancel changes nothing. Only a save that
  is replaced is kept first, as the newest of that save's usual rotating backups ("Backups and recovery"; "Restore an
  earlier version..." puts it back). A save that is added (nothing of that name on the card) needs no backup, and a
  save whose converted contents are already on the card is left alone ("already on the card").
- **The messages.** All are titled "Project Zero - import saves (experimental)": the question (only when something
  would be replaced) and one result box with what was imported (added, replaced, already on the card) and what was
  not and why, [OK] [Saves Folder]. Exit codes: 0 every file imported (or already on the card), 1 some refused and
  the others imported, 3 nothing imported (refused, cancelled, the game running on these saves, no card in Slot A).
  The import asks the player, so an unattended run (`--headless`, a window that is never shown) refuses it with exit
  code 2 and does nothing, as `--restore-saves`.
- **What is refused, and why** (the result box and the line `import: <file>: refused: <reason>`): a GameShark /
  MaxDrive / whole memory card file; a save of another game (its game code, and its maker when it is not `8P`); a
  save of the Japanese or European version; an F-Zero GX file that holds no save (`f_zero_debug.dat`); a damaged save
  (the game would not load it either: its checksum, or a size that does not fit its kind); a save made by another
  version of the game; a file that is already a Project Zero save (copy it into a card folder instead); a file whose
  origin cannot be told (below); anything that is not a `.gci` save.
- **A console save copied straight into a card folder** is no longer called damaged: with a backup of that save, the
  backup is put back and the console file kept as `<name>.bad`; without one, the file is moved aside (not deleted) to
  `<name>.bad`, so the game does not see it and offers no delete. The message ("Project Zero - GameCube / Dolphin
  save") says to import it with "Import .gci files...". Before 0.10.0 such a file was reported as damaged and the game
  offered to delete it.
- **Checksums that read the same both ways.** About one file in 256 has a checksum whose two bytes are equal, so it
  matches in both byte orders. The import decides such a file by its contents (the game data's progress decrypted both
  ways, a ghost's frame count, the garage's machine flags; emblems and replays are the same bytes anyway) and refuses
  it when the two readings cannot be told apart, both look valid or neither does ("it cannot be told whether this is a
  save of a GameCube or Dolphin or a Project Zero save"). The card layer uses the same rule: such a console file
  copied straight into a card folder is moved aside as any other console file. Only a file whose two readings cannot
  be told apart stays and is read as a Project Zero save: a ghost with one of a few frame counts (the ghost then
  drives a wrong line; counts below 3 are raised to 3) or a garage without machines (nothing changes). Import such a
  file instead (the import refuses it too). Before 0.11.0 every such console file stayed and the game read it in the
  wrong byte order ([P-1000](PROBLEMS.md#p-1000)).
- **How it was checked.** `save_import` converts made-up console saves of every kind (written by the test's own
  console writer, not by the converter run backwards) and checks every field both ways, the serial number and the
  stick calibration rule, the refusals, wrong sizes of every kind (the file placed before a page that cannot be read,
  so a read past its end crashes the test), files with a checksum that reads the same both ways, the card's check of
  such files (the console's are moved aside on a mount, the port's own stay), and 2000 changed files;
  `save_import_layout` compares every field the converter swaps with the console's PowerPC layout of the game's
  structures (`tools/test/check_save_import_layout.py`); `scenario_import_game_data` proves the serial number, the new
  card and the encryption in a real start of the game (game data the game saved, written in the console's format by
  the test's writer, imported onto a new card: the game loads it and its progress equals the game's own in every
  logged frame). `scenario_ghost_from_card` copies a ghost the game saved, written in the console's format with equal
  checksum bytes, into the card folder (moved aside at the next start), and races ghosts whose record says 22530, 0, 1
  or 2 frames (raced with 1000 or 3 frames). Outside the tests: a completed game data from a GameCube card (every
  unlock), imported onto a new card, is loaded by the game at its start, and every field of its progress equals the
  original game's (its code, run by a development tool that is not published, reading the console file as it is) in all
  121 logged frames of the title's demo; its stick calibration and dead zones are the game's defaults on that new card.
  The original's garage file (machine flags; emblem fields checked against the game's replay writer and the console
  layout): imported, every byte of it after the header equals the port's own garage file of the same machines. A
  console-made ghost or replay was not tried yet: their fields are checked against the console layout, and replays are
  the same bytes by design.
- **Developers.** The test tool `save_import_tool` (`tests/app/save_import_tool.cpp`): `make <game|ghost|garage|
  emblem|replay> OUT.gci [--seed N] [--serial HEX] [--region]` (a made-up console save), `export NATIVE_FILE OUT.gci
  [--serial HEX] [--equal-checksum]` (a Project Zero save written back in the console's format by the test's own
  writer; `--equal-checksum`: with a checksum that reads the same both ways), `set-frames GHOST.gci N OUT.gci` (a
  Project Zero ghost whose record says N frames, its checksum bytes kept different), `import SAVE_DIR FILE...
  [--answer import|cancel] [--data DIR]` (the program's import, the boxes printed as text), `check PATH [--data DIR]`
  (intact / console / damaged / other, and the unlocks of game data), `table` (the field table the layout check
  compares). There is no export for players.

## Byte order of the game's saves, replays and ghosts

The console's game writes its card files by copying memory: big-endian images of its structures. The port
keeps one rule for each kind of data, so that everything the port writes reads back exactly:

| data | where | byte order in the file | code |
|---|---|---|---|
| GCI directory entry | every `.gci` file | big-endian (the GCI standard) | `src/port/card` |
| file header (checksum, type, comment, banner and icon) | start of every game file (`MemcardFileHeader`) | host order; the banner/icon texels are big-endian GX texels as the game has them in memory | `memcard.c` |
| game data `f_zero` (records, unlocks, options, the race set-up after the save time) | `MEMCARD_FILE_GAME` | host order (native `g_save_data`) | `memcard.c` |
| garage `fzc` (4 custom machines) | `MEMCARD_FILE_GARAGE` | host order (native `CustomMachine`; emblem images are big-endian GX texels) | `custom_memcard.c`, `sel.c` |
| emblems `fze...` | `MEMCARD_FILE_EMBLEM` | big-endian GX texels, as in memory | `customize/emb_memcard.c` |
| ghosts `fzg...` | `MEMCARD_FILE_GHOST` | host order: a `MemcardGhostRecord` and native `GhostFrame`s | `ghost.c` |
| replays `fzr...` | `MEMCARD_FILE_REPLAY` | the replay bit stream (see below) | `replay.c`, `rep_memcard.c` |
| story and staff ghosts on the disc | `story_ghost/`, `staff_ghost/` | big-endian (made by the console); parsed into the native records | `ghost.c` |
| demo replays of the arcade attract screens | `operation/op_rep_*.bin` (not on the GameCube disc) | the replay bit stream | `title/operation.c` |

On the console every row above but the replay bit stream and the GX texels is big-endian, the file header's checksum
included (the CRC is computed over bytes: only how its 16-bit value is stored differs). The game data's save
time (`MemcardSaveHeader.save_time`, declared as two u16) is one u32 in both formats. The import's field table is this
table read from the console's side; `save_import_layout` checks it against the console layout.

- **Memory images are host order.** Every card payload that the console writes as a copy of its structures
  is written by the port as a copy of the native structures (the port's own format; the files are not
  meant to be exchanged with a console; console files are converted by the import (`src/app/save_import.c`,
  "Importing GameCube / Dolphin saves" above), there is no export).
  The hosts the code is written for are little-endian (x86-64, ARM64), so the files would move unchanged to another
  platform.
- **The replay bit stream is the console's format.** `replay.c` writes a replay field by field into a bit
  stream (`replay_bits_write`: each value with its own bit width, floats as their 32 bits), so the stream
  does not depend on the byte order. The one exception on the console is the custom machine of a recorded
  player, written as the 0x81C0 bytes of its big-endian `CustomMachine`. The port writes and reads it in
  that layout too (`replay_bits_write_custom_machine` / `replay_bits_read_custom_machine`, used by
  `replay.c`, the replay module's `replay_mode.c` and the title module's `operation.c`): the multi-byte
  fields (`flags`; per emblem `part`, `flags`, `rot`, `fade_scale`, `fade_offset`, `eye`, `at`,
  `half_width`, `half_height`) are converted, every other byte (u8 fields, colours, unknown fields, the
  emblem image) is copied. So a replay stream is the same bytes on every host and in the console's format,
  a stream the port wrote reads back exactly (test: `tests/game/test_replay_machine.c`), and a
  console-made stream (the arcade demo replays) reads correctly except for unknown multi-byte fields, which
  nothing reads.
- **Disc files are parsed.** Files made by the console's tools (ghosts, courses, motions, machine
  information `.fmi`, ...) are big-endian and are converted into native structures by their loaders
  (docs/DECOMP.md, "Lessons").

## For the app (`src/app`)

1. `pad::host::set_directinput_at_start(older_gamepads, why)` ("Older gamepads"), then
   `SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)` on the main thread, then
   `pad::host::start()` (the input thread, "Threads / SDL"), and pump events there every frame (the
   keyboard's state, window events, SDL's gamepad events); at the end `SDL_Quit` only when
   `pad::host::stop()` returns true. Read gamepads only through `pad::host` (`refresh`, `state`,
   `button`, `rumble`), never with SDL's gamepad calls on the main thread (also not through Dear ImGui's
   SDL3 backend: manual mode, `ui.cpp`): they wait for SDL's joystick lock, which a slow device detection
   on the input thread holds. A change of the setting: `pad::host::set_directinput` on the main thread.
   `PADRead` calls `pad::host::game_read()` (the watch of "the controls stood still").
2. Set `InitOptions::save_dir` (the program: `save` next to it, or `--save`); both modules create their files
   there. After `init`: `card::set_save_check(...)` with the game's check (`save_check.c`), then
   `card::begin_session()` (crash mark and recovery, "Backups and recovery"); the damaged-save messages need
   `card::set_save_describer(...)` and `card::set_recovery_hook(...)` with a `notice::Ui` (all done by
   `src/app/save_notices.cpp` `saves_begin`).
3. A settings UI edits a `pad::Settings` (`pad::settings()`, `pad::default_settings`,
   `pad::save_settings(s, pad::settings_path())`, then `pad::reload_settings()` on the game context,
   e.g. through `post_event`), lists
   `pad::action_label()` names and can insert/remove cards with `card::set_slot_folder()`.
