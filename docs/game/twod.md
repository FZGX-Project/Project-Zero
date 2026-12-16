# 2D: text, sprites and bitmaps

How the game draws its 2D picture: the game's 2D textures ("bitmaps"), sprites and the sprite queue, sprite objects,
text with the bitmap fonts and the ARAM glyph font, the depth-sorted ordering table, 3D lines, the 2D screen layer
with its fade, and the clear colour. Where it sits in the frame: [program start](program.md); wider screens:
[WIDESCREEN](../WIDESCREEN.md); the in-between pictures of unlocked frame rates: [FRAMERATE](../FRAMERATE.md); the GX
calls: [RENDERER](../RENDERER.md).

## What it does

- **Bitmaps** (main/bitmap.c): 188 categories (`BITMAP_CTGR_NUM`), each one texture file per language, loaded on
  demand into the main heap, the OS arena or one of two bitmap heaps, with a GX texture object per image. A sprite
  names its image by category and image number (`BITMAP_ID`). Scenes load and unload lists of categories
  (`bitmap_load_scene`, `bitmap_free_scene`); category 0, the common sprites, is loaded into the arena at start-up and
  never unloaded.
- **Sprites** (main/font.c): `sprite_put` puts a sprite (`FontSprite`: image, position, scale, texture coordinates,
  rotation, opacity, colours, flags) into the sprite queue, moved by a global offset, faded by a global alpha and
  squeezed for 16:9 when that is on; a sprite with `SPRITE_FLAG_IMMEDIATE` is drawn at once instead.
  `sprite_queue_draw` draws the queued sprites far to near and empties the queue. Helpers build window frames, tiled
  fills and outlines from sprites.
- **Sprite objects** (main/font.c, `SpriteObj`): a sprite with an optional update function and draw function, run by
  `sprite_obj_update_all` (not while a race is over, paused or held by the pause menu: `game_is_race_over_dup`) and
  `sprite_obj_draw_all` (with the object's draw function, or its sprite through the queue).
- **Text** (main/font.c): `font_print` draws a text with the current settings (font, scale, colour, alignment) at the
  current position and advances it; it handles new lines, alignment and justification. `font_printf` formats first.
  The glyphs of the ARAM fonts come from a file that `font_aram_init` copies into ARAM; a glyph is read from there
  into a glyph slot when it is needed, and `font_init` loads the ASCII glyphs of the 24 x 24 font for good. Helpers
  put windows and panels around texts (`font_frame_*`, `font_draw_*_window`).
- **Ordering table** (main/font.c, `sprite_order_*`): a table of buckets by depth for things that must be drawn
  sorted, such as models (`objput_queue_model`, the translucent meshes of `objput_draw_model_sorted`) and lines
  (avline.c); `sprite_order_draw` draws it from the highest used bucket down to the lowest and empties it.
- **3D lines** (main/avline.c): coloured lines with the GX line primitives and a line width and blend mode, drawn at
  once, put into the ordering table, or collected in a per-frame list of line strips that `avline_list_draw` draws
  additively.
- **2D screen layer** (dol/screen2d.c): the size of the 2D screen (the size of the video mode, or what a scene sets),
  its orthographic projection, and a full-screen colour drawn over the picture for fades. main/alloc.c's fades set its
  colour and opacity ([program start](program.md)); other code sets its opacity directly, for example
  title/operation.c, and dol/main.c sets its colour to black and its opacity to 0 at start-up.
- **Screen helpers** (dol/screen.c): the clear colour of the frame buffer (the GX copy clear colour plus a quad over
  the whole screen at the far plane), blinking colours, and a textured rectangle with a frame drawn in front of the
  camera.

## Main structures

- `BitmapCtgr` (bitmap.h): one category (whether it is loaded, its file name per language, its file buffer, its heap);
  `g_bitmap_ctgrs` holds all of them.
- `FontSprite` (font.h): one sprite; `SPRITE_FLAG_*` its anchor, flips, perspective and other flags; `SpriteObj`: one
  sprite object.
- `SpriteOrderTable` (font.h, `g_sprite_order`): the ordering table.

## Per-frame flow

In the main loop (main/_prolog.c), after the modes' update and draw (`mode_update`):

1. `sprite_order_draw` draws the ordering table that the modes filled.
2. After the sound, the screen effects and the memory card's 2D, `sprite_obj_update_all` and `sprite_obj_draw_all` run
   the sprite objects (the draw is left out in a skipped frame), and `sprite_queue_draw` draws the queue.
3. `screen2d_set_projection` and `screen2d_draw` draw the 2D screen layer (the fade colour), then the debug texts
   (`print_draw`) and the queue again.

## Files

- `main/bitmap.c`, `bitmap.h`: the bitmap categories and their heaps.
- `main/font.c`, `font.h`: text, sprites, the sprite queue, sprite objects, the ordering table, the view frustum tests
  of spheres (`view_frustum_*`) and the model drawing state `objput_*` with which much of main.rel's model drawing is
  done ([pilots, models and motion](pilots.md)). font.h names the probable original files: font.c, sprite.c and
  objput.c.
- `main/avline.c`, `avline.h`: 3D lines.
- `dol/screen2d.c`, `screen2d.h`: the 2D screen layer.
- `dol/screen.c`, `screen.h`: the clear colour and the screen helpers.

## The port's differences

- Ultrawide pictures ([WIDESCREEN](../WIDESCREEN.md)): the sprite queue keeps the 2D view of each queued sprite for
  split screens, the HUD can be moved towards the screen edges (`prog_port_hud_shift`, 0 unless asked for), and the
  visibility tests of the model drawing are made against the displayed, wider picture.
- Unlocked frame rates ([FRAMERATE](../FRAMERATE.md)): queued sprites, the ordering table's entries and the listed
  line strips note the frame interpolation's tags when they are queued and use them when they are drawn
  (`GXPortInterpQueue`, `GXPortInterpDequeue`).
- bitmap.c converts the image table of each texture file in place to host byte order; the images stay in their GX
  texture format.
- font.c formats its texts (for example `font_printf`) with `vsnprintf` (bounded) where the console used `vsprintf`.
- The pieces of the ordering table's work buffer are rounded up to 8 bytes so that 64-bit pointers in them stay
  aligned.
