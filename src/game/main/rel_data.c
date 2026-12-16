/* rel_data.c - the zero-initialised globals of main.rel's .bss that no function file of main.rel defines: the strafe
 * ramp of the machines (g_car_strafe_ramp), the menu modules' menu cursor (g_submode_cursor), the movie script lines
 * (g_movie_script), the eight function pointers of the Sofdec movie player (g_mwply_*), the race mode and the story
 * links (g_race_mode, g_story_links) and four flags and counters of the selection screens (g_sel_half_size_views, the
 * arrow flash frames, g_sel_map_full). The console clears a module's .bss when it links
 * it (OSLink), so every one starts at zero, as here. Data only: no function lives here. They belong to main.rel
 * (src/game/main), never to a menu module's folder: a menu module's statics start again at every load
 * (docs/ARCHITECTURE.md "Menu modules"), these keep their values. They are kept together in this order on purpose:
 * another order would change which global follows which in memory. Declared, with what each one means, in
 * main/_prolog.h, main/burner.h, main/sel_static_disp.h and main/sound.h. */
/* Subsystem document: docs/game/program.md */
#include "game.h"
#include "main/_prolog.h"
#include "main/burner.h"
#include "main/sel_static_disp.h"
#include "main/sound.h"

u8 g_car_strafe_ramp[CAR_STRAFE_RAMP_NUM];
u8 g_submode_cursor;
char g_movie_script[MAIN_MOVIE_SCRIPT_LINES][MAIN_MOVIE_SCRIPT_LINE_SIZE];
MwsfdCnvFrmY84C44Func g_mwply_fx_cnv_frm_y84c44;  /* .bss 0xE4 */
MwsfdGetTotalFrmFunc g_mwply_get_total_frm;        /* .bss 0x170 */
MwsfdRelCurFrmFunc g_mwply_rel_cur_frm;            /* .bss 0x180 */
MwsfdGetCurFrmFunc g_mwply_get_cur_frm;            /* .bss 0x184 */
MwsfdCreateSofdecFunc g_mwply_create_sofdec;       /* .bss 0x188 */
MwsfdCalcWorkCprmSfdFunc g_mwply_calc_work_cprm_sfd; /* .bss 0x18C */
MwsfdFinishSfdFxFunc g_mwply_finish_sfd_fx;        /* .bss 0x190 */
MwsfdInitSfdFxFunc g_mwply_init_sfd_fx;            /* .bss 0x194 */
RaceMode g_race_mode;
StoryLinks g_story_links;
u8 g_sel_half_size_views;
u32 g_sel_arrow_left_flash_frame;
u32 g_sel_arrow_right_flash_frame;
s16 g_sel_map_full;
