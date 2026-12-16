# The game's subsystems

These documents describe the decompiled game in `src/game` one subsystem at a time: what each part does, its main
structures, its entry points and the flow of a frame where it has one, its files, and where the port differs from the
console. How the port itself runs the game (threads, time, video, audio, data) is in
[ARCHITECTURE](../ARCHITECTURE.md).

`src/game` holds 231 source files: `src/game/dol` is main.dol, the start-up program with the AV engine and the heap
allocator (52 files); `src/game/main` is main.rel, the main program (130 files); each menu module (`fze.<name>.rel` on
the console) has a folder of its own (12 folders, 48 files); and there is `src/game/game.h`. Natively all of them are
linked into one executable ([ARCHITECTURE](../ARCHITECTURE.md) "Menu modules").

The documents use the cleaned names of the code ([CODING](../CODING.md) "Clean code"). Each function decompiled from
the original carries its address in the original in an `@orig` marker, and deliberate differences from the console
are explained in `port:` comments; each document's last section, "The port's differences", sums them up.

## The documents

- [Program start and modes](program.md): how the program starts, the main loop (one pass per frame), the modes and
  submodes, the event lists, the heaps and the loading of the menu modules.
- [Files and loading](files.md): the disc file layer, the ARAM file cache and its request queue, the archives, the
  ".lz" decoder, the model and texture loaders, and the port's converters that turn big-endian files into native
  structures.
- [Support library](support.md): main.dol's helpers that most of the game calls: the engine maths, memory copies
  through the locked cache, the GX state cache, the page table, small engine helpers and the parts of the console's
  C library whose results the game depends on.
- [The race](race.md): setting a race up, running it state by state, its pause and result menus, the results of a
  Grand Prix, the ghosts of the time attack and the replays.
- [Machines](machines.md): the machines' records, display models and controls, where each one is on the course, the
  ranking, and the parts drawn with them (jet flames, the markers over other machines).
- [Computer drivers](drivers.md): how the machines without a player are driven, how their driving lines are
  recorded, and the race HUD that shares their source file.
- [Collision and physics](collision.md): the course collision (what a machine, a camera or a particle runs into),
  the physics of the machines, and the physics objects of some courses.
- [Courses and backgrounds](courses.md): the course models and their moving parts, the backgrounds of each venue,
  the fog, the course map, the lights, the machines' shadows, and the screen effects that copy and redraw parts of
  the frame.
- [Cameras](cameras.md): the cameras that follow the machines, the "live" camera of replays and demo races, a fixed
  camera, the split of the screen into views for two to four players, and the look-at camera of the menu modules.
- [Effects](effects.md): the particles of the race (sparks, boost flames and arcs, smoke, explosions, debris, the
  heat haze) and the effects of some venues and backgrounds.
- [Pilots, models and motion](pilots.md): main.dol's model display, skeleton models animated from motion files, the
  pilot models of the machine set-up screen and the menus, and the pilot faces of the race HUD.
- [2D: text, sprites and bitmaps](twod.md): the 2D textures ("bitmaps"), sprites and the sprite queue, text with the
  bitmap fonts and the ARAM glyph font, the depth-sorted ordering table, 3D lines, and the 2D screen layer with its
  fade.
- [Sound front end](sound.md): main.rel's sound front end (music, the sound effect banks of each mode, race events
  turned into sound effects) and main.dol's sound effect driver "sasnd"; the audio libraries under them are the
  port's ([AUDIO](../AUDIO.md)).
- [Saves and memory card](saves.md): the game's memory card operations and their dialogs, the game data with the
  player's progress and settings, the garage file, the automatic save, and the menus that save and load ghosts,
  emblems and replays; how the port stores the cards: [INPUT_AND_SAVES](../INPUT_AND_SAVES.md).
- [Menus](menus.md): everything around the races: the title screen, the menus before a race, the garage and emblem
  editor, story mode, the options, the screens after a race (pilot points, winning ceremony, interview), the
  profiles, replays and movies.

Other documents of the port: [RENDERER](../RENDERER.md) (the GX calls), [WIDESCREEN](../WIDESCREEN.md),
[FRAMERATE](../FRAMERATE.md) (unlocked frame rates), [TESTING](../TESTING.md) (the comparison with the original).

## The file map

Every file of `src/game` belongs to exactly one document (the number of files in brackets).

- [Program start and modes](program.md) (23): `dol/`: avsystem.c, avsystem.h, main.c, main.h, main_data.c,
  main_data.h, module_sections.h, modules.c, modules.h, osalloc.c, osalloc.h; `main/`: _prolog.c, _prolog.h, alloc.c,
  alloc.h, prog.c, prog.h, rel_data.c, relocation.c, relocation.h, reset.c, reset.h; game.h
