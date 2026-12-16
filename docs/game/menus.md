# Menus

Everything around the races: the title screen, the menus before a race, the garage and emblem editor, the story
mode, the options, the screens after a race (pilot points, winning ceremony, interview), the profiles, replays and
movies. On the console these are separate modules (`fze.<name>.rel`) that main.rel loads when their mode starts; a
few drawing helpers they share stay in main.rel. How the race itself runs is in [the race](race.md); the game data
and memory card side of the menus is in [saves and memory card](saves.md).

## How a menu module runs

Every module is a game mode (`MD_SEL`, `MD_TITLE`, `MD_CUSTOMIZE`, ... in main/_prolog.h; see
[program start and modes](program.md)). main.rel's module modes (`module_mode_init` in main/driver.c) load the mode's
module, whose prolog (`sel_prolog`, `title_prolog`, ...) installs three driver hooks:

- `g_driver_module_frame` - the module's per-frame function (`sel_frame`, `title_frame`, ...);
- `g_driver_module_tasks` - its task (event) lists;
- `g_driver_scene_start` - starts the scene of the current submode; it sets `g_driver_scene_update` and
  `g_driver_scene_exit` from the module's scene table.

Each module has a scene table (`s_scenes` in most modules, `s_sel_scenes` in sel, `s_colchg_scenes` in car_colchg)
with an init, update and exit function per submode (`SMD_SEL_*`, `SMD_TITLE_*`, ...). One scene runs at a time; an
update function reads the controllers and goes to the next scene with a fade, or sets the next mode
(`g_game_next_mode`). The epilog (`sel_epilog`, ...) frees what the prolog allocated.

Natively the modules are linked into the program; each still starts with fresh initial data at every load, as on
the console ([ARCHITECTURE](../ARCHITECTURE.md), "Menu modules").

## The modules

| module | files | what it is |
|---|---|---|
| title | title/title.c, operation.c, name_entry.c | start-up logos, progressive-scan prompt and the first memory card check with the user name entry, the title screen, the attract demo race and story movie; START goes to the mode select. operation.c holds the arcade version's information screens, which no scene of this version reaches |
| sel | sel/sel.c, record.c, name_entry.c | the menus before a race: mode menu, course menu, machine map, race settings and machine set-up, memory card screens, course records, "start your engine"; it fills the race set-up and starts the race |
| customize | customize/customize.c, toolkit.c, editor.c, emblem.c, emb_paste_editor.c, emb_memcard.c | the garage: building custom machines, the shop, the emblem editor (drawing area, tool palette, undo, sample emblems), pasting emblems onto a machine, loading and saving single emblems |
| story | story/story_mode.c | chapter select, mission screen, story races driven by scenario scripts, first-clear rewards, the movies between chapters |
| option | option/_prolog.c, name_entry.c | options, controller settings (calibration, rumble, buttons), screen mode, the game data and save data screens |
| pilotpoint | pilotpoint/pilotpoint.c | after a race: the pilot points counted up by category, parts won for custom machines, machine get, password, memory card and game-over screens |
| winning | winning/winning.c | the ceremony after a Grand Prix (winning run, result board, podium), the multi-player podium, the arcade endings with the staff roll |
| interview | interview/interview.c, interview_camdata.inc | the TV interview of the Grand Prix champion: questions, answers from the pilot's dialogue file with captions and voice, camera paths |
| profile | profile/profile.c | the pilot list, a pilot's page with biography and machine data, the machine viewer, the pilot's ending movie |
| replay | replay/_prolog.c, replay_mode.c | the replay menu and playback of a saved replay (through game.c's race inside a module) |
| movie | movie/movie.c | plays a script of movies, images, race captures, music and the staff roll through the Sofdec player |
| car_colchg | car_colchg/car_colchg.c | a debug tool to change the colour patches of a machine |

The three name entries (title, sel, option) are copies of one source file, each with its own state.

The long texts of three modules are not part of the program: the pilots' biographies with each machine's engine and
maker (profile), the story chapters' titles, synopses and mission texts (story) and the reporter's lines with the news
headlines (interview); only the champion headline of the interview's ticker (one short line per language, interview.c)
and main.rel's own copies of the chapter titles (game.c, spline.c) stay in the program as short menu texts. The
application reads the long texts from the player's fze.profile.rel, fze.story.rel and fze.interview.rel at start, one
window of each module's .data checked by its SHA-1, into the buffers of `dol/disc_texts.c` (`g_disc_texts_profile`,
`g_disc_texts_story`, `g_disc_texts_interview`; `STORY_TEXT` and `INTERVIEW_TEXT` give a text's address by its .data
offset on the console). A data folder without them is not ready and is extracted again (docs/ARCHITECTURE.md "Data").

