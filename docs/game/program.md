# Program start and modes

How the program starts, the main loop (one pass per frame), the modes and submodes, the event lists, the heaps and the
loading of the modules. Modes: [the race](race.md), [menus](menus.md); input: [INPUT_AND_SAVES](../INPUT_AND_SAVES.md).

## What it does

The game is two programs on the console: main.dol, the start-up program with the console libraries, the AV engine and
the heap allocator (`src/game/dol`), and main.rel, the main program (`src/game/main`). main.rel in turn loads a menu
module (`fze.<name>.rel`) for each menu mode. Natively all of them are linked into one executable.

## Start-up

1. `game_main` (dol/main.c) is the entry point. After a hot reset (the reset button) it first takes back the bytes
   main.rel kept across the reset (`boot_restore_reboot_flags`). `boot_init` then starts the console libraries, the AV
   engine (locked cache, memory, render mode, GX and video, matrix stack), the 2D layer, the controllers and the drive
   error screen (`dvderr_init`), shows the start-up logo (`boot_show_logo`) and loads the string table the module
   linker needs.
2. `boot_run_program` starts main.rel by calling its entry `main_prolog` (main/_prolog.c).
3. `main_prolog` reserves the start-up buffers, starts the retrace counter, the memory card, the sound memory, the
   fonts, the bitmaps and the sprite lists, decides whether the progressive-scan prompt is shown
   (`prog_check_at_boot`), asks for the first mode (`MD_TITLE`), loads the common models and the machine and part
   parameters (`main_load_car_data`), loads the language file, makes the heaps (`alloc_init_heaps`), starts the sound
   (`sound_init`) and then runs the main loop forever.

## The main loop

One pass of the loop in `main_prolog` is one frame, in this order: the frame start (`av_end_frame`), the drive check
(`dvderr_check`), the controllers (`pad_update`), the memory card (`memcard_update`, when the boot check is on), the
reset check, the loader (`load_update`), the modes (`mode_update`), the sorted 2D draws, the sound (`sound_update`),
the screen effects, the memory card's 2D (`memcard_draw`), the sprites and the 2D layer, the debug texts, then the end
of the frame: wait for the GPU (`av_wait_draw_done`), the delayed frees, the frame buffer flip (`av_swap_buffers`) and
the frame counters. When the GPU does not finish a frame within a second (`av_wait_draw_done`), the loop reports the
draw sync tokens it sent after the sorted 2D draws, after the 2D layer and at the end of the frame, and asks for a
reset at once (`reset_now`; see the reset below). The frame counters `g_frame_counter`, `_b` and `_c` do not advance
while a race is over, paused or held by the pause menu (`game_is_race_over_dup`); `g_main_loop_count` always does.

## Modes and submodes

A mode (`MD_*`, main/_prolog.h) is a part of the game such as the title screen, the menus before a race, the race
(`MD_GAME`) or the garage; a submode (`SMD_*`) is one screen of a mode. Two tables in main/_prolog.c give each its
functions: `s_mode_table` (init, update, draw, exit) and `s_submode_table` (init, update, exit). Code asks for a
change by setting `g_game_next_mode` or `g_game_next_submode`.

