/* name_entry.c - the sel module (fze.sel.rel, source file "name_entry.c", the file name of its allocations): the
 * user name entry of the arcade memory card scene SMD_SEL_MAG_NAME_INPUT (sel.c). Four pages of characters are
 * shown as lines that scroll through their characters; the selected character sits in a ring in the middle. Each
 * entered character becomes a letter that flies into its slot of the name. Entry points (sel/name_entry.h; the
 * types NameEntryWork, NameEntryPage, NameEntryLetter and NameEntryLine are title/name_entry.h's):
 * sel_name_entry_init, _check_done, _exit and _time_up.
 * This is the same source file as the title module's name entry (title/name_entry.c): the code of the shared
 * functions and all the data are identical (checked instruction by instruction); this module's copy ends with
 * sel_name_entry_time_up instead of the title's get_name / resume functions. */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "sel/name_entry.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/screen.h"
#include "dol/main_data.h"
#include "main/_prolog.h"
#include "main/bitmap.h"
#include "main/custom_memcard.h"
#include "main/font.h"
#include "main/sound.h"
#include "main/driver.h"
#include "dol/lcmem.h"
#include "main/game_c.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Sound effects (sound_se_play). */
#define NAME_ENTRY_SE_CURSOR 0xA9010000u /* page / character / variant changed */
#define NAME_ENTRY_SE_DECIDE 0xA9010100u /* a letter landed, the name was entered */
#define NAME_ENTRY_SE_DELETE 0xA9010200u /* a character deleted, back to editing */
#define NAME_ENTRY_SE_ENTER 0xA9010F00u  /* a character entered, END */
#define NAME_ENTRY_SE_OPEN 0xA9100000u   /* the name entry starts */

/* Font and alignment of the texts (font_print_set_font, font_print_set_align). */
#define NAME_ENTRY_FONT 0x2A
#define NAME_ENTRY_TEXT_ALIGN 9

/* The name entry images are those of BITMAP_CTGR_NAME; with other modes than MD_SEL the categories
 * BITMAP_CTGR_SEL and BITMAP_CTGR_SELAC and the model archive NAME_ENTRY_EXTRA_GMA (game_load_extra_gma) are
 * loaded too. */
#define NAME_ENTRY_EXTRA_GMA 1

/* Images of BITMAP_CTGR_NAME. */
#define NAME_ENTRY_SPRITE_NAME_CURSOR_TOP BITMAP_ID(BITMAP_CTGR_NAME, 0x0)
#define NAME_ENTRY_SPRITE_NAME_CURSOR_BOTTOM BITMAP_ID(BITMAP_CTGR_NAME, 0x1)
#define NAME_ENTRY_SPRITE_ARROW_DOWN BITMAP_ID(BITMAP_CTGR_NAME, 0x2)
#define NAME_ENTRY_SPRITE_PAGE_PLATE BITMAP_ID(BITMAP_CTGR_NAME, 0x3)
#define NAME_ENTRY_SPRITE_ARROW_LEFT BITMAP_ID(BITMAP_CTGR_NAME, 0x4) /* mirrored: the right arrow */
/* Two bands drawn over each other at the same place: the back one (z 0.18), then the front one (z 0.17). */
#define NAME_ENTRY_SPRITE_BAND_BACK BITMAP_ID(BITMAP_CTGR_NAME, 0x5)
#define NAME_ENTRY_SPRITE_BAND_FRONT BITMAP_ID(BITMAP_CTGR_NAME, 0x6)
#define NAME_ENTRY_SPRITE_RING BITMAP_ID(BITMAP_CTGR_NAME, 0x7)
#define NAME_ENTRY_SPRITE_FRAME BITMAP_ID(BITMAP_CTGR_NAME, 0x8)
#define NAME_ENTRY_SPRITE_SLOT_MARK BITMAP_ID(BITMAP_CTGR_NAME, 0x9) /* empty slot, letter flash */
#define NAME_ENTRY_SPRITE_HEADER BITMAP_ID(BITMAP_CTGR_NAME, 0xA)
#define NAME_ENTRY_SPRITE_SLOT_LINE BITMAP_ID(BITMAP_CTGR_NAME, 0xB)
#define NAME_ENTRY_SPRITE_TITLE BITMAP_ID(BITMAP_CTGR_NAME, 0xC)
#define NAME_ENTRY_SPRITE_ARROW_UP BITMAP_ID(BITMAP_CTGR_NAME, 0xD)
#define NAME_ENTRY_SPRITE_LINE_END BITMAP_ID(BITMAP_CTGR_NAME, 0xE) /* behind the END characters */

/* FontSprite.flags used here (g_font_sprite_default has 5). */
#define NAME_ENTRY_SPRITE_FLAGS 10
#define NAME_ENTRY_SPRITE_FLAG_MIRROR 0x80000u

/* Layout: the name slots, the lines. */
#define NAME_ENTRY_SLOT_X0 0x7E /* x of the letter in slot 0 */
#define NAME_ENTRY_SLOT_DX 0x38 /* slot distance */
#define NAME_ENTRY_SLOT_Y 0x17A
#define NAME_ENTRY_NAME_CURSOR_X0 0x62
#define NAME_ENTRY_CURSOR_X 0x140 /* centre of the selected character */
#define NAME_ENTRY_CURSOR_Y 0xB2
#define NAME_ENTRY_LINE_CHARS 21 /* characters of a line (10 on each side of the cursor) */

/* Frames of the letter animations. */
#define NAME_ENTRY_FLY_FRAMES 24
#define NAME_ENTRY_LAND_FRAMES 4
#define NAME_ENTRY_LEAVE_FRAMES 16
/* Frames the cursor pulses after a character was entered. */
#define NAME_ENTRY_BLINK_FRAMES 12
/* Frames an arrow lights up. */
#define NAME_ENTRY_ARROW_FRAMES 8
/* Start of the slide of a line after a cursor move. */
#define NAME_ENTRY_SCROLL 36

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* The characters of the pages (.rodata 0x1548 .. 0x1BEC). 0x81E7 / 0x81E8 at the end of each page are
 * the SPACE and END keys (special glyphs of the font). */

/* 0x1548 */ static const char s_name_jp_alnum[] = "\x89\x70\x90\x94"; /* "英数" */
/* 0x1550: ＡＢＣ..Ｚａｂｃ..ｚ０..９ SPACE END */
static const char s_chars_jp_alnum[] =
    "\x82\x60\x82\x61\x82\x62\x82\x63\x82\x64\x82\x65\x82\x66\x82\x67\x82\x68\x82\x69\x82\x6A\x82\x6B"
    "\x82\x6C\x82\x6D\x82\x6E\x82\x6F\x82\x70\x82\x71\x82\x72\x82\x73\x82\x74\x82\x75\x82\x76\x82\x77"
    "\x82\x78\x82\x79\x82\x81\x82\x82\x82\x83\x82\x84\x82\x85\x82\x86\x82\x87\x82\x88\x82\x89\x82\x8A"
    "\x82\x8B\x82\x8C\x82\x8D\x82\x8E\x82\x8F\x82\x90\x82\x91\x82\x92\x82\x93\x82\x94\x82\x95\x82\x96"
    "\x82\x97\x82\x98\x82\x99\x82\x9A\x82\x4F\x82\x50\x82\x51\x82\x52\x82\x53\x82\x54\x82\x55\x82\x56"
    "\x82\x57\x82\x58\x81\xE7\x81\xE8";
/* 0x15D4: the other case of the letters (ａ..ｚ, Ａ..Ｚ), then full-width spaces */
static const char s_chars_jp_alnum_case[] =
    "\x82\x81\x82\x82\x82\x83\x82\x84\x82\x85\x82\x86\x82\x87\x82\x88\x82\x89\x82\x8A\x82\x8B\x82\x8C"
    "\x82\x8D\x82\x8E\x82\x8F\x82\x90\x82\x91\x82\x92\x82\x93\x82\x94\x82\x95\x82\x96\x82\x97\x82\x98"
    "\x82\x99\x82\x9A\x82\x60\x82\x61\x82\x62\x82\x63\x82\x64\x82\x65\x82\x66\x82\x67\x82\x68\x82\x69"
    "\x82\x6A\x82\x6B\x82\x6C\x82\x6D\x82\x6E\x82\x6F\x82\x70\x82\x71\x82\x72\x82\x73\x82\x74\x82\x75"
    "\x82\x76\x82\x77\x82\x78\x82\x79\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x81\x40\x81\x40\x81\x40\x81\x40";
