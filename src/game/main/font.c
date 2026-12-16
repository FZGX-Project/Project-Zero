/* font.c - text drawing with the bitmap fonts and the ARAM glyph font, 2D sprites, the sprite queue,
 * the sprite objects, the 2D ordering table and the model drawing state of main.dol's model renderer
 * (main.rel 0x487EC-0x56664; see main/font.h for the probable original files font.c / sprite.c /
 * objput.c). */
/* Subsystem document: docs/game/twod.md */
/* clang-format off */
#include "game.h"
#include "main/font.h"
#include "dolphin/ar.h"
#include "dolphin/arq.h"
#include "dol/avdisp.h"
#include "dol/avdisp_mat.h"
#include "dol/avfile.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/lcmem.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/msl_stdlib.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/avline.h"
#include "main/bitmap.h"
#include "main/driver.h"
#include "main/game_c.h"
#include "main/light.h"
#include "main/load.h"
#include "main/objput.h"
#include "main/prog.h"
#include "main/ptclput.h"
#include "main/ranking.h"
#include "main/relocation.h"
/* clang-format on */

/* ---- .rodata ---- */

/* Corner offsets of the sprite styles (font_sprite_apply_style; the style is the top byte of
 * FontSprite.id): x, y of the top left, top right, bottom left and bottom right corner, in half pixels
 * of the sprite scale + 1. Style 0 has no offsets. (.rodata 0xFD0: six styles 0..5, then the 0x30
 * zero bytes tex_spr_put_sub copies its four corners from (rodata 0x1090); the seventh row here stands
 * for the first 0x20 of them, so a style 6 reads zeros as on the console.) */