`mode_update` runs once per frame. It first carries out a pending change (the old submode's and mode's exit, then the
new one's init; a new submode also resets `g_submode_frame_count`), then calls the mode's update and the submode's
update, then the mode's draw. A mode change asked for by the mode's update ends the mode at once and the new mode
starts in the next frame; a change asked for by the submode's update skips the draw unless the mode asked to draw
before the change test (`mode_set_draw_early`).

The race mode uses game.c's functions (`game_init` ...); `MD_ACSETUP` and `MD_ERRORDISP` have functions of their own;
every other mode is a module mode (`module_mode_init` ... in main/driver.c): its init resets the scene heap and loads
the mode's module, its update and draw call the hooks the module installed, its exit unloads the module. The submodes
of a module mode call the module's scene hooks ([menus](menus.md)).

## Event lists

Most of the per-frame work of a race or a menu runs as events: functions in a list (`EventList`, `Event`), called by
`event_run` in 32 priority levels (level 0 first). Each scene keeps its own lists (`event_init`) and makes one current
with `event_set_list`; `event_add` puts a function into a level and returns its id for `event_kill`. An event can end
itself (`event_end_self`) or replace its function (`event_change_func`); levels can be switched off and events
filtered by group bits. The lists are run by game.c's draw (`game_draw`) and by the modules' task functions, among
others.

## Heaps

dol/osalloc.c is the game's heap allocator, a copy of the SDK's (`heap_alloc`, `heap_free`, `heap_create`, first fit,
cells with a 32-byte header). main.rel makes room for 8 heaps (`ALLOC_HEAP_MAX`) in the arena: the resident heap, which
lives as long as the program, and the scene heap, made again from the rest of the arena by `alloc_reset_game_heap`
(every bitmap category but category 0, the common sprites, unloaded; every later heap destroyed) whenever the race
mode, the arcade set-up mode or a module mode starts; a race run inside a module (`game_sub_update`) keeps the current
heap. `alloc_malloc` / `alloc_free` take a heap, and `alloc_free_delayed` frees a block some frames later (memory the
GPU may still read).

## Module loading, screen mode and reset

`rel_load` (main/relocation.c) loads a module by its file name and runs its `_prolog`; `RelDest` runs its `_epilog`
and unloads it, in the reverse load order. Natively the module table of dol/modules.c (`modules_find`) gives the entry
points of each module, and `modules_fresh_data` gives the module's statics their initial values again right before the
`_prolog` (dol/module_sections.h puts them in the module's own sections).

main/prog.c applies the screen mode (`init_system`: render mode, frame buffer copy, viewport, aspect) and keeps the
current perspective projection (`prog_set_perspective`); main/relocation.c also holds the progressive-scan prompt and
the screen mode switch. main/reset.c watches for a reset (`reset_watch_input`: the reset button, or B + X + START held
on a controller for more than 30 reads) and restarts the console (`reset_check`, `reset_now`) once no memory card
write is running; while the progressive-scan prompt is shown (and no drive error screen waits) a reset asked for
with the button or the controllers restarts the prompt instead.

## Files

- `dol/main.c`, `main.h`: `game_main`, the console start-up, the logo screen, the drive error screen.
- `dol/main_data.c`, `main_data.h`, `main/rel_data.c`: zero-initialised globals no function file defines (main.dol's
  frame counters and flags; main.rel's cursor, movie script and movie player entry points, among others).
- `dol/avsystem.c`, `avsystem.h`: the AV engine's frame end, buffer swap, GX FIFOs, locked cache and video start-up.
- `dol/osalloc.c`, `osalloc.h`: the heap allocator.
- `dol/modules.c`, `modules.h`, `module_sections.h`: the module table and the modules' fresh data (port).
- `game.h`: the common include of every game file (types, SDK APIs, panics, PowerPC helpers).
- `main/_prolog.c`, `_prolog.h`: main.rel's entry and main loop, modes, controllers, timers, events, heap wrappers.
- `main/alloc.c`, `alloc.h`: the delayed frees, the screen fade, the debug word and switches.
- `main/prog.c`, `prog.h`: screen mode, video set-up, perspective projection.
- `main/relocation.c`, `relocation.h`: the module loader, the progressive-scan prompt, the screen mode switch.
- `main/reset.c`, `reset.h`: the reset.

## The port's differences

- No loader module: on the console a small loader module decrypts and links main.rel; natively main.rel is part of the
  executable and `boot_run_program` calls `main_prolog` directly. `game_main` leaves out the console's patches of the
  exception vectors.
- The menu modules are linked into the executable; their fresh data at each load comes from the module sections
  ([ARCHITECTURE](../ARCHITECTURE.md) "Menu modules").
- The logo screen is held by the platform layer for the time the console's busy loops and loader took
  (`VIHoldBootLogo`; not in deterministic runs).
- The locked cache is a buffer of the port (`LCGetBase`), the arena an ordinary host allocation, the event list size
  uses the native record sizes (`EVENT_LIST_SIZE`) ([ARCHITECTURE](../ARCHITECTURE.md) "Memory and pointers").
- The machine and part parameters are converted into native records instead of being mapped read-only through the page
  table (`main_load_car_data`).
- The reset button is never reported pressed natively, and a reset (`OSResetSystem`) ends the program.
- The main loop calls the ultrawide option's work (`prog_port_wide_frame`, `prog_port_screen_mode_request`;
  [WIDESCREEN](../WIDESCREEN.md)).
- The checking build marks the heaps' allowed bytes for the address sanitizer (osalloc.c `HEAP_GUARD_*`;
  [OUT_OF_BOUNDS](../OUT_OF_BOUNDS.md)).