/* 0x1658 */ static const char s_name_jp_signs[] = "\x8B\x4C\x8D\x86"; /* "記号" */
/* 0x1660: 、。´｀・，．：；？！＋－／＝＜＞＾＿～｜「」（）｛｝［］￥＄％＃＆＊＠ SPACE END */
static const char s_chars_jp_signs[] =
    "\x81\x41\x81\x42\x81\x4C\x81\x4D\x81\x45\x81\x43\x81\x44\x81\x46\x81\x47\x81\x48\x81\x49\x81\x7B"
    "\x81\x7C\x81\x5E\x81\x81\x81\x83\x81\x84\x81\x4F\x81\x51\x81\x60\x81\x62\x81\x75\x81\x76\x81\x69"
    "\x81\x6A\x81\x6F\x81\x70\x81\x6D\x81\x6E\x81\x8F\x81\x90\x81\x93\x81\x94\x81\x95\x81\x96\x81\x97"
    "\x81\xE7\x81\xE8";
/* 0x16B0 */ static const char s_name_hiragana[] = "\x82\xD0\x82\xE7\x82\xAA\x82\xC8"; /* "ひらがな" */
/* 0x16BC: あ..ん, が..ぽ, ぁぃぅぇぉっゃゅょゎ SPACE END */
static const char s_chars_hiragana[] =
    "\x82\xA0\x82\xA2\x82\xA4\x82\xA6\x82\xA8\x82\xA9\x82\xAB\x82\xAD\x82\xAF\x82\xB1\x82\xB3\x82\xB5"
    "\x82\xB7\x82\xB9\x82\xBB\x82\xBD\x82\xBF\x82\xC2\x82\xC4\x82\xC6\x82\xC8\x82\xC9\x82\xCA\x82\xCB"
    "\x82\xCC\x82\xCD\x82\xD0\x82\xD3\x82\xD6\x82\xD9\x82\xDC\x82\xDD\x82\xDE\x82\xDF\x82\xE0\x82\xE2"
    "\x82\xE4\x82\xE6\x82\xE7\x82\xE8\x82\xE9\x82\xEA\x82\xEB\x82\xED\x82\xEE\x82\xEF\x82\xF0\x82\xF1"
    "\x82\xAA\x82\xAC\x82\xAE\x82\xB0\x82\xB2\x82\xB4\x82\xB6\x82\xB8\x82\xBA\x82\xBC\x82\xBE\x82\xC0"
    "\x82\xC3\x82\xC5\x82\xC7\x82\xCE\x82\xD1\x82\xD4\x82\xD7\x82\xDA\x82\xCF\x82\xD2\x82\xD5\x82\xD8"
    "\x82\xDB\x82\x9F\x82\xA1\x82\xA3\x82\xA5\x82\xA7\x82\xC1\x82\xE1\x82\xE3\x82\xE5\x82\xEC\x81\xE7"
    "\x81\xE8";
/* 0x1768: first variant of each hiragana (small kana, dakuten, ...; full-width space: none) */
static const char s_chars_hiragana_v1[] =
    "\x82\x9F\x82\xA1\x82\xA3\x82\xA5\x82\xA7\x82\xAA\x82\xAC\x82\xAE\x82\xB0\x82\xB2\x82\xB4\x82\xB6"
    "\x82\xB8\x82\xBA\x82\xBC\x82\xBE\x82\xC0\x82\xC1\x82\xC5\x82\xC7\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x81\x40\x82\xCE\x82\xD1\x82\xD4\x82\xD7\x82\xDA\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x82\xE1"
    "\x82\xE3\x82\xE5\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x82\xEC\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x82\xA9\x82\xAB\x82\xAD\x82\xAF\x82\xB1\x82\xB3\x82\xB5\x82\xB7\x82\xB9\x82\xBB\x82\xBD\x82\xBF"
    "\x82\xC2\x82\xC4\x82\xC6\x82\xCF\x82\xD2\x82\xD5\x82\xD8\x82\xDB\x82\xCD\x82\xD0\x82\xD3\x82\xD6"
    "\x82\xD9\x82\xA0\x82\xA2\x82\xA4\x82\xA6\x82\xA8\x82\xC2\x82\xE2\x82\xE4\x82\xE6\x82\xED\x81\x40"
    "\x81\x40";
/* 0x1814: second variant of each hiragana */
static const char s_chars_hiragana_v2[] =
    "\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x82\xC3\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x81\x40\x82\xCF\x82\xD2\x82\xD5\x82\xD8\x82\xDB\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x82\xC1\x81\x40\x81\x40\x82\xCD\x82\xD0\x82\xD3\x82\xD6\x82\xD9\x82\xCE\x82\xD1\x82\xD4\x82\xD7"
    "\x82\xDA\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x82\xC3\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x81\x40";
/* 0x18C0 */ static const char s_name_katakana[] = "\x83\x4A\x83\x5E\x83\x4A\x83\x69"; /* "カタカナ" */
/* 0x18CC: ア..ン, ヴ, ガ..ポ, ァィゥェォヵヶッャュョヮ SPACE END (へ / べ / ぺ are the hiragana ones,
 * which look the same) */
static const char s_chars_katakana[] =
    "\x83\x41\x83\x43\x83\x45\x83\x47\x83\x49\x83\x4A\x83\x4C\x83\x4E\x83\x50\x83\x52\x83\x54\x83\x56"
    "\x83\x58\x83\x5A\x83\x5C\x83\x5E\x83\x60\x83\x63\x83\x65\x83\x67\x83\x69\x83\x6A\x83\x6B\x83\x6C"
    "\x83\x6D\x83\x6E\x83\x71\x83\x74\x82\xD6\x83\x7A\x83\x7D\x83\x7E\x83\x80\x83\x81\x83\x82\x83\x84"
    "\x83\x86\x83\x88\x83\x89\x83\x8A\x83\x8B\x83\x8C\x83\x8D\x83\x8F\x83\x90\x83\x91\x83\x92\x83\x93"
    "\x83\x94\x83\x4B\x83\x4D\x83\x4F\x83\x51\x83\x53\x83\x55\x83\x57\x83\x59\x83\x5B\x83\x5D\x83\x5F"
    "\x83\x61\x83\x64\x83\x66\x83\x68\x83\x6F\x83\x72\x83\x75\x82\xD7\x83\x7B\x83\x70\x83\x73\x83\x76"
    "\x82\xD8\x83\x7C\x83\x40\x83\x42\x83\x44\x83\x46\x83\x48\x83\x95\x83\x96\x83\x62\x83\x83\x83\x85"
    "\x83\x87\x83\x8E\x81\xE7\x81\xE8";
/* 0x1980: first variant of each katakana */
static const char s_chars_katakana_v1[] =
    "\x83\x40\x83\x42\x83\x44\x83\x46\x83\x48\x83\x4B\x83\x4D\x83\x4F\x83\x51\x83\x53\x83\x55\x83\x57"
    "\x83\x59\x83\x5B\x83\x5D\x83\x5F\x83\x61\x83\x62\x83\x66\x83\x68\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x81\x40\x83\x6F\x83\x72\x83\x75\x82\xD7\x83\x7B\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x83\x83"
    "\x83\x85\x83\x87\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x83\x8E\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x83\x45\x83\x4A\x83\x4C\x83\x4E\x83\x50\x83\x52\x83\x54\x83\x56\x83\x58\x83\x5A\x83\x5C\x83\x5E"
    "\x83\x60\x83\x63\x83\x65\x83\x67\x83\x70\x83\x73\x83\x76\x82\xD8\x83\x7C\x83\x6E\x83\x71\x83\x74"
    "\x82\xD6\x83\x7A\x83\x41\x83\x43\x83\x45\x83\x47\x83\x49\x83\x4A\x83\x50\x83\x63\x83\x84\x83\x86"
    "\x83\x88\x83\x8F\x81\x40\x81\x40";
