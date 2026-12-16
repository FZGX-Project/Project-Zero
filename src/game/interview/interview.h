/* interview.h - the interview module (fze.interview.rel, source file "interview.c"): after a Grand Prix
 * the F-ZERO TV reporter interviews the champion in the studio (the "winning" background, bg_win.c):
 * a TV opening, the question menu (SMD_INT_INTERVIEW), the champion's answers played from the pilot's
 * dialogue file (captions, voice, camera paths) and the hand-over to the title, the unlock notice or the
 * pilot's ending movie. Started from the title screen it opens a debug menu instead (SMD_INT_MENU).
 * Declares the camera, talk and caption records (InterviewCam*, InterviewTalk*) and interview.c's functions; used by
 * interview.c, the module table (dol/modules.c) and main.rel's rep_memcard.c; how the menu modules are loaded and
 * linked: docs/ARCHITECTURE.md "Menu modules". */
/* Subsystem document: docs/game/menus.md */
#ifndef FZGX_INTERVIEW_INTERVIEW_H
#define FZGX_INTERVIEW_INTERVIEW_H

#define UNIT_interview_interview

#include "game.h"

struct EventList;
struct SelCar;

/* Languages of the text tables (s_language, from g_language): 0 English, 1..4 the European languages
 * (placeholder texts in this release), 5 Japanese. */
#define INTERVIEW_LANG_NUM 6
#define INTERVIEW_LANG_ENGLISH 0
#define INTERVIEW_LANG_JAPANESE 5

/* Pilots (= machines). */
#define INTERVIEW_PILOT_NUM 41
/* Cups (s_cup: Ruby .. AX) and classes (s_class: Novice .. Master) of the question tables. */
#define INTERVIEW_CUP_NUM 5
#define INTERVIEW_CLASS_NUM 4
/* Questions offered at most (a question table row; -1: no question). */
#define INTERVIEW_QUESTION_MAX 4
/* Talks (answers) in a pilot's dialogue file; question ids are 1..INTERVIEW_TALK_NUM. */
#define INTERVIEW_TALK_NUM 16

/* Pilot models of the scene (s_robs): 0 the champion, 1 the reporter, 2..3 the champion's extra models
 * (sel_machine_get_variant). */
#define INTERVIEW_ROB_NUM 8

/* ---- camera paths ------------------------------------------------------------------------------- */

/* One end of a camera key. */
typedef struct InterviewCamPose {
    /* 0x00 */ u32 frame; /* `from` of a key: the talk frame at which the key starts (0: when the previous key
                             has run its frames) */
    /* 0x04 */ Vec eye;
    /* 0x10 */ Vec at;
    /* 0x1C */ f32 fovy;
    /* 0x20 */ s16 roll;
    /* 0x22 */ s16 unused_22; /* 0 in every key; not used by the game */
} InterviewCamPose; /* size = 0x24 */

/* InterviewCamKey.interp: how the camera moves from `from` to `to` (interview_camera_move). */
#define INTERVIEW_CAM_LINEAR 0   /* linearly over the key's frames */
#define INTERVIEW_CAM_HOLD 1     /* not at all */
#define INTERVIEW_CAM_APPROACH 2 /* each frame by `rate` of the remaining distance */
#define INTERVIEW_CAM_EASE 3     /* accelerating in the first half of the frames, decelerating in the second */

/* One key of a camera path (an array of them ends with frames == -1). */
typedef struct InterviewCamKey {
    /* 0x00 */ s32 frames; /* length of the move; -1: the last key (a path whose first key has -1 is empty) */
    /* 0x04 */ f32 rate;   /* INTERVIEW_CAM_APPROACH */
    /* 0x08 */ InterviewCamPose from;
    /* 0x2C */ InterviewCamPose to;
    /* 0x50 */ s16 interp; /* INTERVIEW_CAM_* */
    /* 0x52 */ s16 unused_52; /* 0 in every key; not used by the game */
} InterviewCamKey; /* size = 0x54 */

