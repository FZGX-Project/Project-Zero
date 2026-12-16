/* movie.c - the movie module (fze.movie.rel, source file "movie.c", the file name of its allocations): the movie
 * mode MD_MOVIE.
 *
 * The menu modules (title, story, profile, interview, ...) put a script into g_movie_script and the parameters of
 * the picture into g_main_state and switch to MD_MOVIE. movie_prolog loads the CRI Sofdec library
 * (fze.movie_module.rel) and starts SMD_MOVIE_MPEG, or SMD_MOVIE_TEST (a debug menu) for the script "TESTMODE".
 *
 * movie_play_start creates a Sofdec player, parses the script into commands (MovieCmd: movies, waits, images, race
 * captures, music, the staff roll) and loads the caption files of the movies; the events "movie_mpeg_play_main"
 * (the commands, the captions, the frame conversion, the fades and the volume) and "movie_mpeg_play_disp" (the
 * picture: the movie frame converted from YUV with four TEV stages, or an image / capture on a black box, then the
 * fade) run it. The skip buttons (g_main_state.movie_skip_buttons) or the end of the script end the mode; the
 * button that ended it is left in g_main_state.movie_skip_button.
 *
 * port: the player is reached through main.rel's table of the library's entry points (g_mwply_*, main/_prolog.h),
 * which the module prolog of fze.movie_module.rel fills with the native player's (cri/cri_mwsfd.h, dol/modules.c). */
/* Subsystem document: docs/game/menus.md */
/* clang-format off */
#include "game.h"
#include "movie/movie.h"
#include "cri/cri_adxt.h"
#include "cri/cri_mwsfd.h"
#include "dolphin/arq.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/osalloc.h"
#include "dol/screen2d.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/bitmap.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/load.h"
#include "main/ranking.h"
#include "main/relocation.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"
#include "main/spline.h"
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* Constants                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Events of each of the four event lists. */
#define MOVIE_EVENT_NUM 2

/* Bitmap scene of the module (not loaded when the story mode comes here: it keeps its own). */
#define MOVIE_BITMAP_SCENE 8

/* What the "Now Playing a Movie." screen needs (s_background): three sprite categories (BITMAP_CTGR_SEL,
 * BITMAP_CTGR_SEL1P and BITMAP_CTGR_PRO) and extra model set 1. The overlay images (s_overlay) are those of
 * BITMAP_CTGR_ADV, the images of the BMP command (image ii + 1) those of BITMAP_CTGR_END. */
#define MOVIE_BG_EXTRA_GMA 1
/* The black box behind images and the fade over the picture (an 8x8 white image). */
#define MOVIE_BMP_BOX 0x12

/* FontSprite.flags anchors (SPRITE_FLAG_ALIGN_*): 1 the left / top edge at the position. */
#define MOVIE_SPRITE_ALIGN_START 1
#define MOVIE_SPRITE_ALIGN(x, y) ((u32)(x) | ((u32)(y) << SPRITE_FLAG_ALIGN_Y_SHIFT))

/* Fade of the screen when the mode is entered from / goes back to the profile module (frames). */
#define MOVIE_PROFILE_FADE_FRAMES 15

/* The captures of a race (game.c): 320 x 224 GX_TF_I8 images one after the other in ARAM from 0xF24000. */
#define MOVIE_CAPTURE_WIDTH 320
#define MOVIE_CAPTURE_HEIGHT 224
#define MOVIE_CAPTURE_ARAM_BASE 0xF24000u

/* Music of the scripts: the ending music ("BGMED") and the music of "BGMIN" / "BGMINM". */
#define MOVIE_BGM_ENDING 0x31
#define MOVIE_BGM_IN 0x28

/* s_volume: -1 the full volume faded with the picture, otherwise SetOutVol(s_volume - MOVIE_VOLUME_OFFSET). */
#define MOVIE_VOLUME_DEFAULT (-1)
#define MOVIE_VOLUME_OFFSET 999

/* s_language: languages of the captions (g_language); -1: no captions. */
#define MOVIE_LANGUAGE_NONE (-1)
#define MOVIE_LANGUAGE_ENGLISH 0
#define MOVIE_LANGUAGE_GERMAN 1
#define MOVIE_LANGUAGE_FRENCH 2
#define MOVIE_LANGUAGE_SPANISH 3
#define MOVIE_LANGUAGE_ITALIAN 4
#define MOVIE_LANGUAGE_JAPANESE 5

/* s_mode (g_main_state.movie_mode): 0 a movie, 1 the captures / a pilot ending (320 x 240), 2 the story ending
 * (g_submode_timer is set to 1). */
#define MOVIE_MODE_ENDING 2

/* Frames of the fades of the picture (1/60 per frame) and the frames before the end of an image (BMP, CAP) at
 * which its fade-out starts. */
#define MOVIE_FADE_STEP (1.0f / 60.0f)
#define MOVIE_IMAGE_FADE_OUT_FRAMES 60
/* A movie fades out this many frames (plus its CUT frames) before its end. */
#define MOVIE_FADE_OUT_FRAMES 30

/* Sizes of GX texture buffers are rounded up to 32 bytes. */
#define MOVIE_ALIGN32(x) (((u32)(x) + 31u) & ~31u)

/* The work buffers of the player: two frames (luma I8, chroma IA8 at half size). */
#define MOVIE_FRAME_BUF_NUM 2

/* ---------------------------------------------------------------------------------------------- */
/* Data                                                                                           */
/* ---------------------------------------------------------------------------------------------- */

/* .data 0x0 */
const s16 g_movie_unused_0[10] = {740, 410, 500, 510, 730, 320, 640, 970, 720, 0};

/* .data 0x14 ("TESTMODE" at 0x1C and "fze.movie_module.rel" at 0x28 follow) */
static const char s_file_name[] = "movie.c";

/* .data 0x40: the submodes SMD_MOVIE_TOP .. SMD_MOVIE_BOTTOM (movie_scene_start). */
static const MovieScene s_scenes[SMD_MOVIE_BOTTOM - SMD_MOVIE_TOP + 1] = {
    {"SMD_MOVIE_TOP", submode_error_init, submode_error_update, submode_error_exit},
    {"SMD_MOVIE_TEST", movie_test_init, movie_test_update, movie_test_exit},
    {"SMD_MOVIE_MPEG", movie_mpeg_init, movie_mpeg_update, movie_mpeg_exit},
    {"SMD_MOVIE_BOTTOM", submode_error_init, submode_error_update, submode_error_exit},
};

/* .data 0xF0: the entries of the debug menu (the strings of the scripts and of movie_test_draw_menu follow up to
 * 0x140C, then the jump table of movie_test_update). */