/* 0x1A34: second variant of each katakana */
static const char s_chars_katakana_v2[] =
    "\x81\x40\x81\x40\x83\x94\x81\x40\x81\x40\x83\x95\x81\x40\x81\x40\x83\x96\x81\x40\x81\x40\x81\x40"
    "\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x83\x64\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x81\x40\x83\x70\x83\x73\x83\x76\x82\xD8\x83\x7C\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x83\x44\x83\x95\x81\x40\x81\x40\x83\x96\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40\x81\x40"
    "\x81\x40\x83\x62\x81\x40\x81\x40\x83\x6E\x83\x71\x83\x74\x82\xD6\x83\x7A\x83\x6F\x83\x72\x83\x75"
    "\x82\xD7\x83\x7B\x81\x40\x81\x40\x83\x94\x81\x40\x81\x40\x83\x4B\x83\x51\x83\x64\x81\x40\x81\x40"
    "\x81\x40\x81\x40\x81\x40\x81\x40";
/* 0x1AE8 */ static const char s_name_capital[] = "Capital Letters";
/* 0x1AF8: ＡＢＣ..Ｚ SPACE END */
static const char s_chars_capital[] =
    "\x82\x60\x82\x61\x82\x62\x82\x63\x82\x64\x82\x65\x82\x66\x82\x67\x82\x68\x82\x69\x82\x6A\x82\x6B"
    "\x82\x6C\x82\x6D\x82\x6E\x82\x6F\x82\x70\x82\x71\x82\x72\x82\x73\x82\x74\x82\x75\x82\x76\x82\x77"
    "\x82\x78\x82\x79\x81\xE7\x81\xE8";
/* 0x1B34 */ static const char s_name_small[] = "Small Letters";
/* 0x1B44: ａｂｃ..ｚ SPACE END */
static const char s_chars_small[] =
    "\x82\x81\x82\x82\x82\x83\x82\x84\x82\x85\x82\x86\x82\x87\x82\x88\x82\x89\x82\x8A\x82\x8B\x82\x8C"
    "\x82\x8D\x82\x8E\x82\x8F\x82\x90\x82\x91\x82\x92\x82\x93\x82\x94\x82\x95\x82\x96\x82\x97\x82\x98"
    "\x82\x99\x82\x9A\x81\xE7\x81\xE8";
/* 0x1B80 */ static const char s_name_signs[] = "Signs";
/* 0x1B88: ，．？！＋－／＼＝＜＞：；´｀＾＿｜（）［］｛｝＄％＃＆＊＠ SPACE END */
static const char s_chars_signs[] =
    "\x81\x43\x81\x44\x81\x48\x81\x49\x81\x7B\x81\x7C\x81\x5E\x81\x5F\x81\x81\x81\x83\x81\x84\x81\x46"
    "\x81\x47\x81\x4C\x81\x4D\x81\x4F\x81\x51\x81\x62\x81\x69\x81\x6A\x81\x6D\x81\x6E\x81\x6F\x81\x70"
    "\x81\x90\x81\x93\x81\x94\x81\x95\x81\x96\x81\x97\x81\xE7\x81\xE8";
/* 0x1BCC */ static const char s_name_numbers[] = "Numbers";
/* 0x1BD4: ０..９ SPACE END */
static const char s_chars_numbers[] =
    "\x82\x4F\x82\x50\x82\x51\x82\x52\x82\x53\x82\x54\x82\x55\x82\x56\x82\x57\x82\x58\x81\xE7\x81\xE8";

/* s_pages (.data 0x68E0): the four pages of the Japanese language, then the four of the others.
 * The cursors are game state (sel_name_entry_init resets only the first page's). */
static NameEntryPage s_pages[2 * NAME_ENTRY_PAGE_NUM] = {
    {0, 64, {s_chars_jp_alnum, s_chars_jp_alnum_case, NULL}, s_name_jp_alnum},
    {0, 38, {s_chars_jp_signs, NULL, NULL}, s_name_jp_signs},
    {0, 85, {s_chars_hiragana, s_chars_hiragana_v1, s_chars_hiragana_v2}, s_name_hiragana},
    {0, 88, {s_chars_katakana, s_chars_katakana_v1, s_chars_katakana_v2}, s_name_katakana},
    {0, 28, {s_chars_capital, NULL, NULL}, s_name_capital},
    {0, 28, {s_chars_small, NULL, NULL}, s_name_small},
    {0, 32, {s_chars_signs, NULL, NULL}, s_name_signs},
    {0, 12, {s_chars_numbers, NULL, NULL}, s_name_numbers},
};

/* .data 0x6980: source file name passed to the heap functions. */
static const char s_file_name[] = "name_entry.c";

/* The characters the code compares with (.data 0x6990 .. 0x69A7). */
#define NAME_ENTRY_CHAR_BLANK "\x81\x40" /* full-width space */
#define NAME_ENTRY_CHAR_SPACE "\x81\xE7" /* the SPACE key */
#define NAME_ENTRY_CHAR_END "\x81\xE8"   /* the END key */

/* .data 0x69C0, 0x69D8: the prompt ("名前を入れてください。" in Japanese). */
static const char s_msg_enter_name_jp[] =
    "\x96\xBC\x91\x4F\x82\xF0\x93\xFC\x82\xEA\x82\xC4\x82\xAD\x82\xBE"
    "\x82\xB3\x82\xA2\x81\x42";
static const char s_msg_enter_name[] = "Please enter your name.  ";

/* .data 0x69F4, 0x6A00: the name used when none was entered ("エフゼロ" in Japanese, "Ｆ－ＺＥＲＯ"). */
static const char s_default_name_jp[] = "\x83\x47\x83\x74\x83\x5B\x83\x8D";
static const char s_default_name[] = "\x82\x65\x81\x7C\x82\x79\x82\x64\x82\x71\x82\x6E";

/* s_work: the work of the running name entry (NULL when none runs). */
static NameEntryWork* s_work;
/* s_closing: set by sel_name_entry_exit; the letters and lines free themselves when they see it. */
static u8 s_closing;
/* s_resume: go back to editing the name (handled by the next name_entry_main). The title module sets it
 * with its resume function; this copy of name_entry.c has none, so it is only ever cleared here. */
static u8 s_resume;

/* port: on the console the lines are built in the memory of the start-up logo image (main.dol
 * g_boot_logo_image, free after the start-up and used as scratch memory by several units); the port keeps
 * its own buffer of the same size (cleared on every use, like the original). */
static char s_line_text[0x400];

/* ---------------------------------------------------------------------------------------------- */
/* Helpers                                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* One step of value towards target: rate of the distance, at least 1 (inlined in the original). */
static inline s32 name_entry_approach(s32 value, s32 target, f64 rate) {
    s32 diff = target - value;
    f64 step = rate * diff;

    if ((s32)step != 0) {
        return (s32)(value + step);
    }
    return value + ((diff < 0) ? -1 : (diff > 0));
}

/* Allocates a letter (every letter is allocated by the same source line). */
static NameEntryLetter* name_entry_letter_alloc(void) {
    return alloc_malloc(g_main_heap, sizeof(NameEntryLetter), s_file_name, 212);
}

