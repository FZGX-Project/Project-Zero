# Saves and memory card (game side)

How the game uses the memory card: the operations that mount, check, format, load, save, list and delete files, the
dialogs it draws for them, the game data with the player's progress and settings, the garage file, the automatic save,
and the menus that save and load ghosts, emblems and replays. How the port stores the cards (files in the save folder,
backups, repair, the import of console saves) is described in [INPUT_AND_SAVES](../INPUT_AND_SAVES.md).

## What it does

`main/memcard.c` runs the game's saves, loads, file lists, deletes and checks as operations (`MEMMODE_*`: save, load,
list, list and load, delete, check) on a card slot; a few helpers also call the card library directly (for example
`memcard_mount_check`, `memcard_find_game_files` and the recovery at a reset, item 4). A caller fills a `MemcardRequest`
and starts it with `memcard_request`; the operation then runs as a state machine of steps (`MEMSUB_*`, the game's own
names: mount, check, format query, serial number, free space, overwrite query, write, rename, ...), one step's start or
poll function per frame, while the game goes on. The player answers the queries and error messages in dialogs the memory
card code draws itself over the game. The other files build on it: `custom_memcard.c` saves and loads the garage,
`rep_memcard.c` holds the replay menu.

## Main structures

- File types (`MEMCARD_FILE_*`) and their descriptions (`MemcardFileDesc`: name on the card, banner and icons,
  version, size): the debug word, the game data, ghosts, the garage, emblems and replays.
- `MemcardFileHeader`: the start of every file of the game - a 16-bit checksum (`crc16_calc`, main/ranking.c) over the
  rest of the file, the type and version, the two comment lines and the banner and icon images.
- `MemcardSlot` / `MemcardFile`: a slot's card state and its running operation (mode, step, flags, result, buffers).
- `MemcardSaveData` (`g_save_data`): the game data - the controller calibration and button assignment, rumble and
  screen mode, the user name, the race set-up the menus restore (`MemcardSaveHeader`, after the save time) and the
  game progress (unlocks and records; `GameProgress` of main/spline.c), which is stored encrypted (`progress_encrypt`
  / `progress_decrypt` in main/spline.c). The card's serial number is kept in it in four parts.
- `MemcardListItem`, `MemcardGhostData`, `MemcardGhostSummary`, `MemcardReplaySummary`: the lists of the game's files
  on a card and the parts of ghost and replay files a race needs.

## Entry points and the per-frame flow

1. `main_prolog` calls `memcard_init` at start-up; while `g_memcard_boot_check` is set (`memcard_init` sets it) the
   main loop calls `memcard_update` before the modes and `memcard_draw` after them, every frame.
2. `memcard_update` (after the controllers are read) probes both slots and reads the dialog buttons. While the slot
   selection is shown it runs only that (`memcard_slot_select_update`); otherwise it runs, for each slot with an
   operation, the mode's update and the current step, and ends the operations that are over.
3. Callers start operations with `memcard_request` (for example the title module's first card check, the sel, option
   and pilotpoint modules, the garage tasks, ghost.c and the file browser) and wait with `memcard_get_busy` /
   `memcard_is_done`; `memcard_get_last_result` gives the result.
4. A save writes a temporary file, sets its status, deletes the old file and renames the temporary one
   (`MEMSUB_CREATE_TMP` .. `MEMSUB_RENAME`). While a file is written (`memcard_is_writing`) no reset is carried out
   and the drive error check is skipped. At a reset `memcard_reset_recover` finishes a save that was left unfinished
   (its file name is still kept): when the card mounts and the temporary file is there, the temporary file is
   deleted when the finished file exists, or renamed to it when the card has no file of that name.
5. A load checks the file's checksum (a mismatch is reported as broken data, with an offer to delete the file) and its
   version. The game data remembers the card it was first saved on (its serial number): a load that copies it to the
   caller treats another serial number as broken data, and a save onto another card is refused.
6. `memcard_save_data_reset` gives the game data its defaults, `memcard_save_data_apply` applies loaded game data
   (controller settings, screen mode, race set-up, progress).
7. The automatic save (`memcard_autosave_start`, then `memcard_autosave_update` once per frame) saves the game data
   when the progress changed, with the "Saving" indicator; without a card in slot A, when there is something to save,
   the game's card is known and the last card operation did not end with the card pulled out, it asks for that card
   to be put back or to go on without saving. The interview, the winning ceremony, the story chapter select, the
   results of the sel module and the garage task start it.
8. The file browser (`memcard_browser_init`, `_update`, `_draw`, `_exit`) lists the ghosts, emblems or replays of both
   cards and saves, loads, copies or deletes one; ghost.c (to save a ghost), the emblem editor's "Load / Save Emblem"
   tools, the replay menu and the options' ghost page use it.

## The garage and the replay menu

- `main/custom_memcard.c`: the memory card tasks of the garage. The customize and sel modules start them with
  `custom_memcard_init`, ask for a garage save or load (`custom_memcard_save_garage`, `custom_memcard_load_garage`) or
  the automatic save of the game data (`custom_memcard_save_game`), and wait until `custom_memcard_is_busy` is 0. The
  emblem editor runs a quiet garage load of its own (`custom_memcard_probe_*`). The file also holds the first
  functions of the machine set-up screen display (`sel_*`), which belong to sel_static_disp.c ([menus](menus.md)).
- `main/rep_memcard.c`: the replay memory card menu, an event ("RepMemcardEvent") with five states around a file
  browser. After a race replay.c hands over the replay (`rep_memcard_set_replay`) and the player can save it; in the
  replay mode the player loads one, which the mode takes when it leaves the menu (`rep_memcard_take_replay`). The file
  also holds the TV caption player of the interview (`tv_caption_*`) and the arcade course tables the sel module reads
  ([menus](menus.md)).

## Files

- `main/memcard.c`, `memcard.h`: the operations, the dialogs, the file browser, the game data, the automatic save.
- `main/custom_memcard.c`, `custom_memcard.h`: the garage's card tasks (and the start of the machine set-up display).
- `main/rep_memcard.c`, `rep_memcard.h`: the replay card menu, the TV caption player, the arcade course tables.

Related: the game progress and its encryption are in main/spline.c ([collision and physics](collision.md)); ghosts and
replays are written by main/ghost.c and main/replay.c ([the race](race.md)); the emblem cards are in the customize
module ([menus](menus.md)).

## The port's differences

- The card itself is the port's (`src/port/card`): every card is a folder of files in the save folder, written
  crash-safe, with backups and repair ([INPUT_AND_SAVES](../INPUT_AND_SAVES.md) "CARD", "Backups and recovery"). The
  waits for a card call are safe points where the call completes.
- The game data (with the race set-up after the save time), the file headers, the garage and the ghosts are written in
  host byte order as copies of the native structures - the port's own format; the checksum is computed the same way.
  Replays keep the console's bit stream ([INPUT_AND_SAVES](../INPUT_AND_SAVES.md) "Byte order of the game's saves,
  replays and ghosts"). Console saves are converted by the port's import, not by the game code.
- Paths where the original uses unset values or reads memory outside its buffers (most of them never reached) get
  defined behaviour: zeroes, an empty text, or the value the console reads there.