/* The camera that follows a path (InterviewTalkPlayer.camera). */
typedef struct InterviewCamera {
    /* 0x00 */ f32 fovy;
    /* 0x04 */ u8 unused_04[4]; /* not used by the game */
    /* 0x08 */ Vec view_eye; /* eye and at put through the identity matrix (what the camera state gets) */
    /* 0x14 */ Vec view_at;
    /* 0x20 */ s16 roll;
    /* 0x22 */ s16 frames_left; /* of the current key */
    /* 0x24 */ s16 frames;
    /* 0x26 */ u8 pad_26[2];
    /* 0x28 */ Vec eye;
    /* 0x34 */ Vec at;
    /* 0x40 */ s16 key;   /* current key of the path */
    /* 0x42 */ s16 path;  /* the path (talk index) */
    /* 0x44 */ s16 pilot; /* the pilot whose paths are used */
    /* 0x46 */ u8 pad_46[2];
    /* 0x48 */ Vec start_eye;
    /* 0x54 */ f32 ease_t;     /* INTERVIEW_CAM_EASE: position 0..1 along the key */
    /* 0x58 */ f32 ease_speed; /* INTERVIEW_CAM_EASE: change of ease_t per frame */
} InterviewCamera; /* size = 0x5C */

/* ---- talks -------------------------------------------------------------------------------------- */

/* A motion cue of the champion in a talk (interview_talk_update). */
typedef struct InterviewTalkCue {
    /* 0x00 */ s16 frame;       /* talk frame at which the motion starts; -1: none */
    /* 0x02 */ char motion[18]; /* the motion, cut at '<' (""; the talk's own motion "INT_<nn>") */
    /* 0x14 */ f32 blend;       /* blend frames into the motion */
} InterviewTalkCue; /* size = 0x18 */
#define INTERVIEW_TALK_CUE_NUM 5

/* One talk: a caption script for the TV caption player (main_rel 0x154ED0 plays `text`, a text with
 * the player's control codes "\p" "\t<frame>" "\l" "\s<scale>") with the cues of the scene. The
 * opening talks are module data; a pilot's answers come from its dialogue file "dlg/<pilot>_int*.bin"
 * (one talk per question; `question` is the question's title, cut at '<'). */
typedef struct InterviewTalk {
    /* 0x000 */ s16 number;       /* the question id (1..16) */
    /* 0x002 */ s16 ask_frame;    /* the reporter asks the question (interview_reporter_ask) */
    /* 0x004 */ s16 mike_frame;   /* the reporter holds the microphone out (interview_reporter_hold_mike) */
    /* 0x006 */ s16 answer_frame; /* the champion's answer starts (interview_champion_answer) */
    /* 0x008 */ InterviewTalkCue cues[INTERVIEW_TALK_CUE_NUM];
    /* 0x080 */ f32 wait_blend;      /* blend frames back into "INT_WAIT" after a cue's motion */
    /* 0x084 */ s16 comment_frame;   /* the reporter's comment (the voice `comment`) */
    /* 0x086 */ char comment[16];    /* cut at '<' ("int_50": with a picture) */
    /* 0x096 */ s16 mike_back_frame; /* the reporter takes the microphone back */
    /* 0x098 */ s16 end_frame;       /* the reporter's closing voice `end_voice` */
    /* 0x09A */ char end_voice[18];  /* cut at '<' */
    /* 0x0AC */ f32 unused_0AC;      /* 1.0 in the files and the module's talks; not used by the game (the caption
                                       player only keeps a pointer to the talk) */
    /* 0x0B0 */ f32 unused_0B0;      /* the same */
    /* 0x0B4 */ char question[0x80];
    /* 0x134 */ const char* text;
} InterviewTalk; /* size = 0x138 (console = the size of a talk in the dialogue file) */
#define INTERVIEW_TALK_FILE_SIZE 0x138