/* clang-format off */
static const MovieTestEntry s_test_entries[MOVIE_TEST_ENTRY_NUM + 1] = {
    {2, 0, 3, "\x81" "E\x83v\x83\x8D\x83\x8D\x81[\x83O"}, /* "・プロローグ" */
    {2, 1, 4, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82PA"}, /* "・シナリオ　１A" */
    {2, 2, 5, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82PB"}, /* "・シナリオ　１B" */
    {2, 3, 6, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82QA"}, /* "・シナリオ　２A" */
    {2, 4, 7, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82QB"}, /* "・シナリオ　２B" */
    {2, 5, 8, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82RA"}, /* "・シナリオ　３A" */
    {2, 6, 9, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82RB"}, /* "・シナリオ　３B" */
    {2, 7, 10, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82SA"}, /* "・シナリオ　４A" */
    {2, 8, 11, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82SB"}, /* "・シナリオ　４B" */
    {2, 9, 12, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82TA"}, /* "・シナリオ　５A" */
    {2, 10, 13, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82TB"}, /* "・シナリオ　５B" */
    {2, 11, 14, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82UA"}, /* "・シナリオ　６A" */
    {2, 12, 15, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82UB"}, /* "・シナリオ　６B" */
    {2, 13, 16, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82VA"}, /* "・シナリオ　７A" */
    {2, 14, 17, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82VB"}, /* "・シナリオ　７B" */
    {2, 15, 18, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82WA"}, /* "・シナリオ　８A" */
    {2, 16, 19, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82WB"}, /* "・シナリオ　８B" */
    {2, 17, 20, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82XA"}, /* "・シナリオ　９A" */
    {2, 18, 21, "\x81" "E\x83V\x83i\x83\x8A\x83I\x81@\x82XB"}, /* "・シナリオ　９B" */
    {2, 19, 30, "\x81" "E\x83G\x83\x93\x83" "f\x83" "B\x83\x93\x83O"}, /* "・エンディング" */
    {2, 20, 31, "\x81" "E\x83L\x83\x83\x83v\x83`\x83\x83\x81[\x83" "e\x83X\x83g"}, /* "・キャプチャーテスト" */
    {14, 0, 40, "\x81" "EE)\x83" "f\x83X\x83{\x81[\x83\x93"}, /* "・E)デスボーン" */
    {14, 1, 41, "\x81" "EE)\x83}\x83" "C\x83" "e\x83" "B\x81[\x83K\x83[\x83\x8B"}, /* "・E)マイティーガゼル" */
    {14, 2, 42, "\x81" "EE)\x83W\x83\x87\x83" "f\x83" "B\x81[\x83T\x83}\x81["}, /* "・E)ジョディーサマー" */
    {14, 3, 43, "\x81" "EE)\x83h\x83N\x83^\x81[\x83X\x83`\x83\x85\x83\x8F\x81[\x83g"}, /* "・E)ドクタースチュワート" */
    {14, 4, 44, "\x81" "EE)\x83o\x83o"}, /* "・E)ババ" */
    {14, 5, 45, "\x81" "EE)\x83T\x83\x80\x83\x89\x83" "C\x83S\x83\x8D\x81["}, /* "・E)サムライゴロー" */
    {14, 6, 46, "\x81" "EE)\x83s\x83R"}, /* "・E)ピコ" */
    {14, 7, 47, "\x81" "EE)\x83L\x83\x83\x83v\x83" "e\x83\x93\x83t\x83@\x83\x8B\x83R\x83\x93"}, /* "・E)キャプテンファルコン" */
    {14, 8, 48, "\x81" "EE)\x83I\x83N\x83g\x83}\x83\x93"}, /* "・E)オクトマン" */
    {14, 9, 49, "\x81" "EE)Mr.EAD"}, /* "・E)Mr.EAD" */
    {14, 10, 50, "\x81" "EE)\x83W\x83" "F\x81[\x83\x80\x83X\x83}\x83N\x83\x89\x83" "E\x83h"}, /* "・E)ジェームスマクラウド" */
    {14, 11, 51, "\x81" "EE)\x83r\x83\x8A\x81["}, /* "・E)ビリー" */
    {14, 12, 52, "\x81" "EE)\x83P\x83" "C\x83g\x83" "A\x83\x8C\x83\x93"}, /* "・E)ケイトアレン" */
    {14, 13, 53, "\x81" "EE)\x83]\x81[\x83_"}, /* "・E)ゾーダ" */
    {14, 14, 54, "\x81" "EE)\x83W\x83\x83\x83" "b\x83N\x83\x8C\x83r\x83\x93"}, /* "・E)ジャックレビン" */
    {14, 15, 55, "\x81" "EE)\x83o\x83" "C\x83I\x83\x8C\x83" "b\x83N\x83X"}, /* "・E)バイオレックス" */
    {14, 16, 56, "\x81" "EE)\x83U\x81" "E\x83X\x83J\x83\x8B"}, /* "・E)ザ・スカル" */
    {14, 17, 57, "\x81" "EE)\x83" "A\x83\x93\x83g\x83j\x83I\x83K\x83X\x83^\x81["}, /* "・E)アントニオガスター" */
    {14, 18, 58, "\x81" "EE)\x83r\x81[\x83X\x83g\x83}\x83\x93"}, /* "・E)ビーストマン" */
    {14, 19, 59, "\x81" "EE)\x83\x8C\x83I\x83\x93"}, /* "・E)レオン" */
    {14, 20, 60, "\x81" "EE)\x83X\x81[\x83p\x81[\x83" "A\x83\x8D\x81["}, /* "・E)スーパーアロー" */
    {30, 0, 61, "\x81" "EE)\x83~\x83Z\x83X\x83" "A\x83\x8D\x81["}, /* "・E)ミセスアロー" */
    {30, 1, 62, "\x81" "EE)\x83S\x83}\x81[\x81\x95\x83V\x83I\x81["}, /* "・E)ゴマー＆シオー" */
    {30, 2, 63, "\x81" "EE)\x83V\x83\x8B\x83o\x81[\x83j\x81[\x83\x8B\x83Z\x83\x93"}, /* "・E)シルバーニールセン" */
    {30, 3, 64, "\x81" "EE)\x83}\x83" "C\x83P\x83\x8B\x83`\x83" "F\x81[\x83\x93"}, /* "・E)マイケルチェーン" */
    {30, 4, 65, "\x81" "EE)\x83u\x83\x89\x83" "b\x83h\x83t\x83@\x83\x8B\x83R\x83\x93"}, /* "・E)ブラッドファルコン" */
    {30, 5, 66, "\x81" "EE)\x83W\x83\x87\x83\x93\x83^\x83i\x83J"}, /* "・E)ジョンタナカ" */
    {30, 6, 67, "\x81" "EE)\x83h\x83\x89\x83N"}, /* "・E)ドラク" */
    {30, 7, 68, "\x81" "EE)\x83\x8D\x83W\x83\x83\x81[\x83o\x83X\x83^\x81["}, /* "・E)ロジャーバスター" */
    {30, 8, 69, "\x81" "EE)\x83h\x83N\x83^\x81[\x83N\x83\x89\x83" "b\x83V\x83\x85"}, /* "・E)ドクタークラッシュ" */
    {30, 9, 70, "\x81" "EE)\x83u\x83\x89\x83" "b\x83N\x83V\x83\x83\x83h\x81["}, /* "・E)ブラックシャドー" */
    {30, 10, 71, "\x81" "EE)\x83h\x83\x93\x83W\x81[\x83j\x81["}, /* "・E)ドンジーニー" */
    {30, 11, 72, "\x81" "EE)\x83" "f\x83W\x83{\x81[\x83" "C"}, /* "・E)デジボーイ" */
    {30, 12, 73, "\x81" "EE)\x83_\x83" "C\x83T\x83\x93\x83Q\x83\x93"}, /* "・E)ダイサンゲン" */
    {30, 13, 74, "\x81" "EE)\x83X\x83y\x81[\x83h"}, /* "・E)スペード" */
    {30, 14, 75, "\x81" "EE)\x83_\x83" "C\x83S\x83\x8D\x81["}, /* "・E)ダイゴロー" */
    {30, 15, 76, "\x81" "EE)\x83v\x83\x8A\x83\x93\x83V\x83" "A\x83\x89\x83\x82\x81[\x83h"}, /* "・E)プリンシアラモード" */
    {30, 16, 77, "\x81" "EE)\x83\x8A\x83\x8A\x81[\x83t\x83\x89\x83" "C\x83\x84\x81["}, /* "・E)リリーフライヤー" */
    {30, 17, 78, "\x81" "EE)PJ"}, /* "・E)PJ" */
    {30, 18, 79, "\x81" "EE)QQQ"}, /* "・E)QQQ" */
    {30, 19, 80, "\x81" "EE)\x83t\x83" "F\x83j\x83" "b\x83N\x83X"}, /* "・E)フェニックス" */
    {0, 0, MOVIE_TEST_ID_END, ""},
};
/* clang-format on */

/* ---------------------------------------------------------------------------------------------- */
/* .bss (zero-initialised)                                                                        */
/* ---------------------------------------------------------------------------------------------- */

/* .bss 0x0: the Sofdec player (NULL: none). */
static MWPLY s_ply;
/* .bss 0x4: the music the next music command plays (MOVIE_BGM_ENDING, MOVIE_BGM_IN). */
static s32 s_bgm_id;
/* .bss 0x8: frames before the music command acts (MOVIE_BGM_PLAY_AT_END: twice the frames before the end of the
 * movie). */
static s32 s_bgm_wait;
/* .bss 0xC: frames of the music fade. */
static s32 s_bgm_fade_frames;
/* .bss 0x10: MOVIE_BGM_* waiting to be carried out. */
static s8 s_bgm_cmd;
/* .bss 0x11: the music command waits until a movie plays. */
static s8 s_bgm_wait_playing;
/* .bss 0x12: the frame buffer (s_ybuf / s_cbcr_buf) the next movie frame is converted into. */
static u8 s_frame_buf;
/* .bss 0x13: the lines of the script parsed (movie_play_start); movie_play_end counts it down. */
static s8 s_cmd_count;
/* .bss 0x14: the command that runs (-1 before the first). */
static s8 s_cmd_index;
/* .bss 0x18: frames left of a WAIT, BMP or CAP command. */
static s32 s_cmd_timer;
/* .bss 0x1C: go to the next command (the current one is done). */
static u8 s_cmd_next;
/* .bss 0x20 / 0x24: the DVD error functions the module replaced (put back by movie_epilog). */
static DvdErrFunc s_prev_dvderr_begin;
static DvdErrFunc s_prev_dvderr_end;
/* .bss 0x28 / 0x2C: the event lists of the module ("StaffRollMain" / "StaffRollDisp", the fades). */
static EventList* s_tasks;
static EventList* s_tasks2;
/* .bss 0x30 / 0x34: the event lists of the player ("movie_mpeg_play_main" / "movie_mpeg_play_disp"). */
static EventList* s_mpeg_tasks;
static EventList* s_mpeg_tasks2;
/* .bss 0x38: the Sofdec library (fze.movie_module.rel). */
static RelModule s_movie_module;
/* .bss 0x40: MOVIE_STATE_*. */
static s8 s_state;
/* .bss 0x41: the movie is to be continued (movie_test_update); nothing sets it. */
static s8 s_paused;
/* .bss 0x44: the work memory of the player. */
static void* s_work;
/* .bss 0x48: the deflicker filter (av_set_deflicker; the debug menu toggles it with X). */
static u8 s_deflicker;
/* .bss 0x4A-0x58: the picture: its size, its offset from the centre of the screen and its scale (the height of
 * the picture is placed with s_scale_x but drawn with s_scale_y). */
static s16 s_width;
static s16 s_height;
static s16 s_x;
static s16 s_y;
static f32 s_scale_x;
static f32 s_scale_y;
/* .bss 0x5C: g_main_state.movie_mode (MOVIE_MODE_ENDING). */
static u8 s_mode;
/* .bss 0x5D: language of the captions (MOVIE_LANGUAGE_*). */
static s8 s_language;
/* .bss 0x5E: the captions show furigana. */
static s8 s_ruby;
/* .bss 0x5F: the movie is shown on the "Now Playing a Movie." screen. */
static s8 s_background;
/* .bss 0x60: MAIN_MOVIE_SKIP_* buttons that end the movie. */
static u8 s_skip_buttons;
/* .bss 0x61: the overlay images of category 1 are shown. */
static s8 s_overlay;
/* .bss 0x62: the controller of the skip buttons (outside 0..3: controller 1). */
static s8 s_pad;
/* .bss 0x64: the volume (MOVIE_VOLUME_DEFAULT or SetOutVol(s_volume - MOVIE_VOLUME_OFFSET)). */
static s16 s_volume;
/* .bss 0x66: the captions are shown (Z toggles them). */
static s8 s_captions;
/* .bss 0x67: MOVIE_FADE_*; 0x68: the visibility of the picture (0 black .. 1); 0x6C: its change per frame. */
static s8 s_fade;
static f32 s_fade_level;
static f32 s_fade_speed;
/* .bss 0x70 / 0x74: bytes of a luma / chroma frame buffer. */
static u32 s_ybuf_size;
static u32 s_cbcr_buf_size;
/* .bss 0x78 / 0x80: the frame buffers (MOVIE_FRAME_BUF_NUM each). */
static u8* s_ybuf[MOVIE_FRAME_BUF_NUM];
static u8* s_cbcr_buf[MOVIE_FRAME_BUF_NUM];
/* .bss 0x88 / 0xA8: the textures of the movie frame (luma GX_TF_I8 at the picture size, chroma GX_TF_IA8 at
 * half size). */
static GXTexObj s_y_tex;
static GXTexObj s_cbcr_tex;
/* .bss 0xC8 / 0xCC: a race capture copied from ARAM (not allocated when the profile module comes here). */
static u32 s_capture_size;
static void* s_capture_buf;
/* .bss 0xD0: the frame of the movie being shown. */
static MwsfdFrmObj s_frame;
/* .bss 0x11C: the commands of the script. */
static MovieCmd s_cmds[MOVIE_CMD_BUF_NUM];
/* .bss 0x374: the movie file of each script line ("<line>.sfd"). */
static char s_movie_files[MOVIE_FILE_NUM][0x40];
/* .bss 0xAF4: the caption file of each script line (NULL: none). */
static char* s_caption_texts[MOVIE_FILE_NUM];
/* .bss 0xB6C: the staff roll was started ("STRL"). */
static s32 s_staff_roll_started;
/* .bss 0xB70: the ARAM transfer of a race capture. */
static ARQRequest s_capture_req;
/* .bss 0xB90: the next line of the caption file being shown (NULL: no more). */
static char* s_caption_ptr;

/* ---------------------------------------------------------------------------------------------- */
/* Functions                                                                                      */
/* ---------------------------------------------------------------------------------------------- */

/* Module start: the four event lists, the bitmaps, the first submode (the debug menu for the script "TESTMODE"),
 * the driver hooks, the Sofdec library, the DVD error hooks and the sound. */
/* @orig movie 0x00000000 */
void movie_prolog(void) {
    /* port: the console allocates 0x584 bytes, EVENT_LIST_SIZE(2) with the console layout. */
    s_tasks = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(MOVIE_EVENT_NUM), s_file_name, 244);
    s_tasks2 = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(MOVIE_EVENT_NUM), s_file_name, 245);
    event_init(s_tasks, MOVIE_EVENT_NUM);
    event_init(s_tasks2, MOVIE_EVENT_NUM);
    s_mpeg_tasks = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(MOVIE_EVENT_NUM), s_file_name, 248);
    s_mpeg_tasks2 = alloc_malloc(g_main_heap, (u32)EVENT_LIST_SIZE(MOVIE_EVENT_NUM), s_file_name, 249);
    event_init(s_mpeg_tasks, MOVIE_EVENT_NUM);
    event_init(s_mpeg_tasks2, MOVIE_EVENT_NUM);
    staff_roll_stop();
    if (g_game_prev_mode != MD_STORY) {
        bitmap_load_scene(MOVIE_BITMAP_SCENE);
    }
    g_submode_timer = 0;
    g_submode_cursor = 0;
    g_game_next_submode = (s16)(SMD_MOVIE_TEST + (strcmp(g_movie_script[0], "TESTMODE") != 0));
    g_driver_module_frame = movie_frame;
    g_driver_module_tasks = movie_run_tasks;
    g_driver_scene_start = movie_scene_start;
    rel_load("fze.movie_module.rel", &s_movie_module);
    if (g_game_prev_mode != MD_PROFILE) {
        screen2d_set_fade_alpha(0.0f);
    } else {
        fade_start(1, MOVIE_PROFILE_FADE_FRAMES, s_tasks2);
        g_profile_work.flags |= PROFILE_FLAG_KEEP;
    }
    s_ply = NULL;
    s_prev_dvderr_begin = dvderr_set_begin_func(movie_dvderr_begin);
    s_prev_dvderr_end = dvderr_set_end_func(movie_dvderr_end);
    sound_open();
}

/* Driver hook, every frame: counts g_submode_timer down to 0. */
/* @orig movie 0x00000200 */
void movie_frame(void) {
    if (g_submode_timer > 0) {
        g_submode_timer--;
    }
}

/* Driver hook: runs the four event lists. */
/* @orig movie 0x00000220 */
void movie_run_tasks(void) {
    event_set_list(s_tasks);
    event_run();
    event_set_list(s_mpeg_tasks);
    event_run();
    debug_set_event_flag();
    event_set_list(s_tasks2);
    event_run();
    event_set_list(s_mpeg_tasks2);
    event_run();
}

/* Module end. As on the console, the four event lists are not given back. */
/* @orig movie 0x00000280 */
void movie_epilog(void) {
    screen2d_set_fade_alpha(0.0f);
    debug_clear_frame_flag();
    staff_roll_stop();
    event_set_list(s_tasks);
    event_kill_all();
    event_set_list(s_tasks2);
    event_kill_all();
    event_set_list(s_mpeg_tasks);
    event_kill_all();
    event_set_list(s_mpeg_tasks2);
    event_kill_all();
    sound_close();
    bitmap_free_scene(MOVIE_BITMAP_SCENE);
    dvderr_set_begin_func(s_prev_dvderr_begin);
    dvderr_set_end_func(s_prev_dvderr_end);
    s_prev_dvderr_begin = NULL;
    s_prev_dvderr_end = NULL;
    RelDest(&s_movie_module);
}

/* Driver hook g_driver_scene_start: installs the update and exit of the submode g_game_submode and runs its
 * init. */
/* @orig movie 0x00000320 */
void movie_scene_start(void) {
    const MovieScene* scene = &s_scenes[g_game_submode - SMD_MOVIE_TOP];

    g_driver_scene_update = scene->update;
    g_driver_scene_exit = scene->exit;
    scene->init();
}

/* SMD_MOVIE_MPEG start: takes the parameters of g_main_state, loads the bitmaps they need and starts the
 * script. English captions follow the caption option (progress_get_captions), the other languages always have
 * them. */
/* @orig movie 0x0000037C */
void movie_mpeg_init(void) {
    s_state = MOVIE_STATE_READY;
    s_paused = 0;
    s_work = NULL;
    s_deflicker = 1;
    s_width = g_main_state.movie_width;
    s_height = g_main_state.movie_height;
    s_x = g_main_state.movie_x;
    s_y = g_main_state.movie_y;
    s_scale_x = g_main_state.movie_scale_x;
    s_scale_y = g_main_state.movie_scale_y;
    s_mode = g_main_state.movie_mode;
    s_language = (s8)g_main_state.movie_language;
    s_ruby = (s8)g_main_state.movie_ruby;
    s_background = (s8)g_main_state.movie_background;
    s_skip_buttons = g_main_state.movie_skip_buttons;
    s_overlay = (s8)g_main_state.movie_overlay;
    s_pad = g_main_state.movie_pad;
    s_volume = g_main_state.movie_volume;
    if (s_background != 0) {
        bitmap_load_ctgr(BITMAP_CTGR_SEL);
        bitmap_load_ctgr(BITMAP_CTGR_SEL1P);
        bitmap_load_ctgr(BITMAP_CTGR_PRO);
        game_load_extra_gma(MOVIE_BG_EXTRA_GMA);
    }
    if (s_overlay != 0) {
        bitmap_load_ctgr(BITMAP_CTGR_ADV);
    }
    s_captions = (s_language == MOVIE_LANGUAGE_ENGLISH) ? (s8)progress_get_captions() : 1;
    g_main_state.movie_skip_button = 0;
    if (s_mode == MOVIE_MODE_ENDING) {
        g_submode_timer = 1;
    }
    movie_play_start();
}

/* SMD_MOVIE_MPEG: while the script runs, the skip buttons of the controller s_pad (not during the fade-in) end
 * it - the button is left in g_main_state.movie_skip_button - and Z toggles the captions (also the caption
 * option). When the script ended the player is destroyed (from the profile module after a fade) and the mode goes
 * back to the previous one. */
/* @orig movie 0x000004C8 */
void movie_mpeg_update(void) {
    u32 skip;
    s32 a;
    s32 b;
    s32 start;
    s32 z;
    u16 pressed;

    if (s_state == MOVIE_STATE_PLAYING || s_state == MOVIE_STATE_READY) {
        skip = 0;
        if (s_fade == MOVIE_FADE_IN) {
            z = 0;
            start = 0;
            b = 0;
            a = 0;
        } else {
            if (s_pad >= 0 && s_pad < PAD_MAX_CONTROLLERS) {
                pressed = g_pad_buttons[s_pad].pressed;
            } else {
                pressed = g_pad_buttons[0].pressed;
            }
            a = (pressed & PAD_BUTTON_A) != 0;
            b = (pressed & PAD_BUTTON_B) != 0;
            z = (pressed & PAD_TRIGGER_Z) != 0;
            start = (pressed & PAD_BUTTON_START) != 0;
        }
        if ((s_skip_buttons & MAIN_MOVIE_SKIP_A) && a != 0) {
            skip |= MAIN_MOVIE_SKIP_A;
        } else if ((s_skip_buttons & MAIN_MOVIE_SKIP_B) && b != 0) {
            skip |= MAIN_MOVIE_SKIP_B;
        } else if ((s_skip_buttons & MAIN_MOVIE_SKIP_START) && start != 0) {
            skip |= MAIN_MOVIE_SKIP_START;
        }
        if (z != 0) {
            s_captions = (s_captions == 0);
            progress_toggle_captions();
        }
        if (skip != 0) {
            movie_play_end();
            g_main_state.movie_skip_button = (s32)skip;
        }
    } else if (s_state == MOVIE_STATE_END) {
        if (g_game_prev_mode == MD_PROFILE) {
            s_state = MOVIE_STATE_CLOSING;
            fade_start(0, MOVIE_PROFILE_FADE_FRAMES, s_tasks2);
        } else {
            movie_play_end();
        }
    } else if (s_state == MOVIE_STATE_CLOSING) {
        if (fade_is_active() == 0) {
            movie_play_end();
        }
    } else if (s_state != MOVIE_STATE_READY) { /* always true here */
        g_game_next_mode = g_game_prev_mode;
    }
}

/* SMD_MOVIE_MPEG end: gives back the bitmaps movie_mpeg_init loaded. */
/* @orig movie 0x00000684 */
void movie_mpeg_exit(void) {
    if (s_background != 0) {
        bitmap_unload_ctgr(BITMAP_CTGR_SEL);
        bitmap_unload_ctgr(BITMAP_CTGR_SEL1P);
        bitmap_unload_ctgr(BITMAP_CTGR_PRO);
        game_free_extra_gma(MOVIE_BG_EXTRA_GMA);
    }
    if (s_overlay != 0) {
        bitmap_unload_ctgr(BITMAP_CTGR_ADV);
    }
}

/* SMD_MOVIE_TEST start: the defaults of the debug menu (no player yet, captions in the game's language). */
/* @orig movie 0x000006E8 */
void movie_test_init(void) {
    s_paused = 0;
    s_state = MOVIE_STATE_CLOSED;
    s_work = NULL;
    s_language = (s8)g_language;
    s_ruby = 1;
    s_x = 0;
    s_y = 0;
    s_scale_x = 1.0f;
    s_scale_y = 1.0f;
    s_deflicker = 1;
    s_background = 0;
    s_volume = MOVIE_VOLUME_DEFAULT;
    s_captions = 1;
    g_submode_cursor = 0;
    bitmap_load_ctgr(BITMAP_CTGR_SEL);
    bitmap_load_ctgr(BITMAP_CTGR_SEL1P);
    bitmap_load_ctgr(BITMAP_CTGR_PRO);
    game_load_extra_gma(MOVIE_BG_EXTRA_GMA);
    screen2d_set_fade_alpha(0.0f);
}

/* SMD_MOVIE_TEST: the debug menu. While no movie plays: Z changes the caption language, up / down / left / right
 * (the latter without R) move the cursor; at any time: X toggles the deflicker filter, Y the furigana, L the
 * background, L + up / down change the scale, R + the pad move the picture, A plays the script of the entry
 * (story movies full screen, the ending, the race captures, a pilot ending), B stops it, START (without R) goes
 * back to the title screen. */
/* @orig movie 0x000007A0 */
void movie_test_update(void) {
    s32 step;
    s16 id;

    /* Resume a paused movie player. */
    if (s_state == MOVIE_STATE_PLAYING) {
        if (s_paused != 0) {
            s_paused = 0;
            s_ply->vtbl->Pause(s_ply, 0);
        }
    } else if (s_state == MOVIE_STATE_END) {
        /* End a finished script. */
        movie_play_end();
    } else if (staff_roll_is_running() == 0 && s_state == MOVIE_STATE_CLOSED) {
        /* While no movie and no staff roll run, the menu takes input. */
        step = 0;
        /* Z cycles the caption language. */
        if (g_pad_buttons_all.pressed & PAD_TRIGGER_Z) {
            s_language++;
            s_language = (s_language <= MOVIE_LANGUAGE_JAPANESE) ? s_language : MOVIE_LANGUAGE_NONE;
        }
        movie_test_draw_menu(s_test_entries);
        if ((g_pad_buttons_all.repeat & PAD_BUTTON_UP) || (g_pad_buttons_all.stick_repeat & PAD_STICK_UP)) {
            step = -1;
        } else if ((g_pad_buttons_all.repeat & PAD_BUTTON_DOWN) || (g_pad_buttons_all.stick_repeat & PAD_STICK_DOWN)) {
            step = 1;
        }
        /* Left/right jump by one column (MOVIE_TEST_COLUMN_ROWS) unless R is held. */
        if (!(g_pad_buttons_all.stick & PAD_TRIGGER_R_ANALOG)) {
            if ((g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons_all.stick_repeat & PAD_STICK_RIGHT)) {
                step += MOVIE_TEST_COLUMN_ROWS;
            } else if ((g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) ||
                       (g_pad_buttons_all.stick_repeat & PAD_STICK_LEFT)) {
                step -= MOVIE_TEST_COLUMN_ROWS;
            }
        }
        if (step != 0) {
            g_submode_cursor =
                (u8)((u32)(g_submode_cursor + step + MOVIE_TEST_ENTRY_NUM) % (u32)MOVIE_TEST_ENTRY_NUM);
        }
    }
    /* B stops the staff roll and the movie. */
    if (s_state != MOVIE_STATE_CLOSED && (g_pad_buttons_all.pressed & PAD_BUTTON_B)) {
        staff_roll_stop();
        ADXT_Stop(g_sound_streams->adxt[0]);
        movie_play_end();
    }
    /* X toggles the deflicker filter. */
    if (g_pad_buttons_all.pressed & PAD_BUTTON_X) {
        s_deflicker = 1 - s_deflicker;
        av_set_deflicker(s_deflicker);
    }
    /* Y toggles furigana. */
    if (g_pad_buttons_all.pressed & PAD_BUTTON_Y) {
        s_ruby = 1 - s_ruby;
    }
    /* Pressing L toggles the background. */
    if (g_pad_buttons_all.stick_pressed & PAD_TRIGGER_L_ANALOG) {
        s_background = 1 - s_background;
    }
    /* Holding L: up/down change the picture scale. */
    if (g_pad_buttons_all.stick & PAD_TRIGGER_L_ANALOG) {
        if ((g_pad_buttons_all.repeat & PAD_BUTTON_UP) || (g_pad_buttons_all.stick_repeat & PAD_STICK_UP)) {
            s_scale_x += 0.1f;
            s_scale_y += 0.1f;
        } else if ((g_pad_buttons_all.repeat & PAD_BUTTON_DOWN) || (g_pad_buttons_all.stick_repeat & PAD_STICK_DOWN)) {
            s_scale_x -= 0.1f;
            s_scale_y -= 0.1f;
        }
    }
    /* Holding R: the pad moves the picture by 8 pixels. */
    if (g_pad_buttons_all.stick & PAD_TRIGGER_R_ANALOG) {
        if ((g_pad_buttons_all.repeat & PAD_BUTTON_UP) || (g_pad_buttons_all.stick_repeat & PAD_STICK_UP)) {
            s_y = (s16)(s32)(s_y - 8.0f);
        } else if ((g_pad_buttons_all.repeat & PAD_BUTTON_DOWN) || (g_pad_buttons_all.stick_repeat & PAD_STICK_DOWN)) {
            s_y = (s16)(s32)(s_y + 8.0f);
        }
        if ((g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons_all.stick_repeat & PAD_STICK_RIGHT)) {
            s_x = (s16)(s32)(s_x + 8.0f);
        } else if ((g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) || (g_pad_buttons_all.stick_repeat & PAD_STICK_LEFT)) {
            s_x = (s16)(s32)(s_x - 8.0f);
        }
    }
    /* A: play the selected debug-menu entry. */
    if (g_pad_buttons_all.pressed & PAD_BUTTON_A) {
        if (s_state != MOVIE_STATE_CLOSED) {
            movie_play_end();
        }
        id = s_test_entries[g_submode_cursor].id;
        switch (id) {
            /* Story entries: full-screen story movies. */
            case 3:
                strcpy(g_movie_script[0], "movie/story00");
                goto story;
            case 4:
                strcpy(g_movie_script[0], "movie/story01A");
                goto story;
            case 5:
                strcpy(g_movie_script[0], "movie/story01B");
                goto story;
            case 6:
                strcpy(g_movie_script[0], "movie/story02A");
                goto story;
            case 7:
                strcpy(g_movie_script[0], "movie/story02B");
                goto story;
            case 8:
                strcpy(g_movie_script[0], "movie/story03A");
                goto story;
            case 9:
                strcpy(g_movie_script[0], "movie/story03B");
                goto story;
            case 10:
                strcpy(g_movie_script[0], "movie/story04A");
                goto story;
            case 11:
                strcpy(g_movie_script[0], "movie/story04B");
                goto story;
            case 12:
                strcpy(g_movie_script[0], "movie/story05A");
                goto story;
            case 13:
                strcpy(g_movie_script[0], "movie/story05B");
                goto story;
            case 14:
                strcpy(g_movie_script[0], "movie/story06A");
                goto story;
            case 15:
                strcpy(g_movie_script[0], "movie/story06B");
                goto story;
            case 16:
                strcpy(g_movie_script[0], "movie/story07A");
                goto story;
            case 17:
                strcpy(g_movie_script[0], "movie/story07B");
                goto story;
            case 18:
                strcpy(g_movie_script[0], "movie/story08A");
                goto story;
            case 19:
                strcpy(g_movie_script[0], "movie/story08B");
                goto story;
            case 20:
                strcpy(g_movie_script[0], "movie/story09A");
                goto story;
            case MOVIE_TEST_ID_STORY09B:
                strcpy(g_movie_script[0], "movie/story09B");
            /* Shared story setup: one movie, 640 x 336 at scale 1, default volume, deflicker on. */
            story:
                strcpy(g_movie_script[1], "end");
                s_mode = 0;
                s_volume = MOVIE_VOLUME_DEFAULT;
                s_scale_x = 1.0f;
                s_scale_y = 1.0f;
                s_width = 640;
                s_height = 336;
                s_x = 0;
                s_y = 0;
                s_deflicker = 1;
                break;
            /* The ending: story09B, then the staff roll over the B movies of chapters 1 to 8. */
            case MOVIE_TEST_ID_ENDING:
                strcpy(g_movie_script[0], "MAXON");
                strcpy(g_movie_script[1], "BGMED");
                strcpy(g_movie_script[2], "movie/story09B");
                strcpy(g_movie_script[3], "STRL");
                strcpy(g_movie_script[4], "MAXOFF");
                strcpy(g_movie_script[5], "WAIT_0100");
                strcpy(g_movie_script[6], "CUT0010");
                strcpy(g_movie_script[7], "movie/story01B");
                strcpy(g_movie_script[8], "CUT0140");
                strcpy(g_movie_script[9], "movie/story02B");
                strcpy(g_movie_script[10], "CUT0010");
                strcpy(g_movie_script[11], "movie/story03B");
                strcpy(g_movie_script[12], "CUT0065");
                strcpy(g_movie_script[13], "movie/story04B");
                strcpy(g_movie_script[14], "CUT0070");
                strcpy(g_movie_script[15], "movie/story05B");
                strcpy(g_movie_script[16], "CUT0080");
                strcpy(g_movie_script[17], "movie/story06B");
                strcpy(g_movie_script[18], "CUT1190");
                strcpy(g_movie_script[19], "movie/story07B");
                strcpy(g_movie_script[20], "CUT0000");
                strcpy(g_movie_script[21], "movie/story08B");
                strcpy(g_movie_script[22], "BGMOU_0500_0500");
                strcpy(g_movie_script[23], "WAIT_1200");
                strcpy(g_movie_script[24], "end");
                s_mode = MOVIE_MODE_ENDING;
                g_submode_timer = 1;
                s_width = g_main_state.movie_width = 640;
                s_height = g_main_state.movie_height = 336;
                s_scale_x = g_main_state.movie_scale_x = 0.5f;
                s_scale_y = g_main_state.movie_scale_y = 0.5f;
                s_x = g_main_state.movie_x = 136;
                s_y = g_main_state.movie_y = 0;
                s_language = MOVIE_LANGUAGE_NONE;
                s_ruby = 0;
                s_deflicker = 1;
                s_volume = 0;
                break;
            /* Set up the six race captures as a 320 x 240 picture. */
            case MOVIE_TEST_ID_CAPTURE:
                strcpy(g_movie_script[0], "STRL");
                strcpy(g_movie_script[1], "CAP01_0900");
                strcpy(g_movie_script[2], "CAP02_0900");
                strcpy(g_movie_script[3], "CAP03_0900");
                strcpy(g_movie_script[4], "CAP04_0900");
                strcpy(g_movie_script[5], "CAP05_0900");
                strcpy(g_movie_script[6], "CAP06_0900");
                strcpy(g_movie_script[7], "end");
                s_width = 320;
                s_height = 240;
                s_x = (s_background != 0) ? 0 : 136;
                s_volume = MOVIE_VOLUME_DEFAULT;
                s_scale_x = 1.0f;
                s_scale_y = 1.0f;
                s_mode = 1;
                s_y = 0;
                s_deflicker = 1;
                break;
            /* Set up a pilot ending script for the selected pilot. */
            case 40:
            case 41:
            case 42:
            case 43:
            case 44:
            case 45:
            case 46:
            case 47:
            case 48:
            case 49:
            case 50:
            case 51:
            case 52:
            case 53:
            case 54:
            case 55:
            case 56:
            case 57:
            case 58:
            case 59:
            case 60:
            case 61:
            case 62:
            case 63:
            case 64:
            case 65:
            case 66:
            case 67:
            case 68:
            case 69:
            case 70:
            case 71:
            case 72:
            case 73:
            case 74:
            case 75:
            case 76:
            case 77:
            case 78:
            case 79:
            case 80:
                strcpy(g_movie_script[0], "STRL");
                strcpy(g_movie_script[1], "WAIT_0200");
                sprintf(g_movie_script[2], "BMP%02d_0300", id - MOVIE_TEST_ID_PILOT);
                strcpy(g_movie_script[3], "BGMINM0120_0240");
                sprintf(g_movie_script[4], "movie/ending/%s", g_pilot_codes[id - MOVIE_TEST_ID_PILOT]);
                strcpy(g_movie_script[5], "WAIT_0200");
                strcpy(g_movie_script[6], "CAP01_0900");
                strcpy(g_movie_script[7], "WAIT_0200");
                strcpy(g_movie_script[8], "CAP02_0900");
                strcpy(g_movie_script[9], "WAIT_0200");
                strcpy(g_movie_script[10], "CAP03_0900");
                strcpy(g_movie_script[11], "WAIT_0200");
                strcpy(g_movie_script[12], "CAP04_0900");
                strcpy(g_movie_script[13], "WAIT_0200");
                strcpy(g_movie_script[14], "CAP05_0900");
                strcpy(g_movie_script[15], "WAIT_0200");
                strcpy(g_movie_script[16], "CAP06_0900");
                strcpy(g_movie_script[17], "STRLWAIT");
                strcpy(g_movie_script[18], "BGMOU_0200_0500");
                strcpy(g_movie_script[19], "WAIT_0600");
                strcpy(g_movie_script[20], "end");
                s_width = 320;
                s_height = 240;
                s_x = (s_background != 0) ? 0 : 136;
                s_volume = MOVIE_VOLUME_DEFAULT;
                s_scale_x = 1.0f;
                s_scale_y = 1.0f;
                s_mode = 1;
                s_y = 0;
                s_deflicker = 1;
                break;
            default: /* the script stays as it is */
                break;
        }
        movie_play_start();
    }
    /* START returns to the title screen unless R is held. */
    if ((g_pad_buttons_all.pressed & PAD_BUTTON_START) && !(g_pad_buttons_all.stick & PAD_TRIGGER_R_ANALOG)) {
        g_game_next_mode = MD_TITLE;
    }
}

/* SMD_MOVIE_TEST end: ends the player if one runs and gives back the bitmaps of movie_test_init. */
/* @orig movie 0x000013B0 */
void movie_test_exit(void) {
    if (s_state != MOVIE_STATE_CLOSED) {
        movie_play_end();
    }
    bitmap_unload_ctgr(BITMAP_CTGR_SEL);
    bitmap_unload_ctgr(BITMAP_CTGR_SEL1P);
    bitmap_unload_ctgr(BITMAP_CTGR_PRO);
    game_free_extra_gma(MOVIE_BG_EXTRA_GMA);
}

/* The debug menu: the entries (the cursor entry g_submode_cursor marked) and the settings. */
/* @orig movie 0x00001404 */
void movie_test_draw_menu(const MovieTestEntry* entry) {
    s32 i;
    f32 x;
    f32 y;
    const char* language;

    font_print_reset();
    font_print_set_scale(0.5f, 0.5f);
    font_print_set_color((GXColor){0x80, 0xFF, 0x80, 0xFF});
    for (i = 0; entry->id != MOVIE_TEST_ID_END; entry++, i++) {
        x = (f32)(entry->x * 12 + 50);
        y = (f32)(entry->y * 12 + 50);
        font_print_set_pos(x, y);
        font_printf("%s", entry->name);
        if (i == g_submode_cursor) {
            font_print_set_pos(x - 12.0f - 4.0f, y);
            font_print_set_color((GXColor){0xFF, 0x00, 0x00, 0xFF});
            font_print("\x81\x84"); /* "＞" */
            font_print_set_color((GXColor){0x80, 0xFF, 0x80, 0xFF});
        }
    }
    font_print_set_color((GXColor){0xFF, 0xFF, 0x80, 0xFF});
    font_print_set_pos(80.0f, 360.0f);
    font_print_set_scale(0.6f, 0.6f);
    font_print_set_style(2);
    /* "デフリッカー : %-3s     ( CHANGE:X )\n" */
    font_printf(
        "\x83"
        "f\x83t\x83\x8A\x83"
        "b\x83J\x81[ : %-3s     ( CHANGE:X )\n",
        (s_deflicker != 0) ? "ON" : "OFF");
    /* "スケール   : %3.1f     ( CHANGE:Lトリガー+パッドUD )\n" */
    font_printf(
        "\x83X\x83P\x81[\x83\x8B   : %3.1f     ( CHANGE:L\x83g\x83\x8A\x83K\x81[+\x83p\x83"
        "b\x83hUD )\n",
        s_scale_x);
    /* "ポジション  : %3d,%3d ( CHANGE:Rトリガー+パッド )\n" */
    font_printf(
        "\x83|\x83W\x83V\x83\x87\x83\x93  : %3d,%3d ( CHANGE:R\x83g\x83\x8A\x83K\x81[+\x83p\x83"
        "b\x83h )\n",
        s_x, s_y);
    if (s_language == MOVIE_LANGUAGE_JAPANESE) {
        language = "JAPANESE";
    } else if (s_language == MOVIE_LANGUAGE_ENGLISH) {
        language = "ENGLISH ";
    } else if (s_language == MOVIE_LANGUAGE_GERMAN) {
        language = "GERMAN  ";
    } else if (s_language == MOVIE_LANGUAGE_FRENCH) {
        language = "FRENCH  ";
    } else if (s_language == MOVIE_LANGUAGE_SPANISH) {
        language = "SPANISH ";
    } else if (s_language == MOVIE_LANGUAGE_ITALIAN) {
        language = "ITALIAN ";
    } else {
        language = "";
    }
    font_printf("\x82\xB0\x82\xF1\x82\xB2    : %8s( CHANGE:Z )\n", language); /* "げんご    : %8s( CHANGE:Z )\n" */
    /* "ふりがな   : %-3s     ( CHANGE:Y )\n" */
    font_printf("\x82\xD3\x82\xE8\x82\xAA\x82\xC8   : %-3s     ( CHANGE:Y )\n", (s_ruby != 0) ? "ON" : "OFF");
    /* "背景     : %-3s     ( CHANGE:L )\n" */
    font_printf("\x94w\x8Ci     : %-3s     ( CHANGE:L )\n", (s_background != 0) ? "ON" : "OFF");
}

/* Starts the player for the script of g_movie_script: the frame buffers and textures (and the capture buffer),
 * the Sofdec library and a player, the commands (s_cmds) with the movie files and the caption files of the
 * movies, then the two events of the player. */
/* @orig movie 0x0000169C */
void movie_play_start(void) {
    LoadFile file;
    MwsfdCrePrm cprm;
    MwsfdInitPrm iprm;
    char path[0x20];
    u32 size;
    s16 cut_frames;
    s8 i;
    MovieCmd* cmd;

    cut_frames = 0;
    GXInvalidateTexAll();
    s_fade = MOVIE_FADE_NONE;
    s_fade_level = 1.0f;
    s_fade_speed = 0.0f;
    s_ybuf_size = MOVIE_ALIGN32(GXGetTexBufferSize((u16)s_width, (u16)s_height, GX_TF_I8, GX_FALSE, 0));
    s_cbcr_buf_size =
        MOVIE_ALIGN32(GXGetTexBufferSize((u16)(s_width / 2), (u16)(s_height / 2), GX_TF_IA8, GX_FALSE, 0));
    for (i = 0; i < MOVIE_FRAME_BUF_NUM; i++) {
        s_ybuf[i] = alloc_malloc(g_main_heap, s_ybuf_size, s_file_name, 1074);
        s_cbcr_buf[i] = alloc_malloc(g_main_heap, s_cbcr_buf_size, s_file_name, 1075);
        DCInvalidateRange(s_ybuf[i], s_ybuf_size);
        DCInvalidateRange(s_cbcr_buf[i], s_cbcr_buf_size);
        mem_set_fast(s_ybuf[i], 0, s_ybuf_size);
        mem_set_fast(s_cbcr_buf[i], 0x80, s_cbcr_buf_size); /* chroma 0x80: grey */
    }
    GXInitTexObj(&s_y_tex, s_ybuf[0], (u16)s_width, (u16)s_height, GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObj(&s_cbcr_tex, s_cbcr_buf[0], (u16)(s_width / 2), (u16)(s_height / 2), GX_TF_IA8, GX_CLAMP, GX_CLAMP,
                 GX_FALSE);
    GXInitTexObjLOD(&s_y_tex, GX_NEAR, GX_NEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GXInitTexObjLOD(&s_cbcr_tex, GX_NEAR, GX_NEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
    if (g_game_prev_mode != MD_PROFILE) {
        s_capture_size =
            MOVIE_ALIGN32(GXGetTexBufferSize(MOVIE_CAPTURE_WIDTH, MOVIE_CAPTURE_HEIGHT, GX_TF_I8, GX_FALSE, 0));
        s_capture_buf = alloc_malloc(g_main_heap, s_capture_size, s_file_name, 1089);
        DCInvalidateRange(s_capture_buf, s_capture_size);
    } else {
        s_capture_buf = NULL;
    }

    mem_set_fast(&iprm, 0, sizeof(iprm));
    iprm.vhz = 59.94f;
    iprm.disp_cycle = 1;
    iprm.disp_latency = 1;
    iprm.dec_svr = 0;
    g_mwply_init_sfd_fx(&iprm);
    mem_set_fast(&cprm, 0, sizeof(cprm));
    cprm.compo_mode = 0;
    cprm.ftype = 1;
    cprm.max_bps = 0xC00000;
    cprm.max_width = 640;
    cprm.max_height = 448;
    cprm.nfrm_pool_wk = 3;
    cprm.max_stm = 4;
    cprm.wksize = g_mwply_calc_work_cprm_sfd(&cprm);
    cprm.work = alloc_malloc(g_main_heap, (u32)cprm.wksize, s_file_name, 1113);
    s_ply = g_mwply_create_sofdec(&cprm);
    s_work = cprm.work;
    mem_set_fast(&s_frame, 0, sizeof(s_frame));

    for (s_cmd_count = 0, cmd = s_cmds; strcmp(g_movie_script[s_cmd_count], "end") != 0; s_cmd_count++, cmd++) {
        char suffix[2] = "";

        cmd->kind = MOVIE_CMD_CUT;
        if (strncmp(g_movie_script[s_cmd_count], "CUT", 3) == 0) {
            cut_frames = movie_parse_number(g_movie_script[s_cmd_count], 3, 4);
            cmd->kind = MOVIE_CMD_CUT;
            cmd->arg1 = 0;
            cmd->arg2 = 0;
        } else if (strncmp(g_movie_script[s_cmd_count], "STRLWAIT", 8) == 0) {
            cmd->kind = MOVIE_CMD_STAFF_ROLL_WAIT;
            cmd->arg1 = 0;
            cmd->arg2 = 0;
        } else if (strncmp(g_movie_script[s_cmd_count], "STRL", 4) == 0) {
            cmd->kind = MOVIE_CMD_STAFF_ROLL;
            cmd->arg1 = 0;
            cmd->arg2 = 0;
        } else if (strncmp(g_movie_script[s_cmd_count], "MAX", 3) == 0) {
            if (strncmp(g_movie_script[s_cmd_count], "MAXON", 5) == 0) {
                cmd->kind = MOVIE_CMD_MAX;
                cmd->arg1 = 1;
                cmd->arg2 = 0;
            } else {
                cmd->kind = MOVIE_CMD_MAX;
                cmd->arg1 = 0;
                cmd->arg2 = 0;
            }
        } else if (strncmp(g_movie_script[s_cmd_count], "WAIT_", 5) == 0) {
            cmd->kind = MOVIE_CMD_WAIT;
            cmd->arg1 = 0;
            cmd->arg2 = movie_parse_number(g_movie_script[s_cmd_count], 5, 4);
        } else if (strncmp(g_movie_script[s_cmd_count], "BMP", 3) == 0) {
            cmd->kind = MOVIE_CMD_BMP;
            cmd->arg1 = movie_parse_number(g_movie_script[s_cmd_count], 3, 2);
            cmd->arg2 = movie_parse_number(g_movie_script[s_cmd_count], 6, 4);
        } else if (strncmp(g_movie_script[s_cmd_count], "CAP", 3) == 0) {
            cmd->kind = MOVIE_CMD_CAPTURE;
            cmd->arg1 = (s16)(movie_parse_number(g_movie_script[s_cmd_count], 3, 2) - 1);
            cmd->arg2 = movie_parse_number(g_movie_script[s_cmd_count], 6, 4);
        } else if (strncmp(g_movie_script[s_cmd_count], "BGM", 3) == 0) {
            if (strncmp(g_movie_script[s_cmd_count], "BGMED", 5) == 0) {
                cmd->kind = MOVIE_CMD_BGM_END;
                cmd->arg1 = 0;
                cmd->arg2 = 0;
            } else {
                if (strncmp(g_movie_script[s_cmd_count], "BGMINM", 6) == 0) {
                    cmd->kind = MOVIE_CMD_BGM_IN_MOVIE;
                } else if (strncmp(g_movie_script[s_cmd_count], "BGMIN", 5) == 0) {
                    cmd->kind = MOVIE_CMD_BGM_IN;
                } else if (strncmp(g_movie_script[s_cmd_count], "BGMOU", 5) == 0) {
                    cmd->kind = MOVIE_CMD_BGM_OUT;
                }
                cmd->arg1 = movie_parse_number(g_movie_script[s_cmd_count], 6, 4);
                cmd->arg2 = movie_parse_number(g_movie_script[s_cmd_count], 11, 4);
            }
        } else {
            /* a movie: its file, the CUT frames given before it, its caption file */
            sprintf(s_movie_files[s_cmd_count], "%s.sfd", g_movie_script[s_cmd_count]);
            cmd->kind = MOVIE_CMD_MOVIE;
            cmd->arg1 = 0;
            cmd->arg2 = cut_frames;
            cut_frames = 0;
            if (s_language != MOVIE_LANGUAGE_NONE) {
                switch (s_language) {
                    case MOVIE_LANGUAGE_ENGLISH:
                        suffix[0] = 'e';
                        break;
                    case MOVIE_LANGUAGE_GERMAN:
                        suffix[0] = 'g';
                        break;
                    case MOVIE_LANGUAGE_FRENCH:
                        suffix[0] = 'f';
                        break;
                    case MOVIE_LANGUAGE_ITALIAN:
                        suffix[0] = 'i';
                        break;
                    default: /* Spanish and Japanese: the file without a suffix */
                        suffix[0] = '\0';
                        break;
                }
                sprintf(path, "%s%s.txt", g_movie_script[s_cmd_count], suffix);
                /* As on the console, the caption file is not closed again. */
                if (load_open(path, &file) == FALSE) {
                    s_caption_texts[s_cmd_count] = NULL;
                } else {
                    size = MOVIE_ALIGN32(load_get_length(&file));
                    if (s_caption_texts[s_cmd_count] != NULL) {
                        GAME_PANIC_AT(s_file_name, 1223, "QA");
                    }
                    /* The text ends at the zero padding up to the 32-byte size (none when the length of the
                     * file is a multiple of 32, as on the console). */
                    s_caption_texts[s_cmd_count] = alloc_calloc(g_main_heap, size, s_file_name, 1224);
                    load_read(&file, s_caption_texts[s_cmd_count], (s32)size, 0);
                }
            }
        }
    }
    cmd->kind = MOVIE_CMD_END;
    cmd->arg1 = 0;
    cmd->arg2 = 0;

    if (VIGetNextField() != 0) {
        VIWaitForRetrace();
    }
    event_set_list(s_mpeg_tasks);
    event_add("movie_mpeg_play_main", movie_mpeg_play_main, NULL, 1);
    event_set_list(s_mpeg_tasks2);
    event_add("movie_mpeg_play_disp", movie_mpeg_play_disp, NULL, 1);
    av_set_deflicker(s_deflicker);
    s_fade = MOVIE_FADE_NONE;
    s_fade_level = 1.0f;
    s_fade_speed = 0.0f;
    s_staff_roll_started = 0;
    s_cmd_index = -1;
    s_cmd_next = 1;
    s_state = MOVIE_STATE_READY;
}

/* Event "movie_mpeg_play_main": starts the next command when the current one is done, runs the current one (the
 * captions of the playing movie, its frame into the textures, the countdowns of WAIT / BMP / CAP), carries out
 * the music command, and moves the fade of the picture (the volume of the movie follows it). */
/* @orig movie 0x000020FC */
void movie_mpeg_play_main(void* arg) {
    MovieCaption caption;
    MovieCmd* cmd;
    f32 frame_scale;
    f32 base_y;
    u32 aram;
    s16 start;
    s16 end;
    u16 length;
    u16 longest; /* computed but not used */

    (void)arg;
    longest = 0;
    if (s_cmd_next != 0) {
        if (++s_cmd_index >= MOVIE_CMD_MAX_NUM) {
            s_cmd_index = MOVIE_CMD_MAX_NUM - 1;
            s_cmds[MOVIE_CMD_MAX_NUM - 1].kind = MOVIE_CMD_END;
        }
        cmd = &s_cmds[s_cmd_index];
        switch (cmd->kind) {
            case MOVIE_CMD_CUT:
                break;
            case MOVIE_CMD_STAFF_ROLL_WAIT:
                s_cmd_next = 0;
                break;
            case MOVIE_CMD_STAFF_ROLL:
                if (s_staff_roll_started == 0) {
                    staff_roll_init(0, 0, 0.75f);
                    event_set_list(s_tasks);
                    event_add("StaffRollMain", staff_roll_main, NULL, 2);
                    event_set_list(s_tasks2);
                    event_add("StaffRollDisp", staff_roll_disp, NULL, 2);
                    s_staff_roll_started = 1;
                }
                break;
            case MOVIE_CMD_MAX:
                if (cmd->arg1 != 0) {
                    s_width = 640;
                    s_height = 336;
                    s_x = 0;
                    s_y = 0;
                    s_scale_x = 1.0f;
                    s_scale_y = 1.0f;
                } else {
                    s_width = g_main_state.movie_width;
                    s_height = g_main_state.movie_height;
                    s_x = g_main_state.movie_x;
                    s_y = g_main_state.movie_y;
                    s_scale_x = g_main_state.movie_scale_x;
                    s_scale_y = g_main_state.movie_scale_y;
                }
                break;
            case MOVIE_CMD_WAIT:
                s_cmd_next = 0;
                s_cmd_timer = cmd->arg2;
                break;
            case MOVIE_CMD_MOVIE:
                s_ply->vtbl->StartFname(s_ply, s_movie_files[s_cmd_index]);
                s_fade = MOVIE_FADE_IN;
                s_fade_level = 0.0f;
                s_fade_speed = MOVIE_FADE_STEP;
                s_state = MOVIE_STATE_PLAYING;
                s_cmd_next = 0;
                break;
            case MOVIE_CMD_BMP:
                s_fade = MOVIE_FADE_IN;
                s_fade_level = 0.0f;
                s_fade_speed = MOVIE_FADE_STEP;
                s_cmd_timer = cmd->arg2;
                s_cmd_next = 0;
                break;
            case MOVIE_CMD_CAPTURE:
                aram = MOVIE_CAPTURE_ARAM_BASE + cmd->arg1 * s_capture_size;
                s_fade = MOVIE_FADE_IN;
                s_fade_level = 0.0f;
                s_fade_speed = MOVIE_FADE_STEP;
                s_cmd_timer = cmd->arg2;
                s_cmd_next = 0;
                DCInvalidateRange(s_capture_buf, s_capture_size);
                ARQPostRequest(&s_capture_req, 0, ARQ_TYPE_ARAM_TO_MRAM, ARQ_PRIORITY_HIGH, aram,
                               (uintptr_t)s_capture_buf, s_capture_size, NULL);
                GXInvalidateTexAll();
                break;
            case MOVIE_CMD_BGM_END:
                s_bgm_id = MOVIE_BGM_ENDING;
                s_bgm_wait_playing = 1;
                s_bgm_cmd = MOVIE_BGM_UNPAUSE;
                sound_bgm_play(g_sound_streams->adxt[0], MOVIE_BGM_ENDING);
                ADXT_Pause(g_sound_streams->adxt[0], 1);
                s_bgm_wait = 0;
                break;
            case MOVIE_CMD_BGM_IN_MOVIE:
                s_bgm_id = MOVIE_BGM_IN;
                s_bgm_wait_playing = 1;
                s_bgm_cmd = MOVIE_BGM_PLAY_AT_END;
                s_bgm_wait = cmd->arg1;
                s_bgm_fade_frames = cmd->arg2;
                break;
            case MOVIE_CMD_BGM_IN:
                s_bgm_id = MOVIE_BGM_IN;
                s_bgm_wait_playing = 0;
                s_bgm_cmd = MOVIE_BGM_PLAY;
                s_bgm_wait = cmd->arg1;
                s_bgm_fade_frames = cmd->arg2;
                break;
            case MOVIE_CMD_BGM_OUT:
                s_bgm_wait_playing = 0;
                s_bgm_cmd = MOVIE_BGM_FADE_OUT;
                s_bgm_wait = cmd->arg1;
                s_bgm_fade_frames = cmd->arg2;
                break;
            case MOVIE_CMD_END:
                s_state = MOVIE_STATE_END;
                g_submode_timer = 1;
                break;
        }
    } else {
        cmd = &s_cmds[s_cmd_index];
    }

    switch (cmd->kind) {
        case MOVIE_CMD_WAIT:
            if (s_cmd_timer > 0) {
                s_cmd_timer--;
            } else {
                s_cmd_next = 1;
            }
            break;
        case MOVIE_CMD_BMP:
            if (s_cmd_timer == MOVIE_IMAGE_FADE_OUT_FRAMES) {
                s_fade = MOVIE_FADE_OUT;
                s_fade_level = 1.0f;
                s_fade_speed = MOVIE_FADE_STEP;
            }
            if (s_cmd_timer > 0) {
                s_cmd_timer--;
            } else {
                s_cmd_next = 1;
            }
            break;
        case MOVIE_CMD_CAPTURE:
            if (s_cmd_timer == MOVIE_IMAGE_FADE_OUT_FRAMES) {
                s_fade = MOVIE_FADE_OUT;
                s_fade_level = 1.0f;
                s_fade_speed = MOVIE_FADE_STEP;
            }
            if (s_cmd_timer > 0) {
                s_cmd_timer--;
            } else {
                s_cmd_next = 1;
            }
            break;
        case MOVIE_CMD_MOVIE:
            g_mwply_get_cur_frm(s_ply, &s_frame);
            /* the captions shown at this frame (their times are in 1/30 s) */
            movie_caption_rewind(s_cmd_index);
            frame_scale = 30000.0f / (f32)s_frame.fps;
            while (s_caption_ptr != NULL) {
                movie_caption_parse(&caption);
                start = (s16)(s32)((f32)caption.start * frame_scale);
                end = (s16)(s32)((f32)(caption.start + caption.length) * frame_scale);
                length = (u16)(end - start);
                if (start <= s_frame.frame && s_frame.frame < end) {
                    base_y = (f32)(prog_is_wide_screen() ? 360 : 334);
                    longest = (length > longest) ? length : longest;
                    if (s_captions != 0) {
                        font_print_reset();
                        font_print_set_shadow();
                        font_print_add_flags(FONT_PRINT_FLAG_KERN);
                        if (s_language == MOVIE_LANGUAGE_JAPANESE) {
                            font_print_set_style(4);
                        } else {
                            font_print_set_style(2);
                            font_print_set_scale((f32)caption.size * 0.03125f, (f32)caption.size / 24.0f);
                        }
                        font_print_set_align(1);
                        font_print_set_space_scale(0.5f);
                        font_set_ruby_display(s_ruby);
                        font_set_proportional(1);
                        /* twice, one pixel apart (bold) */
                        font_print_set_pos(320.0f, base_y + (f32)((caption.size + 14) * caption.line));
                        font_printf("%s", caption.text);
                        font_print_set_pos(321.0f, base_y + (f32)((caption.size + 14) * caption.line));
                        font_printf("%s", caption.text);
                        font_set_proportional(0);
                    }
                }
            }
            if (s_frame.bufadr != NULL) {
                /* the new frame into the frame buffer the textures point at */
                GXInvalidateTexAll();
                GXInitTexObjData(&s_y_tex, s_ybuf[s_frame_buf]);
                GXInitTexObjData(&s_cbcr_tex, s_cbcr_buf[s_frame_buf]);
                g_mwply_fx_cnv_frm_y84c44(s_ply, &s_frame, s_ybuf[s_frame_buf], s_cbcr_buf[s_frame_buf]);
                DCFlushRangeNoSync(s_ybuf[s_frame_buf], s_ybuf_size);
                DCFlushRangeNoSync(s_cbcr_buf[s_frame_buf], s_cbcr_buf_size);
                if (++s_frame_buf >= MOVIE_FRAME_BUF_NUM) {
                    s_frame_buf = 0;
                }
                g_mwply_rel_cur_frm(s_ply);
                if (s_frame.frame >= g_mwply_get_total_frm(s_ply) - cmd->arg2 - MOVIE_FADE_OUT_FRAMES &&
                    s_fade == MOVIE_FADE_NONE) {
                    s_fade = MOVIE_FADE_OUT;
                    s_fade_level = 1.0f;
                    s_fade_speed = MOVIE_FADE_STEP;
                }
            }
            break;
        case MOVIE_CMD_STAFF_ROLL_WAIT:
            if (staff_roll_is_finished() != 0) {
                s_cmd_next = 1;
            }
            break;
    }
    (void)longest;

    /* the music command */
    if (s_bgm_cmd != MOVIE_BGM_NONE) {
        if (s_bgm_wait_playing == 0 || s_ply->vtbl->GetStat(s_ply) == MWSFD_PLY_STAT_PLAYING) {
            if (s_bgm_cmd == MOVIE_BGM_PLAY_AT_END) {
                if (s_frame.frame >= g_mwply_get_total_frm(s_ply) - s_bgm_wait / 2) {
                    g_sound_bgm_flags |= SOUND_BGM_FADE_IN_0;
                    sound_fade_start(SOUND_BGM_FADE_IN_0, s_bgm_fade_frames);
                    sound_bgm_play(g_sound_streams->adxt[0], (u8)s_bgm_id);
                    s_bgm_cmd = MOVIE_BGM_NONE;
                }
            } else if (s_bgm_wait > 0) {
                s_bgm_wait--;
            } else if (s_bgm_wait == 0) {
                switch (s_bgm_cmd) {
                    case MOVIE_BGM_PLAY:
                        g_sound_bgm_flags |= SOUND_BGM_FADE_IN_0;
                        sound_fade_start(SOUND_BGM_FADE_IN_0, s_bgm_fade_frames);
                        sound_bgm_play(g_sound_streams->adxt[0], (u8)s_bgm_id);
                        break;
                    case MOVIE_BGM_FADE_OUT:
                        g_sound_bgm_flags |= SOUND_BGM_FADE_OUT_0;
                        sound_fade_start(SOUND_BGM_FADE_OUT_0, s_bgm_fade_frames);
                        break;
                    case MOVIE_BGM_UNPAUSE:
                        ADXT_Pause(g_sound_streams->adxt[0], 0);
                        break;
                }
                s_bgm_cmd = MOVIE_BGM_NONE;
            }
        }
    }

    /* the fade of the picture; the default volume follows it */
    switch (s_fade) {
        case MOVIE_FADE_IN:
            if (s_fade_level + s_fade_speed < 1.0f) {
                /* a movie fades in only while it plays */
                if (cmd->kind != MOVIE_CMD_MOVIE || s_ply->vtbl->GetStat(s_ply) == MWSFD_PLY_STAT_PLAYING) {
                    s_fade_level = s_fade_level + s_fade_speed;
                }
            } else {
                s_fade_level = 1.0f;
                s_fade = MOVIE_FADE_NONE;
            }
            if (s_volume == MOVIE_VOLUME_DEFAULT && s_state == MOVIE_STATE_PLAYING) {
                s_ply->vtbl->SetOutVol(s_ply, 0);
            } else {
                s_ply->vtbl->SetOutVol(s_ply, s_volume - MOVIE_VOLUME_OFFSET);
            }
            break;
        case MOVIE_FADE_OUT:
            if (s_fade_level - s_fade_speed > 0.0f) {
                s_fade_level = s_fade_level - s_fade_speed;
            } else {
                s_fade_level = 0.0f;
                s_fade = MOVIE_FADE_NONE;
                if (s_state == MOVIE_STATE_PLAYING) {
                    movie_stop();
                }
                s_cmd_next = 1;
            }
            if (s_volume == MOVIE_VOLUME_DEFAULT && s_state == MOVIE_STATE_PLAYING) {
                s_ply->vtbl->SetOutVol(s_ply, (s32)(500.0f * s_fade_level) - 499);
            } else {
                s_ply->vtbl->SetOutVol(s_ply, s_volume - MOVIE_VOLUME_OFFSET);
            }
            break;
    }
}

/* The number of `len` decimal digits at str[start]. */
/* @orig movie 0x00002C54 */
s16 movie_parse_number(const char* str, s8 start, s8 len) {
    s16 value;
    s8 i;

    value = 0;
    for (i = 0; i < len; i++) {
        value = (s16)(value * 10 + (u8)str[start + i] - '0');
    }
    return value;
}

/* Event "movie_mpeg_play_disp": the "Now Playing a Movie." screen and the overlay images if enabled, then the
 * picture in the area of s_width x s_height scaled and moved by s_x / s_y from the centre of the screen: the movie
 * frame (luma and chroma textures turned into RGB by four TEV stages), or an image / a race capture on a black
 * box; last the fade over the picture. */
/* @orig movie 0x00002E00 */
void movie_mpeg_play_disp(void* arg) {
    FontSprite sprite;
    const MovieCmd* cmd;
    f32 screen_w;
    f32 screen_h;
    f32 prev_height;
    f32 w;
    f32 box_y;
    f32 x0f;
    f32 y0f;
    f32 x1f;
    f32 y1f;
    s16 x0;
    s16 y0;

    (void)arg;
    cmd = &s_cmds[s_cmd_index];
    if (s_background != 0) {
        sel_disp_frame();
        sel_disp_help(SEL_HELP_RETURN);
        sel_disp_title("Now Playing a Movie. ");
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_PRO, 0x01);
        sprite.x = 167.0f;
        sprite.y = 38.0f;
        sprite.z = 90.0f;
        sprite.flags = MOVIE_SPRITE_ALIGN(SPRITE_ALIGN_CENTER, SPRITE_ALIGN_CENTER);
        sprite_put(&sprite);
        sel_disp_bg(0);
    }
    if (s_overlay != 0) {
        sprite_set_wide_center(16);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_ADV, 0x00);
        sprite.x = 16.0f;
        sprite.y = 464.0f;
        sprite.z = 0.01f;
        sprite.flags = MOVIE_SPRITE_ALIGN(MOVIE_SPRITE_ALIGN_START, SPRITE_ALIGN_END);
        sprite.alpha = s_fade_level;
        sprite_set_sub_image(&sprite, BITMAP_ID(BITMAP_CTGR_ADV, 0x00), 0, 0, 250, 34);
        sprite_put(&sprite);
        sprite_clear_wide();
        sprite_set_wide_center(624);
        sprite = g_font_sprite_default;
        sprite.id = BITMAP_ID(BITMAP_CTGR_ADV, 0x01);
        sprite.x = 616.0f;
        sprite.y = 424.0f;
        sprite.z = 2.0f;
        sprite.flags = MOVIE_SPRITE_ALIGN(SPRITE_ALIGN_END, MOVIE_SPRITE_ALIGN_START);
        sprite.alpha = s_fade_level;
        sprite_put(&sprite);
        sprite.id = BITMAP_ID(BITMAP_CTGR_ADV, 0x03);
        sprite.z = 3.0f;
        sprite.alpha = 0.75f * s_fade_level;
        sprite_put(&sprite);
        sprite_clear_wide();
    }
    if (prog_is_wide_screen()) {
        screen_w = 640.0f;
        screen_h = 360.0f;
    } else {
        screen_w = 640.0f;
        screen_h = 480.0f;
    }
    prev_height = screen2d_set_height(screen_h);
    screen2d_set_projection();

    if (cmd->kind == MOVIE_CMD_MOVIE) {
        if (s_ply->vtbl->GetStat(s_ply) == MWSFD_PLY_STAT_PLAYING) {
            /* Both texture coordinates are the quad's; stage 0 starts from register C0 / A0 plus konstant 0 times
             * the chroma texture, stage 1 adds twice konstant 1 times the luma, stage 2 adds konstant 2 times the
             * chroma again (with its own channel swap), stage 3 combines the previous colour and alpha with
             * konstant 3: the YUV -> RGB matrix of the frame. */
            gxutil_set_num_tex_gens(2);
            gxutil_set_tex_coord_gen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
            gxutil_set_tex_coord_gen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
            gxutil_set_num_tev_stages(4);
            gxutil_set_tev_direct(GX_TEVSTAGE0);
            gxutil_set_tev_direct(GX_TEVSTAGE1);
            gxutil_set_tev_direct(GX_TEVSTAGE2);
            gxutil_set_tev_direct(GX_TEVSTAGE3);

            gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
            gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_C0);
            gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
            gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_KONST, GX_CA_A0);
            gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
            gxutil_set_tev_kcolor_sel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
            gxutil_set_tev_kalpha_sel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
            gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP1);

            gxutil_set_tev_order(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP0, GX_COLOR_NULL);
            gxutil_set_tev_color_in(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_CPREV);
            gxutil_set_tev_color_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_FALSE, GX_TEVPREV);
            gxutil_set_tev_alpha_in(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_TEXA, GX_CA_KONST, GX_CA_APREV);
            gxutil_set_tev_alpha_op(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_FALSE, GX_TEVPREV);
            gxutil_set_tev_kcolor_sel(GX_TEVSTAGE1, GX_TEV_KCSEL_K1);
            gxutil_set_tev_kalpha_sel(GX_TEVSTAGE1, GX_TEV_KASEL_K1_A);
            gxutil_set_tev_swap_mode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);

            gxutil_set_tev_order(GX_TEVSTAGE2, GX_TEXCOORD0, GX_TEXMAP1, GX_COLOR_NULL);
            gxutil_set_tev_color_in(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_TEXC, GX_CC_KONST, GX_CC_CPREV);
            gxutil_set_tev_color_op(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            gxutil_set_tev_alpha_in(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_TEXA, GX_CA_KONST, GX_CA_APREV);
            gxutil_set_tev_alpha_op(GX_TEVSTAGE2, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            gxutil_set_tev_kcolor_sel(GX_TEVSTAGE2, GX_TEV_KCSEL_K2);
            gxutil_set_tev_kalpha_sel(GX_TEVSTAGE2, GX_TEV_KASEL_K2_A);
            gxutil_set_tev_swap_mode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP2);

            gxutil_set_tev_order(GX_TEVSTAGE3, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR_NULL);
            gxutil_set_tev_color_in(GX_TEVSTAGE3, GX_CC_CPREV, GX_CC_APREV, GX_CC_KONST, GX_CC_ZERO);
            gxutil_set_tev_color_op(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            gxutil_set_tev_alpha_in(GX_TEVSTAGE3, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO);
            gxutil_set_tev_alpha_op(GX_TEVSTAGE3, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
            gxutil_set_tev_swap_mode(GX_TEVSTAGE3, GX_TEV_SWAP0, GX_TEV_SWAP0);
            gxutil_set_tev_kcolor_sel(GX_TEVSTAGE3, GX_TEV_KCSEL_K3);

            GXSetTevColorS10(GX_TEVREG0, (GXColorS10){-111, 0, -138, 68});
            gxutil_set_tev_kcolor(GX_KCOLOR0, (GXColor){0x66, 0x00, 0xFF, 0x32});
            gxutil_set_tev_kcolor(GX_KCOLOR1, (GXColor){0x94, 0x00, 0x94, 0x94});
            gxutil_set_tev_kcolor(GX_KCOLOR2, (GXColor){0xCB, 0x00, 0x05, 0xCF});
            gxutil_set_tev_kcolor(GX_KCOLOR3, (GXColor){0x00, 0xFF, 0x00, 0x00});
            gxutil_set_tev_swap_mode_table(GX_TEV_SWAP0, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
            gxutil_set_tev_swap_mode_table(GX_TEV_SWAP1, GX_CH_RED, GX_CH_ALPHA, GX_CH_ALPHA, GX_CH_ALPHA);
            gxutil_set_tev_swap_mode_table(GX_TEV_SWAP2, GX_CH_RED, GX_CH_RED, GX_CH_ALPHA, GX_CH_RED);
            gxutil_set_num_chans(0);
            gxutil_set_num_ind_stages(0);
            gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE);
            gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
            gxutil_load_tex_obj(&s_y_tex, GX_TEXMAP0);
            gxutil_load_tex_obj(&s_cbcr_tex, GX_TEXMAP1);
            gxutil_nop();
            gxutil_set_vtx_desc_direct((1u << GX_VA_POS) | (1u << GX_VA_TEX0));
            gxutil_set_vtx_attr_fmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
            gxutil_set_vtx_attr_fmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_S16, 0);
            gxutil_set_cull_mode(GX_CULL_BACK);

            w = (f32)s_width * s_scale_x;
            x0f = s_x + (screen_w - w) * 0.5f;
            x1f = x0f + w;
            y0f = s_y + (screen_h - (f32)s_height * s_scale_x) * 0.5f;
            y1f = y0f + (f32)s_height * s_scale_y;
            GXBegin(GX_QUADS, GX_VTXFMT0, 4);
            GXPosition3f32(x1f, y0f, 0.0001f);
            GXTexCoord2s16(1, 0);
            GXPosition3f32(x1f, y1f, 0.0001f);
            GXTexCoord2s16(1, 1);
            GXPosition3f32(x0f, y1f, 0.0001f);
            GXTexCoord2s16(0, 1);
            GXPosition3f32(x0f, y0f, 0.0001f);
            GXTexCoord2s16(0, 0);
            gxutil_invalidate_state_cache();
        }
    } else if (cmd->kind >= MOVIE_CMD_BMP && cmd->kind <= MOVIE_CMD_CAPTURE) {
        sprite_push_wide();
        sprite_clear_wide();
        w = (f32)s_width * s_scale_x;
        x0 = (s16)(s32)(s_x + (screen_w - (s16)(s32)w) * 0.5f);
        y0 = (s16)(s32)(s_y + (screen_h - (s16)(s32)((f32)s_height * s_scale_x)) * 0.5f);
        /* the black box */
        sprite = g_font_sprite_default;
        sprite.id = MOVIE_BMP_BOX;
        box_y = (480.0f * y0) / screen_h;
        sprite.scale_x = sprite.scale_x * (w * 0.125f);
        sprite.color = (GXColor){0x00, 0x00, 0x00, 0xFF};
        sprite.scale_y = sprite.scale_y * (((480.0f * ((f32)s_height * s_scale_y)) / screen_h) * 0.125f);
        sprite.x = (f32)x0;
        sprite.z = sprite.z + 0.1f;
        sprite.y = box_y;
        sprite_draw(&sprite);
        if (cmd->kind == MOVIE_CMD_BMP) {
            sprite = g_font_sprite_default;
            sprite.y = box_y;
            sprite.id = BITMAP_ID(BITMAP_CTGR_END, 0x01) + cmd->arg1;
            sprite.x = (f32)x0;
            sprite.scale_x = sprite.scale_x * (((f32)s_width * s_scale_x) / 320.0f);
            sprite.scale_y = sprite.scale_y * (((480.0f * ((f32)s_height * s_scale_y)) / screen_h) / 240.0f);
            sprite_draw(&sprite);
        } else if (cmd->kind == MOVIE_CMD_CAPTURE && cmd->arg1 < game_get_capture_count()) {
            sprite = g_font_sprite_default;
            sprite.y = box_y;
            sprite.color_add.r = 0xA0;
            sprite.color_add.g = 0x80;
            sprite.color_add.b = 0x50;
            sprite.color.r = 0xA0;
            sprite.color.g = 0xA0;
            sprite.color.b = 0xA0;
            sprite.x = (f32)x0;
            sprite.scale_x = sprite.scale_x * (((f32)s_width * s_scale_x) / 320.0f);
            sprite.scale_y = sprite.scale_y * (((480.0f * ((f32)s_height * s_scale_y)) / screen_h) / 224.0f);
            sprite_draw_with_pixels(&sprite, GX_TF_I8, MOVIE_CAPTURE_WIDTH, MOVIE_CAPTURE_HEIGHT, s_capture_buf);
        }
        sprite_pop_wide();
    }

    /* the fade: the black box over the picture, opaque at fade level 0 */
    sprite_push_wide();
    sprite_clear_wide();
    sprite = g_font_sprite_default;
    w = (f32)s_width * s_scale_x;
    y0 = (s16)(s32)(s_y + (screen_h - (s16)(s32)((f32)s_height * s_scale_x)) * 0.5f);
    x0 = (s16)(s32)(s_x + (screen_w - (s16)(s32)w) * 0.5f);
    sprite.z = 0.10001f;
    sprite.scale_x = w * 0.125f;
    sprite.scale_y = ((480.0f * ((f32)s_height * s_scale_y)) / screen_h) * 0.125f;
    sprite.y = (480.0f * y0) / screen_h;
    sprite.x = (f32)x0;
    sprite.flags = MOVIE_SPRITE_ALIGN(MOVIE_SPRITE_ALIGN_START, MOVIE_SPRITE_ALIGN_START);
    sprite.id = MOVIE_BMP_BOX;
    sprite.color = (GXColor){0x00, 0x00, 0x00, 0x00};
    sprite.alpha = 1.0f - s_fade_level;
    sprite_draw(&sprite);
    sprite_pop_wide();
    screen2d_set_height(prev_height);
}

/* Stops the movie that plays. */
/* @orig movie 0x00003BF8 */
void movie_stop(void) {
    s_ply->vtbl->Stop(s_ply);
    s_state = MOVIE_STATE_READY;
    s_paused = 0;
}

/* Ends the player: stops and destroys it, ends the Sofdec library, frees the work memory, the caption files,
 * the frame buffers and the capture buffer, stops the staff roll and kills all events (deflicker on again). */
/* @orig movie 0x00003C44 */
void movie_play_end(void) {
    u8 i;

    if (s_state == MOVIE_STATE_PLAYING) {
        s_ply->vtbl->Stop(s_ply);
        s_state = MOVIE_STATE_READY;
        s_paused = 0;
    }
    s_ply->vtbl->Destroy(s_ply);
    g_mwply_finish_sfd_fx();
    s_ply = NULL;
    alloc_free(g_main_heap, s_work, s_file_name, 1945);
    s_work = NULL;
    s_caption_ptr = NULL;
    /* from the "end" line down (as on the console, a script of 31 lines would reach one entry too far) */
    while (s_cmd_count >= 0) {
        if (s_caption_texts[s_cmd_count] != NULL) {
            alloc_free(g_main_heap, s_caption_texts[s_cmd_count], s_file_name, 1951);
        }
        s_caption_texts[s_cmd_count--] = NULL;
    }
    for (i = 0; i < MOVIE_FRAME_BUF_NUM; i++) {
        if (s_ybuf[i] != NULL) {
            alloc_free(g_main_heap, s_ybuf[i], s_file_name, 1957);
            s_ybuf[i] = NULL;
        }
        if (s_cbcr_buf[i] != NULL) {
            alloc_free(g_main_heap, s_cbcr_buf[i], s_file_name, 1958);
            s_cbcr_buf[i] = NULL;
        }
    }
    if (s_capture_buf != NULL) {
        alloc_free(g_main_heap, s_capture_buf, s_file_name, 1960);
        s_capture_buf = NULL;
    }
    staff_roll_stop();
    event_set_list(s_tasks);
    event_kill_all();
    event_set_list(s_tasks2);
    event_kill_all();
    event_set_list(s_mpeg_tasks);
    event_kill_all();
    event_set_list(s_mpeg_tasks2);
    event_kill_all();
    av_set_deflicker(1);
    s_state = MOVIE_STATE_CLOSED;
}

/* Starts reading the captions of the movie of script line `index` from the top. */
/* @orig movie 0x00003E54 */
void movie_caption_rewind(s8 index) { s_caption_ptr = s_caption_texts[index]; }

/* Reads the next caption ("start,length,size,line,text*" and the rest of the line) into `caption` and moves
 * s_caption_ptr to the next line (NULL after the line with start -1). Returns the characters outside the furigana
 * brackets [ ] (halved for Japanese); the callers do not use it. */
/* @orig movie 0x00003E74 */
s32 movie_caption_parse(MovieCaption* caption) {
    s32 count;
    s32 in_ruby;
    s16 i;

    count = 0;
    in_ruby = 0;
    sscanf(s_caption_ptr, "%d,%d,%d,%d,%255c", &caption->start, &caption->length, &caption->size, &caption->line,
           caption->text);
    if (caption->start == -1) {
        s_caption_ptr = NULL;
    } else {
        i = 0;
        while ((u8)caption->text[i] != '*' && i < 0xFF) {
            /* (a Shift-JIS second byte equal to '[' or ']' counts as a bracket too) */
            if ((u8)caption->text[i] == '[') {
                in_ruby = 1;
            } else if ((u8)caption->text[i] == ']') {
                in_ruby = 0;
            }
            i++;
            if (in_ruby == 0) {
                count++;
            }
        }
        caption->text[i] = '\0';
        s_caption_ptr = strchr(s_caption_ptr, '\n') + 1;
    }
    if ((u8)s_language == MOVIE_LANGUAGE_JAPANESE) {
        count = (u8)count >> 1; /* 2-byte characters */
    }
    return count;
}

/* DVD error screen begins: the function the module replaced, then the movie pauses. */
/* @orig movie 0x00003F94 */
void movie_dvderr_begin(void) {
    if (s_prev_dvderr_begin != NULL) {
        s_prev_dvderr_begin();
    }
    if (s_ply != NULL) {
        s_ply->vtbl->Pause(s_ply, 1);
    }
}

/* DVD error screen ends: the function the module replaced, then the movie continues. */
/* @orig movie 0x00003FF0 */
void movie_dvderr_end(void) {
    if (s_prev_dvderr_begin != NULL) { /* (sic) the original tests the begin function before calling the end one */
        s_prev_dvderr_end();
    }
    if (s_ply != NULL) {
        s_ply->vtbl->Pause(s_ply, 0);
    }
}