/* ---------------------------------------------------------------------------------------------- */
/* Functions                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Event "name_entry_fixed_letter": one character of the name (NameEntryLetter). */
/* @orig sel 0x0002325C */
static void name_entry_fixed_letter(void* arg) {
    NameEntryLetter* letter = arg;
    char text[3];
    FontSprite sprite;
    GXColor color;
    f32 t;
    f32 scale;

    /* Free this letter and end the event when the name entry is closing. */
    if (s_closing) {
        alloc_free(g_main_heap, letter, s_file_name, 251);
        event_end_self();
        return;
    }
    /* Start the leave animation if this slot was marked to leave. */
    if (s_work->letter_leave & (0x80000000u >> letter->slot)) {
        /* A letter added this frame (FLY with its full timer) keeps the mark and starts leaving one frame later. */
        if (letter->state != NAME_ENTRY_LETTER_FLY || letter->timer != NAME_ENTRY_FLY_FRAMES) {
            letter->state = NAME_ENTRY_LETTER_LEAVE;
            letter->timer = NAME_ENTRY_LEAVE_FRAMES;
            s_work->letter_leave &= ~(0x80000000u >> letter->slot);
            /* A blank (full-width space) letter shows the SPACE key symbol while it leaves. */
            if (strncmp(letter->ch, NAME_ENTRY_CHAR_BLANK, 2) == 0) {
                strncpy(letter->ch, NAME_ENTRY_CHAR_SPACE, 2);
                text[0] = letter->ch[0];
                text[1] = letter->ch[1];
            }
        }
    }
    text[0] = letter->ch[0];
    text[1] = letter->ch[1];
    text[2] = '\0';

    font_print_reset();
    font_print_set_font(NAME_ENTRY_FONT);
    font_print_set_align(NAME_ENTRY_TEXT_ALIGN);
    switch (letter->state) {
        /* FLY: move from the selected character toward the letter's slot, growing. */
        case NAME_ENTRY_LETTER_FLY:
            letter->x = name_entry_approach(letter->x, letter->target_x, 0.21);
            letter->y = name_entry_approach(letter->y, letter->target_y, 0.21);
            color = letter->color;
            font_print_set_color(color);
            font_print_set_pos((f32)letter->x, (f32)letter->y);
            scale = (5.0 / 3.0) * (0.5 + (f32)(NAME_ENTRY_FLY_FRAMES - letter->timer) / 48.0f);
            font_print_set_scale(scale, scale);
            /* On the last fly frame, snap to the slot and switch to LAND. */
            if (letter->timer == 1) {
                letter->state = NAME_ENTRY_LETTER_LAND;
                letter->x = letter->target_x;
                letter->y = letter->target_y;
            }
            break;

        /* LAND: play the decide sound on the first frame, flash the letter and draw the slot mark. */
        case NAME_ENTRY_LETTER_LAND:
            if (letter->timer == 0) {
                letter->timer = NAME_ENTRY_LAND_FRAMES;
                sound_se_play(NAME_ENTRY_SE_DECIDE);
            }
            /* the letter flashes white and fades back to its colour */
            color = letter->color;
            t = (f32)letter->timer * 0.25f;
            color.r = (u8)(s32)(color.r + (255 - color.r) * t);
            color.g = (u8)(s32)(color.g + (255 - color.g) * t);
            color.b = (u8)(s32)(color.b + (255 - color.b) * t);
            font_print_set_color(color);
            font_print_set_pos((f32)letter->x, (f32)letter->y);
            scale = (5.0 / 3.0) * (1.0 + 0.5 * t);
            font_print_set_scale(scale, scale);

            /* The slot mark sprite at the letter shrinks as the flash fades. */
            sprite = g_font_sprite_default;
            sprite.id = NAME_ENTRY_SPRITE_SLOT_MARK;
            scale = 1.5 + 2.0 * t;
            sprite.x = (f32)letter->x;
            sprite.z = 0.13f;
            sprite.y = (f32)letter->y;
            sprite.scale_y = scale;
            sprite.scale_x = scale;
            sprite.flags = NAME_ENTRY_SPRITE_FLAGS;
            sprite_put(&sprite);
            /* When the flash ends, the letter rests; a SPACE key symbol turns back into a blank. */
            if (letter->timer == 1) {
                letter->state = NAME_ENTRY_LETTER_REST;
                if (strncmp(letter->ch, NAME_ENTRY_CHAR_SPACE, 2) == 0) {
                    strncpy(letter->ch, NAME_ENTRY_CHAR_BLANK, 2);
                    text[0] = letter->ch[0];
                    text[1] = letter->ch[1];
                }
            }
            break;

        /* REST: the letter in its colour at the normal scale. */
        case NAME_ENTRY_LETTER_REST:
            color = letter->color;
            font_print_set_color(color);
            font_print_set_pos((f32)letter->x, (f32)letter->y);
            font_print_set_scale(1.6666666f, 1.6666666f);
            break;

        /* LEAVE: the letter grows and fades out, then frees itself and ends its event. */
        case NAME_ENTRY_LETTER_LEAVE:
            if (letter->timer == 0) {
                alloc_free(g_main_heap, letter, s_file_name, 361);
                event_end_self();
                return;
            }
            color = letter->color;
            font_print_set_color(color);
            font_print_set_pos((f32)letter->x, (f32)letter->y);
            scale = (5.0 / 3.0) * (1.0 + 0.5 * (f32)(NAME_ENTRY_LEAVE_FRAMES - letter->timer));
            font_print_set_scale(scale, scale);
            font_print_set_alpha((f32)letter->timer * 0.0625f);
            break;
    }
    /* Print the letter and count its timer down. */
    font_print(text);
    letter->timer--;
}

/* Event "name_entry_line": the characters of one page around its cursor (NameEntryLine). The line of
 * the current page is drawn largest in the middle, with a gap for the selected character. */
/* @orig sel 0x00023990 */
static void name_entry_line(void* arg) {
    NameEntryLine* line = arg;
    char* text;
    NameEntryPage* page;
    char* end;
    s32 n;
    s32 rel;
    s32 target_y = 0;             /* (rel is always 0..3) */
    f32 target_width = 0.0f;      /* (rel is always 0..3) */
    GXColor color = {0, 0, 0, 0}; /* (rel is always 0..3) */
    FontSprite sprite;

    text = s_line_text;
    lcmem_fill(text, 0, sizeof(s_line_text));
    if (s_closing) {
        alloc_free(g_main_heap, line, s_file_name, 465);
        event_end_self();
        return;
    }
    font_print_reset();
    font_print_set_font(NAME_ENTRY_FONT);
    font_print_set_align(NAME_ENTRY_TEXT_ALIGN);
    font_print_set_gap(12.0f, 0.0f);

    /* the 21 characters around the cursor (the page wraps around) */
    page = &s_work->pages[line->page];
    if (page->cursor - 10 >= 0 && page->cursor + 11 <= page->count) {
        strncpy(text, page->chars[0] + (page->cursor - 10) * 2, NAME_ENTRY_LINE_CHARS * 2);
    } else if (page->cursor < 10) {
        n = page->count + (page->cursor - 10);
        if (n < 0) {
            strcpy(text, page->chars[0] + page->cursor * 2);
            strcat(text, page->chars[0]);
            strncat(text, page->chars[0], (n + 10) * 2);
        } else {
            strcpy(text, page->chars[0] + n * 2);
            n = page->cursor + 11;
            if (n > page->count) {
                strcat(text, page->chars[0]);
                strncat(text, page->chars[0], (n - page->count) * 2);
            } else {
                strncat(text, page->chars[0], n * 2);
            }
        }
    } else {
        strcpy(text, page->chars[0] + (page->cursor - 10) * 2);
        strncat(text, page->chars[0], (page->cursor + 11 - page->count) * 2);
    }

    if (line->page == s_work->page) {
        /* characters 3..9 and 11..17, with a gap for the selected one */
        strncpy(text + 0x2C, text + 6, 14);
        strncpy(text + 0x58, text + 0x16, 14);
        sprintf(text, "%s\x81\x40\x81\x40\x81\x40%s", text + 0x2C, text + 0x58);
    }

    rel = line->page - s_work->page;
    if (rel < 0) {
        rel += NAME_ENTRY_PAGE_NUM;
    }
    switch (rel) {
        case 0:
            color = (GXColor){0xFF, 0xFF, 0xFF, 0x00};
            target_y = NAME_ENTRY_CURSOR_Y;
            target_width = 32.0f;
            break;
        case 1:
            color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
            target_y = 0x114;
            target_width = 24.0f;
            break;
        case 2:
            color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
            target_y = 0x139;
            target_width = 18.0f;
            break;
        case 3:
            color = (GXColor){0x00, 0xFF, 0xFF, 0x00};
            target_y = 0x54;
            target_width = 24.0f;
            break;
    }
    line->y = name_entry_approach(line->y, target_y, 0.2);
    line->char_width = line->char_width + 0.2 * (target_width - line->char_width);

    /* slide the line when the cursor moved by one (or wrapped around) */
    if (line->prev_cursor + 1 == page->cursor || line->prev_cursor - 1 > page->cursor) {
        line->scroll = NAME_ENTRY_SCROLL;
    } else if (line->prev_cursor - 1 == page->cursor || line->prev_cursor + 1 < page->cursor) {
        line->scroll = -NAME_ENTRY_SCROLL;
    }
    line->scroll = name_entry_approach(line->scroll, 0, 0.2);
    line->prev_cursor = page->cursor;

    /* a blinking plate behind every END key of the line */
    for (end = strstr(text, NAME_ENTRY_CHAR_END); end != NULL; end = strstr(end + 2, NAME_ENTRY_CHAR_END)) {
        GXColor pulse_a = {0x00, 0x00, 0x00, 0xFF};
        GXColor pulse_b = {0xFF, 0xFF, 0xFF, 0xFF};

        n = (s32)(end - text) / 2 - (s32)((strlen(text) - 1) / 4);
        sprite = g_font_sprite_default;
        sprite.id = NAME_ENTRY_SPRITE_LINE_END;
        sprite.x = (f32)(line->scroll + NAME_ENTRY_CURSOR_X) + (f32)n * line->char_width;
        if (abs(n) > 0) {
            sprite.x += 12.0 * (((n >= 0) ? 1 : -1) * abs(n));
        }
        sprite.y = (f32)line->y;
        sprite.z = 10.1f;
        sprite.flags = NAME_ENTRY_SPRITE_FLAGS;
        sprite.scale_x = sprite.scale_y = line->char_width / 24.0;
        sprite.color = color_pulse_now(&pulse_a, &pulse_b, 1.0f);
        sprite_put(&sprite);
    }

    font_print_set_pos((f32)(line->scroll + NAME_ENTRY_CURSOR_X), (f32)line->y);
    font_print_set_scale(line->char_width / 24.0, line->char_width / 24.0);
    font_print_set_color(color);
    font_print_set_z(10.0f);
    font_print(text);
}

