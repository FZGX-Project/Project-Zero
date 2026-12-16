/* title.h - the declarations of title.c, the title module (fze.title.rel: start-up logos, progressive-scan prompt,
 * memory card check at boot, title screen, attract demo race and the attract-mode information screens; see title.c).
 * Declares the scene record (TitleScene), the module's prolog and epilog (title_prolog, title_epilog: the module table
 * in dol/modules.c), the hooks it installs in main.rel's driver (title_frame, title_run_tasks, title_scene_start), the
 * attract demo race's set-up and hooks (title_demo_setup, title_demo_frame, ...), the scene functions of s_scenes, the
 * module's globals and title_sjis_to_ascii (a full-width character's ASCII one). Used by title.c, operation.c and the
 * module table (dol/modules.c); how the menu modules are loaded and linked: docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_TITLE_TITLE_H
#define FZGX_TITLE_TITLE_H

#define UNIT_title_title

#include "game.h"

/* Languages of the per-language string tables (g_language: 0 English, 1 German, 2 French, 3 Spanish,
 * 4 Italian, 5 Japanese). */
#define TITLE_LANG_NUM 6
#define TITLE_LANG_JAPANESE 5

/* One submode of the title module (SMD_TITLE_PROG .. SMD_TITLE_MOVIE, main/_prolog.h): name (unused
 * by the code) and its functions. */
typedef struct TitleScene {
    /* 0x00 */ const char* name;
    /* 0x04 */ void (*init)(void);
    /* 0x08 */ void (*update)(void);
    /* 0x0C */ void (*exit)(void);
} TitleScene; /* size = 0x10 */

/* Module entry points (called through the module table, see dol/modules.c). */
void title_prolog(void);
void title_epilog(void);

/* Hooks the module installs in main.rel's driver (g_driver_module_frame, g_driver_module_tasks,
 * g_driver_scene_start). */
void title_frame(void);
void title_run_tasks(void);
void title_scene_start(void);

struct FontSprite;
struct FontVertex;
struct GameSettings;

/* The flame effect of the title logo (vertex function of its sprite). */
void title_logo_vertices(struct FontSprite* sprite, struct FontVertex* vertices);

/* The attract demo race: its set-up (game_sub_start) and the hooks it installs. */
void title_demo_setup(struct GameSettings* settings);
s32 title_demo_frame(struct GameSettings* settings);
s32 title_demo_check_end(struct GameSettings* settings);
s32 title_demo_on_pause(struct GameSettings* settings);
s32 title_demo_on_start(struct GameSettings* settings);

/* Variables of the module only ever written by it (kept as in the original). */
extern f32 g_title_logo_back_alpha; /* opacity behind the title logo */
extern u8 g_title_unk_230;
extern u8 g_title_unk_23C;

/* Scene functions (s_scenes). */
void title_prog_init(void);
void title_prog_update(void);
void title_prog_exit(void);
void title_memcard_init(void);
void title_memcard_update(void);
void title_memcard_exit(void);
void title_title_init(void);
void title_title_update(void);
void title_title_exit(void);
void title_demo_init(void);
void title_demo_update(void);
void title_demo_exit(void);
void title_menu_init(void);
void title_menu_update(void);
void title_menu_exit(void);
void title_logo_init(void);
void title_logo_update(void);
void title_logo_exit(void);
void title_warning_init(void);
void title_warning_update(void);
void title_warning_exit(void);
void title_operation_init(void);
void title_operation_update(void);
void title_operation_exit(void);
void title_rating_init(void);
void title_rating_update(void);
void title_rating_exit(void);
void title_card_init(void);
void title_card_update(void);
void title_card_exit(void);
void title_ranking_init(void);
void title_ranking_update(void);
void title_ranking_exit(void);
void title_movie_init(void);
void title_movie_update(void);
void title_movie_exit(void);

/* Half-width ASCII character for a full-width Shift-JIS character of the name entry (NULL when there
 * is none). */
const char* title_sjis_to_ascii(const char* sjis);

#endif