/* InterviewTalkPlayer.flags */
#define INTERVIEW_TALK_FLAG_00000001 0x1u /* cleared when a talk starts, kept when it stops; never set nor tested */
#define INTERVIEW_TALK_FLAG_PLAYING 0x2u  /* the talk's captions and voice run */

/* The talk player with its camera (.bss 0x60). */
typedef struct InterviewTalkPlayer {
    /* 0x00 */ s32 frame; /* frames since the talk started (up to 18000) */
    /* 0x04 */ u32 flags; /* INTERVIEW_TALK_FLAG_* */
    /* 0x08 */ s16 pilot; /* the pilot whose dialogue file is loaded */
    /* 0x0A */ u8 pad_0A[2];
    /* 0x0C */ s16 index; /* the talk (question id - 1) */
    /* 0x0E */ u8 pad_0E[2];
    /* 0x10 */ InterviewTalk* talks; /* the dialogue file (INTERVIEW_TALK_NUM talks), allocated */
    /* 0x14 */ InterviewTalk* talk;  /* the talk played */
    /* 0x18 */ InterviewCamera camera;
} InterviewTalkPlayer; /* size = 0x74 (console) */

/* ---- other state -------------------------------------------------------------------------------- */

/* The F-ZERO TV logo in the corner of the screen (.bss 0x170), drawn from the five models of the
 * background (BgWinWork.models). */
typedef struct InterviewTvLogo {
    /* 0x00 */ u8 visible;
    /* 0x01 */ u8 pad_01[3];
    /* 0x04 */ s32 timer;
    /* 0x08 */ Vec pos;
    /* 0x14 */ f32 scale;
    /* 0x18 */ f32 alpha;
    /* 0x1C */ s16 rot_y[2];  /* models 0..1 and 2 */
    /* 0x20 */ s16 rot3_y;    /* model 3 */
    /* 0x22 */ s16 rot3_z;
    /* 0x24 */ s16 rot4_y;    /* model 4 */
    /* 0x26 */ s16 rot4_z;
} InterviewTvLogo; /* size = 0x28 */

/* A point of the prop effect of pilots 8 and 35 (.bss 0x19C). */
typedef struct InterviewDrop {
    /* 0x00 */ Vec pos;
    /* 0x0C */ Vec vel;
} InterviewDrop; /* size = 0x18 */
#define INTERVIEW_DROP_NUM 15

/* The camera debug menu (.bss 0x12C, interview_camera_debug_update / _draw): rows 0 champion, 1 reporter,
 * 2 clear colour, 3 field of view, 4 question voice, 5 answer voice, 6 champion motion, 7 motion and voice
 * wait, 8 music volume, 9 voice volume, 10 reporter motion, 11 talk. */
typedef struct InterviewDebug {
    /* 0x00 */ s32 unk_00;      /* only cleared (interview_setup), never read */
    /* 0x04 */ s32 unk_04;      /* only cleared (interview_setup; each frame of the camera debug menu), never read */
    /* 0x08 */ s32 row;         /* 0..11 */
    /* 0x0C */ s32 clear_color; /* 0..3: the screen clear colour */
    /* 0x10 */ s32 question;    /* 0..15: the reporter's question voice ("int_com_<n>" / "int_<pilot>_<n>") */
    /* 0x14 */ s32 answer;      /* 0..15: the champion's answer voice ("<pilot>_<n>") */
    /* 0x18 */ s32 wait;        /* frames until the answer voice follows the restarted motion (-1: off) */
    /* 0x1C */ s32 wait_frames; /* the wait to use (row 7) */
} InterviewDebug; /* size = 0x20 */

/* One submode of the module (SMD_INT_MENU, SMD_INT_INTERVIEW). */
typedef struct InterviewScene {
    /* 0x00 */ const char* name;
    /* 0x04 */ void (*init)(void);
    /* 0x08 */ void (*update)(void);
    /* 0x0C */ void (*exit)(void);
} InterviewScene; /* size = 0x10 (console) */