/* Event "name_entry_main": the controls of the name entry. */
/* @orig sel 0x0002406C */
static void name_entry_main(void* arg) {
    NameEntryPage* page;
    const PadButtons* buttons;
    const char* ch = NULL; /* (variant is always 0..2) */
    char entered[2];
    s32 added = FALSE;   /* a character was entered: a new letter flies into the name */
    s32 removed = FALSE; /* the letter of `slot` leaves */
    s32 changed = FALSE; /* the variant of the character changed */
    u8 slot = 0;
    s32 i;
    s32 old_speed;
    s8 stick_x;

    (void)arg;
    if ((s_work->flags & NAME_ENTRY_FLAG_DONE) && !s_resume) {
        return;
    }

    buttons = &g_pad_buttons[s_work->pad];
    page = &s_work->pages[s_work->page];
    if (buttons->pressed & PAD_BUTTON_START) {
        /* START: to END, or END if already there */
        if (page->cursor == page->count - 1) {
            s_work->flags |= NAME_ENTRY_FLAG_END;
            sound_se_play(NAME_ENTRY_SE_ENTER);
        } else {
            s_work->variant = 0;
            for (i = 0; i < s_work->page_count; i++) {
                s_work->pages[i].cursor = s_work->pages[i].count - 1;
            }
            sound_se_play(NAME_ENTRY_SE_ENTER);
        }
    } else if ((buttons->pressed & PAD_BUTTON_A) && !s_resume) {
        if (page->cursor == page->count - 1) {
            /* END */
            s_work->flags |= NAME_ENTRY_FLAG_END;
            sound_se_play(NAME_ENTRY_SE_ENTER);
        } else {
            added = TRUE;
            slot = s_work->pos;
            if (s_work->pos == NAME_ENTRY_NAME_LEN - 1 && s_work->name[(NAME_ENTRY_NAME_LEN - 1) * 2] != '\0') {
                /* the last character is replaced */
                removed = TRUE;
            }
            switch (s_work->variant) {
                case 0:
                    ch = page->chars[0] + page->cursor * 2;
                    break;
                case 1:
                    ch = page->chars[1] + page->cursor * 2;
                    break;
                case 2:
                    ch = page->chars[2] + page->cursor * 2;
                    break;
            }
            strncpy(entered, ch, 2);
            if (strncmp(ch, NAME_ENTRY_CHAR_SPACE, 2) == 0) {
                strncpy(&s_work->name[s_work->pos * 2], NAME_ENTRY_CHAR_BLANK, 2);
            } else {
                strncpy(&s_work->name[s_work->pos * 2], ch, 2);
            }
            if (s_work->pos < NAME_ENTRY_NAME_LEN - 1) {
                s_work->pos++;
            } else {
                /* the name is full: to END */
                for (i = 0; i < s_work->page_count; i++) {
                    s_work->pages[i].cursor = s_work->pages[i].count - 1;
                }
            }
            s_work->variant = 0;
        }
    } else if ((buttons->pressed & PAD_BUTTON_B) && !s_resume) {
        /* B: delete the last character */
        removed = (s_work->pos != 0);
        if (s_work->pos == NAME_ENTRY_NAME_LEN - 1 && s_work->name[(NAME_ENTRY_NAME_LEN - 1) * 2] != '\0') {
            s_work->name[(NAME_ENTRY_NAME_LEN - 1) * 2] = '\0';
            s_work->name[(NAME_ENTRY_NAME_LEN - 1) * 2 + 1] = '\0';
        } else {
            if (s_work->pos != 0) {
                s_work->pos--;
            }
            for (i = s_work->pos; i < NAME_ENTRY_NAME_LEN; i++) {
                if (i < NAME_ENTRY_NAME_LEN - 1) {
                    s_work->name[i * 2] = s_work->name[i * 2 + 2];
                    s_work->name[i * 2 + 1] = s_work->name[i * 2 + 3];
                } else {
                    s_work->name[i * 2] = '\0';
                    s_work->name[i * 2 + 1] = '\0';
                }
            }
        }
        s_work->variant = 0;
        slot = s_work->pos;
    } else if ((buttons->repeat & PAD_BUTTON_UP) || (buttons->stick_repeat & PAD_STICK_UP)) {
        if (s_work->page == 0) {
            s_work->page = s_work->page_count - 1;
        } else {
            s_work->page--;
        }
        s_work->variant = 0;
    } else if ((buttons->repeat & PAD_BUTTON_DOWN) || (buttons->stick_repeat & PAD_STICK_DOWN)) {
        if (s_work->page == s_work->page_count - 1) {
            s_work->page = 0;
        } else {
            s_work->page++;
        }
        s_work->variant = 0;
    } else if ((buttons->repeat & PAD_BUTTON_LEFT) || (buttons->stick_repeat & PAD_STICK_LEFT) ||
               (buttons->stick_repeat & PAD_TRIGGER_L_ANALOG)) {
        if (page->cursor == 0) {
            page->cursor = page->count - 1;
        } else {
            page->cursor--;
        }
        s_work->variant = 0;
    } else if ((buttons->repeat & PAD_BUTTON_RIGHT) || (buttons->stick_repeat & PAD_STICK_RIGHT) ||
               (buttons->stick_repeat & PAD_TRIGGER_R_ANALOG)) {
        if (page->cursor == page->count - 1) {
            page->cursor = 0;
        } else {
            page->cursor++;
        }
        s_work->variant = 0;
    } else if (buttons->pressed & PAD_BUTTON_Y) {
        /* Y: next variant of the character (skipping the ones that do not exist) */
        changed = TRUE;
        s_work->variant++;
        if (s_work->variant > 2) {
            s_work->variant = 0;
        } else if (s_work->variant == 1) {
            if (page->chars[1] == NULL) {
                s_work->variant = 0;
                changed = FALSE;
            } else if (strncmp(page->chars[1] + page->cursor * 2, NAME_ENTRY_CHAR_BLANK, 2) == 0) {
                s_work->variant = 0;
                changed = FALSE;
            }
        } else if (s_work->variant == 2) {
            /* (changed stays set here: going back to the first form makes the sound) */
            if (page->chars[2] == NULL) {
                s_work->variant = 0;
            } else if (strncmp(page->chars[2] + page->cursor * 2, NAME_ENTRY_CHAR_BLANK, 2) == 0) {
                s_work->variant = 0;
            }
        }
    }

    /* the cursor ring turns with the control stick (at least slowly, in the last direction) */
    old_speed = s_work->ring_speed;
    s_work->ring_speed = g_pad_analog[s_work->pad].stick_x >> 2;
    if (s_work->ring_speed == 0) {
        stick_x = g_pad_analog[s_work->pad].stick_x;
        if (stick_x > 0) {
            s_work->ring_speed = 1;
        } else if (stick_x < 0) {
            s_work->ring_speed = -1;
        } else {
            s_work->ring_speed = (old_speed >= 0) ? 1 : -1;
        }
    }
    s_work->ring_angle -= s_work->ring_speed;
    s_work->name_cursor_x =
        name_entry_approach(s_work->name_cursor_x, s_work->pos * NAME_ENTRY_SLOT_DX + NAME_ENTRY_NAME_CURSOR_X0, 0.3);

    /* arrow highlights */
    if (s_work->arrow_timer[0] != 0) {
        s_work->arrow_timer[0]--;
    }
    if (s_work->arrow_timer[1] != 0) {
        s_work->arrow_timer[1]--;
    }
    if (s_work->arrow_timer[2] != 0) {
        s_work->arrow_timer[2]--;
    }
    if (s_work->arrow_timer[3] != 0) {
        s_work->arrow_timer[3]--;
    }
    buttons = &g_pad_buttons[s_work->pad];
    if ((buttons->repeat & PAD_BUTTON_UP) || (buttons->stick_repeat & PAD_STICK_UP)) {
        s_work->arrow_timer[0] = NAME_ENTRY_ARROW_FRAMES;
    }
    if ((buttons->repeat & PAD_BUTTON_DOWN) || (buttons->stick_repeat & PAD_STICK_DOWN)) {
        s_work->arrow_timer[1] = NAME_ENTRY_ARROW_FRAMES;
    }
    if ((buttons->repeat & PAD_BUTTON_LEFT) || (buttons->stick_repeat & PAD_STICK_LEFT) ||
        (buttons->stick_repeat & PAD_TRIGGER_L_ANALOG)) {
        s_work->arrow_timer[2] = NAME_ENTRY_ARROW_FRAMES;
    }
    if ((buttons->repeat & PAD_BUTTON_RIGHT) || (buttons->stick_repeat & PAD_STICK_RIGHT) ||
        (buttons->stick_repeat & PAD_TRIGGER_R_ANALOG)) {
        s_work->arrow_timer[3] = NAME_ENTRY_ARROW_FRAMES;
    }

    if (added) {
        GXColor color = {0x00, 0xFF, 0xFF, 0x00};
        NameEntryLetter* letter = name_entry_letter_alloc();

        letter->target_x = slot * NAME_ENTRY_SLOT_DX + NAME_ENTRY_SLOT_X0;
        letter->target_y = NAME_ENTRY_SLOT_Y;
        letter->state = NAME_ENTRY_LETTER_FLY;
        letter->timer = NAME_ENTRY_FLY_FRAMES;
        letter->x = NAME_ENTRY_CURSOR_X;
        letter->y = NAME_ENTRY_CURSOR_Y;
        letter->ch[0] = entered[0];
        letter->ch[1] = entered[1];
        letter->color = color;
        letter->slot = slot;
        event_set_list(s_work->disp_list);
        event_add("name_entry_fixed_letter", name_entry_fixed_letter, letter, 11);
    }
    if (removed) {
        s_work->letter_leave |= 0x80000000u >> slot;
    }
    if (added) {
        s_work->blink = NAME_ENTRY_BLINK_FRAMES;
    }
    if (added) {
        sound_se_play(NAME_ENTRY_SE_ENTER);
    }
    if (removed) {
        sound_se_play(NAME_ENTRY_SE_DELETE);
    }
    if (changed) {
        sound_se_play(NAME_ENTRY_SE_CURSOR);
    }
    buttons = &g_pad_buttons[s_work->pad];
    if ((buttons->repeat & PAD_BUTTON_UP) || (buttons->stick_repeat & PAD_STICK_UP) ||
        (buttons->repeat & PAD_BUTTON_DOWN) || (buttons->stick_repeat & PAD_STICK_DOWN)) {
        sound_se_play(NAME_ENTRY_SE_CURSOR);
    }
    buttons = &g_pad_buttons[s_work->pad];
    if ((buttons->repeat & PAD_BUTTON_LEFT) || (buttons->stick_repeat & PAD_STICK_LEFT) ||
        (buttons->stick_repeat & PAD_TRIGGER_L_ANALOG) || (buttons->repeat & PAD_BUTTON_RIGHT) ||
        (buttons->stick_repeat & PAD_STICK_RIGHT) || (buttons->stick_repeat & PAD_TRIGGER_R_ANALOG)) {
        sound_se_play(NAME_ENTRY_SE_CURSOR);
    }
    if (s_resume) {
        sound_se_play(NAME_ENTRY_SE_DELETE);
        s_work->flags &= ~NAME_ENTRY_FLAG_DONE;
    }
    s_resume = FALSE;
}