static const f32 s_sprite_style_offsets[7][8] = {
    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {-1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f},
    {2.6f, 0.0f, 2.6f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {1.6f, -1.0f, 3.6f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f},
    {-1.4f, 3.7f, 1.3f, 0.0f, 1.6f, 0.5f, -0.9f, -0.8f},
    {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
};

/* The character width tables of the fonts printed with FONT_PRINT_FLAG_KERN (.rodata 0x1100-0x2667,
 * one 0x1578-byte dtk object with the conversion constant in front): for each listed character (one
 * byte or a two-byte Shift-JIS code) an x offset and the width it advances by, in pixels of the
 * font's cell; each table ends with an entry of width 0 (font_char_width). */
typedef struct FontKernEntry {
    /* 0x0 */ const char* chars;
    /* 0x4 */ s8 offset_x;
    /* 0x5 */ s8 width;
} FontKernEntry; /* size = 0x8 (console) */

/* clang-format off */
/* .rodata 0x1100 */
static const FontKernEntry s_font_kern_42[] = {
    {" ", 0, 13},
    {"'", 7, 13},
    {"\x81\x41", 1, 11},
    {"\x81\x42", 1, 12},
    {"\x81\x43", 2, 7},
    {"\x81\x44", 2, 7},
    {"\x81\x45", 8, 9},
    {"\x81\x4C", 8, 9},
    {"\x81\x65", 16, 8},
    {"\x81\x66", 1, 8},
    {"\x81\x67", 13, 11},
    {"\x81\x68", 1, 11},
    {"\x81\x6A", 1, 10},
    {"\x81\x69", 12, 10},
    {"\x81\x7C", 6, 14},
    {"\x82\x81", 5, 15},
    {"\x82\x82", 5, 15},
    {"\x82\x83", 5, 15},
    {"\x82\x84", 4, 16},
    {"\x82\x85", 5, 15},
    {"\x82\x86", 7, 11},
    {"\x82\x87", 4, 16},
    {"\x82\x88", 5, 15},
    {"\x82\x89", 9, 7},
    {"\x82\x8A", 6, 10},
    {"\x82\x8B", 6, 15},
    {"\x82\x8C", 9, 7},
    {"\x82\x8D", 3, 20},
    {"\x82\x8E", 5, 15},
    {"\x82\x8F", 4, 16},
    {"\x82\x90", 5, 15},
    {"\x82\x91", 4, 16},
    {"\x82\x92", 7, 11},
    {"\x82\x93", 5, 14},
    {"\x82\x94", 7, 11},
    {"\x82\x95", 5, 15},
    {"\x82\x96", 5, 15},
    {"\x82\x97", 2, 21},
    {"\x82\x98", 5, 15},
    {"\x82\x99", 5, 15},
    {"\x82\x9A", 5, 15},
    {"\x82\x60", 4, 17},
    {"\x82\x61", 5, 16},
    {"\x82\x62", 4, 17},
    {"\x82\x63", 4, 18},
    {"\x82\x64", 5, 15},
    {"\x82\x65", 5, 15},
    {"\x82\x66", 4, 17},
    {"\x82\x67", 4, 17},
    {"\x82\x68", 9, 7},
    {"\x82\x69", 5, 12},
    {"\x82\x6A", 5, 17},
    {"\x82\x6B", 6, 14},
    {"\x82\x6C", 2, 20},
    {"\x82\x6D", 4, 17},
    {"\x82\x6E", 4, 18},
    {"\x82\x6F", 5, 16},
    {"\x82\x70", 4, 18},
    {"\x82\x71", 5, 16},
    {"\x82\x72", 6, 15},
    {"\x82\x73", 6, 14},
    {"\x82\x74", 4, 17},
    {"\x82\x75", 5, 17},
    {"\x82\x76", 1, 23},
    {"\x82\x77", 3, 18},
    {"\x82\x78", 4, 17},
    {"\x82\x79", 4, 16},
    {"", 0, 0},
};
/* .rodata 0x1320 */
static const FontKernEntry s_font_kern_10[] = {
    {"0", 0, 22},
    {"1", 0, 22},
    {"2", 0, 22},
    {"3", 0, 22},
    {"4", 0, 22},
    {"5", 0, 22},
    {"6", 0, 22},
    {"7", 0, 22},
    {"8", 0, 22},
    {"9", 0, 22},
    {":", 0, 22},
    {";", 0, 22},
    {"<", 0, 9},
    {"=", 0, 13},
    {"", 0, 0},
};
/* .rodata 0x1398 */
static const FontKernEntry s_font_kern_19[] = {
    {"0", 0, 22},
    {"1", 0, 22},
    {"2", 0, 22},
    {"3", 0, 22},
    {"4", 0, 22},
    {"5", 0, 22},
    {"6", 0, 22},
    {"7", 0, 22},
    {"8", 0, 22},
    {"9", 0, 22},
    {":", 0, 22},
    {";", 0, 22},
    {"<", 0, 9},
    {"=", 0, 13},
    {"", 0, 0},
};
/* .rodata 0x1410 */
static const FontKernEntry s_font_kern_33[] = {
    {"A", 1, 14},
    {"B", 2, 12},
    {"C", 2, 12},
    {"D", 2, 12},
    {"E", 2, 12},
    {"F", 2, 12},
    {"G", 2, 12},
    {"H", 1, 14},
    {"I", 4, 8},
    {"J", 2, 12},
    {"K", 1, 14},
    {"L", 2, 12},
    {"M", 1, 14},
    {"N", 1, 14},
    {"O", 2, 12},
    {"P", 2, 12},
    {"Q", 2, 12},
    {"R", 2, 12},
    {"S", 2, 12},
    {"T", 2, 12},
    {"U", 1, 14},
    {"V", 1, 14},
    {"W", 1, 14},
    {"X", 1, 14},
    {"Y", 1, 14},
    {"Z", 2, 12},
    {"", 0, 0},
};
/* .rodata 0x14E8 */
static const FontKernEntry s_font_kern_29[] = {
    {"A", 0, 25},
    {"B", 0, 23},
    {"C", 0, 23},
    {"D", 0, 23},
    {"E", 0, 18},
    {"F", 0, 17},
    {"G", 0, 23},
    {"H", 0, 23},
    {"I", 0, 11},
    {"J", 0, 15},
    {"K", 0, 24},
    {"L", 0, 17},
    {"M", 0, 29},
    {"N", 0, 21},
    {"O", 0, 23},
    {"P", 0, 21},
    {"Q", 0, 23},
    {"R", 0, 22},
    {"S", 0, 24},
    {"T", 0, 23},
    {"U", 0, 23},
    {"V", 0, 25},
    {"W", 0, 31},
    {"X", 0, 24},
    {"Y", 0, 23},
    {"Z", 0, 19},
    {"", 0, 0},
};
/* .rodata 0x15C0 */
static const FontKernEntry s_font_kern_30[] = {
    {"A", 0, 11},
    {"B", 0, 11},
    {"C", 0, 11},
    {"D", 0, 11},
    {"E", 0, 9},
    {"F", 0, 9},
    {"G", 0, 11},
    {"H", 0, 11},
    {"I", 0, 6},
    {"J", 0, 8},
    {"K", 0, 11},
    {"L", 0, 8},
    {"M", 0, 13},
    {"N", 0, 11},
    {"O", 0, 11},
    {"P", 0, 11},
    {"Q", 0, 11},
    {"R", 0, 11},
    {"S", 0, 11},
    {"T", 0, 11},
    {"U", 0, 11},
    {"V", 0, 11},
    {"W", 0, 15},
    {"X", 0, 11},
    {"Y", 0, 11},
    {"Z", 0, 9},
    {"", 0, 0},
};
/* .rodata 0x1698 */
static const FontKernEntry s_font_kern_18[] = {
    {"0", 0, 16},
    {"1", 0, 16},
    {"2", 0, 16},
    {"3", 0, 16},
    {"4", 0, 16},
    {"5", 0, 16},
    {"6", 0, 16},
    {"7", 0, 16},
    {"8", 0, 16},
    {"9", 0, 16},
    {":", 0, 8},
    {";", 0, 14},
    {"", 0, 0},
};
/* .rodata 0x1700 */
static const FontKernEntry s_font_kern_21[] = {
    {",", 0, 13},
    {"-", 0, 13},
    {".", 0, 13},
    {"/", 0, 13},
    {"0", 0, 13},
    {"1", 0, 13},
    {"2", 0, 13},
    {"3", 0, 13},
    {"4", 0, 13},
    {"5", 0, 13},
    {"6", 0, 13},
    {"7", 0, 13},
    {"8", 0, 13},
    {"9", 0, 13},
    {":", 0, 13},
    {";", 0, 13},
    {"[", 0, 13},
    {"]", 0, 13},
    {"_", 0, 13},
    {"?", 0, 13},
    {" ", 0, 13},
    {"A", 0, 13},
    {"B", 0, 13},
    {"C", 0, 13},
    {"D", 0, 13},
    {"E", 0, 13},
    {"F", 0, 13},
    {"G", 0, 13},
    {"H", 0, 13},
    {"I", 0, 6},
    {"J", 0, 13},
    {"K", 0, 13},
    {"L", 0, 13},
    {"M", 0, 15},
    {"N", 0, 13},
    {"O", 0, 13},
    {"P", 0, 13},
    {"Q", 0, 13},
    {"R", 0, 13},
    {"S", 0, 13},
    {"T", 0, 13},
    {"U", 0, 13},
    {"V", 0, 13},
    {"W", 0, 15},
    {"X", 0, 13},
    {"Y", 0, 13},
    {"Z", 0, 13},
    {"[", 0, 5},
    {"", 0, 0},
};
/* .rodata 0x1888 */
static const FontKernEntry s_font_kern_22[] = {
    {",", 0, 9},
    {"-", 0, 9},
    {".", 0, 9},
    {"/", 0, 9},
    {"0", 0, 9},
    {"1", 0, 9},
    {"2", 0, 9},
    {"3", 0, 9},
    {"4", 0, 9},
    {"5", 0, 9},
    {"6", 0, 9},
    {"7", 0, 9},
    {"8", 0, 9},
    {"9", 0, 9},
    {":", 0, 9},
    {";", 0, 9},
    {"[", 0, 9},
    {"]", 0, 9},
    {"_", 0, 9},
    {"?", 0, 9},
    {" ", 0, 9},
    {"A", 0, 9},
    {"B", 0, 9},
    {"C", 0, 9},
    {"D", 0, 9},
    {"E", 0, 9},
    {"F", 0, 9},
    {"G", 0, 9},
    {"H", 0, 9},
    {"I", 0, 5},
    {"J", 0, 9},
    {"K", 0, 9},
    {"L", 0, 9},
    {"M", 0, 11},
    {"N", 0, 9},
    {"O", 0, 9},
    {"P", 0, 9},
    {"Q", 0, 9},
    {"R", 0, 9},
    {"S", 0, 9},
    {"T", 0, 9},
    {"U", 0, 9},
    {"V", 0, 9},
    {"W", 0, 11},
    {"X", 0, 9},
    {"Y", 0, 9},
    {"Z", 0, 9},
    {"", 0, 0},
};
/* .rodata 0x1A08 */
static const FontKernEntry s_font_kern_25[] = {
    {"0", 0, 25},
    {"1", 0, 25},
    {"2", 0, 25},
    {"3", 0, 25},
    {"4", 0, 25},
    {"5", 0, 25},
    {"6", 0, 25},
    {"7", 0, 25},
    {"8", 0, 25},
    {"9", 0, 25},
    {":", -3, 7},
    {";", -3, 5},
    {"<", -3, 9},
    {"", 0, 0},
};
/* .rodata 0x1A78 */
static const FontKernEntry s_font_kern_36[] = {
    {"0", 0, 17},
    {"1", 0, 17},
    {"2", 0, 17},
    {"3", 0, 17},
    {"4", 0, 17},
    {"5", 0, 17},
    {"6", 0, 17},
    {"7", 0, 17},
    {"8", 0, 17},
    {"9", 0, 17},
    {":", -2, 5},
    {";", -2, 3},
    {"<", -2, 6},
    {"", 0, 0},
};
/* .rodata 0x1AE8 */
static const FontKernEntry s_font_kern_41[] = {
    {"0", 0, 26},
    {"1", 0, 26},
    {"2", 0, 26},
    {"3", 0, 26},
    {"4", 0, 26},
    {"5", 0, 26},
    {"6", 0, 26},
    {"7", 0, 26},
    {"8", 0, 26},
    {"9", 0, 26},
    {":", -3, 12},
    {";", -3, 8},
    {"<", -3, 10},
    {"", 0, 0},
};
/* .rodata 0x1B58 */
static const FontKernEntry s_font_kern_7[] = {
    {" ", 0, 12},
    {"!", 0, 2},
    {" ", 0, 12},
    {" ", 0, 12},
    {" ", 0, 12},
    {" ", 0, 12},
    {"&", 0, 10},
    {"'", 0, 2},
    {"(", 0, 4},
    {")", 0, 4},
    {" ", 0, 12},
    {" ", 0, 12},
    {",", 0, 2},
    {"-", 0, 6},
    {".", 0, 2},
    {"/", 0, 6},
    {"0", 0, 8},
    {"1", 0, 6},
    {"2", 0, 8},
    {"3", 0, 8},
    {"4", 0, 8},
    {"5", 0, 8},
    {"6", 0, 8},
    {"7", 0, 8},
    {"8", 0, 8},
    {"9", 0, 8},
    {":", 0, 2},
    {";", 0, 2},
    {"[", 0, 4},
    {"]", 0, 4},
    {"_", 0, 6},
    {"?", 0, 6},
    {" ", 0, 12},
    {"A", 0, 10},
    {"B", 0, 8},
    {"C", 0, 8},
    {"D", 0, 8},
    {"E", 0, 6},
    {"F", 0, 6},
    {"G", 0, 8},
    {"H", 0, 8},
    {"I", 0, 6},
    {"J", 0, 6},
    {"K", 0, 8},
    {"L", 0, 6},
    {"M", 0, 8},
    {"N", 0, 8},
    {"O", 0, 8},
    {"P", 0, 8},
    {"Q", 0, 8},
    {"R", 0, 8},
    {"S", 0, 8},
    {"T", 0, 8},
    {"U", 0, 8},
    {"V", 0, 10},
    {"W", 0, 10},
    {"X", 0, 8},
    {"Y", 0, 8},
    {"Z", 0, 8},
    {" ", 0, 12},
    {" ", 0, 12},
    {" ", 0, 12},
    {" ", 0, 12},
    {" ", 0, 12},
    {" ", 0, 12},
    {"a", 0, 8},
    {"b", 0, 8},
    {"c", 0, 8},
    {"d", 0, 8},
    {"e", 0, 8},
    {"f", 0, 6},
    {"g", 0, 8},
    {"h", 0, 6},
    {"i", 0, 2},
    {"j", 0, 4},
    {"k", 0, 8},
    {"l", 0, 6},
    {"m", 0, 10},
    {"n", 0, 8},
    {"o", 0, 8},
    {"p", 0, 8},
    {"q", 0, 8},
    {"r", 0, 6},
    {"s", 0, 6},
    {"t", 0, 6},
    {"u", 0, 6},
    {"v", 0, 8},
    {"w", 0, 8},
    {"x", 0, 8},
    {"y", 0, 8},
    {"z", 0, 6},
    {"", 0, 0},
};
/* .rodata 0x1E38 */
static const FontKernEntry s_font_kern_8[] = {
    {" ", 0, 12},
    {"!", 10, 4},
    {" ", 0, 24},
    {" ", 0, 24},
    {" ", 0, 24},
    {" ", 0, 24},
    {"&", 4, 16},
    {"'", 0, 6},
    {"(", 8, 8},
    {")", 8, 8},
    {" ", 0, 24},
    {" ", 0, 24},
    {",", 9, 6},
    {"-", 5, 14},
    {".", 10, 4},
    {"/", 5, 14},
    {"0", 4, 16},
    {"1", 7, 10},
    {"2", 3, 18},
    {"3", 4, 16},
    {"4", 3, 18},
    {"5", 4, 16},
    {"6", 4, 16},
    {"7", 4, 16},
    {"8", 4, 16},
    {"9", 4, 16},
    {" ", 10, 4},
    {" ", 10, 4},
    {" ", 9, 6},
    {" ", 9, 6},
    {" ", 5, 14},
    {" ", 4, 16},
    {" ", 4, 16},
    {"A", 1, 22},
    {"B", 2, 20},
    {"C", 3, 18},
    {"D", 2, 20},
    {"E", 3, 18},
    {"F", 3, 18},
    {"G", 2, 20},
    {"H", 1, 22},
    {"I", 7, 10},
    {"J", 2, 20},
    {"K", 1, 22},
    {"L", 3, 18},
    {"M", 1, 22},
    {"N", 1, 22},
    {"O", 3, 18},
    {"P", 2, 20},
    {"Q", 2, 20},
    {"R", 1, 22},
    {"S", 4, 16},
    {"T", 3, 18},
    {"U", 1, 22},
    {"V", 1, 22},
    {"W", 1, 22},
    {"X", 1, 22},
    {"Y", 1, 22},
    {"Z", 3, 18},
    {" ", 3, 18},
    {" ", 0, 24},
    {" ", 0, 24},
    {" ", 0, 24},
    {" ", 0, 24},
    {" ", 0, 24},
    {"a", 3, 18},
    {"b", 3, 18},
    {"c", 5, 14},
    {"d", 3, 18},
    {"e", 5, 14},
    {"f", 5, 14},
    {"g", 4, 16},
    {"h", 2, 20},
    {"i", 8, 8},
    {"j", 7, 10},
    {"k", 3, 18},
    {"l", 8, 8},
    {"m", 1, 22},
    {"n", 2, 20},
    {"o", 4, 16},
    {"p", 3, 18},
    {"q", 3, 18},
    {"r", 4, 16},
    {"s", 6, 14},
    {"t", 6, 12},
    {"u", 2, 20},
    {"v", 3, 18},
    {"w", 1, 22},
    {"x", 2, 20},
    {"y", 2, 20},
    {"z", 5, 14},
    {"", 0, 0},
};
/* .rodata 0x2118 */
static const FontKernEntry s_font_kern_5[] = {
    {" ", 0, 18},
    {"!", 6, 6},
    {" ", 0, 18},
    {" ", 0, 18},
    {" ", 0, 18},
    {" ", 0, 18},
    {"&", 1, 15},
    {"'", 6, 6},
    {"(", 6, 6},
    {")", 6, 6},
    {" ", 0, 18},
    {"+", 3, 12},
    {",", 0, 18},
    {"-", 3, 12},
    {".", 0, 14},
    {"/", 5, 8},
    {"0", 1, 16},
    {"1", 6, 6},
    {"2", 1, 16},
    {"3", 1, 16},
    {"4", 1, 16},
    {"5", 1, 16},
    {"6", 1, 16},
    {"7", 1, 16},
    {"8", 1, 16},
    {"9", 1, 16},
    {":", 6, 6},
    {";", 6, 6},
    {"[", 6, 6},
    {"]", 6, 6},
    {"_", 2, 14},
    {"?", 1, 16},
    {" ", 0, 18},
    {"A", 1, 16},
    {"B", 1, 16},
    {"C", 1, 16},
    {"D", 1, 16},
    {"E", 1, 16},
    {"F", 1, 16},
    {"G", 1, 16},
    {"H", 1, 16},
    {"I", 6, 6},
    {"J", 1, 16},
    {"K", 1, 16},
    {"L", 1, 16},
    {"M", 1, 16},
    {"N", 1, 16},
    {"O", 1, 16},
    {"P", 1, 16},
    {"Q", 1, 16},
    {"R", 1, 16},
    {"S", 1, 16},
    {"T", 1, 16},
    {"U", 1, 16},
    {"V", 1, 16},
    {"W", 1, 16},
    {"X", 1, 16},
    {"Y", 1, 16},
    {"Z", 1, 16},
    {" ", 0, 18},
    {" ", 0, 18},
    {" ", 0, 18},
    {" ", 0, 18},
    {" ", 0, 18},
    {" ", 0, 18},
    {"a", 0, 18},
    {"b", 0, 18},
    {"c", 4, 10},
    {"d", 0, 18},
    {"e", 0, 18},
    {"f", 0, 18},
    {"g", 0, 18},
    {"h", 0, 18},
    {"i", 6, 6},
    {"j", 0, 18},
    {"k", 0, 18},
    {"l", 0, 18},
    {"m", 0, 18},
    {"n", 4, 10},
    {"o", 0, 18},
    {"p", 0, 18},
    {"q", 0, 18},
    {"r", 0, 18},
    {"s", 0, 18},
    {"", 0, 0},
};
/* .rodata 0x23C0 */
static const FontKernEntry s_font_kern_6[] = {
    {" ", 0, 18},
    {"!", 7, 4},
    {"\"", 4, 10},
    {" ", 0, 18},
    {" ", 0, 18},
    {" ", 0, 18},
    {"&", 1, 15},
    {"'", 6, 8},
    {"(", 6, 6},
    {")", 6, 6},
    {" ", 0, 18},
    {"+", 3, 12},
    {",", 0, 18},
    {"-", 3, 12},
    {".", 0, 14},
    {"/", 5, 8},
    {"0", 1, 16},
    {"1", 1, 16},
    {"2", 1, 16},
    {"3", 1, 16},
    {"4", 1, 16},
    {"5", 1, 16},
    {"6", 1, 16},
    {"7", 1, 16},
    {"8", 1, 16},
    {"9", 1, 16},
    {":", 7, 4},
    {";", 7, 4},
    {"[", 6, 6},
    {"]", 6, 6},
    {"_", 2, 14},
    {"?", 1, 16},
    {" ", 0, 18},
    {"A", 1, 16},
    {"B", 1, 16},
    {"C", 1, 16},
    {"D", 1, 16},
    {"E", 1, 16},
    {"F", 1, 16},
    {"G", 1, 16},
    {"H", 1, 16},
    {"I", 6, 6},
    {"J", 1, 16},
    {"K", 1, 16},
    {"L", 1, 16},
    {"M", 1, 16},
    {"N", 1, 16},
    {"O", 1, 16},
    {"P", 1, 16},
    {"Q", 1, 16},
    {"R", 1, 16},
    {"S", 1, 16},
    {"T", 1, 16},
    {"U", 1, 16},
    {"V", 1, 16},
    {"W", 1, 16},
    {"X", 1, 16},
    {"Y", 1, 16},
    {"Z", 1, 16},
    {" ", 0, 18},
    {" ", 0, 18},
    {" ", 0, 18},
    {" ", 0, 18},
    {" ", 0, 18},
    {" ", 0, 18},
    {"a", 0, 18},
    {"b", 0, 18},
    {"c", 4, 10},
    {"d", 0, 18},
    {"e", 0, 18},
    {"f", 0, 18},
    {"g", 0, 18},
    {"h", 0, 18},
    {"i", 7, 4},
    {"j", 0, 18},
    {"k", 0, 18},
    {"l", 0, 18},
    {"m", 0, 18},
    {"n", 4, 10},
    {"o", 0, 18},
    {"p", 0, 18},
    {"q", 0, 18},
    {"r", 0, 18},
    {"s", 0, 18},
    {"", 0, 0},
};
/* clang-format on */

/* g_font_sprite_default (.rodata 0x26F8): z 0.1, scale 1, the whole texture, opaque white, flags 5. */
const FontSprite g_font_sprite_default = {
    0,                      /* id */
    0.0f, 0.0f, 0.1f,       /* x, y, z */
    1.0f, 1.0f,             /* scale */
    0.0f, 0.0f, 1.0f, 1.0f, /* u0, v0, u1, v1 */
    0, 0,                   /* rot_z, rot_y */
    1.0f,                   /* alpha */
    5,                      /* flags */
    0.0f,                   /* wide_center_x */
    {0xFF, 0xFF, 0xFF, 0xFF},
    {0x00, 0x00, 0x00, 0x00},
    0, 0, 0, NULL, NULL, NULL, 0.0f,
};

/* Scale of the screen offset of a SPRITE_FLAG_PERSPECTIVE sprite per unit of distance (tan(30 deg) /
 * 240, .rodata 0x2790; the projection itself has a 55 degree field of view). */
#define SPRITE_PERSPECTIVE_SCALE 0.002405626

/* ---- font.c .data ---- */

/* s_ascii_font_codes (.data 0x1A3B8): the Shift-JIS code of each glyph of the ARAM font asc_24x24, in
 * the order of the glyph images in ./font/fnt_asc_24x24.bin, 0-terminated. */
static const u16 s_ascii_font_codes[FONT_GLYPH_NUM + 1] = {
    0x8140, 0x8141, 0x8142, 0x8143, 0x8144, 0x8145, 0x8146, 0x8147, 0x8148, 0x8149, 0x814A, 0x814B,
    0x814C, 0x814D, 0x814F, 0x8151, 0x8158, 0x815B, 0x815E, 0x815F, 0x8160, 0x8162, 0x8163, 0x8165,
    0x8166, 0x8167, 0x8168, 0x8169, 0x816A, 0x816D, 0x816E, 0x816F, 0x8170, 0x8171, 0x8172, 0x8175,
    0x8176, 0x8177, 0x8178, 0x817B, 0x817C, 0x817E, 0x8181, 0x8183, 0x8184, 0x818F, 0x8190, 0x8193,
    0x8194, 0x8195, 0x8196, 0x8197, 0x819A, 0x81A0, 0x81A3, 0x81E7, 0x81E8, 0x81F4, 0x824F, 0x8250,
    0x8251, 0x8252, 0x8253, 0x8254, 0x8255, 0x8256, 0x8257, 0x8258, 0x8260, 0x8261, 0x8262, 0x8263,
    0x8264, 0x8265, 0x8266, 0x8267, 0x8268, 0x8269, 0x826A, 0x826B, 0x826C, 0x826D, 0x826E, 0x826F,
    0x8270, 0x8271, 0x8272, 0x8273, 0x8274, 0x8275, 0x8276, 0x8277, 0x8278, 0x8279, 0x8281, 0x8282,
    0x8283, 0x8284, 0x8285, 0x8286, 0x8287, 0x8288, 0x8289, 0x828A, 0x828B, 0x828C, 0x828D, 0x828E,
    0x828F, 0x8290, 0x8291, 0x8292, 0x8293, 0x8294, 0x8295, 0x8296, 0x8297, 0x8298, 0x8299, 0x829A,
    0x829F, 0x82A0, 0x82A1, 0x82A2, 0x82A3, 0x82A4, 0x82A5, 0x82A6, 0x82A7, 0x82A8, 0x82A9, 0x82AA,
    0x82AB, 0x82AC, 0x82AD, 0x82AE, 0x82AF, 0x82B0, 0x82B1, 0x82B2, 0x82B3, 0x82B4, 0x82B5, 0x82B6,
    0x82B7, 0x82B8, 0x82B9, 0x82BA, 0x82BB, 0x82BC, 0x82BD, 0x82BE, 0x82BF, 0x82C0, 0x82C1, 0x82C2,
    0x82C3, 0x82C4, 0x82C5, 0x82C6, 0x82C7, 0x82C8, 0x82C9, 0x82CA, 0x82CB, 0x82CC, 0x82CD, 0x82CE,
    0x82CF, 0x82D0, 0x82D1, 0x82D2, 0x82D3, 0x82D4, 0x82D5, 0x82D6, 0x82D7, 0x82D8, 0x82D9, 0x82DA,
    0x82DB, 0x82DC, 0x82DD, 0x82DE, 0x82DF, 0x82E0, 0x82E1, 0x82E2, 0x82E3, 0x82E4, 0x82E5, 0x82E6,
    0x82E7, 0x82E8, 0x82E9, 0x82EA, 0x82EB, 0x82EC, 0x82ED, 0x82EE, 0x82EF, 0x82F0, 0x82F1, 0x8340,
    0x8341, 0x8342, 0x8343, 0x8344, 0x8345, 0x8346, 0x8347, 0x8348, 0x8349, 0x834A, 0x834B, 0x834C,
    0x834D, 0x834E, 0x834F, 0x8350, 0x8351, 0x8352, 0x8353, 0x8354, 0x8355, 0x8356, 0x8357, 0x8358,
    0x8359, 0x835A, 0x835B, 0x835C, 0x835D, 0x835E, 0x835F, 0x8360, 0x8361, 0x8362, 0x8363, 0x8364,
    0x8365, 0x8366, 0x8367, 0x8368, 0x8369, 0x836A, 0x836B, 0x836C, 0x836D, 0x836E, 0x836F, 0x8370,
    0x8371, 0x8372, 0x8373, 0x8374, 0x8375, 0x8376, 0x8377, 0x8378, 0x8379, 0x837A, 0x837B, 0x837C,
    0x837D, 0x837E, 0x8380, 0x8381, 0x8382, 0x8383, 0x8384, 0x8385, 0x8386, 0x8387, 0x8388, 0x8389,
    0x838A, 0x838B, 0x838C, 0x838D, 0x838E, 0x838F, 0x8390, 0x8391, 0x8392, 0x8393, 0x8394, 0x8395,
    0x8396, 0x839F, 0x83A0, 0x83A1, 0x83A4, 0x83A6, 0x83AD, 0x83AF, 0x83B0, 0x83B2, 0x83B4, 0x83B5,
    0x83BF, 0x83D0, 0x88A4, 0x88AB, 0x88AC, 0x88B3, 0x88B5, 0x88B6, 0x88C0, 0x88C3, 0x88C8, 0x88CA,
    0x88CB, 0x88CC, 0x88CD, 0x88CF, 0x88D3, 0x88D5, 0x88D9, 0x88DA, 0x88DB, 0x88E1, 0x88E3, 0x88E6,
    0x88E7, 0x88EA, 0x88F3, 0x88F5, 0x88F6, 0x88F8, 0x88F9, 0x8940, 0x8941, 0x8945, 0x8946, 0x894A,
    0x895C, 0x895E, 0x8963, 0x8965, 0x8966, 0x8968, 0x8969, 0x8970, 0x897A, 0x897E, 0x8980, 0x8983,
    0x8984, 0x8985, 0x8987, 0x8989, 0x898A, 0x898E, 0x898F, 0x8993, 0x899C, 0x899E, 0x899F, 0x89A1,
    0x89A3, 0x89A4, 0x89AD, 0x89AE, 0x89AF, 0x89B1, 0x89B4, 0x89B7, 0x89B8, 0x89B9, 0x89BA, 0x89BB,
    0x89BC, 0x89BD, 0x89BF, 0x89C1, 0x89C2, 0x89C5, 0x89C6, 0x89C8, 0x89C9, 0x89CA, 0x89CC, 0x89CD,
    0x89D2, 0x89D4, 0x89D7, 0x89D8, 0x89DC, 0x89DD, 0x89DF, 0x89E4, 0x89E5, 0x89E6, 0x89EE, 0x89EF,
    0x89F0, 0x89F1, 0x89F3, 0x89F5, 0x89F6, 0x89F7, 0x89F9, 0x89FC, 0x8A42, 0x8A43, 0x8A44, 0x8A45,
    0x8A4A, 0x8A4D, 0x8A4F, 0x8A51, 0x8A58, 0x8A65, 0x8A67, 0x8A69, 0x8A6C, 0x8A6D, 0x8A6F, 0x8A70,
    0x8A77, 0x8A79, 0x8A7A, 0x8A7C, 0x8A84, 0x8A87, 0x8A88, 0x8AA3, 0x8AA8, 0x8AA9, 0x8AAA, 0x8AAC,
    0x8AAE, 0x8AAF, 0x8AB1, 0x8AB4, 0x8AB5, 0x8AB7, 0x8ABB, 0x8ABD, 0x8AC2, 0x8AC7, 0x8AC8, 0x8ACD,
    0x8ACF, 0x8AD3, 0x8AD4, 0x8AD6, 0x8AD7, 0x8AD9, 0x8ADB, 0x8ADC, 0x8AE2, 0x8AE6, 0x8AE7, 0x8AE8,
    0x8AE9, 0x8AEB, 0x8AEC, 0x8AED, 0x8AEE, 0x8AEF, 0x8AF0, 0x8AF1, 0x8AF3, 0x8AF6, 0x8AFA, 0x8AFC,
    0x8B40, 0x8B41, 0x8B43, 0x8B49, 0x8B4B, 0x8B4C, 0x8B4D, 0x8B4E, 0x8B51, 0x8B53, 0x8B56, 0x8B5A,
    0x8B5E, 0x8B60, 0x8B63, 0x8B6C, 0x8B71, 0x8B74, 0x8B78, 0x8B79, 0x8B7B, 0x8B7D, 0x8B7E, 0x8B81,
    0x8B85, 0x8B86, 0x8B89, 0x8B8B, 0x8B8C, 0x8B8E, 0x8B90, 0x8B91, 0x8B93, 0x8B96, 0x8B97, 0x8B9F,
    0x8BA3, 0x8BA4, 0x8BA5, 0x8BA6, 0x8BAD, 0x8BAF, 0x8BB0, 0x8BB3, 0x8BB5, 0x8BB6, 0x8BB9, 0x8BBB,
    0x8BBD, 0x8BBE, 0x8BBF, 0x8BC1, 0x8BC3, 0x8BC6, 0x8BC7, 0x8BC8, 0x8BC9, 0x8BCF, 0x8BD8, 0x8BD9,
    0x8BDE, 0x8BDF, 0x8BE0, 0x8BE2, 0x8BE3, 0x8BE5, 0x8BE6, 0x8BEA, 0x8BEC, 0x8BEF, 0x8BF0, 0x8BF2,
    0x8BF3, 0x8BF4, 0x8BF6, 0x8BFC, 0x8C4A, 0x8C4D, 0x8C4E, 0x8C50, 0x8C51, 0x8C52, 0x8C57, 0x8C59,
    0x8C5A, 0x8C5E, 0x8C5F, 0x8C60, 0x8C62, 0x8C68, 0x8C69, 0x8C6E, 0x8C6F, 0x8C70, 0x8C76, 0x8C78,
    0x8C79, 0x8C7C, 0x8C7D, 0x8C82, 0x8C83, 0x8C86, 0x8C87, 0x8C88, 0x8C8B, 0x8C8C, 0x8C8D, 0x8C8F,
    0x8C92, 0x8C95, 0x8C96, 0x8C99, 0x8C9A, 0x8CA0, 0x8CA4, 0x8CA8, 0x8CA9, 0x8CAB, 0x8CAD, 0x8CAF,
    0x8CB0, 0x8CB1, 0x8CB3, 0x8CB4, 0x8CB5, 0x8CB6, 0x8CB8, 0x8CB9, 0x8CBB, 0x8CBE, 0x8CC0, 0x8CC2,
    0x8CC3, 0x8CC4, 0x8CC5, 0x8CC7, 0x8CC8, 0x8CCB, 0x8CCC, 0x8CD6, 0x8CD9, 0x8CDD, 0x8CE2, 0x8CE3,
    0x8CE5, 0x8CEB, 0x8CF0, 0x8CF3, 0x8CF5, 0x8CF6, 0x8CF7, 0x8CF8, 0x8CFB, 0x8CFC, 0x8D44, 0x8D48,
    0x8D49, 0x8D4B, 0x8D4C, 0x8D4E, 0x8D52, 0x8D55, 0x8D58, 0x8D5A, 0x8D5C, 0x8D62, 0x8D6C, 0x8D72,
    0x8D73, 0x8D75, 0x8D77, 0x8D7E, 0x8D80, 0x8D82, 0x8D86, 0x8D87, 0x8D8B, 0x8D8F, 0x8D90, 0x8D91,
    0x8D93, 0x8D95, 0x8D96, 0x8D9C, 0x8D9E, 0x8DA0, 0x8DA1, 0x8DA2, 0x8DA5, 0x8DA6, 0x8DAA, 0x8DB0,
    0x8DB6, 0x8DB7, 0x8DB8, 0x8DC3, 0x8DC4, 0x8DC5, 0x8DC8, 0x8DCB, 0x8DCE, 0x8DCF, 0x8DD0, 0x8DD3,
    0x8DD5, 0x8DD7, 0x8DDA, 0x8DDB, 0x8DDD, 0x8DDE, 0x8DDF, 0x8DE0, 0x8DEC, 0x8DED, 0x8E40, 0x8E42,
    0x8E45, 0x8E4F, 0x8E51, 0x8E52, 0x8E59, 0x8E5A, 0x8E5D, 0x8E5E, 0x8E63, 0x8E64, 0x8E67, 0x8E68,
    0x8E69, 0x8E6A, 0x8E6C, 0x8E6D, 0x8E6E, 0x8E70, 0x8E71, 0x8E74, 0x8E75, 0x8E76, 0x8E77, 0x8E78,
    0x8E7B, 0x8E7E, 0x8E80, 0x8E84, 0x8E8A, 0x8E8B, 0x8E8E, 0x8E91, 0x8E95, 0x8E96, 0x8E97, 0x8E99,
    0x8E9A, 0x8E9D, 0x8E9E, 0x8E9F, 0x8EA1, 0x8EA6, 0x8EA9, 0x8EAB, 0x8EAE, 0x8EAF, 0x8EB8, 0x8EBA,
    0x8EBF, 0x8EC0, 0x8ECA, 0x8ECB, 0x8ECC, 0x8ECD, 0x8ED0, 0x8ED2, 0x8ED3, 0x8ED4, 0x8ED7, 0x8EDF,
    0x8EE1, 0x8EE3, 0x8EE5, 0x8EE6, 0x8EE7, 0x8EE8, 0x8EEA, 0x8EEB, 0x8EED, 0x8EEF, 0x8EF1, 0x8EF3,
    0x8EF5, 0x8EF6, 0x8EFB, 0x8EFC, 0x8F43, 0x8F45, 0x8F47, 0x8F49, 0x8F4B, 0x8F50, 0x8F51, 0x8F57,
    0x8F5A, 0x8F5B, 0x8F5C, 0x8F5D, 0x8F5F, 0x8F61, 0x8F62, 0x8F63, 0x8F64, 0x8F68, 0x8F6A, 0x8F6B,
    0x8F6E, 0x8F6F, 0x8F70, 0x8F74, 0x8F75, 0x8F80, 0x8F84, 0x8F87, 0x8F88, 0x8F89, 0x8F8A, 0x8F8F,
    0x8F91, 0x8F94, 0x8F95, 0x8F97, 0x8F98, 0x8F9C, 0x8F9D, 0x8F9E, 0x8F9F, 0x8FA4, 0x8FA7, 0x8FAA,
    0x8FAB, 0x8FAC, 0x8FAD, 0x8FB2, 0x8FB3, 0x8FB8, 0x8FBB, 0x8FC1, 0x8FC4, 0x8FC6, 0x8FC8, 0x8FCC,
    0x8FCD, 0x8FCE, 0x8FD0, 0x8FD5, 0x8FD8, 0x8FDA, 0x8FDC, 0x8FE1, 0x8FE3, 0x8FE4, 0x8FE6, 0x8FE8,
    0x8FEA, 0x8FED, 0x8FEE, 0x8FF3, 0x8FFC, 0x9041, 0x9044, 0x9045, 0x9046, 0x9047, 0x9048, 0x904A,
    0x904B, 0x904D, 0x9053, 0x9054, 0x9055, 0x9056, 0x905B, 0x905E, 0x905F, 0x9065, 0x9067, 0x9069,
    0x906C, 0x906E, 0x9073, 0x907D, 0x9084, 0x9085, 0x9087, 0x9088, 0x908B, 0x908C, 0x9094, 0x909D,
    0x90A2, 0x90A3, 0x90A6, 0x90A7, 0x90A8, 0x90AA, 0x90AB, 0x90AC, 0x90AD, 0x90AE, 0x90AF, 0x90B3,
    0x90B6, 0x90B7, 0x90B8, 0x90BA, 0x90BB, 0x90C0, 0x90C2, 0x90C3, 0x90C8, 0x90C9, 0x90CC, 0x90CD,
    0x90CE, 0x90CF, 0x90D1, 0x90D4, 0x90D5, 0x90D8, 0x90DA, 0x90DC, 0x90DD, 0x90E0, 0x90E1, 0x90E2,
    0x90E6, 0x90E7, 0x90E8, 0x90E9, 0x90EA, 0x90ED, 0x90F2, 0x90F3, 0x90F4, 0x90F5, 0x90F9, 0x90FC,
    0x9144, 0x9149, 0x914F, 0x9150, 0x9152, 0x9153, 0x915E, 0x915F, 0x9161, 0x9163, 0x9166, 0x9167,
    0x9168, 0x916E, 0x9172, 0x9177, 0x917A, 0x917B, 0x917D, 0x9180, 0x9181, 0x9188, 0x918A, 0x918D,
    0x9190, 0x9193, 0x9195, 0x9196, 0x9197, 0x9198, 0x919C, 0x919D, 0x91A0, 0x91A2, 0x91A4, 0x91A5,
    0x91A6, 0x91A7, 0x91A9, 0x91AA, 0x91AB, 0x91AC, 0x91AE, 0x91AF, 0x91B0, 0x91B1, 0x91B6, 0x91B8,
    0x91B9, 0x91BC, 0x91BD, 0x91C5, 0x91CA, 0x91CC, 0x91CE, 0x91D2, 0x91D4, 0x91D6, 0x91D8, 0x91DC,
    0x91DD, 0x91DE, 0x91DF, 0x91E0, 0x91E3, 0x91E4, 0x91E5, 0x91E6, 0x91E8, 0x91EC, 0x91F0, 0x91F5,
    0x9240, 0x9242, 0x9244, 0x9245, 0x924E, 0x9250, 0x9253, 0x9254, 0x9255, 0x9261, 0x9262, 0x9263,
    0x9265, 0x9266, 0x9269, 0x926A, 0x926B, 0x926D, 0x926E, 0x9270, 0x9275, 0x9276, 0x927A, 0x9281,
    0x9285, 0x9286, 0x9287, 0x9288, 0x9289, 0x928D, 0x9298, 0x9299, 0x92A1, 0x92A3, 0x92A6, 0x92A7,
    0x92AD, 0x92AE, 0x92B2, 0x92B4, 0x92B7, 0x92B8, 0x92BC, 0x92C0, 0x92C7, 0x92C9, 0x92CA, 0x92CD,
    0x92D7, 0x92E1, 0x92E8, 0x92E9, 0x92EA, 0x92ED, 0x92EF, 0x92F6, 0x9340, 0x9347, 0x9349, 0x934B,
    0x9353, 0x9354, 0x9356, 0x9357, 0x9358, 0x9359, 0x935C, 0x935D, 0x935F, 0x9360, 0x9364, 0x936E,
    0x936F, 0x9371, 0x9372, 0x9373, 0x9377, 0x9378, 0x937A, 0x937C, 0x9380, 0x9381, 0x938B, 0x9390,
    0x9396, 0x9399, 0x939A, 0x939D, 0x939E, 0x93A5, 0x93A6, 0x93AA, 0x93AC, 0x93AD, 0x93AE, 0x93AF,
    0x93B0, 0x93B7, 0x93B9, 0x93BA, 0x93BE, 0x93BF, 0x93C1, 0x93C6, 0x93C7, 0x93CB, 0x93CD, 0x93DD,
    0x93DF, 0x93E0, 0x93E4, 0x93EE, 0x93EF, 0x93F1, 0x93F7, 0x93FA, 0x93FC, 0x9440, 0x9443, 0x9445,
    0x9446, 0x944D, 0x944E, 0x944F, 0x9452, 0x9459, 0x945C, 0x945D, 0x9465, 0x9468, 0x946A, 0x9470,
    0x9472, 0x9473, 0x9474, 0x9477, 0x9479, 0x947A, 0x947B, 0x947C, 0x9483, 0x9484, 0x948E, 0x9492,
    0x9497, 0x949A, 0x94A0, 0x94AD, 0x94AF, 0x94B1, 0x94B2, 0x94B4, 0x94BA, 0x94BB, 0x94BC, 0x94BD,
    0x94C4, 0x94C5, 0x94C6, 0x94CC, 0x94D4, 0x94DA, 0x94DB, 0x94DE, 0x94DF, 0x94E2, 0x94E3, 0x94E4,
    0x94E5, 0x94E6, 0x94E9, 0x94ED, 0x94EF, 0x94F0, 0x94F1, 0x94F2, 0x94F5, 0x94F6, 0x94FC, 0x9543,
    0x954B, 0x9550, 0x9557, 0x9559, 0x955C, 0x955D, 0x9561, 0x9562, 0x9569, 0x956E, 0x9571, 0x9573,
    0x9574, 0x9576, 0x9577, 0x9578, 0x957A, 0x957B, 0x957C, 0x9581, 0x9582, 0x9583, 0x9584, 0x9589,
    0x958B, 0x9590, 0x9591, 0x9594, 0x9595, 0x9597, 0x959C, 0x959D, 0x959E, 0x95A0, 0x95A1, 0x95A5,
    0x95A8, 0x95AA, 0x95B1, 0x95B6, 0x95B7, 0x95BA, 0x95BD, 0x95BF, 0x95C0, 0x95C2, 0x95C7, 0x95CA,
    0x95CF, 0x95D0, 0x95D4, 0x95D9, 0x95DB, 0x95DF, 0x95E0, 0x95E2, 0x95E5, 0x95E6, 0x95EF, 0x95F1,
    0x95F3, 0x95F6, 0x95F8, 0x95F9, 0x95FA, 0x95FB, 0x9640, 0x964A, 0x964B, 0x964D, 0x964F, 0x9652,
    0x9653, 0x9656, 0x9657, 0x9659, 0x965C, 0x965D, 0x965F, 0x9660, 0x9666, 0x9668, 0x966C, 0x966E,
    0x9676, 0x967A, 0x967B, 0x9681, 0x9682, 0x9683, 0x9684, 0x9687, 0x9688, 0x9695, 0x9696, 0x969C,
    0x969D, 0x969E, 0x969F, 0x96A1, 0x96A2, 0x96A3, 0x96A7, 0x96AD, 0x96AF, 0x96B0, 0x96B1, 0x96B2,
    0x96B3, 0x96B6, 0x96BC, 0x96BD, 0x96BE, 0x96C5, 0x96CA, 0x96CD, 0x96D2, 0x96D7, 0x96D8, 0x96D9,
    0x96DA, 0x96DF, 0x96E2, 0x96E5, 0x96E9, 0x96EC, 0x96F0, 0x96F1, 0x96F3, 0x96F4, 0x96FC, 0x9741,
    0x9744, 0x9745, 0x9746, 0x974C, 0x9752, 0x9754, 0x9756, 0x9759, 0x975C, 0x975D, 0x975E, 0x975F,
    0x9761, 0x9763, 0x9765, 0x976C, 0x9770, 0x9774, 0x9776, 0x9778, 0x977A, 0x977B, 0x977D, 0x977E,
    0x9781, 0x9783, 0x9788, 0x978A, 0x978B, 0x978D, 0x978E, 0x9791, 0x9797, 0x9798, 0x979D, 0x97A0,
    0x97A3, 0x97A5, 0x97A6, 0x97A7, 0x97AC, 0x97AF, 0x97B3, 0x97B7, 0x97B9, 0x97BC, 0x97BF, 0x97C3,
    0x97C7, 0x97CA, 0x97CC, 0x97CD, 0x97CE, 0x97D6, 0x97DC, 0x97DE, 0x97DF, 0x97E1, 0x97E2, 0x97E7,
    0x97ED, 0x97EE, 0x97F0, 0x97F1, 0x97F3, 0x97F6, 0x97FB, 0x9841, 0x9843, 0x9849, 0x984A, 0x9851,
    0x9854, 0x9856, 0x9859, 0x985E, 0x985F, 0x9861, 0x9862, 0x9863, 0x9865, 0x9866, 0x9872, 0x9C66,
    0x9C72, 0x9D7C, 0xE0A3, 0xE0F8, 0xE3A9, 0xE690, 0xE8A6, 0x0000,
};

/* The (empty) code list of the fonts that are a single bitmap (.data 0x1AE90). */
static const u16 s_font_no_codes[2] = {0, 0};
static const char s_font_name_null[] = "NULL";
static const char s_font_name_asc_24x24[] = "asc_24x24";

/* s_font_no_slots / s_ascii_font_slots (.bss 0x4BB9C / 0x4BBA0): FontInfo.slots of the bitmap fonts
 * (unused) and of asc_24x24. */
static s16 s_font_no_slots[2];
static s16 s_ascii_font_slots[FONT_GLYPH_NUM + 1];

/* g_font_table (.data 0x1AEA8): bitmap id, cell size, unused_06/07, first and last character, columns,
 * rows, unused_12, cell size in texture coordinates, texel size, name, glyph size, unused_2A, codes, slots,
 * scale. */
/* clang-format off */
FontInfo g_font_table[FONT_NUM] = {
    /*  0 */ {BITMAP_ID(0x2, 1), 28, 24, 0, 0, 0x30, 0x3A, 11, 1, {0, 0}, 0.09090909f, 1.0f, 0.0032467532f, 0.041666668f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /*  1 */ {BITMAP_ID(0x2, 5), 28, 24, 0, 0, 0x30, 0x39, 5, 2, {0, 0}, 0.2f, 0.5f, 0.007142857f, 0.020833334f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /*  2 */ {BITMAP_ID(0x0, 15), 8, 16, 0, 0, 0x20, 0x7A, 16, 6, {0, 0}, 0.0625f, 0.125f, 0.0078125f, 0.0078125f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /*  3 */ {BITMAP_ID(0x0, 14), 12, 12, 0, 0, 0x0, 0x7F, 16, 8, {0, 0}, 0.0625f, 0.125f, 0.0052083335f, 0.010416667f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /*  4 */ {BITMAP_ID(0x0, 7), 12, 14, 0, 0, 0x41, 0x5A, 8, 4, {0, 0}, 0.125f, 0.25f, 0.010416667f, 0.017857144f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /*  5 */ {BITMAP_ID(0x0, 8), 18, 18, 0, 0, 0x20, 0x73, 12, 7, {0, 0}, 0.083333336f, 0.140625f, 0.0046296297f, 0.0078125f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /*  6 */ {BITMAP_ID(0x0, 8), 18, 18, 0, 0, 0x20, 0x73, 12, 7, {0, 0}, 0.083333336f, 0.140625f, 0.0046296297f, 0.0078125f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /*  7 */ {BITMAP_ID(0x0, 3), 12, 16, 0, 0, 0x20, 0x7A, 12, 8, {0, 0}, 0.083333336f, 0.125f, 0.0069444445f, 0.0078125f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /*  8 */ {BITMAP_ID(0x0, 4), 24, 24, 0, 0, 0x20, 0x7A, 12, 8, {0, 0}, 0.083333336f, 0.125f, 0.0034722222f, 0.0052083335f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /*  9 */ {BITMAP_ID(0x89, 14), 8, 10, 0, 0, 0x41, 0x5A, 8, 4, {0, 0}, 0.125f, 0.25f, 0.015625f, 0.025f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 10 */ {BITMAP_ID(0x94, 78), 24, 32, 0, 0, 0x30, 0x3D, 5, 3, {0, 0}, 0.2f, 0.33333334f, 0.008333334f, 0.010416667f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 11 */ {BITMAP_ID(0x94, 82), 24, 24, 0, 0, 0x31, 0x36, 3, 2, {0, 0}, 0.33333334f, 0.5f, 0.013888889f, 0.020833334f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 12 */ {BITMAP_ID(0x94, 39), 44, 56, 0, 0, 0x30, 0x39, 5, 2, {0, 0}, 0.2f, 0.5f, 0.0045454544f, 0.008928572f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 13 */ {BITMAP_ID(0x94, 40), 16, 20, 0, 0, 0x30, 0x39, 5, 2, {0, 0}, 0.2f, 0.5f, 0.0125f, 0.025f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 14 */ {BITMAP_ID(0x94, 51), 20, 20, 0, 0, 0x30, 0x3D, 5, 3, {0, 0}, 0.2f, 0.33333334f, 0.01f, 0.016666668f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 15 */ {BITMAP_ID(0x94, 44), 24, 32, 0, 0, 0x30, 0x39, 5, 2, {0, 0}, 0.2f, 0.5f, 0.008333334f, 0.015625f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 16 */ {BITMAP_ID(0x94, 46), 60, 52, 0, 0, 0x30, 0x39, 5, 2, {0, 0}, 0.2f, 0.5f, 0.0033333334f, 0.009615385f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 17 */ {BITMAP_ID(0x94, 61), 72, 64, 0, 0, 0x30, 0x39, 5, 2, {0, 0}, 0.2f, 0.5f, 0.0027777778f, 0.0078125f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 18 */ {BITMAP_ID(0x97, 3), 16, 20, 0, 0, 0x30, 0x3B, 12, 1, {0, 0}, 0.083333336f, 1.0f, 0.0052083335f, 0.05f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 19 */ {BITMAP_ID(0x97, 49), 24, 32, 0, 0, 0x30, 0x3D, 5, 3, {0, 0}, 0.2f, 0.33333334f, 0.008333334f, 0.010416667f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 20 */ {BITMAP_ID(0x97, 51), 24, 24, 0, 0, 0x31, 0x36, 3, 2, {0, 0}, 0.33333334f, 0.5f, 0.013888889f, 0.020833334f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 21 */ {BITMAP_ID(0x97, 26), 18, 20, 0, 0, 0x2C, 0x5A, 12, 4, {0, 0}, 0.083333336f, 0.25f, 0.0046296297f, 0.0125f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 22 */ {BITMAP_ID(0x97, 27), 12, 12, 0, 0, 0x2C, 0x5A, 12, 4, {0, 0}, 0.083333336f, 0.25f, 0.0069444445f, 0.020833334f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 23 */ {BITMAP_ID(0x97, 45), 32, 36, 0, 0, 0x30, 0x39, 5, 2, {0, 0}, 0.2f, 0.5f, 0.00625f, 0.013888889f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 24 */ {BITMAP_ID(0x97, 46), 40, 44, 0, 0, 0x30, 0x39, 5, 2, {0, 0}, 0.2f, 0.5f, 0.005f, 0.011363637f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 25 */ {BITMAP_ID(0x98, 17), 32, 24, 0, 0, 0x30, 0x3C, 5, 3, {0, 0}, 0.2f, 0.33333334f, 0.00625f, 0.013888889f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 26 */ {BITMAP_ID(0x99, 2), 8, 12, 0, 0, 0x30, 0x39, 10, 1, {0, 0}, 0.1f, 1.0f, 0.0125f, 0.083333336f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 27 */ {BITMAP_ID(0x99, 5), 10, 16, 0, 0, 0x30, 0x39, 10, 1, {0, 0}, 0.08928572f, 1.0f, 0.008928572f, 0.0625f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 28 */ {BITMAP_ID(0x99, 6), 12, 26, 0, 0, 0x2C, 0x5A, 12, 4, {0, 0}, 0.083333336f, 0.25f, 0.0069444445f, 0.009615385f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 29 */ {BITMAP_ID(0x99, 10), 24, 32, 0, 0, 0x41, 0x5A, 10, 3, {0, 0}, 0.1f, 0.33333334f, 0.004166667f, 0.010416667f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 30 */ {BITMAP_ID(0x99, 11), 12, 16, 0, 0, 0x41, 0x5A, 10, 4, {0, 0}, 0.1f, 0.25f, 0.008333334f, 0.015625f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 31 */ {BITMAP_ID(0x99, 13), 8, 12, 0, 0, 0x30, 0x39, 10, 1, {0, 0}, 0.1f, 1.0f, 0.0125f, 0.083333336f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 32 */ {BITMAP_ID(0x97, 37), 20, 20, 0, 0, 0x30, 0x3D, 5, 3, {0, 0}, 0.2f, 0.33333334f, 0.01f, 0.016666668f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 33 */ {BITMAP_ID(0x9A, 30), 16, 16, 0, 0, 0x41, 0x5A, 8, 4, {0, 0}, 0.125f, 0.25f, 0.0078125f, 0.015625f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 34 */ {BITMAP_ID(0x9A, 38), 16, 16, 0, 0, 0x30, 0x39, 5, 2, {0, 0}, 0.2f, 0.5f, 0.0125f, 0.03125f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 35 */ {BITMAP_ID(0x9A, 7), 12, 26, 0, 0, 0x2C, 0x5A, 12, 4, {0, 0}, 0.083333336f, 0.25f, 0.0069444445f, 0.009615385f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 36 */ {BITMAP_ID(0x9E, 41), 24, 16, 0, 0, 0x30, 0x3C, 5, 3, {0, 0}, 0.2f, 0.33333334f, 0.008333334f, 0.020833334f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 37 */ {BITMAP_ID(0x9E, 34), 40, 52, 0, 0, 0x30, 0x39, 5, 2, {0, 0}, 0.2f, 0.5f, 0.005f, 0.009615385f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 38 */ {BITMAP_ID(0x9E, 39), 56, 68, 0, 0, 0x30, 0x39, 5, 2, {0, 0}, 0.2f, 0.5f, 0.0035714286f, 0.007352941f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 39 */ {BITMAP_ID(0x9F, 10), 32, 24, 0, 0, 0x30, 0x39, 5, 2, {0, 0}, 0.2f, 0.5f, 0.00625f, 0.020833334f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 40 */ {BITMAP_ID(0xBB, 2), 48, 36, 0, 0, 0x30, 0x39, 5, 2, {0, 0}, 0.2f, 0.5f, 0.004166667f, 0.013888889f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 41 */ {BITMAP_ID(0xBB, 4), 32, 24, 0, 0, 0x30, 0x3C, 5, 3, {0, 0}, 0.2f, 0.33333334f, 0.00625f, 0.013888889f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
    /* 42 */ {FONT_BITMAP_ARAM, 24, 24, 0, 0, 0x0, 0x0, 1, 1, {0, 0}, 1.0f, 1.0f, 0.041666668f, 0.041666668f, s_font_name_asc_24x24, 0x120, 0, s_ascii_font_codes, s_ascii_font_slots, 1.0f},
    /* 43 */ {BITMAP_ID(0x96, 3), 24, 32, 0, 0, 0x30, 0x39, 5, 2, {0, 0}, 0.2f, 0.5f, 0.008333334f, 0.015625f, s_font_name_null, 0x0, 0, s_font_no_codes, s_font_no_slots, 1.0f},
};
/* clang-format on */

/* s_font_test_names (.data 0x1BBC4, after the strings 0x1B848-0x1BBC2): the names of the fonts shown
 * by the font test screen (font_test_draw), indexed by font id. */
static const char* const s_font_test_names[FONT_NUM] = {
    "FONT_ADVAC_CREDIT_NUM", "FONT_ADVAC_START_NUM", "FONT_ASC_8x16",         "FONT_ASC_12x12",
    "FONT_ASC_14x16",        "FONT_ASC_18x18",       "FONT_ASC_18x18_TIME",   "FONT_ASC_SEL_12x16",
    "FONT_ASC_SEL_24x24",    "FONT_GAR_ASC_8x10",    "FONT_RAC_ASC_TIME_NUM", "FONT_RAC_FACE_NUM",
    "FONT_RAC_RANK_NUM",     "FONT_RAC_RANK_NUM_S",  "FONT_RAC_VS_RANK_NUM",  "FONT_RAC_SPEED_NUM",
    "FONT_RAC_TIME_AC",      "FONT_RAC_TIME_AC_S",   "FONT_RES_ASC",          "FONT_RES_ASC_TIME_NUM",
    "FONT_RES_FACE_NUM",     "FONT_RES_NAME_ASC",    "FONT_RES_NAME_ASC_S",   "FONT_RES_TIME_NUM",
    "FONT_RES_TIME_NUM_S",   "FONT_RESAC_NUM",       "FONT_RESGC_ASC_SS",     "FONT_RESGC_ASC_Y",
    "FONT_RESGC_CUSTOM_FONT", "FONT_RESGC_PLATE_ASC", "FONT_RESGC_PLATE_ASC_S", "FONT_RESGC_V_ASC",
    "FONT_RES_VS_RANK_NUM",  "FONT_SEL_NAME_ASC",    "FONT_SEL_WEIGHT_NUM",   "FONT_SEL_CUSTOM_FONT",
    "FONT_SELAC_DATA_NUM",   "FONT_SELAC_TIME_NUM",  "FONT_SELAC_TIME_NUM_S", "FONT_SELAF_COIN_NUM",
    "FONT_VIEW_LAP_NUM",     "FONT_VIEW_NUM",        "FONT_ASC_24x24",        "FONT_REP_SPEED_NUM",
};

/* s_font_test_style_names (.data 0x1BCAC): the names of the corner offset styles of the ARAM font glyphs
 * (FontPrintState.style 0..5) shown by the font test screen. */
static const char* const s_font_test_style_names[6] = {
    "ORIGINAL", "REGULAR", "BOLD", "ITALIC", "BOLD ITALIC", "TEGAKI",
};

/* s_font_ruby_display (.data 0x1BCC4): the ruby text is drawn (font_set_ruby_display changes it). */
static s32 s_font_ruby_display = 1;

/* ---- font.c .bss ---- */

/* The ruby (furigana) mode of the print functions (.bss 0x3E058 / 0x3E05C; the print functions address
 * both from 0x3E058): while it is on, text in [brackets] is not printed in line but at half size
 * centred above the character before it, offset_y pixels lower than its top (font_print), and does
 * not count for the measurements (font_measure). */
typedef struct FontRubyMode {
    /* 0x0 */ s32 enabled;  /* font_set_proportional */
    /* 0x4 */ f32 offset_y; /* font_set_spacing */
} FontRubyMode;
static FontRubyMode s_ruby;

/* The glyph slots (.bss 0x3E060..0x40BBC): the image of each loaded glyph (NULL: free), the heap it was
 * allocated from (-1: from the arena, never freed), the number of glyphs loaded at start-up and the
 * number of glyphs of each font. */
static void* s_glyph_images[FONT_GLYPH_NUM];
static s32 s_glyph_heaps[FONT_GLYPH_NUM];
s32 g_font_glyph_count;
static s32 s_font_glyph_num[FONT_NUM];
/* s_glyph_texobjs (.bss 0x40C6C): the texture object of each glyph slot. */
static GXTexObj s_glyph_texobjs[FONT_GLYPH_NUM];

/* s_print_state (.bss 0x4B9CC): the text drawing state. */
static FontPrintState s_print_state;
/* s_print_null_text_seen (.bss 0x4BA28): set by the first font_print / font_measure call that gets no
 * text; that call returns at once (a second one reads through the NULL pointer, as on the console). */
static s32 s_print_null_text_seen;
/* s_text_bounds (.bss 0x4BA30): the area of the text drawn since font_frame_begin. */
static FontTextBounds s_text_bounds;
/* s_glow_bounds (.bss 0x4BA44): the area of the text drawn since font_glow_frame_begin. */
static FontTextBounds s_glow_bounds;

/* The ARAM transfers of the glyph font (.bss 0x4BA58-0x4BB30): a busy flag per direction (cleared by
 * the ARQ callbacks), the request, and an ARAM offset per font (never set: always 0). */
static volatile s32 s_aram_load_busy;
static volatile s32 s_aram_read_busy;
static ARQRequest s_aram_request;
static u32 s_font_aram_base[FONT_NUM];

/* The state of the font test screen (.bss 0x4BB30; font_test_init / font_test_update / font_test_draw). */
typedef struct FontTest {
    /* 0x0 */ s8 font;         /* g_font_table index shown (left / right) */
    /* 0x1 */ s8 prev_font;    /* the font whose images are loaded */
    /* 0x2 */ s8 proportional; /* X: ARAM font printed with FONT_PRINT_FLAG_KERN */
    /* 0x3 */ s8 style;        /* Y: corner offset style of the ARAM font glyphs (0..5) */
    /* 0x4 */ s8 page;         /* down / up: page of the ARAM font's glyph list */
    /* 0x5 */ u8 pad_05[3];
    /* 0x8 */ s32 cursor;      /* C stick: the selected glyph (ARAM font) or character code */
} FontTest; /* size = 0xC */
static FontTest s_font_test;

/* g_font_print_state_is_saved (.bss 0x4BB3C, u8) / s_print_state_saved (.bss 0x4BB40): the copy of the text
 * drawing state kept by font_print_save_state / font_print_restore_state (the flag is never read). */
u8 g_font_print_state_is_saved;
static FontPrintState s_print_state_saved;

/* Where ./font/fnt_asc_24x24.bin is kept in ARAM. */
#define FONT_ARAM_ADDR 0xF96000u
#define FONT_ARAM_FILE "./font/fnt_asc_24x24.bin"

/* ---- sprite.c .data / .bss ---- */

/* s_sprite_secondary (.bss 0x4C678): the queue entry of the last sprite_put_secondary sprite (the second texture
 * stage sprite_use_secondary hands to the following sprites). */
static FontSprite* s_sprite_secondary;
/* s_sprite_queue_overflow_reported (.bss 0x4C67C): sprite_put reported a full queue once. */
static s32 s_sprite_queue_overflow_reported;

/* s_sprite_offset_x / _y (.bss 0x4C680 / 0x4C684) and s_sprite_global_alpha (.data 0x1C508):
 * sprite_set_global_offset / sprite_set_global_alpha. */
static s32 s_sprite_offset_x;
static s32 s_sprite_offset_y;
static f32 s_sprite_global_alpha = 1.0f;

/* s_sprite_objs (.bss 0x4C688). */
static SpriteObj s_sprite_objs[SPRITE_OBJ_NUM];

/* s_sprite_secondary_texobj (.bss 0x4E688): texture object of a SPRITE_FLAG_PIXELS second texture stage
 * (sprite_setup_secondary_stage). */
static GXTexObj s_sprite_secondary_texobj;

/* g_sprite_wide_enabled / g_sprite_wide_center_x (.bss 0x4E6A8 / 0x4E6AC) and the copy that
 * sprite_push_wide / sprite_pop_wide keep (.bss 0x646E0 / 0x646E4). */
s32 g_sprite_wide_enabled;
s32 g_sprite_wide_center_x;
static s32 s_sprite_wide_saved_enabled;
static s32 s_sprite_wide_saved_center_x;
/* s_sprite_vtx_texobj (.bss 0x646E8): texture object of sprite_vtx_pixels_point. */
static GXTexObj s_sprite_vtx_texobj;

/* s_sprite_texobj (.bss 0x4E6B0): texture object of the SPRITE_FLAG_PIXELS sprites. */
static GXTexObj s_sprite_texobj;

/* The sprite queue (.bss 0x4E6D0, the count at 0x646D2; s_sprite_queue .data 0x1C504 points at the
 * buffer and s_sprite_queue_max .data 0x1C500 is its capacity. Nothing in the game changes them: the
 * functions that swapped in another buffer (SprBufChg / SprBufUnChg, by the unused message string in
 * .data 0x1C518) are not in the game). */
static FontSprite s_sprite_queue_buf[SPRITE_QUEUE_MAX];
/* port: ultrawide split screens (prog.h prog_port_2d_view_select; not in the original): the viewport each queued
 * sprite was put under, by queue index. */
static ProgPort2dView s_sprite_queue_view[SPRITE_QUEUE_MAX];
static u16 s_sprite_queue_count;
static u32 s_sprite_queue_max = SPRITE_QUEUE_MAX;
static FontSprite* s_sprite_queue = s_sprite_queue_buf;

/* s_sprite_grid (.bss 0x646D4, after the queue count in the same dtk object): the cell grid of an image
 * sheet (sprite_grid_set, sprite_set_grid_cell). */
typedef struct SpriteGrid {
    /* 0x0 */ s16 x; /* first cell */
    /* 0x2 */ s16 y;
    /* 0x4 */ s16 cell_w;
    /* 0x6 */ s16 cell_h;
    /* 0x8 */ s16 columns;
    /* 0xA */ s16 rows;
} SpriteGrid;
static SpriteGrid s_sprite_grid;

/* The ordinal suffixes (font_ordinal_suffix; .data 0x1C5D4-0x1C5EB strings, 0x1C5EC the table): one row
 * per kind (1st, 2nd, 3rd, others), one column per language. */
static const char s_ordinal_none[] = "";
static const char* const s_ordinal_suffixes[4][6] = {
    {"st", ".", ".", ".", ".", s_ordinal_none},
    {"nd", ".", ".", ".", ".", s_ordinal_none},
    {"rd", ".", ".", ".", ".", s_ordinal_none},
    {"th", ".", ".", ".", ".", s_ordinal_none},
};

/* s_sprite_outline_styles (.rodata 0x27B0): the outlines of sprite_vtx_outline (FontSprite.vertex_param selects one):
 * colour and the x / y distance of the four copies of the sprite. */
typedef struct SpriteOutlineStyle {
    /* 0x0 */ GXColor color;
    /* 0x4 */ f32 offset_x;
    /* 0x8 */ f32 offset_y;
} SpriteOutlineStyle; /* size = 0xC */
static const SpriteOutlineStyle s_sprite_outline_styles[9] = {
    {{0x00, 0x00, 0x00, 0x00}, 2.0f, 2.0f}, {{0x00, 0x00, 0x00, 0x00}, 1.0f, 1.0f},
    {{0x9B, 0x00, 0x00, 0x00}, 2.0f, 2.0f}, {{0x9B, 0x00, 0x00, 0x00}, 1.0f, 1.0f},
    {{0x00, 0x00, 0xFF, 0x00}, 2.0f, 2.0f}, {{0x00, 0x00, 0xFF, 0x00}, 1.0f, 1.0f},
    {{0xFF, 0xF2, 0x00, 0x00}, 1.0f, 1.0f}, {{0xFF, 0x80, 0x00, 0x00}, 1.0f, 1.0f},
    {{0x00, 0x00, 0x80, 0x00}, 2.0f, 2.0f},
};

/* g_font_order_nodes (.bss 0x64710): the buckets of the 2D ordering table. */
FontOrderNode g_font_order_nodes[FONT_ORDER_NODE_NUM];

/* The 2D ordering table and the work buffer (console: in g_lc_work, see SpriteLcWork). */
SpriteOrderTable g_sprite_order;
SpriteWorkBuffer g_sprite_work;

/* s_view_frustum_saved (.bss 0x6C710, 0x88 bytes): the copy view_frustum_save / view_frustum_restore keep. */
static ViewFrustum s_view_frustum_saved;

/* ---- objput.c part .bss ---- */

/* A model draw put into the 2D ordering table (objput_draw_model_sorted, objput_queue_model; allocated from the work
 * buffer) and drawn by objput_order_draw_model / objput_order_draw_translucent with the state it was queued with. */
typedef struct ObjputOrderNode {
    /* 0x00 */ FontOrderNode link;
    /* 0x08 */ struct GmaModel* model;
    /* 0x0C */ Mtx mtx;                   /* matrix A */
    /* 0x3C */ u16 light_set;             /* light_get_last_set */
    /* 0x40 */ ModelDrawState draw_state; /* g_model_draw_state */
    /* 0x68 */ Mtx* tex_mtx[4];           /* copies of the custom texture matrices in use (NULL: not used) */
} ObjputOrderNode;                        /* size = 0x78 (console) */

/* A queued model draw with a custom draw function (objput_draw_model_func): an ObjputOrderNode (base.model is
 * the model handed to the function) plus the function and its two extra arguments (handed to the function
 * unchanged; what they hold is the caller's choice: bg_draw_skinned passes the skeleton and the part list). */
typedef struct ObjputFuncOrderNode {
    /* 0x00 */ ObjputOrderNode base;
    /* 0x78 */ void* arg1;
    /* 0x7C */ void* arg2;
    /* 0x80 */ ObjputDrawFunc func;
} ObjputFuncOrderNode; /* size = 0x84 (console) */

/* g_objput_heap (.bss 0x6C798). */
s32 g_objput_heap;
/* s_objput_model_scale (.bss 0x6C7A0): scale of the bounding sphere of the following model draws (the
 * models drawn scaled; main_rel 0x55FC4 sets it, 0x56530 resets it to 1). */
static f32 s_objput_model_scale;
/* g_model_draw_state (.bss 0x6C7A4). */
ModelDrawState g_model_draw_state;
/* s_objput_tex_mtx (.bss 0x6C7CC, 0x10 bytes): which of the four custom texture matrices are in use. */
typedef struct ObjputTexMtxState {
    /* 0x0 */ u32 mask; /* 0x80000000 >> n: matrix n (kept in SpriteLcWork.tex_mtx) */
    /* 0x4 */ u8 unused_04[0xC]; /* not used by the game */
} ObjputTexMtxState;
static ObjputTexMtxState s_objput_tex_mtx;
/* s_objput_load_file (.bss 0x6C7DC): the file handle of the model / texture loads (objput_set_file_funcs). */
static LoadFile s_objput_load_file;

/* ---- font.c ---- */

/* port: mathutil_mtxA_tf_point works on Vec; the corners are FontVertex (same layout), so each is
 * transformed through a Vec copy (the values are the same). */
static void sprite_tf_corner(FontVertex* corner) {
    Vec p;

    p.x = corner->x;
    p.y = corner->y;
    p.z = corner->z;
    mathutil_mtxA_tf_point(&p, &p);
    corner->x = p.x;
    corner->y = p.y;
    corner->z = p.z;
}

/* Start-up of the text drawing: empties the glyph slots, counts the glyphs of the ARAM fonts and
 * loads every glyph of asc_24x24 for good (into memory taken from the arena). */
/* @orig main_rel 0x000487EC */
void font_init(void) {
    s32 i;
    s32 j;
    FontInfo* font;
    u16 code;

    for (i = 0; i < FONT_GLYPH_NUM; i++) {
        s_glyph_images[i] = NULL;
        s_glyph_heaps[i] = -1;
    }
    g_font_glyph_count = 0;
    for (i = 0; i < FONT_NUM; i++) {
        s_font_glyph_num[i] = 0;
        if (g_font_table[i].bitmap_id == FONT_BITMAP_ARAM) {
            for (j = 0; g_font_table[i].codes[j] != 0; j++) {
                g_font_table[i].slots[j] = -1;
                s_font_glyph_num[i]++;
            }
        }
    }
    font = &g_font_table[FONT_ASCII_24];
    for (i = 0; i < FONT_GLYPH_NUM; i++) {
        code = s_ascii_font_codes[i];
        for (j = 0; font->codes[j] != 0; j++) {
            if (font->codes[j] == code && font_glyph_load(j, FONT_ASCII_24, font, TRUE)) {
                g_font_glyph_count++;
                break;
            }
        }
    }
}

/* Loads glyph `index` of the ARAM font `font_id` (= font) into a free glyph slot: from the arena if
 * `permanent`, otherwise from the main heap. A glyph another ARAM font has already loaded is shared.
 * Returns 1 if a slot was filled. */
/* @orig main_rel 0x00048A0C */
s32 font_glyph_load(s32 index, s32 font_id, FontInfo* font, BOOL permanent) {
    s16* slots = font->slots;
    FontInfo* other;
    s32 i;
    s32 slot;
    u16 code;
    GXTexFmt format;

    if (slots[index] != -1) {
        return 0;
    }
    other = &g_font_table[1];
    for (i = 1; i < FONT_NUM; i++, other++) {
        if (i != font_id && other->bitmap_id == FONT_BITMAP_ARAM && other->slots[index] != -1) {
            slots[index] = other->slots[index];
            return 0;
        }
    }
    slot = -1;
    for (i = 0; i < FONT_GLYPH_NUM; i++) {
        if (s_glyph_images[i] == NULL) {
            slot = i;
            break;
        }
    }
    if (slot == -1) {
        return 0;
    }
    if (permanent) {
        s_glyph_images[slot] = OSAllocFromArenaLo(font->glyph_size, 32);
    } else {
        s_glyph_images[slot] = alloc_malloc(g_main_heap, font->glyph_size, "font.c", 334);
    }
    if (s_glyph_images[slot] == NULL) {
        GAME_PANIC_AT("font.c", 336, "cannot OSAlloc at font_test_init\n");
    }
    font_aram_read_glyph((u8)font_id, index, s_glyph_images[slot]);
    format = GX_TF_I4;
    code = font->codes[index];
    /* the Greek letters and one Cyrillic letter are stored in another format */
    if ((code >= 0x839F && code <= 0x83BE) || code == 0x8452) {
        format = GX_TF_CMPR;
    }
    GXInitTexObj(&s_glyph_texobjs[slot], s_glyph_images[slot], font->char_w, font->char_h, format, GX_CLAMP,
                 GX_CLAMP, GX_FALSE);
    font->slots[index] = (s16)slot;
    if (permanent) {
        s_glyph_heaps[slot] = -1;
    } else {
        s_glyph_heaps[slot] = g_main_heap;
    }
    return 1;
}

/* Frees the glyphs of the ARAM font `font_id` that were loaded from the main heap; a glyph another ARAM
 * font also uses is only forgotten by this font (the slot stays loaded). */
/* @orig main_rel 0x00048C28 */
void font_glyph_unload(s32 font_id) {
    FontInfo* font = &g_font_table[font_id];
    const u16* code;
    FontInfo* other;
    s16* slots;
    s32 i;
    s32 j;
    s32 shared;
    s16 slot;

    if (font->bitmap_id != FONT_BITMAP_ARAM) {
        return;
    }
    for (i = 0, code = font->codes; *code != 0; i++, code++) {
        slots = font->slots;
        slot = slots[i];
        if (slot == -1 || s_glyph_heaps[slot] == -1) {
            continue;
        }
        shared = 0;
        other = &g_font_table[1];
        for (j = 1; j < FONT_NUM; j++, other++) {
            if (j != font_id && other->bitmap_id == FONT_BITMAP_ARAM && other->slots[i] != -1) {
                shared = 1;
                break;
            }
        }
        if (shared) {
            slots[i] = -1;
        } else {
            alloc_free(g_main_heap, s_glyph_images[slot], "font.c", 535);
            s_glyph_images[font->slots[i]] = NULL;
            font->slots[i] = -1;
        }
    }
}

/* Draws a glyph sprite of an ARAM font (SPRITE_FLAG_GLYPH; FontSprite.id = style << 24 | font << 16 |
 * glyph slot) with the 2D state already set up: the glyph cell anchored, wide-screen squeezed, rotated,
 * scaled, styled, coloured and with its vertex function (TEXSprPut_Sub by its assert). */
/* @orig main_rel 0x00048D80 */
void tex_spr_put_sub(FontSprite* sprite) {
    FontVertex v[4] = {{0.0f, 0.0f, 0.0f}};
    FontInfo* font;
    u32 slot;
    f32 width;
    f32 height;
    f32 neg_z;
    f32 x;
    f32 y;
    f32 u0;
    f32 u1;
    f32 v0;
    f32 v1;
    f32 shift;
    Mtx* mtxa;
    GXColor tev_c0;
    GXColor tev_c1;
    u16 screen_w;
    u16 screen_h;

    sprite_set_projection(sprite->flags & SPRITE_FLAG_PERSPECTIVE);
    font = &g_font_table[(sprite->id >> 16) & 0xFF];
    slot = sprite->id & 0xFFFF;
    width = (f32)font->char_w;
    height = (f32)font->char_h;
    neg_z = -sprite->z;
    x = sprite->x;
    y = sprite->y;

    switch (sprite->flags & SPRITE_FLAG_ALIGN_X_MASK) {
    case SPRITE_ALIGN_CENTER:
        v[1].x = v[3].x = (f32)(width * 0.5);
        v[0].x = v[2].x = (f32)(-width * 0.5);
        break;
    case SPRITE_ALIGN_END:
        v[1].x = v[3].x = 0.0f;
        v[0].x = v[2].x = -width;
        break;
    default:
        v[1].x = v[3].x = width;
        v[0].x = v[2].x = 0.0f;
        break;
    }
    switch ((sprite->flags >> SPRITE_FLAG_ALIGN_Y_SHIFT) & 3) {
    case SPRITE_ALIGN_CENTER:
        v[2].y = v[3].y = (f32)(height * 0.5);
        v[0].y = v[1].y = (f32)(-height * 0.5);
        break;
    case SPRITE_ALIGN_END:
        v[2].y = v[3].y = 0.0f;
        v[0].y = v[1].y = -height;
        break;
    default:
        v[2].y = v[3].y = height;
        v[0].y = v[1].y = 0.0f;
        break;
    }

    if ((sprite->flags & SPRITE_FLAG_WIDE) && (prog_get_screen_mode() == 1 || prog_get_screen_mode() == 2)) {
        /* port: ultrawide HUD placement (prog.h prog_port_hud_shift; 0 unless asked for) */
        f32 hud_shift = prog_port_hud_shift(sprite->wide_center_x);

        if (hud_shift != 0.0f) {
            mathutil_mtxA_from_translate_xyz(sprite->wide_center_x + hud_shift, 0.0f, 0.0f);
        } else {
            mathutil_mtxA_from_translate_xyz(sprite->wide_center_x, 0.0f, 0.0f);
        }
        mathutil_mtxA_scale_xyz(0.75f, 1.0f, 1.0f);
        /* an inlined translation of matrix A by (-wide_center_x, 0, 0) */
        shift = -sprite->wide_center_x;
        mtxa = &mathutil_scratch()->mtxa;
        (*mtxa)[0][3] = ppc_fmadds((*mtxa)[0][0], shift, (*mtxa)[0][3]);
        (*mtxa)[1][3] = ppc_fmadds((*mtxa)[1][0], shift, (*mtxa)[1][3]);
        (*mtxa)[2][3] = ppc_fmadds((*mtxa)[2][0], shift, (*mtxa)[2][3]);
        mathutil_mtxA_translate_xyz(x, y, 0.0f);
    } else {
        mathutil_mtxA_from_translate_xyz(x, y, 0.0f);
    }
    mathutil_mtxA_rotate_z((s16)-sprite->rot_z);
    mathutil_mtxA_scale_xyz(sprite->scale_x, sprite->scale_y, 1.0f);
    sprite_tf_corner(&v[0]);
    sprite_tf_corner(&v[1]);
    sprite_tf_corner(&v[2]);
    sprite_tf_corner(&v[3]);
    font_sprite_apply_style(sprite, v);
    gxutil_load_tex_obj(&s_glyph_texobjs[slot], GX_TEXMAP0);

    if (sprite->flags & SPRITE_FLAG_NO_INTENSITY) {
        tev_c0.r = sprite->color.r;
        tev_c0.g = sprite->color.g;
        tev_c0.b = sprite->color.b;
        tev_c0.a = (u8)(s32)(255.0f * sprite->alpha);
        GXSetTevColor(GX_TEVREG0, tev_c0);
        GXSetTevColor(GX_TEVREG1, sprite->color_add);
    } else {
        /* intensity glyphs: alpha from the texture, colour + added colour (not saturated here) */
        tev_c0.r = 0;
        tev_c0.g = 0;
        tev_c0.b = 0;
        tev_c0.a = (u8)(s32)(255.0f * sprite->alpha);
        tev_c1.r = (u8)(sprite->color.r + sprite->color_add.r);
        tev_c1.g = (u8)(sprite->color.g + sprite->color_add.g);
        tev_c1.b = (u8)(sprite->color.b + sprite->color_add.b);
        tev_c1.a = 0;
        GXSetTevColor(GX_TEVREG0, tev_c0);
        GXSetTevColor(GX_TEVREG1, tev_c1);
    }

    u0 = sprite->u0;
    u1 = sprite->u1;
    v0 = sprite->v0;
    v1 = sprite->v1;
    if (sprite->flags & SPRITE_FLAG_VERTEX_FUNC) {
        if (sprite->vertex_func != NULL) {
            sprite->vertex_func(sprite, v);
        } else {
            GAME_PANIC_AT("font.c", 740, "TEXSprPut_Sub : No registration of CALL_BACK.\n");
        }
    }
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(v[0].x, v[0].y, neg_z);
    GXTexCoord2f32(u0, v0);
    GXPosition3f32(v[1].x, v[1].y, neg_z);
    GXTexCoord2f32(u1, v0);
    GXPosition3f32(v[3].x, v[3].y, neg_z);
    GXTexCoord2f32(u1, v1);
    GXPosition3f32(v[2].x, v[2].y, neg_z);
    GXTexCoord2f32(u0, v1);
    if (sprite->flags & SPRITE_FLAG_VERTEX_FUNC) {
        /* the vertex function may have changed the GX state and the scissor box */
        sprite_setup_gx();
        screen_h = video_get_xfb_height();
        screen_w = video_get_fb_width();
        gxutil_set_scissor(0, 0, screen_w, screen_h);
    }
}

/* Moves the four corners of a sprite by the offsets of its style (FontSprite.id >> 24), scaled by
 * 1 + the sprite scale. */
/* @orig main_rel 0x000492F0 */
void font_sprite_apply_style(FontSprite* sprite, FontVertex* vertices) {
    s8 style = (s8)(sprite->id >> 24);
    f32 scale_x = 1.0f + sprite->scale_x;
    f32 scale_y = 1.0f + sprite->scale_y;
    const f32* ofs;

    if (style == 0) {
        return;
    }
    ofs = s_sprite_style_offsets[style];
    vertices[0].x += 0.5 * ofs[0] * scale_x;
    vertices[0].y += 0.5 * ofs[1] * scale_y;
    vertices[1].x += 0.5 * ofs[2] * scale_x;
    vertices[1].y += 0.5 * ofs[3] * scale_y;
    vertices[2].x += 0.5 * ofs[4] * scale_x;
    vertices[2].y += 0.5 * ofs[5] * scale_y;
    vertices[3].x += 0.5 * ofs[6] * scale_x;
    vertices[3].y += 0.5 * ofs[7] * scale_y;
}

/* The text drawing defaults: font asc_24x24, white, z 0.05, scale 1, shadow offset 2/2 at 75 %,
 * the whole screen, glyph sprite flags 5. */
/* @orig main_rel 0x00049410 */
void font_print_reset(void) {
    FontPrintState* st = &s_print_state;

    st->font = FONT_ASCII_24;
    st->color.r = 0xFF;
    st->color.g = 0xFF;
    st->color.b = 0xFF;
    st->color.a = 0xFF;
    st->color_add.r = 0;
    st->color_add.g = 0;
    st->color_add.b = 0;
    st->color_add.a = 0;
    st->rot_z = 0;
    st->z = 0.05f;
    st->scale_x = 1.0f;
    st->scale_y = 1.0f;
    st->space_scale = 1.0f;
    st->alpha = 1.0f;
    st->flags = 0;
    st->align = 0;
    st->justify_width = 0;
    st->shadow_dx = 2;
    st->shadow_dy = 2;
    st->shadow_alpha = 0.75f;
    st->style = 0;
    st->char_gap = 0.0f;
    st->line_gap = 0.0f;
    st->queue = 1;
    st->fit_viewport = 0;
    st->vertex_func = NULL;
    st->vertex_param = 0.0f;
    st->in_2d = 0;
    st->clip_enable = 0;
    st->clip_x = 0;
    st->clip_y = 0;
    st->clip_w = 640;
    st->clip_h = 480;
    st->sprite_flags = 5;
}

/* The following characters go through the sprite queue (on) or are drawn at once (off). */
/* @orig main_rel 0x000494CC */
void font_print_set_queue(u8 on) {
    s_print_state.queue = on;
}

/* Selects the font of the following text (and its natural size). */
/* @orig main_rel 0x000494DC */
void font_print_set_font(s16 font) {
    s_print_state.font = font;
    font_print_set_scale(1.0f, 1.0f);
}

/* Colour of the following text (multiplied with the glyphs). */
/* @orig main_rel 0x00049514 */
void font_print_set_color(GXColor color) {
    s_print_state.color = color;
}

/* Colour added to the following text. */
/* @orig main_rel 0x00049528 */
void font_print_set_color_add(GXColor color) {
    s_print_state.color_add = color;
}

/* Rotation of the following characters. */
/* @orig main_rel 0x0004953C */
void font_print_set_rot_z(s16 rot_z) {
    s_print_state.rot_z = rot_z;
}

/* Depth of the following text. */
/* @orig main_rel 0x0004954C */
void font_print_set_z(f32 z) {
    s_print_state.z = z;
}

/* Character scale of the following text, relative to the font's own scale. */
/* @orig main_rel 0x0004955C */
void font_print_set_scale(f32 scale_x, f32 scale_y) {
    FontPrintState* st = &s_print_state;
    FontInfo* font = &g_font_table[st->font];

    st->scale_x = scale_x * font->scale;
    st->scale_y = scale_y * font->scale;
}

/* Width of ' ' in character cells for the following text. */
/* @orig main_rel 0x00049590 */
void font_print_set_space_scale(f32 scale) {
    s_print_state.space_scale = scale;
}

/* Opacity of the following text. */
/* @orig main_rel 0x000495A0 */
void font_print_set_alpha(f32 alpha) {
    s_print_state.alpha = alpha;
}

/* Sets FONT_PRINT_FLAG_* (or SPRITE_FLAG_*) bits for the following text. */
/* @orig main_rel 0x000495B0 */
void font_print_add_flags(u32 flags) {
    s_print_state.flags |= flags;
}

/* Alignment of the following text (FONT_ALIGN_*). */
/* @orig main_rel 0x000495C8 */
void font_print_set_align(u8 align) {
    s_print_state.align = align;
}

/* Drop shadow for the following text, dx / dy pixels away at opacity alpha (times the text's). */
/* @orig main_rel 0x000495D8 */
void font_print_set_shadow_params(s16 dx, s16 dy, f32 alpha) {
    FontPrintState* st = &s_print_state;

    st->flags |= FONT_PRINT_FLAG_SHADOW;
    st->shadow_dx = dx;
    st->shadow_dy = dy;
    st->shadow_alpha = alpha;
}

/* Drop shadow for the following text. */
/* @orig main_rel 0x000495FC */
void font_print_set_shadow(void) {
    s_print_state.flags |= FONT_PRINT_FLAG_SHADOW;
}

/* No drop shadow for the following text. */
/* @orig main_rel 0x00049614 */
void font_print_clear_shadow(void) {
    s_print_state.flags &= ~FONT_PRINT_FLAG_SHADOW;
}

/* Lower-case letters of the following text printed as capitals. */
/* @orig main_rel 0x0004962C */
void font_print_set_uppercase(void) {
    s_print_state.flags |= FONT_PRINT_FLAG_UPPERCASE;
}

/* Lower-case letters of the following text printed as they are. */
/* @orig main_rel 0x00049644 */
void font_print_clear_uppercase(void) {
    s_print_state.flags &= ~FONT_PRINT_FLAG_UPPERCASE;
}

/* Corner offset style of the following ARAM font glyphs (font_sprite_apply_style). */
/* @orig main_rel 0x0004965C */
void font_print_set_style(u8 style) {
    s_print_state.style = style;
}

/* Extra space after every character and between the lines. */
/* @orig main_rel 0x0004966C */
void font_print_set_gap(f32 char_gap, f32 line_gap) {
    s_print_state.char_gap = char_gap;
    s_print_state.line_gap = line_gap;
}

/* Position of the following text in character cells of the current font (also where its new lines
 * start). */
/* @orig main_rel 0x00049680 */
void font_print_set_cell_pos(f32 column, f32 row) {
    FontPrintState* st = &s_print_state;
    FontInfo* font = &g_font_table[st->font];
    f32 x = font->scale * (column * (f32)font->char_w);

    st->x = x;
    st->line_x = x;
    st->y = font->scale * (row * (f32)font->char_h);
}

/* Position of the following text (also where its new lines start). */
/* @orig main_rel 0x000496FC */
void font_print_set_pos(f32 x, f32 y) {
    s_print_state.x = x;
    s_print_state.line_x = x;
    s_print_state.y = y;
}

/* Position of the following text, with its new lines starting at line_x. */
/* @orig main_rel 0x00049714 */
void font_print_set_pos_line(f32 x, f32 y, f32 line_x) {
    s_print_state.line_x = line_x;
    s_print_state.x = x;
    s_print_state.y = y;
}

/* The following text mapped onto the current GX viewport on / off. */
/* @orig main_rel 0x00049728 */
void font_print_set_fit_viewport(u8 on) {
    s_print_state.fit_viewport = on;
}

/* Vertex function of the following glyph sprites. */
/* @orig main_rel 0x00049738 */
void font_print_set_vertex_func(FontSpriteVertexFunc func) {
    s_print_state.vertex_func = func;
}

/* Parameter of the vertex function of the following glyph sprites. */
/* @orig main_rel 0x00049748 */
void font_print_set_vertex_param(f32 param) {
    s_print_state.vertex_param = param;
}

/* The caller has set up 2D drawing for the following immediately drawn glyphs (on / off). */
/* @orig main_rel 0x00049758 */
void font_print_set_in_2d(u8 on) {
    s_print_state.in_2d = on;
}

/* Clipping of the following characters on / off (see font_print_set_clip_rect). */
/* @orig main_rel 0x00049768 */
void font_print_set_clip_enable(u8 on) {
    s_print_state.clip_enable = on;
}

/* Clip rectangle of the following characters (positions outside it are not drawn). */
/* @orig main_rel 0x00049778 */
void font_print_set_clip_rect(s16 x, s16 y, s16 w, s16 h) {
    s_print_state.clip_x = x;
    s_print_state.clip_y = y;
    s_print_state.clip_w = w;
    s_print_state.clip_h = h;
}

/* The full-width Shift-JIS character of an ASCII character (letters, digits and punctuation; other
 * codes unchanged). '[' and ']' stay ASCII while the ruby mode is on (they enclose the ruby text). */
/* @orig main_rel 0x00049794 */
u16 font_ascii_to_sjis(u16 c) {
    if (c >= 'A' && c <= 'Z') {
        return c + 0x821F; /* 0x8260 = full-width A */
    }
    if (c >= 'a' && c <= 'z') {
        return c + 0x8220; /* 0x8281 = full-width a */
    }
    if (c >= '0' && c <= '9') {
        return c + 0x821F; /* 0x824F = full-width 0 */
    }
    switch ((u8)c) {
    case '!':
        return 0x8149;
    case '"':
        return 0x8168;
    case '#':
        return 0x8194;
    case '$':
        return 0x8190;
    case '%':
        return 0x8193;
    case '&':
        return 0x8195;
    case '\'':
        return 0x8166;
    case '(':
        return 0x8169;
    case ')':
        return 0x816A;
    case '*':
        return 0x8196;
    case '+':
        return 0x817B;
    case ',':
        return 0x8143;
    case '-':
        return 0x817C;
    case '.':
        return 0x8144;
    case '/':
        return 0x815E;
    case ':':
        return 0x8146;
    case ';':
        return 0x8147;
    case '<':
        return 0x8171;
    case '=':
        return 0x8181;
    case '>':
        return 0x8172;
    case '?':
        return 0x8148;
    case '@':
        return 0x8197;
    case '[':
        if (s_ruby.enabled != 0) {
            return c;
        }
        return 0x816D;
    case '\\':
        return 0x815F;
    case ']':
        if (s_ruby.enabled != 0) {
            return c;
        }
        return 0x816E;
    case '^':
        return 0x814F;
    case '_':
        return 0x8151;
    case '`':
        return 0x8165;
    case '{':
        return 0x816F;
    case '|':
        return 0x8162;
    case '}':
        return 0x8170;
    case '~':
        return 0x8160;
    }
    return c;
}

/* The character at `text`: a character code written as "c0xHHHH" (four lower-case hex digits; outside ruby text
 * font_print and font_measure skip the 6 characters after the first when the code is 0x80 or more), otherwise the
 * first byte. */
/* @orig main_rel 0x000499BC */
u16 font_parse_char(const char* text) {
    u16 code;
    s32 shift;
    s32 i;

    /* Text that does not start with "c0x" is one plain character. */
    if ((u8)text[0] != 'c') {
        return (u8)text[0];
    }
    if ((u8)text[1] != '0') {
        return (u8)text[0];
    }
    if ((u8)text[2] != 'x') {
        return (u8)text[0];
    }
    /* The four characters after "c0x", most significant digit first; '0' and any character other than 1-9 or
     * a-f leave their digit 0. */
    code = 0;
    shift = 12;
    for (i = 0; i < 4; i++, shift -= 4) {
        switch ((u8)text[2 + i + 1]) {
        case '1':
            code |= 1 << shift;
            break;
        case '2':
            code |= 2 << shift;
            break;
        case '3':
            code |= 3 << shift;
            break;
        case '4':
            code |= 4 << shift;
            break;
        case '5':
            code |= 5 << shift;
            break;
        case '6':
            code |= 6 << shift;
            break;
        case '7':
            code |= 7 << shift;
            break;
        case '8':
            code |= 8 << shift;
            break;
        case '9':
            code |= 9 << shift;
            break;
        case 'a':
            code |= 10 << shift;
            break;
        case 'b':
            code |= 11 << shift;
            break;
        case 'c':
            code |= 12 << shift;
            break;
        case 'd':
            code |= 13 << shift;
            break;
        case 'e':
            code |= 14 << shift;
            break;
        case 'f':
            code |= 15 << shift;
            break;
        }
    }
    return code;
}

/* The inline commands of the text: "/bcRRGGBB/" sets the colour, "/ocRRGGBB/" the added colour (alpha
 * 0), "/trAA/" the opacity (AA / 255); the digits are hexadecimal (other characters count as 0).
 * Applies the command at `text` to `state` (NULL: only measures) and returns the number of characters
 * it takes after the '/' (0: not a command). */
/* @orig main_rel 0x00049B70 */
s8 font_parse_command(const char* text, FontPrintState* state) {
    u32 value = 0;
    const char* digits;
    s32 mode;
    s32 count;
    s32 shift;
    s8 length;
    s32 i;
    u32 digit;
    u8 c;

    if ((u8)text[0] != '/') {
        return 0;
    }
    c = (u8)text[1];
    if (c == 'b' || c == 'o') {
        mode = (c != 'b'); /* 0: "/bc" colour, 1: "/oc" added colour */
        digits = text + 2;
        if ((u8)text[2] != 'c') {
            return 0;
        }
        if ((u8)digits[7] != '/') {
            return 0;
        }
        count = 3;
        shift = 28;
        length = 9;
    } else if (c == 't') {
        digits = text + 2;
        if ((u8)text[2] != 'r') {
            return 0;
        }
        if ((u8)digits[3] != '/') {
            return 0;
        }
        mode = 2; /* "/tr" opacity */
        count = 1;
        shift = 4;
        length = 5;
    } else {
        return 0;
    }
    for (i = 0; i < count * 2; i++, shift -= 4) {
        switch ((u8)digits[i + 1]) {
        case '1': digit = 1; break;
        case '2': digit = 2; break;
        case '3': digit = 3; break;
        case '4': digit = 4; break;
        case '5': digit = 5; break;
        case '6': digit = 6; break;
        case '7': digit = 7; break;
        case '8': digit = 8; break;
        case '9': digit = 9; break;
        case 'A':
        case 'a': digit = 10; break;
        case 'B':
        case 'b': digit = 11; break;
        case 'C':
        case 'c': digit = 12; break;
        case 'D':
        case 'd': digit = 13; break;
        case 'E':
        case 'e': digit = 14; break;
        case 'F':
        case 'f': digit = 15; break;
        default: digit = 0; break;
        }
        value |= digit << shift;
    }
    switch (mode) {
    case 0:
        if (state != NULL) {
            /* the value is the console's big-endian GXColor word */
            state->color.r = (u8)(value >> 24);
            state->color.g = (u8)(value >> 16);
            state->color.b = (u8)(value >> 8);
            state->color.a = (u8)value;
        }
        break;
    case 1:
        if (state != NULL) {
            state->color_add.r = (u8)(value >> 24);
            state->color_add.g = (u8)(value >> 16);
            state->color_add.b = (u8)(value >> 8);
            state->color_add.a = (u8)value;
        }
        break;
    case 2:
        if (state != NULL) {
            state->alpha = (f32)value / 255.0f;
        }
        break;
    }
    return length;
}

/* The advance of character c: ' ' is space_scale cells wide; with FONT_PRINT_FLAG_KERN the fonts that
 * have a width table give (offset_x << 16 | width) of the character's entry; otherwise (and for the
 * characters not in the table) the cell width. */
/* @orig main_rel 0x00049F08 */
s32 font_char_width(u16 c, const FontPrintState* state, const FontInfo* font) {
    s32 width = font->char_w;
    const FontKernEntry* entry;
    const u8* chars;
    s32 found;

    if (c == ' ') {
        return (u32)((f32)font->char_w * state->space_scale);
    }
    if (!(state->flags & FONT_PRINT_FLAG_KERN)) {
        return width;
    }
    /* Only the fonts listed here have a width table; any other font keeps the cell width. */
    entry = NULL;
    found = 0;
    switch (state->font) {
    case 5:
        entry = s_font_kern_5;
        break;
    case 6:
        entry = s_font_kern_6;
        break;
    case 42:
        entry = s_font_kern_42;
        break;
    case 7:
        entry = s_font_kern_7;
        break;
    case 8:
        entry = s_font_kern_8;
        break;
    case 33:
        entry = s_font_kern_33;
        break;
    case 10:
        entry = s_font_kern_10;
        break;
    case 29:
        entry = s_font_kern_29;
        break;
    case 30:
        entry = s_font_kern_30;
        break;
    case 18:
        entry = s_font_kern_18;
        break;
    case 21:
        entry = s_font_kern_21;
        break;
    case 22:
        entry = s_font_kern_22;
        break;
    case 19:
        entry = s_font_kern_19;
        break;
    case 25:
        entry = s_font_kern_25;
        break;
    case 41:
        entry = s_font_kern_41;
        break;
    case 36:
        entry = s_font_kern_36;
        break;
    }
    if (entry == NULL) {
        return width;
    }
    /* Look for the character's entry; a table ends with an entry of width 0, and a character without an entry
     * keeps the cell width. */
    if (c > 0x80) {
        /* two-byte characters */
        for (; entry->width != 0; entry++) {
            chars = (const u8*)entry->chars;
            if (chars[0] >= 0x80 && c == (u16)((chars[0] << 8) | chars[1])) {
                found = 1;
                break;
            }
        }
    } else {
        for (; entry->width != 0; entry++) {
            chars = (const u8*)entry->chars;
            if (!(chars[0] > 0x80) && chars[0] == c) {
                found = 1;
                break;
            }
        }
    }
    if (found) {
        width = (s32)(((u32)entry->offset_x << 16) | (u32)entry->width);
    }
    return width;
}

/* Looks up character code c in the glyph list of an ARAM font: sprite->id becomes the glyph slot (-1:
 * not loaded, -2: not in the font), *width its advance (unchanged if not found) and *c 0 when the glyph
 * can be drawn (glyph sheets have a single cell). Returns the code's entry in the list (the terminator
 * if not found). Inlined twice by the original into font_print. */
static inline const u16* font_print_find_glyph(FontSprite* sprite, u16* c, s32* width, const FontPrintState* st,
                                               const FontInfo* font) {
    const u16* code = font->codes;
    s32 i = 0;

    sprite->id = (u32)-2;
    for (; *code != 0; i++, code++) {
        if (*code == *c) {
            *width = font_char_width(*c, st, font);
            sprite->id = (u32)(s32)font->slots[i];
            if ((s32)sprite->id != -1) {
                *c = 0;
            }
            break;
        }
    }
    return code;
}

/* Draws a text with the current settings (font_print_set_*) at the current position, which it
 * advances. Handles new lines, alignment, justification, the ruby text of the ruby mode, the inline
 * commands ("/..."), "c0xHHHH" character codes and the drop shadow; the text area is collected for
 * font_frame_draw / font_glow_frame_draw. */
/* @orig main_rel 0x0004A0D8 */
void font_print(const char* text) {
    FontPrintState* st;
    FontInfo* font;
    FontSprite sprite;
    FontPrintState saved;
    char ruby[0x20];
    const u16* code = NULL;
    s32 new_line;
    u16 c;
    s32 width;
    s32 col;
    s32 row;
    s32 index;
    s8 skip;
    u8 ruby_len;
    s16 line_chars;
    f32 line_width;
    f32 justify_gap;
    f32 last_x;
    f32 last_y;
    f32 offset_x;
    f32 advance;

    /* port: these keep their values from earlier characters in the original (registers); a character that
     * is not drawn still advances by the previous width, and the ruby text of a text that starts with a
     * ruby goes to an undefined position. Start them at 0. */
    width = 0;
    last_x = 0.0f;
    last_y = 0.0f;
    line_width = 0.0f;
    justify_gap = 0.0f;

    if (text == NULL && s_print_null_text_seen == 0) {
        s_print_null_text_seen = 1;
        return;
    }
    st = &s_print_state;
    font = &g_font_table[st->font];
    mem_set_fast(&sprite, 0, sizeof(sprite));
    sprite.id = (u32)font->bitmap_id;
    sprite.z = st->z;
    sprite.alpha = st->alpha;
    sprite.rot_z = st->rot_z;
    sprite.color = st->color;
    sprite.color_add = st->color_add;
    sprite.flags = st->sprite_flags | (st->flags & ~0xFu);
    if (font->bitmap_id == FONT_BITMAP_ARAM) {
        sprite.flags |= SPRITE_FLAG_GLYPH;
    }
    new_line = 1;
    switch (st->align & FONT_ALIGN_Y_MASK) {
    case 0:
        break;
    case FONT_ALIGN_MIDDLE:
        st->y -= font_get_text_height(text) * 0.5f;
        break;
    case FONT_ALIGN_BOTTOM:
        st->y -= font_get_text_height(text);
        break;
    }

    for (; *text != 0; text++) {
        if (st->flags & FONT_PRINT_FLAG_Z_STEP) {
            sprite.z += 0.01f;
        }
        if (new_line != 0) {
            new_line = 0;
            line_width = font_get_line_width(text);
            line_chars = (s16)font_get_line_chars(text);
            if ((st->align & FONT_ALIGN_JUSTIFY) && (f32)st->justify_width > line_width) {
                justify_gap = ((f32)st->justify_width - line_width) / (f32)(line_chars - 1);
            } else {
                justify_gap = 0.0f;
            }
        }
        c = (u8)*text;
        if ((st->flags & FONT_PRINT_FLAG_UPPERCASE) && c >= 'a' && c <= 'z') {
            c = (u8)*text - 0x20;
        }

        if (c >= 0x80) {
            /* a two-byte Shift-JIS character */
            text++;
            c = (u16)((c << 8) | (u8)*text);
            if (c == 0x8140) {
                /* full-width space */
                width = font_char_width(c, st, font);
                st->x += st->char_gap + (f32)(u16)width * st->scale_x;
                continue;
            }
            code = font_print_find_glyph(&sprite, &c, &width, st, font);
        } else {
            if ((sprite.flags & SPRITE_FLAG_GLYPH) && c != '\n' && c != ' ' &&
                (s_ruby.enabled == 0 || (c != '[' && c != ']'))) {
                c = font_parse_char(text);
                if (c >= 0x80) {
                    text += 6;
                } else if (c == '/' && (skip = font_parse_command(text, st)) != 0) {
                    text += skip;
                    sprite.color = st->color;
                    sprite.color_add = st->color_add;
                    continue;
                } else {
                    c = font_ascii_to_sjis(c);
                }
            }
            if (c >= 0x80) {
                code = font_print_find_glyph(&sprite, &c, &width, st, font);
            } else {
                if (c == '/' && (skip = font_parse_command(text, st)) != 0) {
                    text += skip;
                    sprite.color = st->color;
                    sprite.color_add = st->color_add;
                    continue;
                }
                width = font_char_width(c, st, font);
                if (c == '\n') {
                    new_line = 1;
                    st->x = st->line_x;
                    st->y += st->line_gap + (f32)font->char_h * st->scale_y;
                    continue;
                }
                if (c == ' ') {
                    st->x += st->char_gap + (f32)(u16)width * st->scale_x;
                    continue;
                }
                if (s_ruby.enabled != 0 && c == '[') {
                    /* ruby text: [text] is drawn at half size centred above the previous character */
                    ruby_len = 0;
                    do {
                        text++;
                        c = font_parse_char(text);
                        if (c >= 0x80) {
                            mem_copy_fast(&ruby[ruby_len], text, 2);
                            text++;
                            ruby_len += 2;
                        } else if (c != ']') {
                            ruby[ruby_len++] = *text;
                        }
                    } while (c != ']');
                    ruby[ruby_len] = 0;
                    if (s_font_ruby_display != 0) {
                        mem_copy_fast(&saved, st, sizeof(saved));
                        /* inlined setters (font_print_set_gap, _pos, _align, _z, _space_scale, _scale) */
                        st->char_gap = 0.0f;
                        st->line_gap = 0.0f;
                        st->x = last_x;
                        st->line_x = last_x;
                        st->align = FONT_ALIGN_CENTER | FONT_ALIGN_BOTTOM;
                        st->space_scale = 1.0f;
                        s_ruby.enabled = 0;
                        st->z = saved.z - 0.01f;
                        st->y = (last_y - 1.0f) + s_ruby.offset_y;
                        st->scale_x = (0.5f * saved.scale_x) / g_font_table[saved.font].scale *
                                      g_font_table[st->font].scale;
                        st->scale_y = (0.5f * saved.scale_y) / g_font_table[saved.font].scale *
                                      g_font_table[st->font].scale;
                        font_print(ruby);
                        s_ruby.enabled = 1;
                        mem_copy_fast(st, &saved, sizeof(saved));
                    }
                    continue;
                }
                if ((s32)c < font->first_char || (s32)c > font->last_char) {
                    /* not on the sheet: only the space */
                    st->x += st->char_gap + (f32)(u16)width * st->scale_x;
                    continue;
                }
            }
        }

        /* draw the character */
        if ((s32)sprite.id >= 0) {
            if (sprite.flags & SPRITE_FLAG_GLYPH) {
                sprite.id = ((u32)(u8)st->style << 24) | ((u32)(u8)st->font << 16) | (u16)sprite.id;
            }
            index = (s32)c - font->first_char;
            row = index / (s8)font->columns;
            col = index - row * (s8)font->columns;
            if ((st->align & FONT_ALIGN_X_MASK) == FONT_ALIGN_RIGHT) {
                sprite.x = st->x - line_width;
            } else if ((st->align & FONT_ALIGN_X_MASK) == FONT_ALIGN_CENTER) {
                sprite.x = st->x - line_width * 0.5f;
            } else {
                sprite.x = st->x;
            }
            last_y = st->y;
            offset_x = (f32)(s16)((u32)width >> 16) * st->scale_x;
            sprite.x = sprite.x - offset_x;
            last_x = sprite.x + 0.5f * (st->scale_x * (f32)(u16)width);
            advance = (f32)(u16)width;
            sprite.y = st->y;
            sprite.u0 = font->cell_u * (f32)col;
            sprite.v0 = font->cell_v * (f32)row;
            sprite.u1 = sprite.u0 + font->cell_u;
            sprite.v1 = sprite.v0 + font->cell_v;
            sprite.scale_x = st->scale_x * font->cell_u;
            sprite.scale_y = st->scale_y * font->cell_v;
            if (st->vertex_func != NULL) {
                sprite.vertex_func = st->vertex_func;
                sprite.vertex_param = st->vertex_param;
                sprite.flags |= SPRITE_FLAG_VERTEX_FUNC;
            }
            if (s_text_bounds.active != 0) {
                sprite.x += offset_x;
                font_text_bounds_add(&sprite, st, font, advance);
                sprite.x -= offset_x;
            }
            if (s_glow_bounds.active != 0) {
                sprite.x += offset_x;
                font_glow_bounds_add(&sprite, st, font, advance);
                sprite.x -= offset_x;
            }
            /* the Greek letters are not intensity images */
            if (code != NULL && *code >= 0x839F && *code <= 0x83B8) {
                sprite.flags |= SPRITE_FLAG_NO_INTENSITY;
            } else {
                sprite.flags &= ~SPRITE_FLAG_NO_INTENSITY;
            }
            if ((sprite.flags & SPRITE_FLAG_GLYPH) && (st->flags & FONT_PRINT_FLAG_SHADOW)) {
                sprite.x += (f32)st->shadow_dx;
                sprite.z += 0.02f;
                sprite.y += (f32)st->shadow_dy;
                sprite.alpha = st->alpha * st->shadow_alpha;
                sprite.color = (GXColor){0x00, 0x00, 0x00, 0x00};
                font_print_glyph(&sprite);
                sprite.x -= (f32)st->shadow_dx;
                sprite.alpha = st->alpha;
                sprite.z -= 0.02f;
                sprite.y -= (f32)st->shadow_dy;
                sprite.color = st->color;
            }
            font_print_glyph(&sprite);
        }
        st->x += justify_gap + (st->char_gap + (f32)(u16)width * st->scale_x);
    }

    switch (st->align & FONT_ALIGN_Y_MASK) {
    case 0:
        break;
    case FONT_ALIGN_MIDDLE:
        st->y += font_get_text_height(text) * 0.5f;
        break;
    case FONT_ALIGN_BOTTOM:
        st->y += font_get_text_height(text);
        break;
    }
}

/* Draws one character sprite of font_print: mapped onto the viewport (fit_viewport), clipped, then
 * queued (queue) or drawn at once (glyphs inside the caller's 2D setup when in_2d). */
/* @orig main_rel 0x0004AC20 */
void font_print_glyph(const FontSprite* sprite) {
    FontSprite copy = *sprite;
    FontPrintState* st = &s_print_state;
    BOOL inside;

    if (st->fit_viewport) {
        copy.x = sprite_viewport_x(copy.x);
        copy.y = sprite_viewport_y(copy.y);
        copy.scale_x = sprite_viewport_scale_x(copy.scale_x);
        copy.scale_y = sprite_viewport_scale_y(copy.scale_y);
    }
    if (st->clip_enable) {
        /* inlined range tests */
        if (copy.x > (f32)(st->clip_x + st->clip_w)) {
            inside = FALSE;
        } else if (copy.x < (f32)st->clip_x) {
            inside = FALSE;
        } else {
            inside = TRUE;
        }
        if (!inside) {
            return;
        }
        if (copy.y > (f32)(st->clip_y + st->clip_h)) {
            inside = FALSE;
        } else if (copy.y < (f32)st->clip_y) {
            inside = FALSE;
        } else {
            inside = TRUE;
        }
        if (!inside) {
            return;
        }
    }
    if (st->queue) {
        sprite_put(&copy);
    } else if (copy.flags & SPRITE_FLAG_GLYPH) {
        if (!st->in_2d) {
            sprite_begin_2d();
        }
        tex_spr_put_sub(&copy);
        if (!st->in_2d) {
            sprite_end_2d();
        }
    } else {
        sprite_draw(&copy);
    }
}

/* font_print of a printf-formatted text. */
/* @orig main_rel 0x0004AE0C */
void font_printf(const char* format, ...) {
    char text[0x200];
    va_list args;

    va_start(args, format);
    /* port: vsnprintf; the original vsprintf has no bound */
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    font_print(text);
}

/* Vertical offset of the ruby text (see FontRubyMode; the name is from an earlier reading). */
/* @orig main_rel 0x0004AEB4 */
void font_set_spacing(f32 spacing) {
    s_ruby.offset_y = spacing;
}

/* Ruby mode on / off for the following text (see FontRubyMode; the offset goes back to 0); returns
 * the previous setting. */
/* @orig main_rel 0x0004AEC0 */
s32 font_set_proportional(s32 on) {
    s32 old = s_ruby.enabled;

    s_ruby.offset_y = 0.0f;
    s_ruby.enabled = on;
    return old;
}

/* Whether the ruby text is drawn at all (the ruby offset goes back to 0); returns the previous setting. */
/* @orig main_rel 0x0004AEE8 */
s32 font_set_ruby_display(s32 on) {
    s32 old = s_font_ruby_display;

    s_ruby.offset_y = 0.0f;
    s_font_ruby_display = on;
    return old;
}

/* font_print with the ruby mode on for this call. */
/* @orig main_rel 0x0004AF10 */
void font_print_ruby(const char* text) {
    s32 old = font_set_proportional(TRUE); /* inlined in the original */

    font_print(text);
    s_ruby.enabled = old;
}

/* font_printf with the ruby mode on for this call. */
/* @orig main_rel 0x0004AF64 */
void font_printf_ruby(const char* format, ...) {
    char text[0x200];
    va_list args;
    s32 old = s_ruby.enabled;

    va_start(args, format);
    /* port: vsnprintf; the original vsprintf has no bound */
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    font_set_proportional(TRUE); /* inlined in the original */
    font_print(text);
    s_ruby.enabled = old;
}

/* Width of the first line of a text. */
/* @orig main_rel 0x0004B040 */
f32 font_get_line_width(const char* text) {
    return font_measure(FONT_MEASURE_LINE_WIDTH, text);
}

/* Width of the widest line of a text. */
/* @orig main_rel 0x0004B068 */
f32 font_get_text_width(const char* text) {
    return font_measure(FONT_MEASURE_WIDTH, text);
}

/* Height of a text: its lines and the line gaps between them. */
/* @orig main_rel 0x0004B090 */
f32 font_get_text_height(const char* text) {
    FontInfo* font = &g_font_table[s_print_state.font];
    s32 gaps;
    s32 lines;

    gaps = (font_get_line_count(text) - 1 > 0) ? font_get_line_count(text) - 1 : 0;
    lines = font_get_line_count(text);
    return s_print_state.scale_y * (font->scale * (f32)(font->char_h * lines)) +
           s_print_state.line_gap * (f32)gaps;
}

/* Number of lines of a text (1 for the bitmap fonts, see font_measure). */
/* @orig main_rel 0x0004B16C */
s32 font_get_line_count(const char* text) {
    return (s32)font_measure(FONT_MEASURE_LINES, text);
}

/* Number of characters of the first line of a text. */
/* @orig main_rel 0x0004B1A0 */
s32 font_get_line_chars(const char* text) {
    return (s32)font_measure(FONT_MEASURE_LINE_CHARS, text);
}

/* Measures a text with the current font settings (FONT_MEASURE_*; -1 for an unknown mode). The ruby
 * text and the inline commands do not count. */
/* @orig main_rel 0x0004B1D4 */
f32 font_measure(s32 mode, const char* text) {
    FontPrintState* st = &s_print_state;
    FontInfo* font;
    const char* p;
    f32 max_width = 0.0f;
    f32 line_width = -st->char_gap;
    s32 width = 0;
    s32 chars = 0;
    s32 max_chars = 0;
    s32 lines = 1;
    s32 measure_width = FALSE;
    s32 count_chars = FALSE;
    s32 count_lines = FALSE;
    s32 all_lines = FALSE;
    s32 line_pending = FALSE;
    s32 i;
    s8 skip;
    u16 c;

    if (text == NULL && s_print_null_text_seen == 0) {
        s_print_null_text_seen = 1;
        return max_width;
    }
    switch (mode) {
    case FONT_MEASURE_LINE_WIDTH:
        measure_width = TRUE;
        break;
    case FONT_MEASURE_WIDTH:
        measure_width = TRUE;
        all_lines = TRUE;
        break;
    case FONT_MEASURE_LINES:
        count_lines = TRUE;
        break;
    case FONT_MEASURE_LINE_CHARS:
        count_chars = TRUE;
        break;
    case FONT_MEASURE_MAX_CHARS:
        count_chars = TRUE;
        all_lines = TRUE;
        break;
    }

    font = &g_font_table[st->font];
    for (i = 0; (p = &text[i], *p != 0); i++) {
        c = (u8)*p;
        if ((st->flags & FONT_PRINT_FLAG_UPPERCASE) && c >= 'a' && c <= 'z') {
            c = (u8)*p - 0x20;
        }
        if (line_pending) {
            line_pending = FALSE;
            lines++;
        }
        if (measure_width) {
            width = (u16)font_char_width(c, st, font);
        }
        if (c >= 0x80) {
            /* a two-byte character: only its width (c keeps the first byte) */
            i++;
            if (measure_width) {
                width = (u16)font_char_width((u16)((c << 8) | (u8)text[i]), st, font);
            }
        } else if (font->bitmap_id == FONT_BITMAP_ARAM) {
            c = font_parse_char(p);
            if (c >= 0x80) {
                i += 6;
            } else if (c == '/' && (skip = font_parse_command(p, NULL)) != 0) {
                i += skip;
                continue;
            } else {
                c = font_ascii_to_sjis(c);
            }
            if (s_ruby.enabled != 0 && c == '[') {
                /* the ruby text */
                for (p = &text[i]; *p != ']'; i++, p++) {
                }
                continue;
            }
            if (c == '\n') {
                if (count_lines) {
                    line_pending = TRUE;
                } else {
                    if (!all_lines) {
                        break;
                    }
                    if (measure_width) {
                        max_width = (max_width > line_width) ? max_width : line_width;
                        line_width = -st->char_gap;
                    } else if (count_chars) {
                        max_chars = (max_chars > chars) ? max_chars : chars;
                        chars = 0;
                    }
                    continue;
                }
            }
            if (measure_width) {
                width = (u16)font_char_width(c, st, font);
            }
        } else {
            if (c == '/' && (skip = font_parse_command(p, NULL)) != 0) {
                i += skip;
                continue;
            }
            if (s_ruby.enabled != 0 && c == '[') {
                for (p = &text[i]; *p != ']'; i++, p++) {
                }
                continue;
            }
            if (c == '\n') {
                /* the line count stops at the first line with the bitmap fonts */
                if (count_lines) {
                    break;
                }
                if (!all_lines) {
                    break;
                }
                if (measure_width) {
                    max_width = (max_width > line_width) ? max_width : line_width;
                    line_width = -st->char_gap;
                } else if (count_chars) {
                    max_chars = (max_chars > chars) ? max_chars : chars;
                    chars = 0;
                }
                continue;
            }
        }
        if (measure_width) {
            line_width += st->char_gap + st->scale_x * ((f32)width * font->scale);
        } else if (count_chars) {
            chars++;
        }
    }

    if (all_lines) {
        if (measure_width) {
            max_width = (max_width > line_width) ? max_width : line_width;
        } else if (count_chars) {
            max_chars = (max_chars > chars) ? max_chars : chars;
        }
    }
    switch (mode) {
    case FONT_MEASURE_LINE_WIDTH:
        return line_width;
    case FONT_MEASURE_WIDTH:
        return max_width;
    case FONT_MEASURE_LINES:
        return (f32)lines;
    case FONT_MEASURE_LINE_CHARS:
        return (f32)chars;
    case FONT_MEASURE_MAX_CHARS:
        return (f32)max_chars;
    default:
        return -1.0f;
    }
}

/* Adds a character sprite (its advance `width` pixels before scaling) to the area of
 * font_frame_draw. (The tests are written as on the console, where a NaN position is taken.) */
/* @orig main_rel 0x0004B6D4 */
void font_text_bounds_add(const FontSprite* sprite, const FontPrintState* state, const FontInfo* font, f32 width) {
    f32 v;

    if (!(sprite->x >= s_text_bounds.min_x)) {
        s_text_bounds.min_x = sprite->x;
    }
    v = sprite->x + width * state->scale_x;
    if (!(v <= s_text_bounds.max_x)) {
        s_text_bounds.max_x = v;
    }
    if (!(sprite->y >= s_text_bounds.min_y)) {
        s_text_bounds.min_y = sprite->y;
    }
    v = sprite->y + (f32)font->char_h * state->scale_y;
    if (!(v <= s_text_bounds.max_y)) {
        s_text_bounds.max_y = v;
    }
}

/* The same for the area of font_glow_frame_draw. */
/* @orig main_rel 0x0004B788 */
void font_glow_bounds_add(const FontSprite* sprite, const FontPrintState* state, const FontInfo* font, f32 width) {
    f32 v;

    if (!(sprite->x >= s_glow_bounds.min_x)) {
        s_glow_bounds.min_x = sprite->x;
    }
    v = sprite->x + width * state->scale_x;
    if (!(v <= s_glow_bounds.max_x)) {
        s_glow_bounds.max_x = v;
    }
    if (!(sprite->y >= s_glow_bounds.min_y)) {
        s_glow_bounds.min_y = sprite->y;
    }
    v = sprite->y + (f32)font->char_h * state->scale_y;
    if (!(v <= s_glow_bounds.max_y)) {
        s_glow_bounds.max_y = v;
    }
}

/* sprintf(dst, format, n) with n = strlen(str) + the number of characters of the first line of
 * text + strlen(str). */
/* @orig main_rel 0x0004B83C */
void font_format_width(char* dst, const char* format, const char* text, const char* str) {
    s32 len = (s32)strlen(str);

    sprintf(dst, format, len + (s32)font_measure(FONT_MEASURE_LINE_CHARS, text + len));
}

/* ARQ callback of the font file transfer to ARAM. */
/* @orig main_rel 0x0004B8BC */
static void font_aram_load_done(ARQRequest* request) {
    (void)request;
    s_aram_load_busy = 0;
}

/* ARQ callback of a glyph transfer from ARAM. */
/* @orig main_rel 0x0004B8CC */
static void font_aram_read_done(ARQRequest* request) {
    (void)request;
    s_aram_read_busy = 0;
}

/* Copies ./font/fnt_asc_24x24.bin to ARAM (FONT_ARAM_ADDR) through a buffer taken from the top of the
 * arena (given back afterwards). */
/* @orig main_rel 0x0004B8DC */
void font_aram_init(void) {
    AvFile file;
    void* arena_hi;
    void* buf;
    u32 size;
    u32 chunk_size;

    arena_hi = OSGetArenaHi();
    if (!avfile_open(FONT_ARAM_FILE, &file)) {
        OSReport("dvdopen err %s\n", FONT_ARAM_FILE);
        GAME_PANIC_AT("font.c", 2679, "Stopped...\n");
    }
    size = (avfile_get_length(&file) + 0x1F) & ~0x1Fu;
    buf = OSAllocFromArenaHi(size, 32);
    avfile_read(&file, buf, (s32)size, 0);
    chunk_size = ARQGetChunkSize();
    while (ARGetDMAStatus() != 0) {
    }
    ARQSetChunkSize(size);
    s_aram_load_busy = 1;
    DCFlushRange(buf, size);
    ARQPostRequest(&s_aram_request, 1, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH, (uintptr_t)buf, FONT_ARAM_ADDR,
                   size, font_aram_load_done);
    while (s_aram_load_busy != 0) {
        /* port: safe point - the ARQ callback runs as a posted event */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    ARQSetChunkSize(chunk_size);
    OSSetArenaHi(arena_hi);
}

/* Reads the image of glyph `index` of the ARAM font `font_id` into dst (FontInfo.glyph_size bytes). */
/* @orig main_rel 0x0004BA24 */
void font_aram_read_glyph(u8 font_id, s32 index, void* dst) {
    u32 size;
    u32 src;
    u32 chunk_size;

    if (font_id >= FONT_NUM) {
        OSReport("Type = %d (Max %d)\n", font_id, FONT_NUM);
        GAME_PANIC_AT("font.c", 2740, "Font Type Error");
    }
    size = g_font_table[font_id].glyph_size;
    src = s_font_aram_base[font_id] + FONT_ARAM_ADDR + size * (u32)index;
    chunk_size = ARQGetChunkSize();
    ARQSetChunkSize(32);
    s_aram_read_busy = 1;
    while (ARGetDMAStatus() != 0) {
    }
    DCInvalidateRange(dst, size);
    ARQPostRequest(&s_aram_request, 1, ARQ_TYPE_ARAM_TO_MRAM, ARQ_PRIORITY_HIGH, src, (uintptr_t)dst, size,
                   font_aram_read_done);
    while (s_aram_read_busy != 0) {
        /* port: safe point - the ARQ callback runs as a posted event */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    ARQSetChunkSize(chunk_size);
}

/* Loads every glyph of an ARAM font that is not loaded yet from the main heap (inlined twice by the
 * original, into font_test_init and font_test_update). */
static inline void font_test_load_font(s32 font_id) {
    FontInfo* font = &g_font_table[font_id];
    const u16* code;
    s32 i;

    if (font->bitmap_id != FONT_BITMAP_ARAM) {
        return;
    }
    for (i = 0, code = font->codes; *code != 0; i++, code++) {
        if (font->slots[i] == -1) {
            font_glyph_load(i, font_id, font, FALSE);
        }
    }
}

/* Start of the font test screen: font 3, forgets the glyphs of every ARAM font that came from the main
 * heap (without freeing them), counts the glyphs of the ARAM fonts and loads the shown font. */
/* @orig main_rel 0x0004BB5C */
void font_test_init(void) {
    FontTest* t = &s_font_test;
    FontInfo* old = &g_font_table[t->font];
    FontInfo* font;
    s32 i;
    s32 j;

    t->prev_font = 3;
    t->font = 3;
    t->proportional = 0;
    t->style = 0;
    t->page = 0;
    t->cursor = 0;
    font = g_font_table;
    for (i = 0; i < FONT_NUM; i++, font++) {
        s_font_glyph_num[i] = 0;
        if (font->bitmap_id == FONT_BITMAP_ARAM) {
            for (j = 0; font->codes[j] != 0; j++) {
                if (font->slots[j] != -1 && s_glyph_heaps[font->slots[j]] != -1) {
                    font->slots[j] = -1;
                }
                s_font_glyph_num[i]++;
            }
        }
    }
    /* the test looks at the font shown before the reset (the bitmap category of that one is loaded) */
    if (old->bitmap_id == FONT_BITMAP_ARAM) {
        font_test_load_font(t->font);
    } else {
        bitmap_load_ctgr((u16)((u32)old->bitmap_id >> 8));
    }
}

/* The font test screen's exit step: empty. */
/* @orig main_rel 0x0004BD48 */
void font_test_exit(void) {
}

/* One frame of the font test screen: left / right select the font (loading its images), down / up the
 * page of an ARAM font, the C stick the character, X switches proportional printing and Y the glyph
 * style of the ARAM fonts, START goes back to the test menu; then draws the screen. */
/* @orig main_rel 0x0004BD4C */
void font_test_update(void) {
    FontTest* t = &s_font_test;
    FontInfo* font = &g_font_table[t->font];
    s32 cols;
    s32 rows;
    s32 old_font;
    s32 count;
    s32 old_cursor;

    /* An ARAM font is shown 16 characters by 8 per page, the others by the font's own columns and rows. */
    if (font->bitmap_id == FONT_BITMAP_ARAM) {
        cols = 16;
        rows = 8;
    } else {
        cols = (s8)font->columns;
        rows = (s8)font->rows;
    }
    /* Right / left: the next / previous font, wrapping around; a new font starts on page 0. */
    old_font = t->font;
    if (g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) {
        t->font++;
        if (t->font > FONT_NUM - 1) {
            t->font = 0;
        }
    }
    if (g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) {
        t->font--;
        if (t->font < 0) {
            t->font = FONT_NUM - 1;
        }
    }
    font = &g_font_table[t->font];
    if (old_font != t->font) {
        t->page = 0;
        if (font->bitmap_id == FONT_BITMAP_ARAM) {
            font_glyph_unload(t->prev_font);
            font_test_load_font(t->font);
        } else {
            bitmap_unload_ctgr((u16)((u32)g_font_table[t->prev_font].bitmap_id >> 8));
            bitmap_load_ctgr((u16)((u32)font->bitmap_id >> 8));
        }
        t->prev_font = t->font;
    }
    /* ARAM fonts: down / up the next / previous page, wrapping around; a page change moves the cursor to the
     * page's first character unless the cursor is already on that page. */
    if (font->bitmap_id == FONT_BITMAP_ARAM) {
        s32 per_page = cols * rows;
        s32 last_page = s_font_glyph_num[t->font] / per_page;
        s32 old_page = t->page;

        if (g_pad_buttons_all.repeat & PAD_BUTTON_DOWN) {
            t->page++;
            if (t->page > last_page) {
                t->page = 0;
            }
        }
        if (g_pad_buttons_all.repeat & PAD_BUTTON_UP) {
            t->page--;
            if (t->page < 0) {
                t->page = (s8)last_page;
            }
        }
        if (old_page != t->page && t->page != t->cursor / per_page) {
            t->cursor = t->page * per_page;
        }
    }
    /* C stick: right / left move the cursor one character, down / up one row, wrapping around; the page then
     * follows the cursor. */
    old_cursor = t->cursor;
    if (font->bitmap_id == FONT_BITMAP_ARAM) {
        count = s_font_glyph_num[t->font];
    } else {
        count = font->last_char + 1;
    }
    if (g_pad_buttons_all.stick_repeat & PAD_SUBSTICK_RIGHT) {
        t->cursor++;
        if (t->cursor > count - 1) {
            t->cursor = 0;
        }
    }
    if (g_pad_buttons_all.stick_repeat & PAD_SUBSTICK_LEFT) {
        t->cursor--;
        if (t->cursor < 0) {
            t->cursor = count - 1;
        }
    }
    if (g_pad_buttons_all.stick_repeat & PAD_SUBSTICK_DOWN) {
        t->cursor += cols;
        if (t->cursor > count - 1) {
            t->cursor = t->cursor % cols;
        }
    }
    if (g_pad_buttons_all.stick_repeat & PAD_SUBSTICK_UP) {
        t->cursor -= cols;
        if (t->cursor < 0) {
            t->cursor = t->cursor % cols + ((count - 1) / cols + 1) * cols;
        }
        if (t->cursor > count - 1) {
            t->cursor -= cols;
        }
    }
    if (old_cursor != t->cursor) {
        s32 page = t->cursor / (cols * rows);

        if (t->page != page) {
            t->page = (s8)page;
        }
    }
    /* ARAM fonts: X switches proportional printing on / off, Y steps through the 6 glyph styles. */
    if (font->bitmap_id == FONT_BITMAP_ARAM) {
        if (g_pad_buttons_all.pressed & PAD_BUTTON_X) {
            t->proportional ^= 1;
        }
        if (g_pad_buttons_all.pressed & PAD_BUTTON_Y) {
            t->style++;
            if (t->style == 6) {
                t->style = 0;
            }
        }
    }
    if (g_pad_buttons_all.pressed & PAD_BUTTON_START) {
        g_game_next_submode = SMD_TEST_MENU;
    }
    font_test_draw();
}

/* Draws character c of the current bitmap font at the print position without advancing it (font_test_draw
 * shows the codes 0 and '\n', which font_print does not draw, this way; inlined twice by the original). */
static inline void font_test_put_char(s32 c) {
    FontPrintState* st = &s_print_state;
    FontInfo* font = &g_font_table[st->font];
    FontSprite sprite;
    s32 index = c - font->first_char;
    s32 row = index / (s8)font->columns;
    s32 col = index - row * (s8)font->columns;

    /* port: the original leaves the fields that are not set below uninitialised */
    memset(&sprite, 0, sizeof(sprite));
    sprite.id = (u32)font->bitmap_id;
    sprite.x = st->x;
    sprite.y = st->y;
    sprite.z = st->z;
    sprite.scale_x = st->scale_x * font->cell_u;
    sprite.scale_y = st->scale_y * font->cell_v;
    sprite.u0 = font->cell_u * (f32)col;
    sprite.v0 = font->cell_v * (f32)row;
    sprite.u1 = sprite.u0 + font->cell_u;
    sprite.v1 = sprite.v0 + font->cell_v;
    sprite.rot_z = st->rot_z;
    sprite.alpha = st->alpha;
    sprite.flags = st->sprite_flags | (st->flags & ~0xFu);
    sprite.color = st->color;
    sprite.color_add = st->color_add;
    if (st->vertex_func != NULL) {
        sprite.flags |= SPRITE_FLAG_VERTEX_FUNC;
        sprite.vertex_func = st->vertex_func;
    }
    font_print_glyph(&sprite); /* inlined in the original */
}

/* Draws the font test screen: the help text (debug print), the characters of the font (an ARAM font one
 * page of 16 x 8 glyphs: white the ones of asc_24x24, grey the others, "・" the ones not loaded), the
 * selected one yellow and again at twice the size, and its code. */
/* @orig main_rel 0x0004C16C */
void font_test_draw(void) {
    static const GXColor white = {0xFF, 0xFF, 0xFF, 0x00};
    static const GXColor grey = {0x80, 0x80, 0x80, 0x00};
    static const GXColor yellow = {0xFF, 0xFF, 0x00, 0x00};
    static const GXColor red = {0xFF, 0x00, 0x00, 0x00};
    static const GXColor black = {0x00, 0x00, 0x00, 0x00};
    FontTest* t = &s_font_test;
    FontPrintState* st = &s_print_state;
    FontInfo* font = &g_font_table[t->font];
    s32 cols;
    s32 rows;
    s32 i;

    if (font->bitmap_id == FONT_BITMAP_ARAM) {
        cols = 16;
        rows = 8;
    } else {
        cols = (s8)font->columns;
        rows = (s8)font->rows;
    }
    print_locate(1, 3);
    if (font->bitmap_id == FONT_BITMAP_ARAM) {
        print_printf("\"%s\" %12s %d/%d\n", s_font_test_names[t->font], s_font_test_style_names[t->style], t->style,
                     5);
    } else {
        print_printf("\"%s\"\n", s_font_test_names[t->font]);
    }
    print_puts("\n");
    print_puts("LR:font select\n");
    if (font->bitmap_id == FONT_BITMAP_ARAM) {
        print_puts("DU:page next/prev\n");
    }
    print_puts("3D:charactor select\n"); /* sic (the original string) */
    if (font->bitmap_id == FONT_BITMAP_ARAM) {
        print_puts("X :fixed/proportional\n");
        print_puts("Y :style change\n");
    }

    /* inlined setters in the original */
    font_print_reset();
    font_print_set_font(t->font);
    font_print_set_pos(320.0f - font->scale * (f32)(font->char_w * cols) * 0.5f, 150.0f);
    if (t->proportional != 0) {
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
    }
    font_print_set_style((u8)t->style);

    if (font->bitmap_id == FONT_BITMAP_ARAM) {
        s32 per_page = cols * rows;
        const u16* code;
        char glyph[3];
        s32 j;

        font_frame_begin(); /* inlined in the original */
        glyph[2] = 0;
        for (i = 0, code = font->codes; *code != 0; i++, code++) {
            if (i < t->page * per_page) {
                continue;
            }
            if (i >= per_page + t->page * per_page) {
                break;
            }
            glyph[0] = (char)(u8)(*code >> 8);
            glyph[1] = (char)(u8)*code;
            font_print_set_color(grey);
            for (j = 0; j < FONT_GLYPH_NUM; j++) {
                if (*code == s_ascii_font_codes[j]) {
                    font_print_set_color(white);
                }
            }
            if (t->cursor == i) {
                font_print_set_color(yellow);
            }
            if (font->slots[i] == -1) {
                font_print("\x81\x45"); /* "・" */
                font_print_set_font(t->font);
            } else {
                font_print(glyph);
            }
            if (cols - 1 == i % cols) {
                font_print("\n");
            }
            font_print_set_color(white);
        }
        s_text_bounds.active = 0;
        st->flags &= ~FONT_PRINT_FLAG_KERN;
        if (font->slots[t->cursor] != -1) {
            u16 c = font->codes[t->cursor];

            glyph[0] = (char)(u8)(c >> 8);
            glyph[1] = (char)(u8)c;
            font_print_set_pos(12.0f, 150.0f);
            font_print_set_scale(2.0f, 2.0f);
            font_print(glyph);
        }
        font_print_set_font(3);
        font_print_set_pos(12.0f, (f32)(font->char_h * 2 + 162));
        font_print_set_scale(1.0f, 1.0f);
        font_printf("%X\n", font->codes[t->cursor]);
        if (font->slots[t->cursor] == -1) {
            font_print("is no load.\n");
        } else {
            font_printf("aram:%d\n", font->slots[t->cursor]);
        }
        font_printf("\npage:%d/%d\n", t->page, s_font_glyph_num[t->font] / per_page);
    } else {
        char ch[2];
        s32 c;

        font_frame_begin(); /* inlined in the original */
        ch[1] = 0;
        for (i = 0, c = font->first_char; c < font->last_char + 1; c++, i++) {
            if (t->cursor == c) {
                font_print_set_color(yellow);
            }
            if (c == 0) {
                font_print_set_color_add(red);
                font_test_put_char(0);
                font_print(" ");
            } else if (c == '\n') {
                font_print_set_color_add(red);
                font_test_put_char('\n');
                font_print(" ");
            } else {
                ch[0] = (char)c;
                font_print(ch);
            }
            if (cols - 1 == i % cols) {
                font_print("\n");
            }
            font_print_set_color(white);
            font_print_set_color_add(black);
        }
        s_text_bounds.active = 0;
        st->flags &= ~FONT_PRINT_FLAG_KERN;
        ch[0] = (char)t->cursor;
        font_print_set_pos(12.0f, 150.0f);
        font_print_set_scale(2.0f, 2.0f);
        font_print(ch);
        font_print_set_font(3);
        font_print_set_pos(12.0f, (f32)(font->char_h * 2 + 162));
        font_print_set_scale(1.0f, 1.0f);
        font_printf("%X", t->cursor);
    }
}

/* Size of a character cell of the current font in pixels. */
/* @orig main_rel 0x0004CDE4 */
void font_print_get_cell_size(f32* width, f32* height) {
    FontInfo* font = &g_font_table[s_print_state.font];

    *width = (f32)font->char_w;
    *height = (f32)font->char_h;
}

/* Prints a text squeezed horizontally (for this call only) so that its widest line, with the character
 * gaps, is at most max_width pixels wide. */
/* @orig main_rel 0x0004CE48 */
void font_print_fit_width(const char* text, f32 max_width) {
    FontPrintState* st = &s_print_state;
    f32 saved_scale_x = st->scale_x;
    f32 width = font_measure(FONT_MEASURE_WIDTH, text);
    s32 chars = (s32)font_measure(FONT_MEASURE_LINE_CHARS, text);

    width = width + s_print_state.char_gap * (f32)(chars - 1);
    if (width > max_width) {
        st->scale_x = st->scale_x * (max_width / width);
    }
    font_print(text);
    st->scale_x = saved_scale_x;
}

/* font_print_fit_width of a printf-formatted text (inlined in the original).
 * port: max_width is an f32 in the original (see font.h). */
/* @orig main_rel 0x0004CF3C */
void font_printf_fit_width(const char* format, f64 max_width, ...) {
    FontPrintState* st = &s_print_state;
    char text[0x200];
    va_list args;
    f32 max_w = (f32)max_width;
    f32 saved_scale_x;
    f32 width;
    s32 chars;

    va_start(args, max_width);
    /* port: vsnprintf; the original vsprintf has no bound */
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    saved_scale_x = st->scale_x;
    width = font_measure(FONT_MEASURE_WIDTH, text);
    chars = (s32)font_measure(FONT_MEASURE_LINE_CHARS, text);
    width = width + st->char_gap * (f32)(chars - 1);
    if (width > max_w) {
        st->scale_x = st->scale_x * (max_w / width);
    }
    font_print(text);
    st->scale_x = saved_scale_x;
}

/* Starts collecting the area of the following text (for font_frame_draw; the bounds start inverted). */
/* @orig main_rel 0x0004D0A0 */
void font_frame_begin(void) {
    s_text_bounds.active = 1;
    s_text_bounds.min_x = 640.0f;
    s_text_bounds.max_x = 0.0f;
    s_text_bounds.min_y = 480.0f;
    s_text_bounds.max_y = 0.0f;
}

/* font_frame_draw_panel_z at z 0.1. */
/* @orig main_rel 0x0004D0D4 */
void font_frame_draw_panel(GXColor color, f32 margin) {
    font_frame_draw_panel_z(&color, 0.1f, margin);
}

/* Ends the collection started by font_frame_begin and puts a window (font_draw_panel, bitmap 12, colour
 * `color`) around the text drawn since, `margin` pixels larger than the text. */
/* @orig main_rel 0x0004D10C */
void font_frame_draw_panel_z(const GXColor* color, f32 z, f32 margin) {
    FontTextBounds* bounds = &s_text_bounds;
    f32 min_x;
    s32 width;
    s32 height;
    s32 center_x;
    s32 center_y;

    if (bounds->active == 0) {
        return;
    }
    min_x = bounds->min_x;
    bounds->active = 0;
    if (640.0f == min_x && 0.0 == bounds->max_x && 480.0f == bounds->min_y && 0.0 == bounds->max_y) {
        return;
    }
    if (bounds->min_y > bounds->max_y) {
        return;
    }
    if (min_x > bounds->max_x) {
        return;
    }
    width = (s32)(bounds->max_x - min_x);
    height = (s32)(bounds->min_y - bounds->max_y);
    center_x = (s32)((min_x + bounds->max_x) * 0.5f);
    center_y = (s32)((bounds->min_y + bounds->max_y) * 0.5f);
    width = (width < 0) ? -width : width;
    height = (height < 0) ? -height : height;
    font_draw_panel(color, (f32)center_x, (f32)center_y, (f32)width + margin, (f32)height + margin, z);
}

/* font_frame_draw_z at z 0.1. */
/* @orig main_rel 0x0004D274 */
void font_frame_draw(const GXColor* color, f32 margin) {
    GXColor copy = *color;

    font_frame_draw_z(&copy, 0.1f, margin);
}

/* Ends the collection started by font_frame_begin and draws a window frame (bitmap 2, colour `color`)
 * around the text drawn since, `margin` pixels larger than the text. */
/* @orig main_rel 0x0004D2AC */
void font_frame_draw_z(const GXColor* color, f32 z, f32 margin) {
    FontTextBounds* bounds = &s_text_bounds;
    FontSprite sprite;
    f32 min_x;
    s32 width;
    s32 height;

    if (bounds->active == 0) {
        return;
    }
    min_x = bounds->min_x;
    bounds->active = 0;
    if (min_x == 640.0f && bounds->max_x == 0.0f && bounds->min_y == 480.0f && bounds->max_y == 0.0f) {
        return;
    }
    if (bounds->min_y > bounds->max_y) {
        return;
    }
    if (min_x > bounds->max_x) {
        return;
    }
    width = (s32)(bounds->max_x - min_x);
    height = (s32)(bounds->min_y - bounds->max_y);
    width = (width < 0) ? -width : width;
    height = (height < 0) ? -height : height;
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0, 2);
    sprite.x = (f32)(s32)((min_x + bounds->max_x) * 0.5f);
    sprite.y = (f32)(s32)((bounds->min_y + bounds->max_y) * 0.5f);
    sprite.z = z;
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.color = *color;
    sprite.alpha = (f32)color->a / 255.0f;
    sprite_put_frame(&sprite, (f32)width + margin, (f32)height + margin, 13.0f, 26.0f);
}

/* Starts collecting the area of the following text (for font_glow_frame_draw). */
/* @orig main_rel 0x0004D494 */
void font_glow_frame_begin(void) {
    s_glow_bounds.active = 1;
    s_glow_bounds.min_x = 640.0f;
    s_glow_bounds.max_x = 0.0f;
    s_glow_bounds.min_y = 480.0f;
    s_glow_bounds.max_y = 0.0f;
}

/* Ends the collection started by font_glow_frame_begin and draws a glow around the text drawn since:
 * five frames (bitmap 0x12) `margin` pixels larger than the text and then wider and fainter. */
/* @orig main_rel 0x0004D4C8 */
void font_glow_frame_draw(GXColor color, f32 z, f32 margin) {
    FontTextBounds* bounds = &s_glow_bounds;
    FontSprite sprite;
    f32 min_x;
    f32 width;
    f32 height;
    s32 w;
    s32 h;

    if (bounds->active == 0) {
        return;
    }
    min_x = bounds->min_x;
    bounds->active = 0;
    if (640.0f == min_x && 0.0 == bounds->max_x && 480.0f == bounds->min_y && 0.0 == bounds->max_y) {
        return;
    }
    if (bounds->min_y > bounds->max_y) {
        return;
    }
    if (min_x > bounds->max_x) {
        return;
    }
    w = (s32)(bounds->max_x - min_x);
    h = (s32)(bounds->min_y - bounds->max_y);
    w = (w < 0) ? -w : w;
    h = (h < 0) ? -h : h;
    sprite = g_font_sprite_default;
    sprite.x = (f32)(s32)((min_x + bounds->max_x) * 0.5f);
    sprite.y = (f32)(s32)((bounds->min_y + bounds->max_y) * 0.5f);
    sprite.z = z;
    width = (f32)w + margin;
    height = (f32)h + margin;
    sprite.id = BITMAP_ID(0, 0x12);
    sprite.alpha = 0.1882353f; /* 48 / 255 */
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.color = color;
    sprite_put_frame(&sprite, width, height, 2.0f, 2.0f);
    sprite.alpha *= 0.8f;
    sprite_put_frame(&sprite, 4.0f + width, 2.0f + height, 2.0f, 2.0f);
    sprite.alpha *= 0.8f;
    sprite_put_frame(&sprite, 8.0f + width, 4.0f + height, 2.0f, 2.0f);
    sprite.alpha *= 0.8f;
    sprite_put_frame(&sprite, 12.0f + width, 6.0f + height, 2.0f, 2.0f);
    sprite.alpha *= 0.8f;
    sprite_put_frame(&sprite, 16.0f + width, 8.0f + height, 2.0f, 2.0f);
}

/* The character classes of font_wrap_text: the MSL __ctype_map bits it tests (0xD0: digit, lower or upper
 * case letter; 0x06: white space) in the "C" locale, where bytes >= 0x80 are in no class.
 * port: written out instead of reading the C library's table. */
static inline BOOL font_wrap_is_alnum(u8 c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

/* TRUE for a space and for the control characters '\t' to '\r' (tab, line feed, vertical tab, form feed,
 * carriage return). */
static inline BOOL font_wrap_is_space(u8 c) {
    return c == ' ' || (c >= '\t' && c <= '\r');
}

/* Characters a word-wrapped line does not break between (letters, digits, - " ' ( )). */
static inline BOOL font_wrap_is_word(u8 c) {
    return font_wrap_is_alnum(c) || c == '-' || c == '"' || c == '\'' || c == '(' || c == ')';
}

/* Word-wraps a printf-formatted text into lines of at most `width` pixels (see font.h). */
/* @orig main_rel 0x0004D784 */
char* font_wrap_text(s32 word_wrap, s32 hyphenate, s32 kinsoku, s16 width, char* out, const char* format, ...) {
    char line[0x200];
    char text[0x400];
    va_list args;
    char* p;
    s16 i;
    s16 start;
    s16 len;
    s32 hyphen;
    s32 joined;

    va_start(args, format);
    /* port: vsnprintf; the original vsprintf has no bound */
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    p = line;
    /* port: the original copies the uninitialised line buffer to `out` when the text is empty */
    line[0] = 0;
    for (i = 0; text[i] != 0; i++) {
        start = i;
        hyphen = 0;
        joined = 0;
        if ((u8)text[i] < 0x80) {
            /* kinsoku: "." and "," stay with the character after them */
            if (kinsoku == 1 && (strncmp(&text[i], ".", 1) == 0 || strncmp(&text[i], ",", 1) == 0)) {
                *p++ = text[i];
                i++;
                joined = 1;
            }
            len = 1;
            *p++ = text[i];
            if (hyphenate == 1 && i > 0 && font_wrap_is_alnum((u8)text[i - 1]) && font_wrap_is_alnum((u8)text[i])) {
                hyphen = 1;
            }
        } else {
            /* kinsoku: "\x81\x42" (full stop), "\x81\x41" (comma) and "\x81\x76" (closing bracket) stay with the
             * character after them */
            if (kinsoku == 1 && (strncmp(&text[i], "\x81\x42", 2) == 0 || strncmp(&text[i], "\x81\x41", 2) == 0 ||
                                 strncmp(&text[i], "\x81\x76", 2) == 0)) {
                p[0] = text[i];
                i++;
                joined = 1;
                p[1] = text[i];
                i++;
                p += 2;
            }
            len = 2;
            p[0] = text[i];
            i++;
            p[1] = text[i];
            p += 2;
        }
        *p = 0;
        if (font_measure(FONT_MEASURE_WIDTH, line) > (f32)width) {
            /* the line is full: end it before this character (and before the word it belongs to) */
            p -= len;
            len = 0;
            if (word_wrap != 0) {
                /* port: stops at the start of the buffer (the original reads the stack bytes before it) */
                while (p > line && font_wrap_is_word((u8)p[-1]) && font_wrap_is_word((u8)p[0])) {
                    p--;
                    len++;
                }
            }
            if (hyphen == 1) {
                *p++ = '-';
            }
            p[0] = '\n';
            p[1] = 0;
            strcpy(out, line);
            out += strlen(line);
            line[0] = 0;
            p = line;
            /* the next line starts with the moved word and this character (not with white space) */
            if ((u8)text[start] < 0x80) {
                while (len-- != 0) {
                    *p++ = text[start - len - 1];
                }
                if (joined == 1) {
                    start++;
                }
                if (!font_wrap_is_space((u8)text[start])) {
                    *p++ = text[start];
                    start++;
                }
            } else {
                if (joined == 1) {
                    start += 2;
                }
                line[0] = text[start];
                start++;
                line[1] = text[start];
                start++;
                p += 2;
            }
            if (text[start] == 0) {
                *p = 0;
                break;
            }
        }
    }
    strcpy(out, line);
    out += strlen(line);
    out[1] = 0;
    return out;
}

/* Saves the text drawing state (one level, font_print_restore_state). */
/* @orig main_rel 0x0004DC20 */
void font_print_save_state(void) {
    s_print_state_saved = s_print_state;
    g_font_print_state_is_saved = 1;
}

/* Restores the text drawing state saved by font_print_save_state. */
/* @orig main_rel 0x0004DC6C */
void font_print_restore_state(void) {
    s_print_state = s_print_state_saved;
    g_font_print_state_is_saved = 0;
}

/* FontSprite.flags of the following glyph sprites; returns the previous ones. */
/* @orig main_rel 0x0004DCB8 */
u32 font_print_set_sprite_flags(u32 flags) {
    u32 old = s_print_state.sprite_flags;

    s_print_state.sprite_flags = flags;
    return old;
}

/* ---- sprite.c ---- */

/* Pointers to the fields of the first sprite object (nothing calls them; probably for a debug value
 * editor). */
/* @orig main_rel 0x0004DCD0 */
f32* sprite_obj0_x_ptr(void) {
    return &s_sprite_objs[0].sprite.x;
}

/* The first sprite object's sprite.y. */
/* @orig main_rel 0x0004DCE0 */
f32* sprite_obj0_y_ptr(void) {
    return &s_sprite_objs[0].sprite.y;
}

/* The first sprite object's sprite.z. */
/* @orig main_rel 0x0004DCF0 */
f32* sprite_obj0_z_ptr(void) {
    return &s_sprite_objs[0].sprite.z;
}

/* The first sprite object's sprite.scale_x. */
/* @orig main_rel 0x0004DD00 */
f32* sprite_obj0_scale_x_ptr(void) {
    return &s_sprite_objs[0].sprite.scale_x;
}

/* The first sprite object's sprite.scale_y. */
/* @orig main_rel 0x0004DD10 */
f32* sprite_obj0_scale_y_ptr(void) {
    return &s_sprite_objs[0].sprite.scale_y;
}

/* The first sprite object's sprite.rot_z. */
/* @orig main_rel 0x0004DD20 */
s16* sprite_obj0_rot_z_ptr(void) {
    return &s_sprite_objs[0].sprite.rot_z;
}

/* The first sprite object's sprite.alpha. */
/* @orig main_rel 0x0004DD30 */
f32* sprite_obj0_alpha_ptr(void) {
    return &s_sprite_objs[0].sprite.alpha;
}

/* The first sprite object's sprite.color.r. */
/* @orig main_rel 0x0004DD40 */
u8* sprite_obj0_color_r_ptr(void) {
    return &s_sprite_objs[0].sprite.color.r;
}

/* The first sprite object's sprite.color.g. */
/* @orig main_rel 0x0004DD50 */
u8* sprite_obj0_color_g_ptr(void) {
    return &s_sprite_objs[0].sprite.color.g;
}

/* The first sprite object's sprite.color.b. */
/* @orig main_rel 0x0004DD60 */
u8* sprite_obj0_color_b_ptr(void) {
    return &s_sprite_objs[0].sprite.color.b;
}

/* The first sprite object's sprite.color_add.r. */
/* @orig main_rel 0x0004DD70 */
u8* sprite_obj0_color_add_r_ptr(void) {
    return &s_sprite_objs[0].sprite.color_add.r;
}

/* The first sprite object's sprite.color_add.g. */
/* @orig main_rel 0x0004DD80 */
u8* sprite_obj0_color_add_g_ptr(void) {
    return &s_sprite_objs[0].sprite.color_add.g;
}

/* The first sprite object's sprite.color_add.b. */
/* @orig main_rel 0x0004DD90 */
u8* sprite_obj0_color_add_b_ptr(void) {
    return &s_sprite_objs[0].sprite.color_add.b;
}

/* The first sprite object's frame count (SpriteObj.frames). */
/* @orig main_rel 0x0004DDA0 */
s16* sprite_obj0_frames_ptr(void) {
    return &s_sprite_objs[0].frames;
}

/* The first sprite object's index. */
/* @orig main_rel 0x0004DDB0 */
s32* sprite_obj0_index_ptr(void) {
    return &s_sprite_objs[0].index;
}

/* Frees every sprite object. */
/* @orig main_rel 0x0004DDC0 */
void sprite_obj_clear_all(void) {
    s32 i;

    for (i = 0; i < SPRITE_OBJ_NUM; i++) {
        s_sprite_objs[i].active = 0;
    }
}

/* Frees every sprite object (a second copy of sprite_obj_clear_all, used by the game mode set-ups). */
/* @orig main_rel 0x0004DE04 */
void sprite_obj_free_all(void) {
    s32 i;

    for (i = 0; i < SPRITE_OBJ_NUM; i++) {
        s_sprite_objs[i].active = 0;
    }
}

/* Runs the update function of every sprite object (not while the game is paused). */
/* @orig main_rel 0x0004DE44 */
void sprite_obj_update_all(void) {
    SpriteObj* obj;
    s32 i;

    if (game_is_race_over_dup() != 0) {
        return;
    }
    obj = s_sprite_objs;
    for (i = 0; i < SPRITE_OBJ_NUM; i++, obj++) {
        if (obj->active != 0 && obj->update != NULL) {
            obj->update(obj);
        }
    }
}

/* Draws every sprite object: with its draw function, or its sprite through the queue. */
/* @orig main_rel 0x0004DEC0 */
void sprite_obj_draw_all(void) {
    SpriteObj* obj;
    FontSprite sprite;
    s32 i;

    obj = s_sprite_objs;
    for (i = 0; i < SPRITE_OBJ_NUM; i++, obj++) {
        if (obj->active != 0) {
            if (obj->draw == NULL) {
                sprite = obj->sprite;
                sprite_put(&sprite);
            } else {
                obj->draw(obj);
            }
        }
    }
}

/* A free sprite object, cleared: active, the default sprite, no functions; NULL if all are in use. */
/* @orig main_rel 0x0004DF60 */
SpriteObj* sprite_obj_alloc(void) {
    SpriteObj* obj = s_sprite_objs;
    s32 i;

    for (i = 0; i < SPRITE_OBJ_NUM; i++, obj++) {
        if (obj->active == 0) {
            break;
        }
    }
    /* port: when all are in use the original tests (and could hand out) the word after the array */
    if (i == SPRITE_OBJ_NUM || obj->active != 0) {
        return NULL;
    }
    obj->active = 1;
    obj->sprite = g_font_sprite_default;
    obj->frames = 0;
    obj->unk_68 = 0;
    obj->unk_64 = 0;
    obj->index = 0;
    obj->unk_74 = 0.0f;
    obj->unk_70 = 0.0f;
    obj->unk_6C = 0.0f;
    obj->draw = NULL;
    obj->update = NULL;
    obj->unk_04 = 0;
    return obj;
}

/* Frees every sprite object (a third copy of sprite_obj_clear_all; the winning and story modes). */
/* @orig main_rel 0x0004E060 */
void sprite_obj_reset_all(void) {
    s32 i;

    for (i = 0; i < SPRITE_OBJ_NUM; i++) {
        s_sprite_objs[i].active = 0;
    }
}

/* qsort order of the queue indices: far (larger z) first. Sprites of equal z compare equal, so main.dol's qsort
 * (msl_qsort, a heapsort) decides which of them is drawn later, on top (no z test; sprite_queue_draw). */
/* @orig main_rel 0x0004E0A4 */
static int sprite_queue_compare(const void* a, const void* b) {
    f32 z_a = s_sprite_queue[*(const u16*)a].z;
    f32 z_b = s_sprite_queue[*(const u16*)b].z;

    if (z_a > z_b) {
        return -1;
    }
    return z_a != z_b;
}

/* The GX state of the 2D sprites: position and texture coordinate direct, one texture, colour =
 * C1 + C0 * texture colour, alpha = A1 + A0 * texture alpha, blended, no z test, no fog. Inlined by
 * the original into every function that sets it. */
static inline void sprite_set_gx_state(void) {
    gxutil_nop();
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));
    gxutil_set_num_chans(0);
    gxutil_set_num_tex_gens(1);
    gxutil_set_num_tev_stages(1);
    gxutil_set_num_ind_stages(0);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_C0, GX_CC_TEXC, GX_CC_C1);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_A0, GX_CA_TEXA, GX_CA_A1);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    gxutil_enable_fog(0);
    gxutil_set_cull_mode(GX_CULL_BACK);
}

/* The GX state of the 2D sprites as a function (tex_spr_put_sub, the customize module). */
/* @orig main_rel 0x0004E0F4 */
void sprite_setup_gx(void) {
    sprite_set_gx_state();
}

/* Second texture stage of a sprite (SPRITE_FLAG_SECONDARY): the image of `sprite` (its own pixels, or
 * its bitmap if that is loaded and the sprite has a scale) as texture map tex_map, mapped through texture
 * matrix tex_mtx = the inverse of the sprite's placement (position, scale, rotation) so that it covers
 * the screen where that sprite would be drawn. The stage keeps the previous colour where the texture
 * covers it: intensity images multiply the previous alpha by the texture, the others keep the previous
 * colour where the texture's red is above zero and the previous alpha where its alpha is (black / 0
 * elsewhere). Only the matrix when the bitmap is not there. */
/* @orig main_rel 0x0004E220 */
void sprite_setup_secondary_stage(FontSprite* sprite, u8 tev_stage, u8 tex_coord, u8 tex_map, u8 tex_mtx) {
    Mtx mtx;

    mathutil_mtxA_from_translate_xyz(sprite->x, sprite->y, 0.0f);
    mathutil_mtxA_scale_xyz(sprite->scale_x, sprite->scale_y, 1.0f);
    if (sprite->rot_z != 0) {
        mathutil_mtxA_rotate_z(sprite->rot_z);
    }
    mathutil_mtxA_invert();
    mathutil_mtxA_to_mtx(mtx);
    gxutil_set_tex_coord_gen((GXTexCoordID)tex_coord, GX_TG_MTX2x4, GX_TG_TEX0, tex_mtx, GX_FALSE, GX_PTIDENTITY);
    GXLoadTexMtxImm(mtx, tex_mtx, GX_MTX2x4);
    if (sprite->flags & SPRITE_FLAG_PIXELS) {
        u32 size = (u32)(sprite->height * (sprite->width * sprite_tex_bytes_per_pixel(sprite->format)));

        DCFlushRange(sprite->pixels, size);
        GXInitTexObj(&s_sprite_secondary_texobj, sprite->pixels, sprite->width, sprite->height,
                     (GXTexFmt)sprite->format, GX_CLAMP, GX_CLAMP, GX_FALSE);
        gxutil_load_tex_obj(&s_sprite_secondary_texobj, (GXTexMapID)tex_map);
    } else {
        u32 id = sprite->id;
        BitmapFile* file = g_bitmap_ctgrs[(u16)(id >> 8)].file;

        if (0.0f == sprite->scale_x || 0.0f == sprite->scale_y || file == NULL) {
            return;
        }
        gxutil_load_tex_obj(&file->texobjs[id & 0xFF], (GXTexMapID)tex_map);
    }
    gxutil_set_tev_direct((GXTevStageID)tev_stage);
    gxutil_set_tev_order((GXTevStageID)tev_stage, (GXTexCoordID)tex_coord, (GXTexMapID)tex_map, GX_COLOR_NULL);
    if (sprite->format == GX_TF_I4 || sprite->format == GX_TF_I8) {
        gxutil_set_tev_color_in((GXTevStageID)tev_stage, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
        gxutil_set_tev_color_op((GXTevStageID)tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        gxutil_set_tev_alpha_in((GXTevStageID)tev_stage, GX_CA_ZERO, GX_CA_APREV, GX_CA_TEXA, GX_CA_ZERO);
        gxutil_set_tev_alpha_op((GXTevStageID)tev_stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    } else {
        gxutil_set_tev_swap_mode_table(GX_TEV_SWAP2, GX_CH_RED, GX_CH_RED, GX_CH_RED, GX_CH_RED);
        gxutil_set_tev_swap_mode((GXTevStageID)tev_stage, GX_TEV_SWAP0, GX_TEV_SWAP2);
        gxutil_set_tev_color_in((GXTevStageID)tev_stage, GX_CC_TEXC, GX_CC_ZERO, GX_CC_CPREV, GX_CC_ZERO);
        gxutil_set_tev_color_op((GXTevStageID)tev_stage, GX_TEV_COMP_R8_GT, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE,
                                GX_TEVPREV);
        gxutil_set_tev_alpha_in((GXTevStageID)tev_stage, GX_CA_TEXA, GX_CA_ZERO, GX_CA_APREV, GX_CA_ZERO);
        gxutil_set_tev_alpha_op((GXTevStageID)tev_stage, GX_TEV_COMP_A8_GT, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE,
                                GX_TEVPREV);
    }
}

/* Sets up 2D sprite drawing (until sprite_end_2d). */
/* @orig main_rel 0x0004E500 */
void sprite_begin_2d(void) {
    prog_push_perspective();
    sprite_set_gx_state();
    mathutil_mtxA_from_identity();
    gxutil_load_mtxa();
}

/* Projection of the sprites: a 55 degree perspective, or the 640x480 screen. */
/* @orig main_rel 0x0004E638 */
void sprite_set_projection(BOOL perspective) {
    SpriteMtxScratch* scratch;

    if (perspective) {
        f32 aspect = prog_get_aspect();

        scratch = sprite_mtx_scratch();
        C_MTXPerspective(scratch->projection, 55.0f, aspect, 0.1f, 90000.0f);
        prog_port_display_projection(scratch->projection); /* port: ultrawide (prog.h) */
        gxutil_set_projection(sprite_mtx_scratch()->projection, GX_PERSPECTIVE);
    } else {
        scratch = sprite_mtx_scratch();
        C_MTXOrtho(scratch->projection, 0.0f, 480.0f, 0.0f, 640.0f, 0.0f, 90000.0f);
        prog_port_display_projection(scratch->projection); /* port: ultrawide (prog.h) */
        gxutil_set_projection(sprite_mtx_scratch()->projection, GX_ORTHOGRAPHIC);
    }
}

/* Ends 2D sprite drawing: the previous projection and the usual z mode. */
/* @orig main_rel 0x0004E6F4 */
void sprite_end_2d(void) {
    prog_pop_perspective();
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

/* Draws one sprite at once (not through the queue). Returns 0 if nothing was drawn. */
/* @orig main_rel 0x0004E724 */
s32 sprite_draw(const FontSprite* sprite) {
    FontSprite copy = *sprite;
    s32 result;

    sprite_begin_2d();
    if (g_sprite_wide_enabled != 0) {
        copy.flags |= SPRITE_FLAG_WIDE;
        copy.wide_center_x = (f32)g_sprite_wide_center_x;
    }
    sprite_mtx_scratch()->perspective = 0xFF;
    if (copy.flags & SPRITE_FLAG_PIXELS) {
        result = sprite_draw_pixels(&copy);
    } else {
        result = sprite_draw_bitmap(&copy);
    }
    sprite_end_2d();
    return result;
}

/* Draws a sprite with its own image (SPRITE_FLAG_PIXELS: format, width x height pixels) at once (the
 * immediate form of sprite_put_pixels). Returns 0 if nothing was drawn. */
/* @orig main_rel 0x0004E92C */
s32 sprite_draw_with_pixels(const FontSprite* sprite, u32 format, u16 width, u16 height, void* pixels) {
    FontSprite copy = *sprite;

    copy.flags |= SPRITE_FLAG_PIXELS;
    copy.format = format;
    copy.width = width;
    copy.height = height;
    copy.pixels = pixels;
    return sprite_draw(&copy); /* inlined in the original */
}

/* Draws a sprite with its bitmap (loading the bitmap's category if needed). Returns 0 if it is hidden
 * or its category is not loaded. */
/* @orig main_rel 0x0004EB74 */
s32 sprite_draw_bitmap(FontSprite* sprite) {
    BitmapCtgr* ctgr;
    BitmapFile* file;
    u32 image;
    f32 width;
    f32 height;

    if (sprite->flags & SPRITE_FLAG_HIDDEN) {
        return 0;
    }
    bitmap_pool_request(sprite->id);
    ctgr = &g_bitmap_ctgrs[(u16)(sprite->id >> 8)];
    if (ctgr->loaded == 0) {
        return 0;
    }
    file = ctgr->file;
    image = sprite->id & 0xFF;
    width = file->images[image].width;
    height = file->images[image].height;
    gxutil_load_tex_obj(&file->texobjs[image], GX_TEXMAP0);
    sprite_draw_quad(sprite, width, height);
    return 1;
}

/* Draws a SPRITE_FLAG_PIXELS sprite (its own image). Returns 0 if it is hidden. */
/* @orig main_rel 0x0004EC74 */
s32 sprite_draw_pixels(FontSprite* sprite) {
    u32 size;

    if (sprite->flags & SPRITE_FLAG_HIDDEN) {
        return 0;
    }
    size = (u32)(sprite->height * (sprite->width * sprite_tex_bytes_per_pixel(sprite->format)));
    DCFlushRange(sprite->pixels, size);
    GXInitTexObj(&s_sprite_texobj, sprite->pixels, sprite->width, sprite->height, (GXTexFmt)sprite->format,
                 GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&s_sprite_texobj, GX_NEAR, GX_NEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
    gxutil_load_tex_obj(&s_sprite_texobj, GX_TEXMAP0);
    sprite_draw_quad(sprite, sprite->width, sprite->height);
    return 1;
}

/* Draws the quad of a sprite whose texture is loaded (GX_TEXMAP0), width x height pixels before
 * scaling: anchored, wide-screen squeezed, rotated, scaled, styled, coloured and with its vertex
 * function. */
/* @orig main_rel 0x0004EDAC */
void sprite_draw_quad(FontSprite* sprite, f32 width, f32 height) {
    SpriteMtxScratch* scratch = sprite_mtx_scratch();
    FontVertex* c = scratch->corners;
    u8 perspective;
    f32 x;
    f32 y;
    f32 neg_z;
    f32 u0;
    f32 u1;
    f32 v0;
    f32 v1;
    f32 k;
    s32 i;
    s32 sum;
    u16 screen_w;
    u16 screen_h;
    GXColor tev_c0;
    GXColor tev_c1;

    memset(scratch->corners, 0, sizeof(scratch->corners));
    perspective = (sprite->flags & SPRITE_FLAG_PERSPECTIVE) ? 1 : 0;
    sprite_set_projection(perspective); /* inlined in the original */
    sprite_mtx_scratch()->perspective = perspective;
    if ((sprite->flags & SPRITE_FLAG_SECONDARY) && sprite->secondary != NULL) {
        gxutil_set_num_tex_gens(2);
        gxutil_set_num_tev_stages(2);
        sprite_setup_secondary_stage(sprite->secondary, GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP1, GX_TEXMTX1);
    } else {
        gxutil_set_num_tev_stages(1);
    }
    neg_z = -sprite->z;
    x = sprite->x;
    y = sprite->y;
    u0 = sprite->u0;
    u1 = sprite->u1;
    v0 = sprite->v0;
    v1 = sprite->v1;

    switch (sprite->flags & SPRITE_FLAG_ALIGN_X_MASK) {
    case SPRITE_ALIGN_CENTER:
        c[0].x = c[2].x = (f32)(-width * 0.5);
        c[1].x = c[3].x = (f32)(width * 0.5);
        break;
    case SPRITE_ALIGN_END:
        c[0].x = c[2].x = -width;
        c[1].x = c[3].x = 0.0f;
        break;
    default:
        c[0].x = c[2].x = 0.0f;
        c[1].x = c[3].x = width;
        break;
    }
    switch ((sprite->flags >> SPRITE_FLAG_ALIGN_Y_SHIFT) & 3) {
    case SPRITE_ALIGN_CENTER:
        c[0].y = c[1].y = (f32)(-height * 0.5);
        c[2].y = c[3].y = (f32)(height * 0.5);
        break;
    case SPRITE_ALIGN_END:
        c[0].y = c[1].y = -height;
        c[2].y = c[3].y = 0.0f;
        break;
    default:
        c[0].y = c[1].y = 0.0f;
        c[2].y = c[3].y = height;
        break;
    }

    if ((sprite->flags & SPRITE_FLAG_WIDE) && (prog_get_screen_mode() == 1 || prog_get_screen_mode() == 2)) {
        /* port: ultrawide HUD placement (prog.h prog_port_hud_shift; 0 unless asked for) */
        f32 hud_shift = prog_port_hud_shift(sprite->wide_center_x);

        if (hud_shift != 0.0f) {
            mathutil_mtxA_from_translate_xyz(sprite->wide_center_x + hud_shift, 0.0f, 0.0f);
        } else {
            mathutil_mtxA_from_translate_xyz(sprite->wide_center_x, 0.0f, 0.0f);
        }
        mathutil_mtxA_scale_xyz(0.75f, 1.0f, 1.0f);
        mathutil_mtxA_translate_xyz(x - sprite->wide_center_x, y, 0.0f);
    } else {
        mathutil_mtxA_from_translate_xyz(x, y, 0.0f);
    }
    if (sprite->rot_z != 0) {
        mathutil_mtxA_rotate_z((s16)-sprite->rot_z);
    }
    if (sprite->rot_y != 0) {
        mathutil_mtxA_rotate_y((s16)-sprite->rot_y);
    }
    mathutil_mtxA_scale_xyz(sprite->scale_x, sprite->scale_y, 1.0f);
    for (i = 0; i < 4; i++) {
        sprite_tf_corner(&c[i]);
    }
    font_sprite_apply_style(sprite, c);
    if (perspective) {
        k = (f32)(SPRITE_PERSPECTIVE_SCALE * sprite->z);
        for (i = 0; i < 4; i++) {
            c[i].x = (c[i].x - 320.0f) * k;
            c[i].y = -((c[i].y - 240.0f) * k);
        }
    }
    if (sprite->flags & SPRITE_FLAG_FLIP_U) {
        u0 = sprite->u1;
        u1 = sprite->u0;
    }
    if (sprite->flags & SPRITE_FLAG_FLIP_V) {
        v0 = sprite->v1;
        v1 = sprite->v0;
    }

    if (!(sprite->flags & SPRITE_FLAG_PIXELS) && !(sprite->flags & SPRITE_FLAG_NO_INTENSITY) &&
        (bitmap_get_format(sprite->id) == GX_TF_I4 || bitmap_get_format(sprite->id) == GX_TF_I8)) {
        /* intensity images: alpha from the texture, colour + added colour (saturated) */
        tev_c0.r = 0;
        tev_c0.g = 0;
        tev_c0.b = 0;
        tev_c0.a = (u8)(s32)(255.0f * sprite->alpha);
        sum = sprite->color.r + sprite->color_add.r;
        tev_c1.r = (sum >= 255) ? 255 : (u8)sum;
        sum = sprite->color.g + sprite->color_add.g;
        tev_c1.g = (sum >= 255) ? 255 : (u8)sum;
        sum = sprite->color.b + sprite->color_add.b;
        tev_c1.b = (sum >= 255) ? 255 : (u8)sum;
        tev_c1.a = 0;
        GXSetTevColor(GX_TEVREG0, tev_c0);
        GXSetTevColor(GX_TEVREG1, tev_c1);
    } else {
        tev_c0.r = sprite->color.r;
        tev_c0.g = sprite->color.g;
        tev_c0.b = sprite->color.b;
        tev_c0.a = (u8)(s32)(255.0f * sprite->alpha);
        GXSetTevColor(GX_TEVREG0, tev_c0);
        GXSetTevColor(GX_TEVREG1, sprite->color_add);
    }

    if ((sprite->flags & SPRITE_FLAG_VERTEX_FUNC) && sprite->vertex_func != NULL) {
        sprite->vertex_func(sprite, c);
    }
    if (!perspective) {
        c[0].z = c[1].z = c[2].z = c[3].z = neg_z;
    }
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(c[0].x, c[0].y, c[0].z);
    GXTexCoord2f32(u0, v0);
    GXPosition3f32(c[1].x, c[1].y, c[1].z);
    GXTexCoord2f32(u1, v0);
    GXPosition3f32(c[3].x, c[3].y, c[3].z);
    GXTexCoord2f32(u1, v1);
    GXPosition3f32(c[2].x, c[2].y, c[2].z);
    GXTexCoord2f32(u0, v1);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);

    if ((sprite->flags & SPRITE_FLAG_SECONDARY) && sprite->secondary != NULL) {
        sprite_set_gx_state();
        gxutil_set_num_tex_gens(1);
        gxutil_set_tev_swap_mode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
    }
    if (sprite->flags & SPRITE_FLAG_VERTEX_FUNC) {
        /* the vertex function may have changed the GX state and the scissor box */
        sprite_set_gx_state();
        screen_h = video_get_xfb_height();
        screen_w = video_get_fb_width();
        gxutil_set_scissor(0, 0, screen_w, screen_h);
    }
}

/* Empties the sprite queue. */
/* @orig main_rel 0x0004F724 */
void sprite_queue_clear(void) {
    s_sprite_queue_count = 0;
}

/* Puts a sprite into the sprite queue (SprToBuf), moved by the global offset, faded by the global
 * alpha and squeezed for 16:9 when that is on; SPRITE_FLAG_IMMEDIATE sprites are drawn at once instead.
 * Returns 0 if nothing was queued / drawn (no image: id >= 0xFFFF0000, or the queue is full). */
/* @orig main_rel 0x0004F734 */
s32 sprite_put(const FontSprite* sprite) {
    FontSprite* entry;

    if (sprite->id >= 0xFFFF0000u) {
        return 0;
    }
    if (sprite->flags & SPRITE_FLAG_IMMEDIATE) {
        return sprite_draw(sprite); /* inlined in the original */
    }
    if (s_sprite_queue_count >= s_sprite_queue_max) {
        if (s_sprite_queue_overflow_reported == 0) {
            OSReport("*** SprToBuf : SPRITE BUFFER OVER !! ***\n");
            s_sprite_queue_overflow_reported = 1;
        }
        return 0;
    }
    entry = &s_sprite_queue[s_sprite_queue_count];
    mem_copy_fast(entry, sprite, sizeof(FontSprite));
    entry->x += (f32)sprite_get_global_offset_x();
    entry->y += (f32)sprite_get_global_offset_y();
    entry->alpha *= sprite_get_global_alpha();
    if (g_sprite_wide_enabled != 0) {
        entry->flags |= SPRITE_FLAG_WIDE;
        entry->wide_center_x = (f32)g_sprite_wide_center_x;
    }
    prog_port_2d_view_current(&s_sprite_queue_view[s_sprite_queue_count]); /* port: ultrawide (prog.h) */
    GXPortInterpQueue(entry); /* port: the frame interpolation's tags for its draw (docs/FRAMERATE.md) */
    s_sprite_queue_count++;
    return 1;
}

/* Puts a sprite with its own image (format, width x height pixels) into the sprite queue, squeezed for
 * 16:9 when that is on (no global offset / alpha, never drawn at once). Returns 0 if nothing was queued
 * (no image: id >= 0xFFFF0000, or the queue is full; not reported). */
/* @orig main_rel 0x0004FC50 */
s32 sprite_put_pixels(const FontSprite* sprite, u32 format, u16 width, u16 height, void* pixels) {
    FontSprite* entry;

    if (sprite->id >= 0xFFFF0000u) {
        return 0;
    }
    if (s_sprite_queue_count >= s_sprite_queue_max) {
        return 0;
    }
    entry = &s_sprite_queue[s_sprite_queue_count];
    mem_copy_fast(entry, sprite, sizeof(FontSprite));
    entry->flags |= SPRITE_FLAG_PIXELS;
    entry->format = format;
    entry->width = width;
    entry->height = height;
    entry->pixels = pixels;
    if (g_sprite_wide_enabled != 0) {
        entry->flags |= SPRITE_FLAG_WIDE;
        entry->wide_center_x = (f32)g_sprite_wide_center_x;
    }
    prog_port_2d_view_current(&s_sprite_queue_view[s_sprite_queue_count]); /* port: ultrawide (prog.h) */
    GXPortInterpQueue(entry); /* port: (as sprite_put) */
    s_sprite_queue_count++;
    return 1;
}

/* Draws the queued sprites far to near and empties the queue. */
/* @orig main_rel 0x0004FD64 */
void sprite_queue_draw(void) {
    u16* order = ((SpriteLcWork*)g_lc_work)->queue_order;
    u16* entry;
    FontSprite* sprite;
    s32 i;

    for (i = 0; i < s_sprite_queue_count; i++) {
        order[i] = (u16)i;
    }
    msl_qsort(order, s_sprite_queue_count, sizeof(u16), sprite_queue_compare);
    sprite_begin_2d();
    sprite_mtx_scratch()->perspective = 0xFF;
    entry = order;
    for (i = 0; i < s_sprite_queue_count; i++, entry++) {
        sprite = &s_sprite_queue[*entry];
        if (sprite->flags & SPRITE_FLAG_HIDDEN) {
            continue;
        }
        /* port: a split screen's HUD widens around its own view's middle (prog.h; nothing at factor 1) */
        prog_port_2d_view_select(&s_sprite_queue_view[*entry]);
        GXPortInterpDequeue(sprite); /* port: the frame interpolation's tags of when it was queued */
        if (sprite->flags & SPRITE_FLAG_GLYPH) {
            tex_spr_put_sub(sprite);
        } else if (sprite->flags & SPRITE_FLAG_PIXELS) {
            sprite_draw_pixels(sprite); /* inlined in the original */
        } else {
            sprite_draw_bitmap(sprite); /* inlined in the original */
        }
    }
    prog_port_2d_view_select(NULL); /* port: (above) */
    GXPortInterpDequeue(NULL);      /* port: (above) the tags of before the queue again */
    sprite_end_2d();
    s_sprite_queue_count = 0;
}

/* sprite_put_frame_ex with the same border on the left and right and on the top and bottom. */
/* @orig main_rel 0x00050164 */
void sprite_put_frame(const FontSprite* sprite, f32 width, f32 height, f32 border_x, f32 border_y) {
    sprite_put_frame_ex(sprite, width, height, border_x, border_x, border_y, border_y);
}

/* Puts a window frame of width x height pixels: the sprite's image cut into nine parts (corners of
 * left/right x top/bottom pixels, the edges and the middle stretched), anchored as the sprite. Nothing
 * if a size is not positive or a border negative. */
/* @orig main_rel 0x00050190 */
void sprite_put_frame_ex(const FontSprite* sprite, f32 width, f32 height, f32 left, f32 right, f32 top,
                         f32 bottom) {
    FontSprite part;
    f32 image_w;
    f32 image_h;
    f32 mid_src_w;
    f32 mid_src_h;
    f32 mid_w;
    f32 mid_h;
    f32 x0;
    f32 x1;
    f32 x2;
    f32 y0;
    f32 y1;
    f32 y2;
    f32 src_x2;
    f32 src_y2;
    f32 stretch_x;
    f32 stretch_y;

    image_w = (f32)bitmap_get_width(sprite->id);
    image_h = (f32)bitmap_get_height(sprite->id);
    mid_src_w = image_w - left - right;
    mid_w = width - left - right;
    mid_h = height - top - bottom;
    mid_src_h = image_h - top - bottom;
    if (width <= 0.0f || height <= 0.0f || mid_src_w <= 0.0f || mid_src_h <= 0.0f || mid_w <= 0.0f ||
        mid_h <= 0.0f || left < 0.0f || right < 0.0f || top < 0.0f || bottom < 0.0f) {
        return;
    }
    switch (sprite->flags & SPRITE_FLAG_ALIGN_X_MASK) {
    case SPRITE_ALIGN_CENTER:
        x0 = sprite->x - width * 0.5f;
        break;
    case SPRITE_ALIGN_END:
        x0 = sprite->x - width;
        break;
    default:
        x0 = sprite->x;
        break;
    }
    switch ((sprite->flags >> SPRITE_FLAG_ALIGN_Y_SHIFT) & 3) {
    case SPRITE_ALIGN_CENTER:
        y0 = sprite->y - height * 0.5f;
        break;
    case SPRITE_ALIGN_END:
        y0 = sprite->y - height;
        break;
    default:
        y0 = sprite->y;
        break;
    }

    /* top left */
    part = *sprite;
    sprite_set_sub_image(&part, sprite->id, 0, 0, (s16)(s32)left, (s16)(s32)top);
    part.x = x0;
    part.y = y0;
    part.flags &= ~0xFu;
    sprite_put(&part);
    /* top */
    part = *sprite;
    sprite_set_sub_image(&part, sprite->id, (s16)(s32)left, 0, (s16)(s32)mid_src_w, (s16)(s32)top);
    stretch_x = mid_w / mid_src_w;
    part.y = y0;
    part.flags &= ~0xFu;
    x1 = x0 + left;
    part.x = x1;
    part.scale_x *= stretch_x;
    sprite_put(&part);
    /* top right */
    part = *sprite;
    src_x2 = left + mid_src_w;
    sprite_set_sub_image(&part, sprite->id, (s16)(s32)src_x2, 0, (s16)(s32)right, (s16)(s32)top);
    x2 = mid_w + x1;
    part.y = y0;
    part.flags &= ~0xFu;
    part.x = x2;
    sprite_put(&part);
    /* left */
    part = *sprite;
    sprite_set_sub_image(&part, sprite->id, 0, (s16)(s32)top, (s16)(s32)left, (s16)(s32)mid_src_h);
    stretch_y = mid_h / mid_src_h;
    part.x = x0;
    part.flags &= ~0xFu;
    y1 = y0 + top;
    part.y = y1;
    part.scale_y *= stretch_y;
    sprite_put(&part);
    /* middle */
    part = *sprite;
    sprite_set_sub_image(&part, sprite->id, (s16)(s32)left, (s16)(s32)top, (s16)(s32)mid_src_w,
                         (s16)(s32)mid_src_h);
    part.x = x1;
    part.y = y1;
    part.scale_x *= stretch_x;
    part.scale_y *= stretch_y;
    part.flags &= ~0xFu;
    sprite_put(&part);
    /* right */
    part = *sprite;
    sprite_set_sub_image(&part, sprite->id, (s16)(s32)src_x2, (s16)(s32)top, (s16)(s32)right,
                         (s16)(s32)mid_src_h);
    part.scale_y *= stretch_y;
    part.x = x2;
    part.y = y1;
    part.flags &= ~0xFu;
    sprite_put(&part);
    /* bottom left */
    part = *sprite;
    src_y2 = top + mid_src_h;
    sprite_set_sub_image(&part, sprite->id, 0, (s16)(s32)src_y2, (s16)(s32)left, (s16)(s32)bottom);
    y2 = mid_h + y1;
    part.x = x0;
    part.y = y2;
    part.flags &= ~0xFu;
    sprite_put(&part);
    /* bottom */
    part = *sprite;
    sprite_set_sub_image(&part, sprite->id, (s16)(s32)left, (s16)(s32)src_y2, (s16)(s32)mid_src_w,
                         (s16)(s32)bottom);
    part.scale_x *= stretch_x;
    part.x = x1;
    part.y = y2;
    part.flags &= ~0xFu;
    sprite_put(&part);
    /* bottom right */
    part = *sprite;
    sprite_set_sub_image(&part, sprite->id, (s16)(s32)src_x2, (s16)(s32)src_y2, (s16)(s32)right,
                         (s16)(s32)bottom);
    part.x = x2;
    part.y = y2;
    part.flags &= ~0xFu;
    sprite_put(&part);
}

/* Fills width x height pixels from the sprite's position (its anchor is kept) with copies of its image
 * (scaled by the sprite scale), cutting the last row and column short. */
/* @orig main_rel 0x000508C4 */
void sprite_put_tiled(const FontSprite* sprite, f32 width, f32 height) {
    FontSprite part;
    s32 x0;
    s32 x1;
    s32 y0;
    s32 y1;
    s32 tile_w;
    s32 tile_h;
    s32 x;
    s32 y;
    s32 part_w;
    s32 part_h;

    x0 = (s32)sprite->x;
    x1 = (s32)(sprite->x + width);
    y0 = (s32)sprite->y;
    y1 = (s32)(sprite->y + height);
    tile_w = (s32)(sprite->scale_x * (f32)bitmap_get_width(sprite->id));
    tile_h = (s32)(sprite->scale_y * (f32)bitmap_get_height(sprite->id));
    for (y = y0; y < y1; y += tile_h) {
        for (x = x0; x < x1; x += tile_w) {
            part = *sprite;
            part_h = tile_h;
            if (y1 - y < tile_h) {
                part_h = y1 - y;
            }
            part_w = tile_w;
            if (x1 - x < tile_w) {
                part_w = x1 - x;
            }
            sprite_set_sub_image(&part, sprite->id, 0, 0, (s16)part_w, (s16)part_h);
            part.x = (f32)x;
            part.y = (f32)y;
            sprite_put(&part);
        }
    }
}

/* Puts a window frame of width x height pixels (at least the two corners) made of the sprite's image:
 * corners of corner_w x corner_h pixels (negative: 0), the edges repeated (not stretched) along the
 * sides, the middle stretched; anchored as the sprite. */
/* @orig main_rel 0x00050A90 */
void sprite_put_frame_tiled(const FontSprite* sprite, s32 corner_w, s32 corner_h, s32 width, s32 height) {
    FontSprite part;
    s32 cw;
    s32 ch;
    s32 w;
    s32 h;
    f32 image_w;
    f32 image_h;
    f32 mid_src_w;
    f32 mid_src_h;
    f32 mid_w;
    f32 mid_h;
    f32 x0;
    f32 x1;
    f32 x2;
    f32 y0;
    f32 y1;
    f32 y2;
    f32 src_x2;
    f32 src_y2;
    f32 stretch_x;
    f32 stretch_y;
    f32 rest;
    f32 pos;
    s16 count;
    s16 i;

    cw = (corner_w > 0) ? corner_w : 0;
    ch = (corner_h > 0) ? corner_h : 0;
    w = cw * 2;
    if (width > cw * 2) {
        w = width;
    }
    h = ch * 2;
    if (height > ch * 2) {
        h = height;
    }
    image_w = (f32)bitmap_get_width(sprite->id);
    image_h = (f32)bitmap_get_height(sprite->id);
    mid_src_w = image_w - (f32)(cw * 2);
    mid_src_h = image_h - (f32)(ch * 2);
    mid_w = (f32)(w - cw * 2);
    mid_h = (f32)(h - ch * 2);
    switch (sprite->flags & SPRITE_FLAG_ALIGN_X_MASK) {
    case SPRITE_ALIGN_CENTER:
        x0 = sprite->x - (f32)(w / 2);
        break;
    case SPRITE_ALIGN_END:
        x0 = sprite->x - (f32)w;
        break;
    default:
        x0 = sprite->x;
        break;
    }
    switch ((sprite->flags >> SPRITE_FLAG_ALIGN_Y_SHIFT) & 3) {
    case SPRITE_ALIGN_CENTER:
        y0 = sprite->y - (f32)(h / 2);
        break;
    case SPRITE_ALIGN_END:
        y0 = sprite->y - (f32)h;
        break;
    default:
        y0 = sprite->y;
        break;
    }

    /* top left */
    part = *sprite;
    sprite_set_sub_image(&part, sprite->id, 0, 0, (s16)cw, (s16)ch);
    part.x = x0;
    part.y = y0;
    part.flags &= ~0xFu;
    sprite_put(&part);
    /* top right */
    part = *sprite;
    src_x2 = image_w - (f32)cw;
    sprite_set_sub_image(&part, sprite->id, (s16)(s32)src_x2, 0, (s16)cw, (s16)ch);
    x1 = x0 + (f32)cw;
    x2 = mid_w + x1;
    part.y = y0;
    part.x = x2;
    part.flags &= ~0xFu;
    sprite_put(&part);
    /* bottom left */
    part = *sprite;
    src_y2 = image_h - (f32)ch;
    sprite_set_sub_image(&part, sprite->id, 0, (s16)(s32)src_y2, (s16)cw, (s16)ch);
    y1 = y0 + (f32)ch;
    y2 = mid_h + y1;
    part.x = x0;
    part.y = y2;
    part.flags &= ~0xFu;
    sprite_put(&part);
    /* bottom right */
    part = *sprite;
    sprite_set_sub_image(&part, sprite->id, (s16)(s32)src_x2, (s16)(s32)src_y2, (s16)cw, (s16)ch);
    part.x = x2;
    part.y = y2;
    part.flags &= ~0xFu;
    sprite_put(&part);
    /* middle (stretched) */
    part = *sprite;
    sprite_set_sub_image(&part, sprite->id, (s16)cw, (s16)ch, (s16)(s32)mid_src_w, (s16)(s32)mid_src_h);
    stretch_x = mid_w / mid_src_w;
    stretch_y = mid_h / mid_src_h;
    part.x = x1;
    part.y = y1;
    part.flags &= ~0xFu;
    part.scale_x = part.scale_x * stretch_x;
    part.scale_y = part.scale_y * stretch_y;
    sprite_put(&part);

    /* top and bottom edges: whole copies of the middle of the image's edges, then the rest */
    if (0.0f != mid_w) {
        count = (s16)(s32)stretch_x;
        src_y2 = (f32)ch + mid_src_h;
        for (i = 0; i < count; i++) {
            part = *sprite;
            sprite_set_sub_image(&part, sprite->id, (s16)cw, 0, (s16)(s32)mid_src_w, (s16)ch);
            pos = x1 + (f32)i * mid_src_w;
            part.y = y0;
            part.flags &= ~0xFu;
            part.x = pos;
            sprite_put(&part);
            part = *sprite;
            sprite_set_sub_image(&part, sprite->id, (s16)cw, (s16)(s32)src_y2, (s16)(s32)mid_src_w, (s16)ch);
            part.x = pos;
            part.y = y2;
            part.flags &= ~0xFu;
            sprite_put(&part);
        }
        rest = mid_w - mid_src_w * (f32)count;
        part = *sprite;
        sprite_set_sub_image(&part, sprite->id, (s16)cw, 0, (s16)(s32)rest, (s16)ch);
        pos = x1 + (f32)i * mid_src_w;
        part.y = y0;
        part.flags &= ~0xFu;
        part.x = pos;
        sprite_put(&part);
        part = *sprite;
        sprite_set_sub_image(&part, sprite->id, (s16)cw, (s16)(s32)src_y2, (s16)(s32)rest, (s16)ch);
        part.x = pos;
        part.y = y2;
        part.flags &= ~0xFu;
        sprite_put(&part);
    }
    /* left and right edges */
    if (0.0f != mid_h) {
        count = (s16)(s32)stretch_y;
        src_x2 = (f32)cw + mid_src_w;
        for (i = 0; i < count; i++) {
            part = *sprite;
            sprite_set_sub_image(&part, sprite->id, 0, (s16)ch, (s16)cw, (s16)(s32)mid_src_h);
            pos = y1 + (f32)i * mid_src_h;
            part.x = x0;
            part.flags &= ~0xFu;
            part.y = pos;
            sprite_put(&part);
            part = *sprite;
            sprite_set_sub_image(&part, sprite->id, (s16)(s32)src_x2, (s16)ch, (s16)cw, (s16)(s32)mid_src_h);
            part.x = x2;
            part.y = pos;
            part.flags &= ~0xFu;
            sprite_put(&part);
        }
        rest = mid_h - mid_src_h * (f32)count;
        part = *sprite;
        sprite_set_sub_image(&part, sprite->id, 0, (s16)ch, (s16)cw, (s16)(s32)rest);
        pos = y1 + (f32)i * mid_src_h;
        part.x = x0;
        part.flags &= ~0xFu;
        part.y = pos;
        sprite_put(&part);
        part = *sprite;
        sprite_set_sub_image(&part, sprite->id, (s16)(s32)src_x2, (s16)ch, (s16)cw, (s16)(s32)rest);
        part.x = x2;
        part.y = pos;
        part.flags &= ~0xFu;
        sprite_put(&part);
    }
}

/* Sets the cell grid of an image sheet (sprite_set_grid_cell). */
/* @orig main_rel 0x00051564 */
void sprite_grid_set(s16 x, s16 y, s16 cell_w, s16 cell_h, s16 columns, s16 rows) {
    s_sprite_grid.x = x;
    s_sprite_grid.y = y;
    s_sprite_grid.cell_w = cell_w;
    s_sprite_grid.cell_h = cell_h;
    s_sprite_grid.columns = columns;
    s_sprite_grid.rows = rows;
}

/* Makes the sprite show cell (column, row) of the grid on image `id` (both clamped to the grid). */
/* @orig main_rel 0x0005158C */
void sprite_set_grid_cell(FontSprite* sprite, u32 id, s16 column, s16 row) {
    s32 max;

    max = s_sprite_grid.columns - 1;
    if (!(column <= max && column >= 0)) {
        if (column < 0) {
            column = 0;
        } else if (column > max) {
            column = (s16)max;
        }
    }
    max = s_sprite_grid.rows - 1;
    if (!(row <= max && row >= 0)) {
        if (row < 0) {
            row = 0;
        } else if (row > max) {
            row = (s16)max;
        }
    }
    sprite_set_sub_image(sprite, id, (s16)(s_sprite_grid.x + column * s_sprite_grid.cell_w),
                         (s16)(s_sprite_grid.y + row * s_sprite_grid.cell_h), s_sprite_grid.cell_w,
                         s_sprite_grid.cell_h);
}

/* Makes the sprite show the part x, y, width x height (pixels) of image `id`: the texture coordinates
 * select it and the scale is reduced so that the part keeps its pixel size. */
/* @orig main_rel 0x00051678 */
void sprite_set_sub_image(FontSprite* sprite, u32 id, s16 x, s16 y, s16 width, s16 height) {
    s16 image_h;
    s16 image_w;
    f32 inv_w;
    f32 inv_h;

    sprite->id = id;
    image_h = (s16)bitmap_get_height(id);
    image_w = (s16)bitmap_get_width(id);
    inv_w = 1.0f / (f32)image_w;
    inv_h = 1.0f / (f32)image_h;
    sprite->scale_x = sprite->scale_x * ((f32)width * inv_w);
    sprite->scale_y = sprite->scale_y * ((f32)height * inv_h);
    sprite->u0 = (f32)x * inv_w;
    sprite->v0 = (f32)y * inv_h;
    sprite->u1 = inv_w * (f32)(x + width);
    sprite->v1 = inv_h * (f32)(y + height);
}

/* sprite_set_sub_image for an image of image_w x image_h pixels given by the caller (the sprite keeps
 * its id; the customize module's own images). */
/* @orig main_rel 0x000517EC */
void sprite_set_sub_image_sized(FontSprite* sprite, s16 x, s16 y, s16 width, s16 height, s16 image_w,
                                s16 image_h) {
    f32 inv_w = 1.0f / (f32)image_w;
    f32 inv_h = 1.0f / (f32)image_h;

    sprite->scale_x = sprite->scale_x * ((f32)width * inv_w);
    sprite->scale_y = sprite->scale_y * ((f32)height * inv_h);
    sprite->u0 = (f32)x * inv_w;
    sprite->v0 = (f32)y * inv_h;
    sprite->u1 = inv_w * (f32)(x + width);
    sprite->v1 = inv_h * (f32)(y + height);
}

/* Queues a hidden copy of the sprite (sprite_put) and remembers the queue entry it gets, as the second
 * texture stage of the following sprite_use_secondary sprites. */
/* @orig main_rel 0x00051914 */
void sprite_put_secondary(const FontSprite* sprite) {
    FontSprite copy = *sprite;

    copy.flags |= SPRITE_FLAG_HIDDEN;
    s_sprite_secondary = &s_sprite_queue[s_sprite_queue_count];
    sprite_put(&copy);
}

/* The sprite gets the last sprite_put_secondary sprite as its second texture stage. */
/* @orig main_rel 0x00051990 */
void sprite_use_secondary(FontSprite* sprite) {
    sprite->secondary = s_sprite_secondary;
    sprite->flags |= SPRITE_FLAG_SECONDARY;
}

/* Bytes per texel of the texture formats (GXTexFmt): I4 and CMPR 0.5, I8, IA4 and Z8 1, IA8, RGB565,
 * RGB5A3 and Z16 2, RGBA8 and Z24X8 4, the others 0. */
/* @orig main_rel 0x000519AC */
f32 sprite_tex_bytes_per_pixel(u32 format) {
    switch (format) {
    case GX_TF_I4:
    case GX_TF_CMPR:
        return 0.5f;
    case GX_TF_I8:
    case GX_TF_IA4:
    case GX_TF_Z8:
        return 1.0f;
    case GX_TF_IA8:
    case GX_TF_RGB565:
    case GX_TF_RGB5A3:
    case GX_TF_Z16:
        return 2.0f;
    case GX_TF_RGBA8:
    case GX_TF_Z24X8:
        return 4.0f;
    default:
        return 0.0f;
    }
}

/* A 640x480 screen x position mapped onto the current GX viewport. */
/* @orig main_rel 0x000519FC */
f32 sprite_viewport_x(f32 x) {
    f32 viewport[6];
    f32 left;
    f32 width;
    f32 offset;

    GXGetViewportv(viewport);
    left = viewport[0];
    width = viewport[2];
    offset = (640.0f * left) / (f32)video_get_fb_width();
    return (x * width) / (f32)video_get_fb_width() + offset;
}

/* A 640x480 screen y position mapped onto the current GX viewport. */
/* @orig main_rel 0x00051AC0 */
f32 sprite_viewport_y(f32 y) {
    f32 viewport[6];
    f32 top;
    f32 height;
    f32 offset;

    GXGetViewportv(viewport);
    top = viewport[1];
    height = viewport[3];
    offset = (480.0f * top) / (f32)video_get_xfb_height();
    return (y * height) / (f32)video_get_xfb_height() + offset;
}

/* A horizontal scale mapped onto the current GX viewport. */
/* @orig main_rel 0x00051B84 */
f32 sprite_viewport_scale_x(f32 scale) {
    f32 viewport[6];
    f32 width;

    GXGetViewportv(viewport);
    width = viewport[2];
    return (scale * width) / (f32)video_get_fb_width();
}

/* A vertical scale mapped onto the current GX viewport. */
/* @orig main_rel 0x00051BFC */
f32 sprite_viewport_scale_y(f32 scale) {
    f32 viewport[6];
    f32 height;

    GXGetViewportv(viewport);
    height = viewport[3];
    return (scale * height) / (f32)video_get_xfb_height();
}

/* Maps the position and scale of a sprite object's sprite onto the current GX viewport (in place). */
/* @orig main_rel 0x00051C74 */
void sprite_obj_map_to_viewport(SpriteObj* obj) {
    /* inlined in the original */
    obj->sprite.x = sprite_viewport_x(obj->sprite.x);
    obj->sprite.y = sprite_viewport_y(obj->sprite.y);
    obj->sprite.scale_x = sprite_viewport_scale_x(obj->sprite.scale_x);
    obj->sprite.scale_y = sprite_viewport_scale_y(obj->sprite.scale_y);
}

/* sprite_put of a copy of the sprite with its position and scale mapped onto the current GX viewport. */
/* @orig main_rel 0x00051E60 */
void sprite_put_viewport(const FontSprite* sprite) {
    FontSprite copy = *sprite;

    /* inlined in the original */
    copy.x = sprite_viewport_x(copy.x);
    copy.y = sprite_viewport_y(copy.y);
    copy.scale_x = sprite_viewport_scale_x(copy.scale_x);
    copy.scale_y = sprite_viewport_scale_y(copy.scale_y);
    sprite_put(&copy);
}

/* Squeezes the following sprites horizontally around center_x in the 16:9 screen modes. */
/* @orig main_rel 0x00052070 */
void sprite_set_wide_center(s32 center_x) {
    g_sprite_wide_center_x = center_x;
    g_sprite_wide_enabled = 1;
}

/* Ends the 16:9 squeeze of sprite_set_wide_center for the following sprites (centre back to 0). */
/* @orig main_rel 0x00052088 */
void sprite_clear_wide(void) {
    g_sprite_wide_enabled = 0;
    g_sprite_wide_center_x = 0;
}

/* Saves the wide-screen squeeze setting (one level). */
/* @orig main_rel 0x000520A0 */
void sprite_push_wide(void) {
    s_sprite_wide_saved_enabled = g_sprite_wide_enabled;
    s_sprite_wide_saved_center_x = g_sprite_wide_center_x;
}

/* Puts back the squeeze setting sprite_push_wide saved. */
/* @orig main_rel 0x000520CC */
void sprite_pop_wide(void) {
    g_sprite_wide_enabled = s_sprite_wide_saved_enabled;
    g_sprite_wide_center_x = s_sprite_wide_saved_center_x;
}

/* A screen x position with the wide-screen squeeze applied (16:9 mode with sprite_set_wide_center on:
 * moved towards the centre x to 0.75 of its distance). */
/* @orig main_rel 0x000520F8 */
f32 sprite_wide_x(s32 x) {
    if (prog_is_wide_screen() && g_sprite_wide_enabled != 0) {
        return (f32)g_sprite_wide_center_x + 0.75f * (f32)(x - g_sprite_wide_center_x);
    }
    return (f32)x;
}

/* A screen width with the wide-screen squeeze applied (0.75 of it in the squeezed 16:9 mode). */
/* @orig main_rel 0x000521B8 */
f32 sprite_wide_width(s32 width) {
    if (prog_is_wide_screen() && g_sprite_wide_enabled != 0) {
        return 0.75f * (f32)width;
    }
    return (f32)width;
}

/* Vertex function of slanted text: moves the two top corners right by FontSprite.vertex_param. */
/* @orig main_rel 0x00052250 */
void sprite_vtx_slant(FontSprite* sprite, FontVertex* vertices) {
    vertices[0].x = vertices[0].x + sprite->vertex_param;
    vertices[1].x = vertices[1].x + sprite->vertex_param;
}

/* Vertex function: the texture colour blends between the added colour (texture black) and the sprite
 * colour (texture white); the alpha is the sprite's alpha alone. */
/* @orig main_rel 0x00052270 */
void sprite_vtx_color_lerp(FontSprite* sprite, FontVertex* vertices) {
    GXColor color;
    GXColor color_add;

    (void)vertices;
    color.r = sprite->color.r;
    color.g = sprite->color.g;
    color.b = sprite->color.b;
    color.a = (u8)(s32)(255.0f * sprite->alpha);
    color_add.r = sprite->color_add.r;
    color_add.g = sprite->color_add.g;
    color_add.b = sprite->color_add.b;
    color_add.a = 0;
    GXSetTevColor(GX_TEVREG0, color);
    GXSetTevColor(GX_TEVREG1, color_add);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_C1, GX_CC_C0, GX_CC_TEXC, GX_CC_ZERO);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0);
}

/* Vertex function of outlined text (FontSpriteVertexFunc): draws the sprite four times, moved up, down,
 * left and right by the offsets of outline style FontSprite.vertex_param, in the style's colour (TEV register
 * C1), slightly behind it; then sets C1 to the sprite's colour (alpha 0) for the sprite itself. Nothing
 * for SPRITE_FLAG_NO_INTENSITY sprites. */
/* @orig main_rel 0x0005233C */
void sprite_vtx_outline(FontSprite* sprite, FontVertex* vertices) {
    SpriteOutlineStyle styles[9];
    const SpriteOutlineStyle* style;
    FontSprite s;
    GXColor color;
    f32 dx;
    f32 dy;
    f32 z;

    memcpy(styles, s_sprite_outline_styles, sizeof(styles));
    style = &styles[(u32)sprite->vertex_param];
    if (sprite->flags & SPRITE_FLAG_NO_INTENSITY) {
        return;
    }
    s = *sprite;
    color = style->color;
    dx = style->offset_x;
    dy = style->offset_y;
    GXSetTevColor(GX_TEVREG1, color);
    GXBegin(GX_QUADS, GX_VTXFMT7, 16);
    z = -(0.1f + s.z);
    /* up */
    GXPosition3f32(vertices[0].x, vertices[0].y - dy, z);
    GXTexCoord2f32(s.u0, s.v0);
    GXPosition3f32(vertices[1].x, vertices[1].y - dy, z);
    GXTexCoord2f32(s.u1, s.v0);
    GXPosition3f32(vertices[3].x, vertices[3].y - dy, z);
    GXTexCoord2f32(s.u1, s.v1);
    GXPosition3f32(vertices[2].x, vertices[2].y - dy, z);
    GXTexCoord2f32(s.u0, s.v1);
    /* down */
    GXPosition3f32(vertices[0].x, vertices[0].y + dy, z);
    GXTexCoord2f32(s.u0, s.v0);
    GXPosition3f32(vertices[1].x, vertices[1].y + dy, z);
    GXTexCoord2f32(s.u1, s.v0);
    GXPosition3f32(vertices[3].x, vertices[3].y + dy, z);
    GXTexCoord2f32(s.u1, s.v1);
    GXPosition3f32(vertices[2].x, vertices[2].y + dy, z);
    GXTexCoord2f32(s.u0, s.v1);
    /* left */
    GXPosition3f32(vertices[0].x - dx, vertices[0].y, z);
    GXTexCoord2f32(s.u0, s.v0);
    GXPosition3f32(vertices[1].x - dx, vertices[1].y, z);
    GXTexCoord2f32(s.u1, s.v0);
    GXPosition3f32(vertices[3].x - dx, vertices[3].y, z);
    GXTexCoord2f32(s.u1, s.v1);
    GXPosition3f32(vertices[2].x - dx, vertices[2].y, z);
    GXTexCoord2f32(s.u0, s.v1);
    /* right */
    GXPosition3f32(vertices[0].x + dx, vertices[0].y, z);
    GXTexCoord2f32(s.u0, s.v0);
    GXPosition3f32(vertices[1].x + dx, vertices[1].y, z);
    GXTexCoord2f32(s.u1, s.v0);
    GXPosition3f32(vertices[3].x + dx, vertices[3].y, z);
    GXTexCoord2f32(s.u1, s.v1);
    GXPosition3f32(vertices[2].x + dx, vertices[2].y, z);
    GXTexCoord2f32(s.u0, s.v1);
    color.r = s.color.r;
    color.g = s.color.g;
    color.b = s.color.b;
    color.a = 0;
    GXSetTevColor(GX_TEVREG1, color);
}

/* Vertex function of SPRITE_FLAG_PIXELS sprites (the customize module's editor): loads the sprite's own
 * image again as texture map 0 with point sampling (the pixels are not flushed here). */
/* @orig main_rel 0x00052690 */
void sprite_vtx_pixels_point(FontSprite* sprite, FontVertex* vertices) {
    (void)vertices;
    GXInitTexObj(&s_sprite_vtx_texobj, sprite->pixels, sprite->width, sprite->height, (GXTexFmt)sprite->format,
                 GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&s_sprite_vtx_texobj, GX_NEAR, GX_NEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
    gxutil_load_tex_obj(&s_sprite_vtx_texobj, GX_TEXMAP0);
}

/* Vertex function of additively drawn sprites (FontSpriteVertexFunc): the sprite's colours into the TEV
 * registers and additive blending. */
/* @orig main_rel 0x00052718 */
void sprite_vtx_additive(FontSprite* sprite, FontVertex* vertices) {
    GXColor color;

    (void)vertices;
    color.r = sprite->color.r;
    color.g = sprite->color.g;
    color.b = sprite->color.b;
    color.a = (u8)(s32)(255.0f * sprite->alpha);
    GXSetTevColor(GX_TEVREG0, color);
    GXSetTevColor(GX_TEVREG1, sprite->color_add);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
}

/* Vertex function (enemy_ctrl.c): the image of the sprite_put_secondary sprite as texture map 1 through
 * texture matrix 1 (its position, scale and rotation inverted); TEV stage 0 gives black and stage 1 white
 * where the mask is white and TEV colour C1 where it is black (alpha from stage 0). Returns before the
 * TEV set-up when the mask is scaled to nothing or its bitmap is not loaded. */
/* @orig main_rel 0x000527B4 */
void sprite_vtx_mask(FontSprite* sprite, FontVertex* vertices) {
    FontSprite* mask = s_sprite_secondary;
    Mtx mtx;

    (void)sprite;
    (void)vertices;
    if (mask != NULL) {
        u32 id;
        BitmapFile* file;

        gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
        mathutil_mtxA_from_translate_xyz(mask->x, mask->y, 0.0f);
        mathutil_mtxA_scale_xyz(mask->scale_x, mask->scale_y, 1.0f);
        mathutil_mtxA_rotate_z(mask->rot_z);
        mathutil_mtxA_invert();
        mathutil_mtxA_to_mtx(mtx);
        gxutil_set_tex_coord_gen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX1, GX_FALSE, GX_PTIDENTITY);
        GXLoadTexMtxImm(mtx, GX_TEXMTX1, GX_MTX2x4);
        id = mask->id;
        file = g_bitmap_ctgrs[(u16)(id >> 8)].file;
        if (0.0f == mask->scale_x || 0.0f == mask->scale_y || file == NULL) {
            return;
        }
        gxutil_load_tex_obj(&file->texobjs[id & 0xFF], GX_TEXMAP1);
    }
    gxutil_set_num_tex_gens(2);
    gxutil_set_num_tev_stages(2);
    gxutil_set_tev_direct(GX_TEVSTAGE1);
    gxutil_set_tev_order(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP1, GX_COLOR_NULL);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO);
    gxutil_set_tev_color_in(GX_TEVSTAGE1, GX_CC_C1, GX_CC_ONE, GX_CC_TEXC, GX_CC_ZERO);
    gxutil_set_tev_color_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

/* Draws a printf-formatted text at x, y four times with the glow vertex functions (z, z + 0.1, z + 0.2,
 * z + 0.3) and, except in language 5, once more 3 pixels lower with sprite_vtx_glow_drop at z + 0.5. */
/* @orig main_rel 0x00052968 */
void font_printf_glow(s32 x, s32 y, f32 z, const char* format, ...) {
    /* .rodata 0x281C (the end of the s_sprite_outline_styles object) */
    FontSpriteVertexFunc funcs[4] = {sprite_vtx_glow_0, sprite_vtx_glow_1, sprite_vtx_glow_2, sprite_vtx_glow_3};
    char text[0x1000];
    va_list args;
    u32 i;

    va_start(args, format);
    /* port: vsnprintf; the original vsprintf has no bound */
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    for (i = 0; i < 4; i++) {
        font_print_set_pos((f32)x, (f32)y);
        font_print_set_vertex_func(funcs[i]);
        font_print_set_z(z + 0.1f * (f32)(s32)i);
        font_print(text);
    }
    if (g_language != LANGUAGE_JAPANESE) {
        font_print_set_pos((f32)x, (f32)(y + 3));
        font_print_set_vertex_func(sprite_vtx_glow_drop);
        font_print_set_z(0.5f + z);
        font_print(text);
    }
}

static void sprite_vtx_glow(FontSprite* sprite, FontVertex* vertices, s16 angle);

/* The glow at 0, 22.5, 45 and 67.5 degrees. */
/* @orig main_rel 0x00052B68 */
void sprite_vtx_glow_0(FontSprite* sprite, FontVertex* vertices) {
    sprite_vtx_glow(sprite, vertices, 0);
}

/* The glow at 22.5 degrees (angle 0x1000). */
/* @orig main_rel 0x00052B8C */
void sprite_vtx_glow_1(FontSprite* sprite, FontVertex* vertices) {
    sprite_vtx_glow(sprite, vertices, 0x1000);
}

/* The glow at 45 degrees (angle 0x2000). */
/* @orig main_rel 0x00052BB0 */
void sprite_vtx_glow_2(FontSprite* sprite, FontVertex* vertices) {
    sprite_vtx_glow(sprite, vertices, 0x2000);
}

/* The glow at 67.5 degrees (angle 0x3000). */
/* @orig main_rel 0x00052BD4 */
void sprite_vtx_glow_3(FontSprite* sprite, FontVertex* vertices) {
    sprite_vtx_glow(sprite, vertices, 0x3000);
}

/* The TEV set-up of the glow vertex functions: texture coordinates 0-3 through texture matrices 0-3 from
 * the sprite's texture coordinates, stages 0-3 sum the four samples of texture map 0 (colour and alpha),
 * stage 4 gives C0 * sum + C1 / A0 * sum + A1 (inlined twice by the original). */
static inline void sprite_glow_setup_tev(void) {
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));
    gxutil_set_num_tev_stages(5);
    gxutil_set_num_tex_gens(4);
    gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tex_coord_gen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX1, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tex_coord_gen(GX_TEXCOORD2, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX2, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tex_coord_gen(GX_TEXCOORD3, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX3, GX_FALSE, GX_PTIDENTITY);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tev_direct(GX_TEVSTAGE1);
    gxutil_set_tev_direct(GX_TEVSTAGE2);
    gxutil_set_tev_direct(GX_TEVSTAGE3);
    gxutil_set_tev_direct(GX_TEVSTAGE4);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_order(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_order(GX_TEVSTAGE2, GX_TEXCOORD2, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_order(GX_TEVSTAGE3, GX_TEXCOORD3, GX_TEXMAP0, GX_COLOR_NULL);
    gxutil_set_tev_order(GX_TEVSTAGE4, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR_NULL);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_color_in(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_TEXC, GX_CC_ONE, GX_CC_CPREV);
    gxutil_set_tev_color_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE1, GX_CA_TEXA, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_color_in(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_TEXC, GX_CC_ONE, GX_CC_CPREV);
    gxutil_set_tev_color_op(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE2, GX_CA_TEXA, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_color_in(GX_TEVSTAGE3, GX_CC_ZERO, GX_CC_TEXC, GX_CC_ONE, GX_CC_CPREV);
    gxutil_set_tev_color_op(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE3, GX_CA_TEXA, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_color_in(GX_TEVSTAGE4, GX_CC_ZERO, GX_CC_C0, GX_CC_CPREV, GX_CC_C1);
    gxutil_set_tev_color_op(GX_TEVSTAGE4, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE4, GX_CA_ZERO, GX_CA_A0, GX_CA_APREV, GX_CA_A1);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE4, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

/* The glow vertex functions: texture matrices 0-3 translate the texture coordinates by FontSprite.vertex_param
 * in the directions angle, angle + 90, + 180 and + 270 degrees; then sprite_glow_setup_tev. */
/* @orig main_rel 0x00052BF8 */
static void sprite_vtx_glow(FontSprite* sprite, FontVertex* vertices, s16 angle) {
    (void)vertices;
    mathutil_mtxA_from_identity();
    g_mtxa[0][3] = sprite->vertex_param * mathutil_sin((s16)(angle + 0x4000));
    g_mtxa[1][3] = sprite->vertex_param * mathutil_sin(angle);
    GXLoadTexMtxImm(g_mtxa, GX_TEXMTX0, GX_MTX2x4);
    g_mtxa[0][3] = sprite->vertex_param * mathutil_sin((s16)(angle + 0x8000));
    g_mtxa[1][3] = sprite->vertex_param * mathutil_sin((s16)(angle + 0x4000));
    GXLoadTexMtxImm(g_mtxa, GX_TEXMTX1, GX_MTX2x4);
    g_mtxa[0][3] = sprite->vertex_param * mathutil_sin((s16)(angle + 0xC000));
    g_mtxa[1][3] = sprite->vertex_param * mathutil_sin((s16)(angle + 0x8000));
    GXLoadTexMtxImm(g_mtxa, GX_TEXMTX2, GX_MTX2x4);
    g_mtxa[0][3] = sprite->vertex_param * mathutil_sin((s16)(angle + 0x10000));
    g_mtxa[1][3] = sprite->vertex_param * mathutil_sin((s16)(angle + 0xC000));
    GXLoadTexMtxImm(g_mtxa, GX_TEXMTX3, GX_MTX2x4);
    sprite_glow_setup_tev(); /* inlined in the original */
}

/* The glow of the drop shadow of font_printf_glow: four samples FontSprite.vertex_param texels away at -33.75,
 * -11.25, 11.25 and 33.75 degrees around straight down, 0.125 lower; then sprite_glow_setup_tev. */
/* @orig main_rel 0x000530C8 */
void sprite_vtx_glow_drop(FontSprite* sprite, FontVertex* vertices) {
    (void)vertices;
    mathutil_mtxA_from_identity();
    g_mtxa[0][3] = sprite->vertex_param * mathutil_sin(-0x1800);
    g_mtxa[1][3] = 0.125f + sprite->vertex_param * mathutil_sin(-0x5800);
    GXLoadTexMtxImm(g_mtxa, GX_TEXMTX0, GX_MTX2x4);
    g_mtxa[0][3] = sprite->vertex_param * mathutil_sin(-0x800);
    g_mtxa[1][3] = 0.125f + sprite->vertex_param * mathutil_sin(-0x4800);
    GXLoadTexMtxImm(g_mtxa, GX_TEXMTX1, GX_MTX2x4);
    g_mtxa[0][3] = sprite->vertex_param * mathutil_sin(0x800);
    g_mtxa[1][3] = 0.125f + sprite->vertex_param * mathutil_sin(-0x3800);
    GXLoadTexMtxImm(g_mtxa, GX_TEXMTX2, GX_MTX2x4);
    g_mtxa[0][3] = sprite->vertex_param * mathutil_sin(0x1800);
    g_mtxa[1][3] = 0.125f + sprite->vertex_param * mathutil_sin(-0x2800);
    GXLoadTexMtxImm(g_mtxa, GX_TEXMTX3, GX_MTX2x4);
    sprite_glow_setup_tev(); /* inlined in the original */
}

/* Puts the outline of a width x height rectangle at x, y (top left) with lines `thickness` pixels wide, in
 * the given colour: four sprites of bitmap 18 (8x8 pixels), the bottom line above y + height and the right
 * line left of x + width (the sel module's debug display).
 * port: the original takes the GXColor by value (CodeWarrior passes a pointer to a copy). */
/* @orig main_rel 0x000535A0 */
void sprite_put_rect_outline(GXColor color, f32 x, f32 y, f32 z, f32 width, f32 height, f32 thickness) {
    FontSprite sprite;
    f32 line_w;
    f32 line_t;
    f32 line_h;

    /* top */
    sprite = g_font_sprite_default;
    line_w = width * 0.125f;
    line_t = thickness * 0.125f;
    sprite.id = BITMAP_ID(0, 18);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    sprite.scale_x = sprite.scale_x * line_w;
    sprite.scale_y = sprite.scale_y * line_t;
    sprite.color = color;
    sprite_put(&sprite);
    /* left */
    sprite = g_font_sprite_default;
    line_h = height * 0.125f;
    sprite.id = BITMAP_ID(0, 18);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    sprite.scale_x = sprite.scale_x * line_t;
    sprite.scale_y = sprite.scale_y * line_h;
    sprite.color = color;
    sprite_put(&sprite);
    /* bottom (anchored at its bottom edge) */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0, 18);
    sprite.x = x;
    sprite.y = y + height;
    sprite.z = z;
    sprite.scale_x = sprite.scale_x * line_w;
    sprite.scale_y = sprite.scale_y * line_t;
    sprite.flags = 1 | (SPRITE_ALIGN_END << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.color = color;
    sprite_put(&sprite);
    /* right (anchored at its right edge) */
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0, 18);
    sprite.x = x + width;
    sprite.y = y;
    sprite.z = z;
    sprite.scale_x = sprite.scale_x * line_t;
    sprite.scale_y = sprite.scale_y * line_h;
    sprite.flags = SPRITE_ALIGN_END | (1 << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite.color = color;
    sprite_put(&sprite);
}

/* Pulsing colours with the frame counter: during the first half of each period `add` goes from black to
 * add_level grey and back (mul white), during the second half `mul` goes from white down to min_mul and
 * back (add black). */
/* @orig main_rel 0x00053830 */
void sprite_color_pulse(u32 period, u8 add_level, GXColor* add, GXColor* mul, f32 min_mul) {
    u32 t = (u32)g_frame_counter % period;
    f32 s;
    u8 level;

    if (t < (period >> 1)) {
        s = mathutil_sin((s16)(s32)(65536.0f * (f32)t / (f32)period));
        level = (u8)(s32)((f32)add_level * s);
        add->b = level;
        add->g = level;
        add->r = level;
        add->a = 0;
        *mul = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
    } else {
        s = mathutil_sin((s16)(s32)(65536.0f * (f32)t / (f32)period));
        level = (u8)(s32)(255.0f * (1.0f + (1.0f - min_mul) * s));
        mul->b = level;
        mul->g = level;
        mul->r = level;
        mul->a = 0;
        *add = (GXColor){0x00, 0x00, 0x00, 0x00};
    }
}

/* a * t + b * (1 - t), per component. */
/* @orig main_rel 0x000539CC */
GXColor font_color_lerp(const GXColor* a, const GXColor* b, f32 t) {
    GXColor color;
    f32 u = 1.0f - t;

    color.r = (u8)(s32)((f32)a->r * t + (f32)b->r * u);
    color.g = (u8)(s32)((f32)a->g * t + (f32)b->g * u);
    color.b = (u8)(s32)((f32)a->b * t + (f32)b->b * u);
    color.a = (u8)(s32)((f32)a->a * t + (f32)b->a * u);
    return color;
}

/* Puts a panel (bitmap 12, borders 8 pixels) of width x height centred on x, y; color NULL: white. */
/* @orig main_rel 0x00053B14 */
void font_draw_panel(const GXColor* color, f32 x, f32 y, f32 width, f32 height, f32 z) {
    FontSprite sprite = g_font_sprite_default;

    sprite.id = BITMAP_ID(0, 12);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    if (color != NULL) {
        sprite.alpha = (f32)(color->a / 255.0);
        sprite.color = *color;
    }
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame_ex(&sprite, width, height, 8.0f, 8.0f, 8.0f, 8.0f);
}

/* Puts a window (bitmap 2, borders 13 / 26 pixels) of width x height centred on x, y; color NULL: white. */
/* @orig main_rel 0x00053BD8 */
void font_draw_window(const GXColor* color, f32 x, f32 y, f32 width, f32 height, f32 z) {
    FontSprite sprite = g_font_sprite_default;

    sprite.id = BITMAP_ID(0, 2);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    if (color != NULL) {
        sprite.alpha = (f32)(color->a / 255.0);
        sprite.color = *color;
    }
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame(&sprite, width, height, 13.0f, 26.0f); /* inlined in the original */
}

/* Prints a text centred on x, y at `scale` and puts a window (bitmap 12, borders 8 pixels) around it,
 * margin * scale pixels larger than the text; z at least 0.01 (the text slightly in front). */
/* @orig main_rel 0x00053C9C */
void font_draw_text_window(const GXColor* color, const char* text, f32 x, f32 y, f32 z, f32 margin, f32 scale) {
    FontSprite sprite;
    f32 border;
    f32 width;
    f32 height;

    if (!(z >= 0.01f)) { /* (a NaN also becomes 0.01, as on the console) */
        z = 0.01f;
    }
    font_print_set_pos(x, y);
    font_print_set_z((f32)(z - 0.0005));
    font_print_set_scale(scale, scale);
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    font_print(text);
    border = margin * scale;
    width = border + font_get_text_width(text);
    height = border + font_get_text_height(text);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0, 12);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    if (color != NULL) {
        sprite.alpha = (f32)(color->a / 255.0);
        sprite.color = *color;
    }
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame(&sprite, width, height, 8.0f, 8.0f); /* inlined in the original */
}

/* Prints a text centred on x, y at `scale` and puts a window (bitmap 2, borders 13 / 26 pixels) around
 * it, margin * scale pixels larger than the text; z at least 0.01 (the text slightly in front). The
 * option module's titles and messages. */
/* @orig main_rel 0x00053E40 */
void font_draw_title_window(const GXColor* color, const char* text, f32 x, f32 y, f32 z, f32 margin, f32 scale) {
    FontSprite sprite;
    f32 border;
    f32 width;
    f32 height;

    if (!(z >= 0.01f)) { /* (a NaN also becomes 0.01, as on the console) */
        z = 0.01f;
    }
    font_print_set_pos(x, y);
    font_print_set_z((f32)(z - 0.0005));
    font_print_set_scale(scale, scale);
    font_print_set_align(FONT_ALIGN_CENTER | FONT_ALIGN_MIDDLE);
    font_print(text);
    border = margin * scale;
    width = border + font_get_text_width(text);
    height = border + font_get_text_height(text);
    sprite = g_font_sprite_default;
    sprite.id = BITMAP_ID(0, 2);
    sprite.x = x;
    sprite.y = y;
    sprite.z = z;
    if (color != NULL) {
        sprite.alpha = (f32)(color->a / 255.0);
        sprite.color = *color;
    }
    sprite.flags = SPRITE_ALIGN_CENTER | (SPRITE_ALIGN_CENTER << SPRITE_FLAG_ALIGN_Y_SHIFT);
    sprite_put_frame_ex(&sprite, width, height, 13.0f, 13.0f, 26.0f, 26.0f);
}

/* Puts cell `index` of an image sheet of 20x20 pixel cells, ten per row, with the sprite (the sprite
 * shows that cell afterwards). */
/* @orig main_rel 0x00053FE4 */
void sprite_put_cell20(FontSprite* sprite, u8 index) {
    s16 x = (s16)((index % 10) * 20);
    s16 y = (s16)((index / 10) * 20);

    sprite_set_sub_image(sprite, sprite->id, x, y, 20, 20); /* inlined in the original */
    sprite_put(sprite);
}

/* The ordinal suffix of n in a language (font_ordinal_suffix). */
/* @orig main_rel 0x0005415C */
const char* font_ordinal_suffix_lang(u32 n, s32 language) {
    return font_ordinal_suffix(n, language);
}

/* The ordinal suffix of n in the current language. */
/* @orig main_rel 0x0005417C */
const char* font_ordinal_suffix_cur(u32 n) {
    return font_ordinal_suffix(n, g_language);
}

/* The ordinal suffix of n ("st", "nd", "rd", "th" in English, "." in the other European languages,
 * nothing in language 5 and for 0); the language is clamped to 0..5. */
/* @orig main_rel 0x000541A8 */
const char* font_ordinal_suffix(u32 n, s32 language) {
    u32 last2;
    u32 last;
    s32 kind;
    BOOL teen;
    BOOL th;

    if (n == 0) {
        return s_ordinal_none;
    }
    last2 = n % 100;
    teen = FALSE;
    if (last2 >= 10 && last2 <= 20) {
        teen = TRUE;
    }
    if (teen) {
        kind = 3;
    } else {
        last = last2 % 10;
        th = FALSE;
        if (last >= 4 || last == 0) {
            th = TRUE;
        }
        kind = 3;
        if (!th) {
            kind = (s32)last - 1;
        }
    }
    if (language < 0) {
        language = 0;
    } else if (language > 5) {
        language = 5;
    }
    return s_ordinal_suffixes[kind][language];
}

/* Adds (x, y) to the position of the sprites sprite_put queues from now on; (0, 0) ends it. */
/* @orig main_rel 0x00054278 */
void sprite_set_global_offset(s32 x, s32 y) {
    s_sprite_offset_x = x;
    s_sprite_offset_y = y;
}

/* Multiplies the alpha of the sprites sprite_put queues from now on by alpha (1.0 leaves it unchanged). */
/* @orig main_rel 0x0005428C */
void sprite_set_global_alpha(f32 alpha) {
    s_sprite_global_alpha = alpha;
}

/* The x offset of sprite_set_global_offset. */
/* @orig main_rel 0x00054298 */
s32 sprite_get_global_offset_x(void) {
    return s_sprite_offset_x;
}

/* The y offset of sprite_set_global_offset. */
/* @orig main_rel 0x000542A8 */
s32 sprite_get_global_offset_y(void) {
    return s_sprite_offset_y;
}

/* The alpha factor of sprite_set_global_alpha. */
/* @orig main_rel 0x000542B8 */
f32 sprite_get_global_alpha(void) {
    return s_sprite_global_alpha;
}

/* Sets up the 2D ordering table with node_num buckets for the depths z_near..z_far. */
/* @orig main_rel 0x000542C4 */
void sprite_order_init(FontOrderNode* nodes, u32 node_num, f32 z_offset, f32 z_near, f32 z_far) {
    f32 z_range = z_far - z_near;

    g_sprite_order.nodes = nodes;
    g_sprite_order.node_num = node_num;
    g_sprite_order.z_offset = z_offset;
    g_sprite_order.z_near = z_near;
    g_sprite_order.z_far = z_far;
    g_sprite_order.z_range = z_range;
    sprite_order_reset();
}

/* Empties the ordering table (and the work buffer). */
/* @orig main_rel 0x00054320 */
void sprite_order_reset(void) {
    sprite_order_link(g_sprite_order.nodes, (s32)g_sprite_order.node_num, TRUE);
    g_sprite_order.lowest = &g_sprite_order.nodes[g_sprite_order.node_num - 1];
    g_sprite_order.highest = g_sprite_order.nodes;
}

/* The bucket for depth d (the distance beyond z_near, already offset): 0 in front of z_near, then
 * node_num * d / (d + z_range) (so the buckets get deeper further away), at most the last one. The used
 * range of the table grows to include it. Inlined by the original into sprite_order_bucket_z and
 * sprite_order_bucket_pos. */
static inline FontOrderNode* sprite_order_bucket(f32 d) {
    SpriteOrderTable* table = &g_sprite_order;
    FontOrderNode* node;
    s32 index;

    if (!(d >= 0.0f)) { /* (d < 0; a NaN also takes bucket 0, as on the console) */
        index = 0;
    } else {
        index = (s32)(((f32)(s32)table->node_num * d) / (d + table->z_range));
        if (index >= (s32)table->node_num) {
            index = (s32)table->node_num - 1;
        }
    }
    node = &table->nodes[index];
    if (table->lowest > node) {
        table->lowest = node;
    }
    if (table->highest < node) {
        table->highest = node;
    }
    return node;
}

/* The bucket for view-space depth z (negative in front of the eye). */
/* @orig main_rel 0x00054384 */
FontOrderNode* sprite_order_bucket_z(f32 z) {
    return sprite_order_bucket((-z + g_sprite_order.z_offset) - g_sprite_order.z_near);
}

/* Bucket `index` of the ordering table (0: the nearest); widens the used range. */
/* @orig main_rel 0x00054448 */
FontOrderNode* sprite_order_bucket_at(s32 index) {
    FontOrderNode* node = &g_sprite_order.nodes[index];

    if (g_sprite_order.lowest > node) {
        g_sprite_order.lowest = node;
    }
    if (g_sprite_order.highest < node) {
        g_sprite_order.highest = node;
    }
    return node;
}

/* The bucket for a position: transformed by matrix A, its distance from the eye (with the depth at least
 * z_near). */
/* @orig main_rel 0x0005448C */
FontOrderNode* sprite_order_bucket_pos(const Vec* pos) {
    Vec p;
    f32 z_near;
    f32 dist;

    mathutil_mtxA_tf_point(pos, &p);
    z_near = g_sprite_order.z_near;
    p.z = -p.z;
    if (!(p.z >= z_near)) { /* (a NaN also becomes z_near, as on the console) */
        p.z = z_near;
    }
    dist = mathutil_sqrt(ppc_len2(p.x, p.y, p.z));
    return sprite_order_bucket((g_sprite_order.z_offset + dist) - z_near);
}

/* Draws what was put into the ordering table this frame (from the highest used bucket down to the
 * lowest), empties it, then draws the particles and the lines. */
/* @orig main_rel 0x000545B8 */
void sprite_order_draw(void) {
    SpriteOrderTable* table = &g_sprite_order;

    if (table->highest >= table->lowest) {
        if (table->lowest > table->nodes) {
            table->lowest[-1].next = NULL;
        }
        sprite_order_draw_chain(table->highest);
    }
    sprite_order_reset(); /* inlined in the original */
    ptclput_draw();
    avline_list_draw();
}

/* Links node_num empty buckets into one chain: each to the next one, or (down) each to the previous
 * one; also resets the work buffer. */
/* @orig main_rel 0x00054668 */
void sprite_order_link(FontOrderNode* nodes, s32 node_num, BOOL down) {
    s32 i;

    if (!down) {
        for (i = node_num - 1; i > 0; i--) {
            nodes->next = nodes + 1;
            nodes->draw = NULL;
            nodes++;
        }
        nodes->next = NULL;
        nodes->draw = NULL;
    } else {
        nodes += node_num - 1;
        for (i = node_num - 1; i > 0; i--) {
            nodes->next = nodes - 1;
            nodes->draw = NULL;
            nodes--;
        }
        nodes->next = NULL;
        nodes->draw = NULL;
    }
    sprite_work_reset();
}

/* Calls the draw function of every node of a chain. */
/* @orig main_rel 0x000547F8 */
void sprite_order_draw_chain(FontOrderNode* node) {
    for (; node != NULL; node = node->next) {
        if (node->draw != NULL) {
            GXPortInterpDequeue(node); /* port: the frame interpolation's tags of when it was queued (docs/FRAMERATE.md) */
            node->draw(node);
        }
    }
    GXPortInterpDequeue(NULL); /* port: (above) the tags of before the chain again */
}

/* Gives the whole work buffer back. */
/* @orig main_rel 0x00054848 */
void sprite_work_reset(void) {
    g_sprite_work.cur = g_sprite_work.base;
    g_sprite_work.left = g_sprite_work.size;
}

/* Hands the sprite work buffer its memory: size bytes at buffer, all of them free. */
/* @orig main_rel 0x00054868 */
void sprite_work_init(void* buffer, u32 size) {
    g_sprite_work.base = buffer;
    g_sprite_work.size = size;
    g_sprite_work.cur = g_sprite_work.base;
    g_sprite_work.left = g_sprite_work.size;
}

/* Links a draw node right after a bucket of the ordering table (it is drawn with that bucket). */
/* @orig main_rel 0x0005489C */
void sprite_order_insert(FontOrderNode* bucket, void* node) {
    FontOrderNode* n = node;

    n->next = bucket->next;
    bucket->next = n;
    GXPortInterpQueue(n); /* port: notes the frame interpolation's current tags for its draw (docs/FRAMERATE.md) */
}

/* Takes size bytes of the work buffer; NULL if fewer are left.
 * port: sizes are rounded up to 8 bytes so that the pieces keep 64-bit pointers aligned (the console
 * pieces are 4-byte multiples). */
/* @orig main_rel 0x000548AC */
void* sprite_work_alloc(u32 size) {
    u8* p;

    PORT_NOTE("work buffer pieces rounded up to 8 bytes");
    size = (size + 7u) & ~7u;
    if (g_sprite_work.left < size) {
        return NULL;
    }
    p = g_sprite_work.cur;
    g_sprite_work.cur = p + size;
    g_sprite_work.left -= size;
    return p;
}

/* The index of a bucket of the ordering table (searched among the first 0x1000), -1 if it is none. */
/* @orig main_rel 0x000548EC */
s32 sprite_order_bucket_index(const FontOrderNode* bucket) {
    s32 i;

    for (i = 0; i < FONT_ORDER_NODE_NUM; i++) {
        if (bucket == &g_sprite_order.nodes[i]) {
            return i;
        }
    }
    return -1;
}

/* Sets the view frustum: the camera, and the normals of the four side planes from
 * the half angles of the field of view (fovy degrees vertically, aspect * its tangent horizontally),
 * shifted by shift_x / shift_y (fractions of the half width / half height), in view space and rotated into
 * world space by the camera rotation (left in matrix A). 0x10000 = 360 degrees. */
/* @orig main_rel 0x000549F4 */
void view_frustum_set(const Vec* eye, const S16Vec* rot, f32 fovy, f32 aspect, f32 shift_x, f32 shift_y) {
    ViewFrustum* frustum = &((SpriteLcWork*)g_lc_work)->frustum;
    f32 sin_cos[2];
    f32 tan_y = 0.0f;
    f32 tan_x;
    s16 angle;
    s16 angle_top;
    s16 angle_bottom;
    s16 angle_right;
    s16 angle_left;

    /* Keeps the six inputs in the frustum. */
    frustum->eye = *eye;
    frustum->rot = *rot;
    frustum->fovy = fovy;
    frustum->aspect = aspect;
    frustum->shift_x = shift_x;
    frustum->shift_y = shift_y;

    /* The angles of planes 2 and 3 (angle_top, angle_bottom) from fovy, and from shift_y when it is not 0. */
    if (0.0f == shift_y) {
        angle = (s16)(s32)(182.04445f * fovy);
        angle_top = -angle / 2;
        angle_bottom = angle / 2;
    } else {
        tan_y = mathutil_tan((s16)(s32)(182.04445f * (0.5f * fovy)));
        angle_top = -mathutil_atan((f32)(tan_y * (1.0 - shift_y)));
        angle_bottom = mathutil_atan((f32)(tan_y * (1.0 + shift_y)));
    }
    /* The angles of planes 0 and 1 (angle_right, angle_left) from fovy and aspect, and from shift_x when not 0. */
    if (0.0f == shift_x) {
        angle = (s16)(mathutil_atan(aspect * mathutil_tan((s16)(s32)(182.04445f * (0.5 * fovy)))) * 2);
        angle_right = angle / 2;
        angle_left = -angle / 2;
    } else {
        if (0.0f == shift_y) {
            tan_x = aspect * mathutil_tan((s16)(s32)(182.04445f * (0.5f * fovy)));
        } else {
            tan_x = tan_y * aspect;
        }
        angle_right = mathutil_atan((f32)(tan_x * (1.0 + shift_x)));
        angle_left = -mathutil_atan((f32)(tan_x * (1.0 - shift_x)));
    }

    /* Matrix A: the translation by eye, then rotate_y, rotate_x and rotate_z by rot.y, rot.x and rot.z. */
    mathutil_mtxA_from_translate(eye);
    mathutil_mtxA_rotate_y(rot->y);
    mathutil_mtxA_rotate_x(rot->x);
    mathutil_mtxA_rotate_z(rot->z);

    /* Each plane: side_view from its angle, then side_world = side_view through matrix A as a direction (w = 0). */
    /* Planes 0 and 1 from angle_right and angle_left; their side_view y is 0. */
    mathutil_sin_cos_v((s16)(angle_right - 0x4000), sin_cos);
    frustum->side_view[0].x = -sin_cos[0];
    frustum->side_view[0].y = 0.0f;
    frustum->side_view[0].z = -sin_cos[1];
    mathutil_mtxA_tf_vec(&frustum->side_view[0], &frustum->side_world[0]);
    mathutil_sin_cos_v((s16)(angle_left + 0x4000), sin_cos);
    frustum->side_view[1].x = -sin_cos[0];
    frustum->side_view[1].y = 0.0f;
    frustum->side_view[1].z = -sin_cos[1];
    mathutil_mtxA_tf_vec(&frustum->side_view[1], &frustum->side_world[1]);
    /* Planes 2 and 3 from angle_top and angle_bottom; their side_view x is 0. */
    mathutil_sin_cos_v((s16)(angle_top + 0x4000), sin_cos);
    frustum->side_view[2].x = 0.0f;
    frustum->side_view[2].y = -sin_cos[0];
    frustum->side_view[2].z = -sin_cos[1];
    mathutil_mtxA_tf_vec(&frustum->side_view[2], &frustum->side_world[2]);
    mathutil_sin_cos_v((s16)(angle_bottom - 0x4000), sin_cos);
    frustum->side_view[3].x = 0.0f;
    frustum->side_view[3].y = -sin_cos[0];
    frustum->side_view[3].z = -sin_cos[1];
    mathutil_mtxA_tf_vec(&frustum->side_view[3], &frustum->side_world[3]);
}

/* Copies the view frustum out. */
/* @orig main_rel 0x00054DCC */
void view_frustum_get(ViewFrustum* dst) {
    lcmem_copy_words(dst, &((SpriteLcWork*)g_lc_work)->frustum, sizeof(ViewFrustum));
}

/* Sets the view frustum from a copy. */
/* @orig main_rel 0x00054E00 */
void view_frustum_load(const ViewFrustum* src) {
    lcmem_copy_words(&((SpriteLcWork*)g_lc_work)->frustum, src, sizeof(ViewFrustum));
}

/* Is a sphere (centre transformed by matrix A into view space) in front of the eye and inside the four
 * side planes of the view frustum? 0: not visible. */
/* @orig main_rel 0x00054E34 */
s32 view_frustum_test_sphere(const Vec* center, f32 radius) {
    ViewFrustum* frustum;
    Vec p;

    mathutil_mtxA_tf_point(center, &p);
    if (!(p.z <= radius)) { /* (a NaN is not visible, as on the console) */
        return 0;
    }
    radius = -radius;
    frustum = &((SpriteLcWork*)g_lc_work)->frustum;
    if (!(p.x * frustum->side_view[0].x + p.y * frustum->side_view[0].y + p.z * frustum->side_view[0].z >= radius)) {
        return 0;
    }
    if (!(p.x * frustum->side_view[1].x + p.y * frustum->side_view[1].y + p.z * frustum->side_view[1].z >= radius)) {
        return 0;
    }
    if (!(p.x * frustum->side_view[2].x + p.y * frustum->side_view[2].y + p.z * frustum->side_view[2].z >= radius)) {
        return 0;
    }
    if (!(p.x * frustum->side_view[3].x + p.y * frustum->side_view[3].y + p.z * frustum->side_view[3].z >= radius)) {
        return 0;
    }
    return 1;
}

/* view_frustum_test_sphere with the radius times scale (the view-space centre is kept in SpriteLcWork.test_pos). */
/* @orig main_rel 0x00054F5C */
s32 view_frustum_test_sphere_scaled(const Vec* center, f32 radius, f32 scale) {
    SpriteLcWork* lc = g_lc_work;
    Vec* p = &lc->test_pos;
    ViewFrustum* frustum;

    mathutil_mtxA_tf_point(center, p);
    radius = radius * scale;
    if (!(p->z <= radius)) { /* (a NaN is not visible, as on the console) */
        return 0;
    }
    radius = -radius;
    frustum = &lc->frustum;
    if (!(p->x * frustum->side_view[0].x + p->y * frustum->side_view[0].y + p->z * frustum->side_view[0].z >= radius)) {
        return 0;
    }
    if (!(p->x * frustum->side_view[1].x + p->y * frustum->side_view[1].y + p->z * frustum->side_view[1].z >= radius)) {
        return 0;
    }
    if (!(p->x * frustum->side_view[2].x + p->y * frustum->side_view[2].y + p->z * frustum->side_view[2].z >= radius)) {
        return 0;
    }
    if (!(p->x * frustum->side_view[3].x + p->y * frustum->side_view[3].y + p->z * frustum->side_view[3].z >= radius)) {
        return 0;
    }
    return 1;
}

/* Saves the view frustum (one level, view_frustum_restore). */
/* @orig main_rel 0x000550A8 */
void view_frustum_save(void) {
    lcmem_copy_words(&s_view_frustum_saved, &((SpriteLcWork*)g_lc_work)->frustum, sizeof(ViewFrustum));
}

/* Puts back the view frustum view_frustum_save kept. */
/* @orig main_rel 0x000550E0 */
void view_frustum_restore(void) {
    lcmem_copy_words(&((SpriteLcWork*)g_lc_work)->frustum, &s_view_frustum_saved, sizeof(ViewFrustum));
}

/* ---- port: ultrawide pictures (docs/WIDESCREEN.md; not in the original) ------------------------------------------- */

/* The horizontal side planes (side_view[0], [1]) of the view frustum `base` widened for the displayed picture. */
static struct {
    s32 valid;
    ViewFrustum base;
    Vec side_view[2];
} s_view_frustum_display;

/* side_view of planes 0 and 1 of the current view frustum as view_frustum_set makes them with aspect * factor, for
 * the *_display sphere tests (view_frustum_display_sides); kept with a copy of that frustum and valid 1. At factor
 * 1, with shift_x not 0 or with an aspect not above 0 only valid = 0 is set. Callers: camera_set_view (twice). */
void view_frustum_port_set_display(f32 factor) {
    const ViewFrustum* frustum = &((SpriteLcWork*)g_lc_work)->frustum;
    f32 sin_cos[2];
    s16 angle;

    s_view_frustum_display.valid = 0;
    if (factor == 1.0f || 0.0f != frustum->shift_x || !(frustum->aspect > 0.0f)) {
        return;
    }
    /* as view_frustum_set with the aspect times factor (centred frustums only) */
    angle = (s16)(mathutil_atan(frustum->aspect * factor *
                                mathutil_tan((s16)(s32)(182.04445f * (0.5 * frustum->fovy)))) * 2);
    mathutil_sin_cos_v((s16)(angle / 2 - 0x4000), sin_cos);
    s_view_frustum_display.side_view[0].x = -sin_cos[0];
    s_view_frustum_display.side_view[0].y = 0.0f;
    s_view_frustum_display.side_view[0].z = -sin_cos[1];
    mathutil_sin_cos_v((s16)(-angle / 2 + 0x4000), sin_cos);
    s_view_frustum_display.side_view[1].x = -sin_cos[0];
    s_view_frustum_display.side_view[1].y = 0.0f;
    s_view_frustum_display.side_view[1].z = -sin_cos[1];
    /* the frustum these planes belong to: view_frustum_display_sides uses them only while it is the current one */
    memcpy(&s_view_frustum_display.base, frustum, sizeof(ViewFrustum));
    s_view_frustum_display.valid = 1;
}

/* The two horizontal side planes to test against: the widened ones while the frustum they were made for is the
 * current one, else the frustum's own. */
static const Vec* view_frustum_display_sides(const ViewFrustum* frustum) {
    if (s_view_frustum_display.valid && memcmp(&s_view_frustum_display.base, frustum, sizeof(ViewFrustum)) == 0) {
        return s_view_frustum_display.side_view;
    }
    return frustum->side_view;
}

/* view_frustum_test_sphere's test of an already transformed centre p, with planes 0 and 1 from
 * view_frustum_display_sides: 1 when p.z <= radius and p's dot product with each of the four side normals is
 * >= -radius, else 0. Callers: view_frustum_test_sphere_display, view_frustum_test_sphere_scaled_display. */
static s32 view_frustum_display_test(const Vec* p, f32 radius) {
    const ViewFrustum* frustum = &((SpriteLcWork*)g_lc_work)->frustum;
    const Vec* sides = view_frustum_display_sides(frustum);

    if (!(p->z <= radius)) {
        return 0;
    }
    radius = -radius;
    /* planes 0 and 1 from sides, planes 2 and 3 from the frustum itself */
    if (!(p->x * sides[0].x + p->y * sides[0].y + p->z * sides[0].z >= radius)) {
        return 0;
    }
    if (!(p->x * sides[1].x + p->y * sides[1].y + p->z * sides[1].z >= radius)) {
        return 0;
    }
    if (!(p->x * frustum->side_view[2].x + p->y * frustum->side_view[2].y + p->z * frustum->side_view[2].z >= radius)) {
        return 0;
    }
    if (!(p->x * frustum->side_view[3].x + p->y * frustum->side_view[3].y + p->z * frustum->side_view[3].z >= radius)) {
        return 0;
    }
    return 1;
}

/* view_frustum_display_test of a sphere: its centre is transformed by matrix A first. */
s32 view_frustum_test_sphere_display(const Vec* center, f32 radius) {
    Vec p;

    mathutil_mtxA_tf_point(center, &p);
    return view_frustum_display_test(&p, radius);
}

/* view_frustum_test_sphere_display with the radius times scale. */
s32 view_frustum_test_sphere_scaled_display(const Vec* center, f32 radius, f32 scale) {
    SpriteLcWork* lc = g_lc_work;

    /* (the view-space centre stays in SpriteLcWork.test_pos, as in view_frustum_test_sphere_scaled) */
    mathutil_mtxA_tf_point(center, &lc->test_pos);
    return view_frustum_display_test(&lc->test_pos, radius * scale);
}

/* ---- objput.c part ---- */

/* Start-up of the model drawing: main.dol's model renderer, the loaders' file and memory functions,
 * and the default drawing state (no colour change, opaque, z test less-or-equal with update). */
/* @orig main_rel 0x00055118 */
void objput_init(void) {
    g_objput_heap = g_main_heap;
    avdisp_init();
    objput_set_file_funcs();
    gxutil_invalidate_state_cache();
    avload_set_alloc_func(objput_alloc);
    avload_set_free_func(objput_free);
    g_objput_mtx_pool_size = 0x60;
    s_objput_model_scale = 1.0f;
    memset(&g_model_draw_state, 0, sizeof(g_model_draw_state));
    g_model_draw_state.color_mul.r = 0xFF;
    g_model_draw_state.color_mul.g = 0xFF;
    g_model_draw_state.color_mul.b = 0xFF;
    g_model_draw_state.color_mul.a = 0xFF;
    g_model_draw_state.color_add.r = 0;
    g_model_draw_state.color_add.g = 0;
    g_model_draw_state.color_add.b = 0;
    g_model_draw_state.color_add.a = 0;
    g_model_draw_state.alpha = 1.0f;
    g_model_draw_state.z_compare_enable = GX_TRUE;
    g_model_draw_state.z_func = GX_LEQUAL;
    g_model_draw_state.z_update_enable = GX_TRUE;
    g_model_draw_state.cull_invert = 0;
    g_model_draw_state.dst_alpha_enable = GX_FALSE;
    g_model_draw_state.dst_alpha = 0;
    objput_set_dst_alpha(FALSE, 0);
    avdisp_set_custom_tex_mtx(0, NULL);
    s_objput_tex_mtx.mask = 0;
}

/* Puts a model draw with matrix A, the current light set, drawing state and custom texture matrices into
 * an ordering table bucket (drawn later by `draw`); nothing if the work buffer is used up. Inlined by the
 * original into objput_draw_model_sorted, objput_draw_model_sorted_at, objput_queue_model and
 * objput_queue_model_at (the bucket is chosen before the node is allocated). */
static inline void objput_queue_model_draw_in(GmaModel* model, FontOrderNode* bucket, FontOrderDrawFunc draw) {
    SpriteLcWork* lc;
    ObjputOrderNode* node;
    BOOL complete;
    s32 i;

    node = sprite_work_alloc(sizeof(ObjputOrderNode));
    if (node != NULL) {
        complete = TRUE;
        node->link.draw = draw;
        node->model = model;
        mathutil_mtxA_to_mtx(node->mtx);
        node->light_set = light_get_last_set();
        node->draw_state = g_model_draw_state;
        for (i = 0; i < 4; i++) {
            if (s_objput_tex_mtx.mask & (0x80000000u >> i)) {
                node->tex_mtx[i] = sprite_work_alloc(sizeof(Mtx));
                if (node->tex_mtx[i] != NULL) {
                    lc = g_lc_work;
                    mathutil_mtx_copy(lc->tex_mtx[i], *node->tex_mtx[i]);
                } else {
                    complete = FALSE;
                }
            } else {
                node->tex_mtx[i] = NULL;
            }
        }
        if (complete) {
            sprite_order_insert(bucket, node);
        }
    }
}

/* objput_queue_model_draw_in with the bucket of the model's centre. */
static inline void objput_queue_model_draw(GmaModel* model, FontOrderDrawFunc draw) {
    FontOrderNode* bucket = sprite_order_bucket_pos(&model->center);

    objput_queue_model_draw_in(model, bucket, draw);
}

/* Draws a model with its translucent meshes depth sorted: if it is opaque (alpha 1) the opaque meshes are
 * drawn at once and the translucent ones (if any) through the ordering table; otherwise the whole model
 * goes through the table (objput_queue_model). Resets the per-draw settings. */
/* @orig main_rel 0x00055210 */
void objput_draw_model_sorted(GmaModel* model) {
    if (1.0f == g_model_draw_state.alpha) {
        if (model->translucent_mesh_count == 0) {
            objput_draw_model(model);
            return;
        }
        if (model->opaque_mesh_count != 0) {
            objput_apply_draw_state(&g_model_draw_state);
            avdisp_draw_model_opaque(model);
        }
        objput_queue_model_draw(model, objput_order_draw_translucent);
        objput_reset_draw();
    } else {
        objput_queue_model(model);
    }
}

/* objput_draw_model_sorted with the translucent meshes (or, with an alpha below 1, the whole model) put
 * into ordering table bucket `bucket_index` (sprite_order_bucket_at) instead of the bucket of the model's
 * centre. */
/* @orig main_rel 0x000553C4 */
void objput_draw_model_sorted_at(GmaModel* model, s32 bucket_index) {
    FontOrderNode* bucket;

    if (1.0f == g_model_draw_state.alpha) {
        if (model->translucent_mesh_count == 0) {
            objput_draw_model(model);
            return;
        }
        if (model->opaque_mesh_count != 0) {
            objput_apply_draw_state(&g_model_draw_state);
            avdisp_draw_model_opaque(model);
        }
        bucket = sprite_order_bucket_at(bucket_index);
        objput_queue_model_draw_in(model, bucket, objput_order_draw_translucent);
        objput_reset_draw();
    } else {
        objput_queue_model_at(model, bucket_index);
    }
}

/* Draws a model if its bounding sphere (scaled by the model scale) is in view, otherwise only resets
 * the per-draw settings (main_rel 0x56530). */
/* @orig main_rel 0x0005557C */
void objput_draw_model_if_visible(GmaModel* model) {
    /* port: only drawn, so culled against the displayed picture (docs/WIDESCREEN.md) */
    if (view_frustum_test_sphere_scaled_display(&model->center, model->radius, s_objput_model_scale) != 0) {
        objput_draw_model_sorted(model);
        return;
    }
    objput_reset_draw();
}

/* objput_draw_model_sorted (after loading matrix A into GX) if the model's bounding sphere (scaled by the model scale)
 * is in view, otherwise only resets the per-draw settings. */
/* @orig main_rel 0x000555D0 */
void objput_draw_model_sorted_if_visible(GmaModel* model) {
    /* port: only drawn, so culled against the displayed picture (docs/WIDESCREEN.md) */
    if (view_frustum_test_sphere_scaled_display(&model->center, model->radius, s_objput_model_scale) != 0) {
        gxutil_load_mtxa();
        objput_draw_model_sorted(model);
        return;
    }
    objput_reset_draw();
}

/* Models with translucent meshes, and every model while the alpha is below 1, go through the 2D ordering
 * table; the others are drawn at once. */
/* @orig main_rel 0x00055628 */
void objput_draw_model_or_queue(GmaModel* model) {
    if (model->translucent_mesh_count != 0 || 1.0f != g_model_draw_state.alpha) {
        objput_queue_model(model);
    } else {
        objput_draw_model(model);
    }
}

/* Draws only the geometry of a model (positions, no materials) with the current drawing state. */
/* @orig main_rel 0x00055678 */
void objput_draw_model_geometry(GmaModel* model) {
    objput_apply_draw_state(&g_model_draw_state);
    avdisp_draw_model_geometry(model);
    objput_reset_draw();
}

/* Draws a model with main.dol's model renderer and the current drawing state (then resets the
 * per-draw settings). */
/* @orig main_rel 0x000556B8 */
void objput_draw_model(GmaModel* model) {
    objput_apply_draw_state(&g_model_draw_state);
    avdisp_draw_model(model);
    objput_reset_draw();
}

/* Draws a model at once with the current drawing state (no depth sorting of its translucent meshes) if
 * its bounding sphere (scaled by the model scale) is in view; resets the per-draw settings either way. */
/* @orig main_rel 0x000556F8 */
void objput_draw_model_direct_if_visible(GmaModel* model) {
    /* port: only drawn, so culled against the displayed picture (docs/WIDESCREEN.md) */
    if (view_frustum_test_sphere_scaled_display(&model->center, model->radius, s_objput_model_scale) != 0) {
        objput_draw_model(model); /* inlined in the original */
    } else {
        objput_reset_draw();
    }
}

/* objput_draw_model_direct_if_visible, loading matrix A into GX first. */
/* @orig main_rel 0x0005575C */
void objput_draw_model_direct_if_visible_mtxa(GmaModel* model) {
    /* port: only drawn, so culled against the displayed picture (docs/WIDESCREEN.md) */
    if (view_frustum_test_sphere_scaled_display(&model->center, model->radius, s_objput_model_scale) != 0) {
        gxutil_load_mtxa();
        objput_draw_model(model); /* inlined in the original */
    } else {
        objput_reset_draw();
    }
}

/* Puts the whole model draw into the ordering table (drawn later by objput_order_draw_model), then resets the
 * per-draw settings. */
/* @orig main_rel 0x000557C4 */
void objput_queue_model(GmaModel* model) {
    objput_queue_model_draw(model, objput_order_draw_model);
    objput_reset_draw();
}

/* Sets up the state a queued model draw was put with (matrix A, drawing state, light set, its custom
 * texture matrices; the ones in use now but not then are switched off). Inlined by the original into
 * objput_order_draw_model and objput_order_draw_translucent. */
static inline void objput_order_begin(const ObjputOrderNode* node) {
    s32 i;

    mathutil_mtxA_from_mtx(node->mtx);
    gxutil_load_mtxa();
    objput_apply_saved_state(&node->draw_state);
    light_apply_set(node->light_set);
    for (i = 0; i < 4; i++) {
        if (node->tex_mtx[i] != NULL) {
            avdisp_set_custom_tex_mtx(i, *node->tex_mtx[i]);
        } else if (s_objput_tex_mtx.mask & (0x80000000u >> i)) {
            avdisp_set_custom_tex_mtx(i, NULL);
        }
    }
}

/* After a queued model draw: back to the current drawing state and custom texture matrices. Inlined by the
 * original into objput_order_draw_model and objput_order_draw_translucent. */
static inline void objput_order_end(const ObjputOrderNode* node) {
    SpriteLcWork* lc;
    s32 i;

    objput_restore_draw_state();
    for (i = 0; i < 4; i++) {
        if (s_objput_tex_mtx.mask & (0x80000000u >> i)) {
            lc = g_lc_work;
            avdisp_set_custom_tex_mtx(i, lc->tex_mtx[i]);
        } else if (node->tex_mtx[i] != NULL) {
            avdisp_set_custom_tex_mtx(i, NULL);
        }
    }
}

/* objput_queue_model into ordering table bucket `bucket_index` (sprite_order_bucket_at). */
/* @orig main_rel 0x00055924 */
void objput_queue_model_at(GmaModel* model, s32 bucket_index) {
    FontOrderNode* bucket = sprite_order_bucket_at(bucket_index);

    objput_queue_model_draw_in(model, bucket, objput_order_draw_model);
    objput_reset_draw();
}

/* Draws a model with a custom draw function func(model, arg1, arg2) and the current drawing state: at once if
 * the model has no translucent meshes and the alpha is 1, otherwise through the 2D ordering table (bucket of
 * the model's centre; objput_order_draw_func calls the function later with matrix A, the light set, the
 * drawing state and the custom texture matrices of now). Resets the per-draw settings either way. */
/* @orig main_rel 0x00055A84 */
void objput_draw_model_func(ObjputDrawFunc func, GmaModel* model, void* arg1, void* arg2) {
    SpriteLcWork* lc;
    FontOrderNode* bucket;
    ObjputFuncOrderNode* node;
    BOOL complete;
    s32 i;

    if (model->translucent_mesh_count == 0 && 1.0f == g_model_draw_state.alpha) {
        objput_apply_draw_state(&g_model_draw_state);
        func(model, arg1, arg2);
        objput_reset_draw();
        return;
    }
    bucket = sprite_order_bucket_pos(&model->center);
    node = sprite_work_alloc(sizeof(ObjputFuncOrderNode));
    if (node != NULL) {
        complete = TRUE;
        node->base.link.draw = objput_order_draw_func;
        node->base.model = model;
        mathutil_mtxA_to_mtx(node->base.mtx);
        node->base.light_set = light_get_last_set();
        node->base.draw_state = g_model_draw_state;
        for (i = 0; i < 4; i++) {
            if (s_objput_tex_mtx.mask & (0x80000000u >> i)) {
                node->base.tex_mtx[i] = sprite_work_alloc(sizeof(Mtx));
                if (node->base.tex_mtx[i] != NULL) {
                    lc = g_lc_work;
                    mathutil_mtx_copy(lc->tex_mtx[i], *node->base.tex_mtx[i]);
                } else {
                    complete = FALSE;
                }
            } else {
                node->base.tex_mtx[i] = NULL;
            }
        }
        node->arg1 = arg1;
        node->arg2 = arg2;
        node->func = func;
        if (complete) {
            sprite_order_insert(bucket, node);
        }
    }
    objput_reset_draw();
}

/* FontOrderNode.draw of a queued whole model (objput_queue_model). */
/* @orig main_rel 0x00055C48 */
void objput_order_draw_model(FontOrderNode* link) {
    ObjputOrderNode* node = (ObjputOrderNode*)link;

    objput_order_begin(node);
    avdisp_draw_model(node->model);
    objput_order_end(node);
}

/* FontOrderNode.draw of a queued custom model draw (objput_draw_model_func). */
/* @orig main_rel 0x00055D6C */
void objput_order_draw_func(FontOrderNode* link) {
    ObjputFuncOrderNode* node = (ObjputFuncOrderNode*)link;

    objput_order_begin(&node->base);
    node->func(node->base.model, node->arg1, node->arg2);
    objput_order_end(&node->base);
}

/* FontOrderNode.draw of the queued translucent meshes of a model (objput_draw_model_sorted). */
/* @orig main_rel 0x00055EA0 */
void objput_order_draw_translucent(FontOrderNode* link) {
    ObjputOrderNode* node = (ObjputOrderNode*)link;

    objput_order_begin(node);
    avdisp_draw_model_translucent(node->model);
    objput_order_end(node);
}

/* Scale of the bounding sphere of the next model draw (objput_reset_draw sets it back to 1). */
/* @orig main_rel 0x00055FC4 */
void objput_set_model_scale(f32 scale) {
    s_objput_model_scale = scale;
}

/* Ambient light colour of the model renderer (components 0..1; passed on at once, not kept in
 * g_model_draw_state). */
/* @orig main_rel 0x00055FD0 */
void objput_set_ambient(f32 r, f32 g, f32 b) {
    avdisp_set_ambient(r, g, b);
}

/* Opacity of the next model draw (objput_reset_draw sets it back to 1). */
/* @orig main_rel 0x00055FF0 */
void objput_set_alpha(f32 alpha) {
    g_model_draw_state.alpha = alpha;
}

/* Z mode of the following model draws (GXSetZMode arguments). */
/* @orig main_rel 0x00056000 */
void objput_set_z_mode(u8 compare_enable, u8 func, u8 update_enable) {
    g_model_draw_state.z_compare_enable = compare_enable;
    g_model_draw_state.z_func = func;
    g_model_draw_state.z_update_enable = update_enable;
}

/* enable 0: the custom texture matrices in use are switched off and forgotten; otherwise the ones in use
 * are handed to the model renderer again. Returns whether any was in use.
 * (The original switches off index 0 once for every matrix in use, not each matrix.) */
/* @orig main_rel 0x00056018 */
s32 objput_enable_custom_tex_mtx(s32 enable) {
    SpriteLcWork* lc;
    s32 in_use = s_objput_tex_mtx.mask != 0;
    s32 i;

    if (enable == 0) {
        for (i = 0; i < 4; i++) {
            if (s_objput_tex_mtx.mask & (0x80000000u >> i)) {
                avdisp_set_custom_tex_mtx(0, NULL);
            }
        }
        s_objput_tex_mtx.mask = 0;
    } else {
        for (i = 0; i < 4; i++) {
            if (s_objput_tex_mtx.mask & (0x80000000u >> i)) {
                lc = g_lc_work;
                avdisp_set_custom_tex_mtx(i, lc->tex_mtx[i]);
            }
        }
    }
    return in_use;
}

/* Custom texture matrix `index` of the model renderer; a matrix is also kept in g_lc_work (and marked
 * in s_objput_tex_mtx) for the models drawn later through the ordering table. */
/* @orig main_rel 0x000560F0 */
void objput_set_custom_tex_mtx(s32 index, Mtx mtx) {
    if (mtx != NULL) {
        s_objput_tex_mtx.mask |= 0x80000000u >> index;
        mathutil_mtx_copy(mtx, ((SpriteLcWork*)g_lc_work)->tex_mtx[index]);
    }
    avdisp_set_custom_tex_mtx(index, mtx);
}

/* Custom texture matrix `index` = a translation of the texture coordinates by u, v (kept in g_lc_work
 * and marked in use, as objput_set_custom_tex_mtx). */
/* @orig main_rel 0x0005616C */
void objput_set_tex_translate(s32 index, f32 u, f32 v) {
    SpriteLcWork* lc;

    s_objput_tex_mtx.mask |= 0x80000000u >> index;
    lc = g_lc_work;
    mathutil_mtx_from_identity(lc->tex_mtx[index]);
    lc->tex_mtx[index][0][3] = u;
    lc->tex_mtx[index][1][3] = v;
    avdisp_set_custom_tex_mtx(index, lc->tex_mtx[index]);
}

/* Colour multiplied into the following models (components 0..1). */
/* @orig main_rel 0x0005621C */
void objput_set_color_mul(f32 r, f32 g, f32 b, f32 a) {
    g_model_draw_state.color_mul.r = (u8)(s32)(255.0f * r);
    g_model_draw_state.color_mul.g = (u8)(s32)(255.0f * g);
    g_model_draw_state.color_mul.b = (u8)(s32)(255.0f * b);
    g_model_draw_state.color_mul.a = (u8)(s32)(255.0f * a);
    avdisp_set_post_mult_gxcolor(g_model_draw_state.color_mul);
}

/* Colour added to the following models (components 0..1). */
/* @orig main_rel 0x00056298 */
void objput_set_color_add_rgba(f32 r, f32 g, f32 b, f32 a) {
    g_model_draw_state.color_add.r = (u8)(s32)(255.0f * r);
    g_model_draw_state.color_add.g = (u8)(s32)(255.0f * g);
    g_model_draw_state.color_add.b = (u8)(s32)(255.0f * b);
    g_model_draw_state.color_add.a = (u8)(s32)(255.0f * a);
    avdisp_set_post_add_gxcolor(g_model_draw_state.color_add);
}

/* Colour added to the following models.
 * port: the original takes the GXColor by value (CodeWarrior passes a pointer to it). */
/* @orig main_rel 0x0005631C */
void objput_set_color_add(const GXColor* color) {
    g_model_draw_state.color_add = *color;
    avdisp_set_post_add_gxcolor(*color);
}

/* Fog of the following models on / off (applied with the drawing state). */
/* @orig main_rel 0x0005634C */
void objput_set_fog_enable(u8 on) {
    g_model_draw_state.fog_enable = on;
}

/* Fog type and range of the following models (applied with the drawing state while the fog is on). */
/* @orig main_rel 0x0005635C */
void objput_set_fog(GXFogType type, f32 start_z, f32 end_z) {
    g_model_draw_state.fog_type = (u8)type;
    g_model_draw_state.fog_start = start_z;
    g_model_draw_state.fog_end = end_z;
}

/* Fog colour of the following models (alpha unchanged). */
/* @orig main_rel 0x00056374 */
void objput_set_fog_color(u8 r, u8 g, u8 b) {
    g_model_draw_state.fog_color.r = r;
    g_model_draw_state.fog_color.g = g;
    g_model_draw_state.fog_color.b = b;
}

/* Material callback of the following models (kept in g_model_draw_state and passed on at once); returns the
 * previous one. */
/* @orig main_rel 0x0005638C */
AvdispMatCallback objput_set_mat_callback(AvdispMatCallback func) {
    g_model_draw_state.mat_callback = func;
    return avdisp_set_mat_callback(func);
}

/* Mesh (material) function of the following models (kept in g_model_draw_state and passed on at once); returns
 * the previous one. */
/* @orig main_rel 0x000563B8 */
ModelMaterialFunc objput_set_mesh_func(ModelMaterialFunc func) {
    g_model_draw_state.material_func = func;
    return avdisp_set_mesh_func(func);
}

/* Applies a model drawing state: alpha, z mode and (without a material function) the fog. */
/* @orig main_rel 0x000563E4 */
void objput_apply_draw_state(const ModelDrawState* state) {
    avdisp_set_alpha(state->alpha);
    gxutil_set_z_mode(state->z_compare_enable, (GXCompare)state->z_func, state->z_update_enable);
    if (state->material_func == NULL) {
        if (state->fog_enable) {
            gxutil_set_fog((GXFogType)state->fog_type, state->fog_start, state->fog_end);
            gxutil_set_fog_color(state->fog_color);
            gxutil_enable_fog(1);
        } else {
            gxutil_enable_fog(0);
        }
    }
}

/* Applies all of a model drawing state to the model renderer: alpha, colours, z mode, culling, destination
 * alpha, material callback and function, and (without a material function) the fog. */
/* @orig main_rel 0x00056470 */
void objput_apply_saved_state(const ModelDrawState* state) {
    avdisp_set_alpha(state->alpha);
    avdisp_set_post_mult_gxcolor(state->color_mul);
    avdisp_set_post_add_gxcolor(state->color_add);
    gxutil_set_z_mode(state->z_compare_enable, (GXCompare)state->z_func, state->z_update_enable);
    avdisp_set_cull_invert(state->cull_invert);
    GXSetDstAlpha(state->dst_alpha_enable, state->dst_alpha);
    avdisp_set_mat_callback(state->mat_callback);
    avdisp_set_mesh_func(state->material_func);
    if (state->material_func == NULL) {
        if (state->fog_enable) {
            gxutil_set_fog((GXFogType)state->fog_type, state->fog_start, state->fog_end);
            gxutil_set_fog_color(state->fog_color);
            gxutil_enable_fog(1);
        } else {
            gxutil_enable_fog(0);
        }
    }
}

/* Resets the per-draw settings after a model draw: model scale and alpha 1. */
/* @orig main_rel 0x00056530 */
void objput_reset_draw(void) {
    s_objput_model_scale = 1.0f;
    g_model_draw_state.alpha = 1.0f;
}

/* Re-applies g_model_draw_state to the model renderer (colours, z mode, culling, destination alpha,
 * material callback and function; not alpha and fog). */
/* @orig main_rel 0x00056554 */
void objput_restore_draw_state(void) {
    avdisp_set_post_mult_gxcolor(g_model_draw_state.color_mul);
    avdisp_set_post_add_gxcolor(g_model_draw_state.color_add);
    gxutil_set_z_mode(g_model_draw_state.z_compare_enable, (GXCompare)g_model_draw_state.z_func,
                      g_model_draw_state.z_update_enable);
    avdisp_set_cull_invert(g_model_draw_state.cull_invert);
    GXSetDstAlpha(g_model_draw_state.dst_alpha_enable, g_model_draw_state.dst_alpha);
    avdisp_set_mat_callback(g_model_draw_state.mat_callback);
    avdisp_set_mesh_func(g_model_draw_state.material_func);
}

/* AvLoadFileFuncs.get_handle: the one file handle of the loads. */
/* @orig main_rel 0x000565E8 */
void* objput_get_load_file(void) {
    return &s_objput_load_file;
}

/* AvLoadFileFuncs.release: nothing to give back. */
/* @orig main_rel 0x000565F4 */
void objput_release_load_file(void* handle) {
    (void)handle;
}

/* port: adapters from the generic handle of AvLoadFileFuncs to load.c's LoadFile (the console stored
 * load_open, load_get_length, load_read and load_close directly). */
static BOOL objput_file_open(const char* name, void* handle) {
    return load_open(name, (LoadFile*)handle);
}

/* The length of the open file (load_get_length). */
static u32 objput_file_get_size(void* handle) {
    return load_get_length((LoadFile*)handle);
}

/* Reads size bytes at offset into buf (load_read). */
static s32 objput_file_read(void* handle, void* buf, s32 size, s32 offset) {
    return load_read((LoadFile*)handle, buf, size, offset);
}

/* Closes the file (load_close). */
static BOOL objput_file_close(void* handle) {
    return load_close((LoadFile*)handle);
}

/* Makes the model / texture loaders read through load.c (files cached in ARAM or the disc). */
/* @orig main_rel 0x000565F8 */
void objput_set_file_funcs(void) {
    AvLoadFileFuncs funcs;

    funcs.get_handle = objput_get_load_file;
    funcs.open = objput_file_open;
    funcs.get_size = objput_file_get_size;
    funcs.read = objput_file_read;
    funcs.close = objput_file_close;
    funcs.release = objput_release_load_file;
    avload_set_file_funcs(&funcs);
}