/* ---- functions ---------------------------------------------------------------------------------- */

/* Module entry points (called through the module table, see dol/modules.c). */
void interview_prolog(void);
void interview_epilog(void);

/* Driver hooks (g_driver_module_frame, g_driver_module_tasks, g_driver_scene_start). */
void interview_frame(void);
void interview_run_tasks(void);
void interview_scene_start(void);

void interview_start_ending_movie(void);
void interview_leave(void);
void interview_finish(void);

/* SMD_INT_MENU */
void interview_menu_init(void);
void interview_menu_update(void);
void interview_menu_exit(void);

void interview_update(void);
void interview_question_update(void);
void interview_question_draw(void);

/* SMD_INT_INTERVIEW */
void interview_scene_init(void);
void interview_scene_update(void);
void interview_scene_exit(void);

void interview_setup(struct EventList* list_a, struct EventList* list_b);
void interview_calc_task(void* arg);
void interview_disp_task(void* arg);
void interview_cleanup(struct EventList* list_a, struct EventList* list_b);
void interview_tv_logo_init(void);
void interview_tv_logo_update(void);
void interview_tv_logo_disp_task(void* arg);
void interview_rob_create(s16 model, s16 slot, s16 racer);
void interview_robs_create(void);
void interview_robs_place(void);
void interview_robs_free(void);
void interview_prop_place_task(void* arg);
void interview_prop_create(void);
void interview_prop_update(void);
void interview_prop_draw(void);
void interview_prop_free(void);
void interview_effects_init(void);
void interview_effects_update(void);
void interview_effects_free(void);
void interview_machine_load(void);
void interview_machine_update(void);
void interview_machine_draw(void);
void interview_machine_free(void);

/* The camera debug menu. */
void interview_camera_debug_update(void);
void interview_camera_debug_draw(void);

/* Talks: the champion's and the reporter's motions and voices. */
void interview_talk_update(void);
void interview_talk_draw(void);
void interview_talks_free(void);
void interview_pilot_special_update(void);
void interview_board_update(void);
void interview_board_draw(void);
void interview_champion_on_machine_update(void);
void interview_reporter_hold_mike(InterviewTalkPlayer* player);
void interview_reporter_play_after(const char* motion);
void interview_champion_play(const char* motion, u8 then_wait, f32 blend);
void interview_champion_play_after(const char* motion, f32 blend);
void interview_reporter_lower_mike(InterviewTalkPlayer* player);
void interview_reporter_ask(InterviewTalkPlayer* player);
void interview_champion_answer(InterviewTalkPlayer* player);
void interview_reporter_comment(InterviewTalkPlayer* player);
void interview_reporter_end_voice(InterviewTalkPlayer* player);
void interview_talk_start(InterviewTalkPlayer* player);
void interview_talk_stop(InterviewTalkPlayer* player);
void interview_light_calc_task(void* arg);
void interview_light_disp_task(void* arg);
InterviewTalk* interview_talks_load(s16 pilot);

/* The camera paths. */
void interview_camera_start(InterviewTalkPlayer* player);
void interview_camera_update(InterviewTalkPlayer* player);
void interview_camera_start_key(InterviewCamera* camera);
void interview_camera_move(InterviewCamera* camera);
void interview_camera_init(void);

/* 2D overlays. */
void interview_overlay_draw(void);
void interview_end_logo_draw(f32 alpha);
void interview_caption_window_draw(f32 x, f32 y, f32 width, f32 height);
void interview_outro_sprite_draw(f32 alpha);
void interview_diamond_cup_notice_draw(f32 alpha);
void interview_master_class_notice_draw(f32 alpha);
void interview_comment_sprite_draw(s16 x);
void interview_tv_overlay_draw(void);
void interview_date_draw(s16 x, s16 y);
void interview_reporter_caption_draw(void);
void interview_ticker_draw(const char* text);

#endif