/* Event "name_entry_disp_main": draws the screen of the name entry (frames, arrows, the cursor ring
 * with the selected character, the name slots and cursor, the page title and the help line). */
/* @orig sel 0x00024BD0 */
static void name_entry_disp_main(void* arg) {
    NameEntryPage* page;
    FontSprite sprite;
    f32 blink_scale;
    u32 i;
    u32 x;
    char text[3];
    const char* ch;

    (void)arg;
    font_print_reset();
    page = &s_work->pages[s_work->page];
    if (s_work->blink != 0) {
        /* the cursor ring shrinks to half its size and grows back */
        if (s_work->blink > 9) {
            blink_scale = 0.5 + (f32)(s_work->blink - 10) / 6.0;
        } else {
            blink_scale = 0.5 + (f32)(10 - s_work->blink) / 20.0;
        }
        s_work->blink--;
    } else {
        blink_scale = 1.0f;
    }
    sel_disp_frame();
    if (g_game_mode != MD_OPTION) {
        sprite = g_font_sprite_default;
        sprite.id = NAME_ENTRY_SPRITE_TITLE;
        sprite.x = 167.0f;
        sprite.y = 38.0f;
        sprite.z = 0.5f;
        sprite.flags = NAME_ENTRY_SPRITE_FLAGS;
        sprite_put(&sprite);
    }

    /* help line */
    if (!(s_work->flags & NAME_ENTRY_FLAG_DONE)) {
        if (g_language == LANGUAGE_JAPANESE) {
            sel_disp_title(s_msg_enter_name_jp);
        } else {
            sel_disp_title(s_msg_enter_name);
        }
    } else {
        sel_disp_title(g_custom_memcard_wait_msg[g_language]);
    }
    sel_disp_help(0x18000000);

    sprite = g_font_sprite_default;
    sprite.id = NAME_ENTRY_SPRITE_HEADER;
    sprite.x = 0.0f;
    sprite.y = 68.0f;
    sprite.z = 10.2f;
    sprite_put(&sprite);
    sprite.x = 320.0f;
    sprite.flags |= NAME_ENTRY_SPRITE_FLAG_MIRROR;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = NAME_ENTRY_SPRITE_FRAME;
    sprite.x = 140.0f;
    sprite.y = 98.0f;
    sprite.z = 0.19f;
    sprite_put(&sprite);
    sprite.x = 320.0f;
    sprite.flags |= NAME_ENTRY_SPRITE_FLAG_MIRROR;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = NAME_ENTRY_SPRITE_BAND_BACK;
    sprite.x = 320.0f;
    sprite.y = 178.0f;
    sprite.z = 0.18f;
    sprite.flags = NAME_ENTRY_SPRITE_FLAGS;
    sprite_put(&sprite);

    sprite = g_font_sprite_default;
    sprite.id = NAME_ENTRY_SPRITE_BAND_FRONT;
    sprite.x = 320.0f;
    sprite.y = 178.0f;
    sprite.z = 0.17f;
    sprite.flags = NAME_ENTRY_SPRITE_FLAGS;
    sprite_put(&sprite);

    /* the lines under the name slots */
    sprite = g_font_sprite_default;
    sprite.id = NAME_ENTRY_SPRITE_SLOT_LINE;
    sprite.y = 352.0f;
    sprite.z = 0.16f;
    for (i = 0, x = NAME_ENTRY_NAME_CURSOR_X0; i < NAME_ENTRY_NAME_LEN; i++, x += NAME_ENTRY_SLOT_DX) {
        sprite.x = (f32)x;
        sprite_put(&sprite);
    }

    /* the cursor ring (turned by the control stick) */
    sprite = g_font_sprite_default;
    sprite.id = NAME_ENTRY_SPRITE_RING;
    sprite.x = 320.0f;
    sprite.y = 178.0f;
    sprite.z = 0.15f;
    sprite.flags = NAME_ENTRY_SPRITE_FLAGS;
    sprite.rot_z = (s16)(s_work->ring_angle << 8);
    if (1.0 != blink_scale) {
        sprite.scale_y = blink_scale;
        sprite.scale_x = blink_scale;
    }
    sprite_put(&sprite);

    /* the arrows, lit up while their direction is used */
    {
        GXColor glow = {0x00, 0x00, 0x00, 0x00};

        sprite = g_font_sprite_default;
        sprite.x = 320.0f;
        sprite.z = 0.14f;
        sprite.flags = NAME_ENTRY_SPRITE_FLAGS;
        sprite.id = NAME_ENTRY_SPRITE_ARROW_UP;
        sprite.y = 110.0f;
        glow.r = glow.g = glow.b = (u8)((s_work->arrow_timer[0] & 0xF) << 4);
        sprite.color_add = glow;
        sprite.scale_x = sprite.scale_y = 1.0 + s_work->arrow_timer[0] / 12.0;
        sprite_put(&sprite);
    }
    {
        GXColor glow = {0x00, 0x00, 0x00, 0x00};

        sprite.y = 250.0f;
        sprite.id = NAME_ENTRY_SPRITE_ARROW_DOWN;
        glow.r = glow.g = glow.b = (u8)((s_work->arrow_timer[1] & 0xF) << 4);
        sprite.color_add = glow;
        sprite.scale_x = sprite.scale_y = 1.0 + s_work->arrow_timer[1] / 12.0;
        sprite_put(&sprite);
    }
    {
        GXColor glow = {0x00, 0x00, 0x00, 0x00};

        sprite = g_font_sprite_default;
        sprite.y = 180.0f;
        sprite.id = NAME_ENTRY_SPRITE_ARROW_LEFT;
        sprite.z = 0.14f;
        sprite.x = 250.0f;
        sprite.flags = NAME_ENTRY_SPRITE_FLAGS;
        glow.r = glow.g = glow.b = (u8)((s_work->arrow_timer[2] & 0xF) << 4);
        sprite.color_add = glow;
        sprite.scale_x = sprite.scale_y = 1.0 + s_work->arrow_timer[2] / 12.0;
        sprite_put(&sprite);
    }
    {
        GXColor glow = {0x00, 0x00, 0x00, 0x00};

        sprite.flags |= NAME_ENTRY_SPRITE_FLAG_MIRROR;
        sprite.x = 390.0f;
        glow.r = glow.g = glow.b = (u8)((s_work->arrow_timer[3] & 0xF) << 4);
        sprite.color_add = glow;
        sprite.scale_x = sprite.scale_y = 1.0 + s_work->arrow_timer[3] / 12.0;
        sprite_put(&sprite);
    }

    /* marks on the free slots (none when the name is full) */
    if (!(s_work->pos == NAME_ENTRY_NAME_LEN - 1 && s_work->name[(NAME_ENTRY_NAME_LEN - 1) * 2] != '\0')) {
        f32 scale;

        sprite = g_font_sprite_default;
        sprite.y = 378.0f;
        sprite.id = NAME_ENTRY_SPRITE_SLOT_MARK;
        sprite.z = 0.13f;
        scale = 1.1 + 0.25 * mathutil_sin((s16)(g_frame_counter << 8));
        sprite.flags = NAME_ENTRY_SPRITE_FLAGS;
        sprite.scale_y = scale;
        sprite.scale_x = scale;
        for (i = s_work->pos, x = i * NAME_ENTRY_SLOT_DX + 0x7C; i < NAME_ENTRY_NAME_LEN;
             x += NAME_ENTRY_SLOT_DX, i++) {
            sprite.x = (f32)x;
            sprite_put(&sprite);
        }
    }

    /* the name cursor */
    if (!(s_work->flags & NAME_ENTRY_FLAG_DONE)) {
        sprite = g_font_sprite_default;
        sprite.id = NAME_ENTRY_SPRITE_NAME_CURSOR_TOP;
        sprite.y = 346.0f;
        sprite.z = 0.12f;
        sprite.x = (f32)s_work->name_cursor_x;
        sprite_put(&sprite);
        sprite.id = NAME_ENTRY_SPRITE_NAME_CURSOR_BOTTOM;
        sprite.y = 397.0f;
        sprite_put(&sprite);
    }

    /* the selected character in the ring */
    memset(text, 0, sizeof(text));
    switch (s_work->variant) {
        case 1:
            ch = page->chars[1] + page->cursor * 2;
            break;
        case 2:
            ch = page->chars[2] + page->cursor * 2;
            break;
        default:
            ch = page->chars[0] + page->cursor * 2;
            break;
    }
    strncpy(text, ch, 2);
    font_print_reset();
    font_print_set_font(NAME_ENTRY_FONT);
    font_print_set_align(NAME_ENTRY_TEXT_ALIGN);
    font_print_set_pos(321.0f, 178.0f);
    font_print_set_scale((13.0 / 6.0) * blink_scale, (13.0 / 6.0) * blink_scale);
    font_print(text);

    /* the page title */
    sprite = g_font_sprite_default;
    sprite.id = NAME_ENTRY_SPRITE_PAGE_PLATE;
    sprite.x = 118.0f;
    sprite.y = 118.0f;
    sprite.z = 0.19f;
    sprite_put(&sprite);
    font_print_reset();
    font_print_set_font(NAME_ENTRY_FONT);
    font_print_set_pos(140.0f, 118.0f);
    {
        GXColor color = {0x00, 0xFF, 0xFF, 0x00};

        font_print_set_color(color);
    }
    if (g_language == LANGUAGE_JAPANESE) {
        font_print_set_scale(0.625f, 0.625f);
    } else {
        font_print_set_scale(0.5f, 0.5f);
        font_print_set_space_scale(0.3f);
        font_print_add_flags(FONT_PRINT_FLAG_KERN);
    }
    font_print(page->name);
    sel_disp_bg(1);
}