- [Files and loading](files.md) (22): `dol/`: arc.c, arc.h, avfile.c, avfile.h, avload.c, avload.h; `main/`:
  archive.c, archive.h, coli_file.c, coli_file.h, fmi_file.c, fmi_file.h, fzc_file.c, fzc_file.h, load.c, load.h,
  mdlload.c, mdlload.h, mta_file.c, mta_file.h, som.c, som.h
- [Support library](support.md) (17): `dol/`: gxutil.c, gxutil.h, lcmem.c, lcmem.h, mathutil.c, mathutil.h,
  mathutil_ext.c, mathutil_ext.h, mathutil_tables.inc, mmu.c, mmu.h, msl_math.c, msl_math.h, msl_stdlib.c,
  msl_stdlib.h, util.c, util.h
- [The race](race.md) (10): `main/`: car_test.c, car_test.h, driver.c, driver.h, game.c, game_c.h, ghost.c, ghost.h,
  replay.c, replay.h
- [Machines](machines.md) (10): `dol/`: steer_force.c, steer_force.h, steering.c, steering.h; `main/`: burner.c,
  burner.h, car.c, car.h, car_marker.c, car_marker.h
- [Computer drivers](drivers.md) (4): `main/`: enemy_ctrl.c, enemy_ctrl.h, get_line.c, get_line.h
- [Collision and physics](collision.md) (11): `main/`: cloth.c, cloth.h, coli.c, coli.h, phys.c, phys.h, spline.c,
  spline.h, stcoli.c, stcoli.h, stcoli_types.h
- [Courses and backgrounds](courses.md) (33): `main/`: background.c, background.h, bg_aur.c, bg_aur.h, bg_big.c,
  bg_big.h, bg_cas.c, bg_cas.h, bg_common.c, bg_common.h, bg_for.c, bg_for.h, bg_interp.h, bg_lig.c, bg_lig.h,
  bg_por.c, bg_por.h, bg_san.c, bg_san.h, bg_tow.c, bg_tow.h, bg_win.c, bg_win.h, light.c, light.h, objput.c,
  objput.h, ptclput.c, ptclput.h, screen_effect.c, screen_effect.h, shadowmap.c, shadowmap.h
- [Cameras](cameras.md) (4): `main/`: camera.c, camera.h, live_camera.c, live_camera.h
- [Effects](effects.md) (4): `main/`: effect.c, effect.h, effect_car.c, effect_car.h
- [Pilots, models and motion](pilots.md) (14): `dol/`: avdisp.c, avdisp.h, avdisp_mat.c, avdisp_mat.h; `main/`:
  accessory.c, accessory.h, face.c, face.h, motasglist.c, motasglist.h, rob.c, rob.h, sel_static.c, sel_static.h
- [2D: text, sprites and bitmaps](twod.md) (10): `dol/`: screen.c, screen.h, screen2d.c, screen2d.h; `main/`:
  avline.c, avline.h, bitmap.c, bitmap.h, font.c, font.h
- [Sound front end](sound.md) (9): `dol/`: sasnd.c, sasnd.h, sasnd_se.c, sasnd_se.h, sasnd_voice.c, sasnd_voice.h;
  `main/`: sound.c, sound.h, sound_ahx_files.inc
- [Saves and memory card](saves.md) (6): `main/`: custom_memcard.c, custom_memcard.h, memcard.c, memcard.h,
  rep_memcard.c, rep_memcard.h
- [Menus](menus.md) (55): `dol/`: disc_texts.c, disc_texts.h; `main/`: ax_data.c, ax_data.h, ranking.c, ranking.h, sel_static_disp.c, sel_static_disp.h;
  `car_colchg/`: car_colchg.c, car_colchg.h; `customize/`: customize.c, customize.h, editor.c, editor.h,
  emb_memcard.c, emb_memcard.h, emb_paste_editor.c, emb_paste_editor.h, emblem.c, emblem.h, toolkit.c, toolkit.h;
  `interview/`: interview.c, interview.h, interview_camdata.inc; `movie/`: movie.c, movie.h; `option/`: _prolog.c,
  _prolog.h, name_entry.c, name_entry.h; `pilotpoint/`: pilotpoint.c, pilotpoint.h; `profile/`: profile.c, profile.h;
  `replay/`: _prolog.c, _prolog.h, replay_mode.c, replay_mode.h; `sel/`: name_entry.c, name_entry.h,
  record.c, record.h, sel.c, sel.h; `story/`: story_mode.c, story_mode.h; `title/`: name_entry.c, name_entry.h,
  operation.c, operation.h, title.c, title.h; `winning/`: winning.c, winning.h