## Shared parts in main.rel

- `main/sel_static_disp.c`: drawing helpers of the selection screens (backgrounds, frames, machine icons and panels,
  part tables) and the race result screens that game.c shows after a race.
- `main/ranking.c`: the time attack ranking of a course, a CRC-16, stubs of the arcade set-up mode, the steering
  wheel's force feedback (`wheel_ffb_*`), the staff roll, background 19 (`bg_rai_*`), bitmap pools and the record
  codes (the ID code and record passwords of the time attack records).
- `main/ax_data.c`: data of the link with the F-ZERO AX arcade machine.

## Main structures

- `RaceSetup` (`g_race_setup`, main/archive.h): most of the menu state - the race kind (`RACE_SETUP_MODE_*`), the
  class, the `RACE_SETUP_FLAG_*` bits, the players' machines; the sel module fills it before a race.
- `SelSceneWork` (sel/sel.h): per sel scene its step, the cursors and the players' wait states; `SelCarMap`
  (`g_sel_car_map`): the machine map.
- Story mode: `StoryChapter` (`s_story_chapters`) and the script interpreter (`story_script_main`,
  `StoryScriptState`); `story_race_setup` installs the race hooks of `GameSettings` ([race](race.md)).
- `ProfileWork` (`g_profile_work`): the profile state that outlives the module.

## A typical path

The title module goes to `MD_SEL` on START. The sel module sets up the race (`game_setup_race`) and goes to `MD_GAME`.
After the race the race scene usually goes to the mode in `GameSettings.next_mode`; the exceptions are "Select Course"
in the race's menu (back to `MD_SEL`), the race state "pilotpoint" (the pilot point scene, `MD_PILOTPOINT`) and a VS
battle in which a player has points (the winning scene's podium). After the last race of a Grand Prix, "Proceed to Next"
sets the next mode to the winning scene (`MD_WINNING`), which goes on to the interview when the main player won the cup
and no machine built from garage parts is among the racers it shows. The title (attract demo and operation.c's screens),
replay and story modules run their races inside their own scene with `game_sub_start` / `game_sub_update`.

## The port's differences

- The movie module reaches the player through main.rel's table of the Sofdec library's entry points
  (`g_mwply_*`), which the port fills with its native player ([AUDIO](../AUDIO.md) for movie sound and sync).
- Some result-screen drawing follows the ultrawide layout: a model placed like the panel's 2D, a clip box that
  moves with the 16:9 layout in the middle ([WIDESCREEN](../WIDESCREEN.md), "Result screens").
- The garage file, and the menu settings the record screen writes after the save time, use the port's own save
  format (host byte order) and read back unchanged ([INPUT_AND_SAVES](../INPUT_AND_SAVES.md), "Byte order of the
  game's saves, replays and ghosts").
- The record codes use 0 where the console uses its processor's chip number, so the ID code depends only on the save
  time and the user name, and the ID codes and record passwords are the same on every PC.
- Event lists and work records are allocated with native sizes (the console sizes are noted where they differ).
- Several places where the original leaves a value unset or reads one entry past a table get a defined value or a
  bound; the behaviour the player sees is unchanged.

See also [RENDERER](../RENDERER.md) and [TESTING](../TESTING.md).