/* Starts the name entry. */
/* @orig sel 0x00025610 */
void sel_name_entry_init(EventList* list, EventList* disp_list, u8 pad) {
    u32 i;

    s_work = alloc_malloc(g_main_heap, sizeof(NameEntryWork), s_file_name, 1263);
    lcmem_fill(s_work, 0, sizeof(NameEntryWork));
    s_work->list = list;
    s_work->disp_list = disp_list;
    event_set_list(list);
    s_work->main_event = event_add("name_entry_main", name_entry_main, NULL, 10);
    bitmap_load_ctgr(BITMAP_CTGR_NAME);
    if (g_game_mode != MD_SEL) {
        bitmap_load_ctgr(BITMAP_CTGR_SEL);
        bitmap_load_ctgr(BITMAP_CTGR_SELAC);
        game_load_extra_gma(NAME_ENTRY_EXTRA_GMA);
    }
    event_set_list(disp_list);
    s_work->disp_event = event_add("name_entry_disp_main", name_entry_disp_main, NULL, 10);
    if (g_language == LANGUAGE_JAPANESE) {
        s_work->pages = &s_pages[0];
        s_work->page_count = NAME_ENTRY_PAGE_NUM;
    } else {
        s_work->pages = &s_pages[NAME_ENTRY_PAGE_NUM];
        s_work->page_count = NAME_ENTRY_PAGE_NUM;
    }
    for (i = 0; i < s_work->page_count; i++) {
        NameEntryLine* line = alloc_malloc(g_main_heap, sizeof(NameEntryLine), s_file_name, 421);

        lcmem_fill(line, 0, sizeof(NameEntryLine));
        line->page = i;
        switch ((u8)i) {
            case 0:
                line->y = NAME_ENTRY_CURSOR_Y;
                line->char_width = 32.0f;
                break;
            case 1:
                line->y = 0x114;
                line->char_width = 24.0f;
                break;
            case 2:
                line->y = 0x139;
                line->char_width = 18.0f;
                break;
            case 3:
                line->y = 0x54;
                line->char_width = 24.0f;
                break;
        }
        event_add("name_entry_line", name_entry_line, line, 11);
    }
    s_work->pad = pad;
    for (i = 0; i < s_work->page_count; i++) {
        /* (the original resets only the first page's cursor, page_count times) */
        s_work->pages->cursor = 0;
    }
    s_work->name_cursor_x = NAME_ENTRY_NAME_CURSOR_X0;
    sound_se_play(NAME_ENTRY_SE_OPEN);
    s_closing = FALSE;
    s_resume = FALSE;
}

