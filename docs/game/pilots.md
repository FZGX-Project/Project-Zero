# Pilots, models and motion

How the game draws its 3D models (main.dol's model display), how it animates skeleton models from motion files, and
the pilot models of the machine set-up screen and the menus: their motions, lip sync, clothes and hair, and the pilot
faces of the race HUD. Loading of the model and motion files: [files and loading](files.md); the screens that show the
pilots: [menus](menus.md); the GX calls: [RENDERER](../RENDERER.md).

## What it does

- **Model display** (dol/avdisp.c, dol/avdisp_mat.c): draws the meshes of GMA models. Ordinary models are display
  lists, skinned models use a table of skin matrices, and "effective" (deformable) models are drawn from triangle
  strip index lists after their vertices are deformed through weighted bones. avdisp_mat.c turns each mesh and its
  textures into GX lighting channels, TEV stages, texture coordinates and blending, and keeps the global switches the
  game sets (ambient colour, opacity, light mask, colour multiply and add, custom texture matrices, a material
  callback). Much of main.rel's model drawing goes through the `objput_*` functions of main/font.c, which pass a
  drawing state (opacity, colours, fog, z mode) to the model display ([2D](twod.md)); background.c and car_test.c
  also call the model display directly.
- **Skeleton motion** (main/motasglist.c): a `MotModel` is the bones of a ".skl" skeleton posed from the key-frame
  motions of a ".mta" motion file, with blending between motions (`MOT_BLEND_*`), mirroring (`MOT_MODEL_MIRROR`) and
  two-bone IK chains. A `MotAsgList` (a "<pilot>_common.mal" file) drives the hand, face, lip and prop motions of a
  pilot model from the keys of its body motion. Users of `MotModel` include rob.c and the scene objects of
  background.c ([courses](courses.md)).
- **Pilot models** (main/rob.c, the "robs"): the skeleton-animated pilots of the machine set-up screen and of menu
  modules such as the interview, the winning ceremony, the profile and the pilot points.
- **Clothes and hair** (main/accessory.c): the vertex physics of collars, capes, scarves, jackets and hair of those
  pilot models.
- **HUD faces** (main/face.c): the pilot faces next to the first six placings in the race HUD, in the races that show
  them (see below).

## Main structures

- `GmaModel`, `GmaMesh` (dol/avload.h): a model and its meshes; `AvdispTevState` (avdisp_mat.h): the TEV and texture
  resources one mesh has used so far.
- `MotModel`, `MotBone` (motasglist.h): a posed skeleton; `MotAsgList`: the assignment list of a pilot.
- `SelCar` (main/archive.h): one pilot model object. It has up to five model sets (`SEL_CAR_GMA_NUM`: the full model
  and the "_3000", "_1000", "_500", "_100" sets), up to four colour variants of their textures, and motion slots
  (`SelCarAnim`) for the body, both hands, the face, the lips, the eyes and up to 20 props (`acce`). `SelCarLip` is
  its lip sync state; `SelRob` holds the extra models of a machine with several figures.
- `Accessory`, `AccessoryNode`, `AccessoryLink` (accessory.h): one simulated part, its nodes (all vertices at one
  position) and the distance constraints between nodes; at most `ACCESSORY_MAX` (70) at once.
- `FaceSlot` (face.h): one HUD face slot (`FACE_SLOT_NUM`, 6).

## Entry points and per-frame flow

1. A screen creates a pilot model with `rob_create` (model id, model sets, colour variants): it loads the pilot's
   archives "/chara/arc/<pilot>_sel[_<set>].arc.lz" for the sets asked for (not the "_100" set, and none for the
   interviewer model, `ROB_PILOT_INTERVIEWER`), and when only one colour variant is asked for it cuts the other
   variants' textures out of the archive and shrinks its memory block.
   `rob_setup` then loads the models, the skeleton, the motion files and the assignment list, starts the rest motions
   and calls `accessory_create`. `rob_create_from_disc` does the same set-up without archives.
2. The screen runs `rob_update` once per frame, as a "RobExec" event (for example `sel_robs_create` in sel_static.c
   for the set-up screen, and the pilot points module) or directly. `rob_update` does nothing while
   `SEL_CAR_FLAG_NO_UPDATE` is set. Otherwise it updates the assignment list (the body), turns the head towards
   `look_at` with `SEL_CAR_FLAG_LOOK`, then poses the hands, the face, the props whose motion is named after the body
   motion, the lips and the eyes, and at the end runs `accessory_update` unless `SEL_CAR_FLAG_NO_ACCESSORY` is set.
3. While a voice plays (`rob_voice_play`; its callers are the interview module and rob.c's debug viewer), the lips
   follow the voice's ".ltt" file: each sample holds a mouth shape and a level (`rob_lip_update`). Otherwise the lips
   follow the assignment list, or play their own motion when the lip slot's `hold` is set.
4. `accessory_update` runs one accessory per pass (each kind has a pass): the first of the pilot's accessories whose
   kind runs in that pass. When the pilot's model set changed it frees and creates them again instead; when the
   motion stands still but the bone moved (a new pose), it puts the nodes back on the bone and lets them settle for
   some steps first.
5. The screen draws the model with `rob_draw` or `rob_draw_clipped` (`rob_draw_ex`): nothing while
   `SEL_CAR_FLAG_HIDDEN` is set (the winning ceremony module sets it); otherwise the parts of the current model set,
   then the accessories (`accessory_draw`, or `accessory_draw_visible` with the view test).

When a race has fewer than two players and the mode is not the title or a replay, game.c adds the events "Face"
(`face_update`) and "FaceDisp" (`face_disp`); both return at once while more than one view is shown. `face_update`
follows the placings: a slot whose placing changed takes it over after `FACE_RANK_DELAY` (20) frames, frees the pilot
that left the first six and loads the one that came in (the "<pilot>_face.gma" model "KAO" and its textures, in
face.c's own heap). `face_disp` renders each shown face into a corner of the EFB and copies it into a 64 x 64
texture per slot; the race HUD of enemy_ctrl.c draws those textures.

## Clothes and hair

A pilot's model sets contain, next to the pilot, deformable models named "<PILOT>_<PART>_vtx". For the current model
set, if it is one of the first three, `accessory_create` makes one `Accessory` for each such model listed in the kind
table (98 kinds, `ACCESSORY_KIND_NUM`; in the third set only the 19 kinds of `ACCESSORY_ALT_KIND_NUM`) and calls the
kind's init function; it leaves out the scarves of Dai San Gen on the set-up screen with four players. The vertices
with flag bit 0 are simulated (Verlet steps with gravity, distance constraints between nodes, spheres around the bones
pushing them out); the others follow their bone. The update functions write the node positions back into the model's
vertices, which are then drawn as usual.

## Files

- `dol/avdisp.c`, `avdisp.h`: the model display, the skin matrix pool, the set-up of loaded GMA files.
- `dol/avdisp_mat.c`, `avdisp_mat.h`: the material set-up of the meshes and the global material switches.
- `main/motasglist.c`, `motasglist.h`: skeleton motion and motion assignment lists.
- `main/rob.c`, `rob.h`: the pilot models, their motion slots, lip sync, drawing and a debug viewer.
- `main/accessory.c`, `accessory.h`: clothes and hair.
- `main/face.c`, `face.h`: the HUD faces; also the loader of the debug window module ("fze.window.rel", only with
  extended memory).
- `main/sel_static.c`, `sel_static.h`: creating and freeing the players' pilot models of the set-up screen
  (`sel_robs_create`, `sel_robs_free`).
- Linked from here ([files and loading](files.md)): `main/mta_file.c`, the converter of the ".mta" motion files, and
  `main/fmi_file.c`, the converter of the machine information files.

## The port's differences

- `avdisp_init_gma` builds native model headers (with pointers, in host byte order) from the loaded file image; the
  display lists stay in the file image, converted to host byte order in place ([ARCHITECTURE](../ARCHITECTURE.md)
  "Memory and pointers").
- Where the console writes GX commands into the FIFO itself (display list calls, the vertices of effective models),
  the port calls GX; the deformation of effective models, hand-written paired-single code streaming through the locked
  cache on the console, reads the entries in the same order natively.
- ".mta" motion files are converted into native structures when they are loaded (`mot_mta_load`); ".skl" files stay
  big-endian; the key and channel tables of ".mal" files are copied into native tables.
- accessory.c: where the console reads one node past the node block when building the normals of some capes, the port
  reads a node at the origin (`accessory_next_node`), so the result does not depend on host addresses.
- rob.c: the lip sync's mouth shape table has six entries; shapes past it give an empty motion name instead of reading
  past the table.