/* Called once per frame by sel.c while the name entry runs: re-creates the letters after the name
 * was changed, and handles END. Returns non-zero once the name is entered (NAME_ENTRY_FLAG_DONE). */
/* @orig sel 0x00025888 */
s32 sel_name_entry_check_done(void) {
    s32 done = FALSE;
    u8 i;
    u32 flags;

    if (s_work->flags & NAME_ENTRY_FLAG_REBUILD) {
        GXColor color = {0x00, 0xFF, 0xFF, 0x00};

        event_set_list(s_work->disp_list);
        for (i = 0; s_work->name[i * 2] != '\0'; i++) {
            NameEntryLetter* letter = name_entry_letter_alloc();

            letter->target_x = i * NAME_ENTRY_SLOT_DX + NAME_ENTRY_SLOT_X0;
            letter->target_y = NAME_ENTRY_SLOT_Y;
            letter->state = NAME_ENTRY_LETTER_LAND;
            letter->timer = 0;
            letter->x = letter->target_x;
            letter->y = letter->target_y;
            letter->ch[0] = s_work->name[i * 2];
            letter->ch[1] = s_work->name[i * 2 + 1];
            letter->color = color;
            letter->slot = i;
            event_add("name_entry_fixed_letter", name_entry_fixed_letter, letter, 11);
        }
        s_work->flags &= ~NAME_ENTRY_FLAG_REBUILD;
    }

    flags = s_work->flags;
    if (flags & NAME_ENTRY_FLAG_DONE) {
        return TRUE;
    }
    if ((flags & NAME_ENTRY_FLAG_END) || (flags & NAME_ENTRY_FLAG_TIME_UP)) {
        sound_se_play(NAME_ENTRY_SE_DECIDE);
        s_work->flags &= ~NAME_ENTRY_FLAG_END;
        s_work->flags &= ~NAME_ENTRY_FLAG_TIME_UP;
        s_work->flags |= NAME_ENTRY_FLAG_DONE;
        if (sel_name_filter(s_work->name) != 0) {
            /* the name was changed: all letters leave, they are made again next time */
            s_work->flags |= NAME_ENTRY_FLAG_REBUILD;
            for (i = 0; s_work->name[i * 2] != '\0'; i++) {
                s_work->letter_leave |= 0x80000000u >> i;
            }
        }
        if (s_work->name[0] == '\0') {
            /* nothing entered: the default name */
            GXColor color = {0x00, 0xFF, 0xFF, 0x00};

            if (g_language == LANGUAGE_JAPANESE) {
                strcpy(s_work->name, s_default_name_jp);
            } else {
                strcpy(s_work->name, s_default_name);
            }
            event_set_list(s_work->disp_list);
            for (i = 0; s_work->name[i * 2] != '\0'; i++) {
                NameEntryLetter* letter = name_entry_letter_alloc();

                letter->target_x = i * NAME_ENTRY_SLOT_DX + NAME_ENTRY_SLOT_X0;
                letter->target_y = NAME_ENTRY_SLOT_Y;
                letter->state = NAME_ENTRY_LETTER_LAND;
                letter->timer = 0;
                letter->x = letter->target_x;
                letter->y = letter->target_y;
                letter->ch[0] = s_work->name[i * 2];
                letter->ch[1] = s_work->name[i * 2 + 1];
                letter->color = color;
                letter->slot = i;
                event_add("name_entry_fixed_letter", name_entry_fixed_letter, letter, 11);
            }
            s_work->pos = i;
        }
        done = TRUE;
    }
    return done;
}

/* Ends the name entry. */
/* @orig sel 0x00025BC8 */
void sel_name_entry_exit(void) {
    s_closing = TRUE;
    event_set_list(s_work->list);
    event_kill(s_work->main_event);
    print_clear();
    bitmap_unload_ctgr(BITMAP_CTGR_NAME);
    if (g_game_mode != MD_SEL) {
        if (g_game_mode != MD_OPTION) {
            game_free_extra_gma(NAME_ENTRY_EXTRA_GMA);
            bitmap_unload_ctgr(BITMAP_CTGR_SEL);
        }
        bitmap_unload_ctgr(BITMAP_CTGR_SELAC);
    }
    event_set_list(s_work->disp_list);
    event_kill(s_work->disp_event);
    alloc_free(g_main_heap, s_work, s_file_name, 1378);
    s_work = NULL;
}

/* Called by sel.c when the scene's timer runs out: an empty name becomes the default name (its letters
 * appear in their slots at once), and the entry ends (sel_name_entry_check_done reports it done). */
/* @orig sel 0x00025CB0 */
void sel_name_entry_time_up(void) {
    u8 i;

    if (s_work->name[0] == '\0') {
        GXColor color = {0x00, 0xFF, 0xFF, 0x00};

        if (g_language == LANGUAGE_JAPANESE) {
            strcpy(s_work->name, s_default_name_jp);
        } else {
            strcpy(s_work->name, s_default_name);
        }
        event_set_list(s_work->disp_list);
        for (i = 0; s_work->name[i * 2] != '\0'; i++) {
            NameEntryLetter* letter = name_entry_letter_alloc();

            letter->target_x = i * NAME_ENTRY_SLOT_DX + NAME_ENTRY_SLOT_X0;
            letter->target_y = NAME_ENTRY_SLOT_Y;
            letter->state = NAME_ENTRY_LETTER_LAND;
            letter->timer = 0;
            letter->x = letter->target_x;
            letter->y = letter->target_y;
            letter->ch[0] = s_work->name[i * 2];
            letter->ch[1] = s_work->name[i * 2 + 1];
            letter->color = color;
            letter->slot = i;
            event_add("name_entry_fixed_letter", name_entry_fixed_letter, letter, 11);
        }
        s_work->pos = i;
    }
    s_work->flags |= NAME_ENTRY_FLAG_TIME_UP;
}
