/* car.h - the machines of a race (main/car.c, main.rel): the machine (Car, CAR_FLAG*), where it is on the course
 * (CarCourse), its computer driver (CarCpu), its display model parameters (CarModelParams; SelMachineModel is in
 * main/archive.h), the racer views (CarView), the race information the winning and interview modules read
 * (CarRaceInfo), the replay's racer entries (CarRacerEntry), and car.c's functions. Used by most of main.rel and the
 * menu modules. */
/* Subsystem document: docs/game/machines.md */
#ifndef FZGX_MAIN_CAR_H
#define FZGX_MAIN_CAR_H

#define UNIT_main_rel_car

#include "game.h"
#include "dol/avload.h"           /* Gma, Tpl */
#include "main/_prolog.h"         /* EventList */
#include "main/sel_static_disp.h" /* SelPartsSpec, SelCustomView */
#include "main/stcoli_types.h"     /* ColiTrackQuery, ColiTrackInfo, ColiCurveCache */

struct SelMachineModel; /* main/archive.h */
struct SelMachineDisp;  /* main/archive.h */
struct CustomMachine;   /* main/archive.h */

/* A view rendered into a texture: set up by car_view_init (with its width and height), its texture
 * buffer allocated by car_view_alloc_tex and freed by car_view_free_tex; car_view_render draws it
 * (car_view_render_sprite also hands the texture to a sprite). */
typedef struct CarView {
    /* 0x00 */ f32 vp_left; /* the viewport (GXSetViewport) while the view is drawn: 0, 0, width, height, 0, 1 */
    /* 0x04 */ f32 vp_top;
    /* 0x08 */ f32 vp_width;
    /* 0x0C */ f32 vp_height;
    /* 0x10 */ f32 vp_near;
    /* 0x14 */ f32 vp_far;
    /* 0x18 */ f32 sc_left; /* the scissor box (converted to integers): 0, 0, width, height */
    /* 0x1C */ f32 sc_top;
    /* 0x20 */ f32 sc_width;
    /* 0x24 */ f32 sc_height;
    /* 0x28 */ u16 copy_left; /* the frame buffer area copied into the texture: 0, 0, width, height */
    /* 0x2A */ u16 copy_top;
    /* 0x2C */ u16 copy_width;
    /* 0x2E */ u16 copy_height;
    /* 0x30 */ u16 tex_width; /* the texture the view is rendered into (the sel module draws it as a
                                 sprite through main_rel 0x4FC50); half the copied size with copy_mipmap */
    /* 0x32 */ u16 tex_height;
    /* 0x34 */ u32 tex_format;  /* GXTexFmt: GX_TF_RGB5A3 with g_sel_half_size_views, else GX_TF_RGBA8 */
    /* 0x38 */ u8 copy_clear;   /* GXCopyTex clear: 1 */
    /* 0x39 */ u8 copy_mipmap;  /* GX_TRUE (box-filtered half size) with g_sel_half_size_views */
    /* 0x3A */ u8 z_compare;    /* gxutil_set_z_mode while the view is drawn: 1, GX_ALWAYS, 0 */
    /* 0x3B */ u8 pad_3B;
    /* 0x3C */ u32 z_func;      /* GXCompare */
    /* 0x40 */ u8 z_update;
    /* 0x41 */ u8 pad_41[3];
    /* 0x44 */ f32 fovy; /* projection of the view (passed to C_MTXPerspective); 55 by default, the
                            profile module sets fovy 30 */
    /* 0x48 */ f32 aspect; /* default: 0.93333334 * width / height */
    /* 0x4C */ f32 near_z; /* default 0.1 */
    /* 0x50 */ f32 far_z;  /* default 90000 */
    /* 0x54 */ s16 draw_sprites; /* non-zero: the sprites queued by the draw function are drawn into the view as
                                    well (sprite_order_draw); default 1 */
    /* 0x56 */ u8 pad_56[2];
    /* 0x58 */ s32 clear_far;    /* non-zero: the view is first filled with clear_color at the far plane
                                    (screen_fill_far); default 1 */
    /* 0x5C */ GXColor clear_color; /* default 0, 0, 0, 0 */
    /* 0x60 */ void* tex; /* the texture buffer (car_view_alloc_tex) */
} CarView;                /* size = 0x64 (console) */

/* What car_view_render draws into a view (called with the argument passed along; its result is
 * returned). */
typedef s32 (*CarViewDrawFunc)(void* arg);

/* Machine ids with something special in car.c's loaders. */
#define CAR_MACHINE_EMBLEM_2 4    /* (fsting) two emblem sets (car_emblem_load) */
#define CAR_MACHINE_EMBLEM_3 0x28 /* (rainp) three emblem sets, like the custom machines (ids >= 41) */
#define CAR_MACHINE_GTAXI 0x26    /* Groovy Taxi: car_model_draw_body scrolls its texture-matrix layers */
#define CAR_MACHINE_RAINP 0x28    /* Rainbow Phoenix: car_model_pose_parts_rest orders its part matrices per slot */
/* Languages of car_get_display_name (0..4: the European ones, all English in this version). */
#define CAR_LANGUAGE_NUM 6
#define CAR_LANGUAGE_JAPANESE 5
/* Machine ids from CAR_CUSTOM_MACHINE_BASE on are the custom machines of game.c (main_rel 0x36AD0) in a
 * race: id - CAR_CUSTOM_MACHINE_BASE is the index of the custom machine (car_get_custom_machine). */
#define CAR_CUSTOM_MACHINE_BASE 50

/* CarModelParams.flags */
#define CAR_MODEL_PARAMS_FLAG_PLAYER                                                                       \
    0xF0000000u                                  /* a player's machine (copied into SelMachineModel.flags; \
                                                    sorted after the computer machines) */
#define CAR_MODEL_PARAMS_FLAG_PARTS 0x04000000u  /* a custom machine made of parts (`parts`) */
#define CAR_MODEL_PARAMS_FLAG_COMMON 0x00100000u /* load the generic "cmn_a/b/c" files of the machine */

/* Model slot masks (CarModelParams.gma_mask) of car_get_gma_mask. */
#define CAR_GMA_MASK_PLAYER 0xD /* gmas 0, 2, 3 */
#define CAR_GMA_MASK_CPU 0xE    /* gmas 1, 2, 3 */
#define CAR_GMA_MASK_ALL 0xF    /* gmas 0..3 */

/* Parameters of a machine model load (main_rel 0x80058 fills the defaults, 0x80270 loads). */
typedef struct CarModelParams {
    /* 0x00 */ union { /* one member: the union keeps its accesses' aliasing (and so the code) as they were */
        s16 player; /* the models are sorted by it (SelMachineModel.player); the sel module stores the
                       index of the machine in the loaded list */
    };
    /* 0x02 */ s16 machine;
    /* 0x04 */ union { /* one member: the union keeps its accesses' aliasing (and so the code) as they were */
        u32 gma_mask; /* bit n: load model slot n ("<name>.gma", "_02".."_04.gma", n = 4: "_crash.gma");
                         default 0xF */
    };
    /* 0x08 */ union { /* one member: the union keeps its accesses' aliasing (and so the code) as they were */
        u8 color_mask; /* bit n: load colour n ("<name>.tpl", "_cv1".."_cv3.tpl", n >= 4: "_sv<n-4>.tpl");
                          default 1 */
    };
    /* 0x09 */ u8 pad_09[3];
    /* 0x0C */ u32 flags;          /* CAR_MODEL_PARAMS_FLAG_* */
    /* 0x10 */ SelPartsSpec parts; /* CAR_MODEL_PARAMS_FLAG_PARTS: the parts (sel_static_disp 0x14D728) */
    /* 0x1C */ u8 unused_1C[4];    /* not used by the game */
} CarModelParams; /* size = 0x20 */

/* g_car_common_tpl (first word of a 0xC object whose other words are car.c's
 * load statistics): the common machine texture "carcmntex.tpl", loaded once (by sel_static.c among
 * others) and bound to every machine model (car_gma_bind_common_tex). */
extern struct Tpl* g_car_common_tpl;

/* An emblem model of a machine: "<name>_emb.gma" with its textures "<name>_emb.tpl" (slot 0) or
 * "<name>_0<n+1>emb.*" (slot n) - car_emblem_load_models; sel_static_disp 0x1502BC loads those of a
 * part the same way. */
typedef struct CarEmblemModel {
    /* 0x0 */ Gma* gma;
    /* 0x4 */ Tpl* tpl;
} CarEmblemModel; /* size = 0x8 (console) */

#define CAR_EMBLEM_MODEL_NUM 3

/* The emblem models of a machine (or of one part of a custom machine) per model slot (the mask
 * bit 1 << SelMachineModel.model_slot). car_emblem_load allocates 1..3 of them (SelMachineModel.emblem_set). */
typedef struct CarEmblemSet {
    /* 0x00 */ CarEmblemModel models[CAR_EMBLEM_MODEL_NUM];
    /* 0x18 */ u8 unused_18[0x18]; /* not used by the game */
} CarEmblemSet;                 /* size = 0x30 (console) */

/* CarShadow.flags / CarShadow.tex_view: the two ways shadowmap.c renders a machine's shadow texture. */
#define CAR_SHADOW_VIEW_TOP 0x1u    /* the machine's model seen from straight above in its own frame (always the
                                       same picture: car_shadow_prerender renders it only once) */
#define CAR_SHADOW_VIEW_ALONG                                                            \
    0x2u /* the model with its current rotation seen along Car.ground_up (rendered every \
            frame); car_shadow_calc clears this bit every frame and never sets it */
/* CarShadow.flags: the shadow is drawn this frame (on screen, above the ground; car_shadow_calc). */
#define CAR_SHADOW_VISIBLE 0x4u

/* The car shadow record of a machine (shadowmap.c: car_shadows_init initialises the array, car_shadow_bind
 * binds a record to its machine, car_shadow_calc / car_shadow_prerender are its events, car_shadow_draw
 * queues the shadow quad). car.c allocates one per racer. */
typedef struct CarShadow {
    /* 0x00 */ u32 flags;       /* CAR_SHADOW_VIEW_* the shadow wants this frame, CAR_SHADOW_VISIBLE */
    /* 0x04 */ u32 tex_view;    /* CAR_SHADOW_VIEW_*: the view tex_buf holds (0: none rendered yet) */
    /* 0x08 */ f32 alpha;       /* 0..1: 0.05 x the height above the ground (Car.ground_proximity) */
    /* 0x0C */ Mtx mtx;         /* shadow quad (+-3 units) -> world: the machine flattened onto the ground plane
                                   at Car.ground_point */
    /* 0x3C */ GXTexObj* tex_obj; /* the texture of tex_buf */
    /* 0x40 */ void* tex_buf;   /* 64 x 64 GX_TF_I4: the copy of the machine's silhouette */
    /* 0x44 */ struct SelMachineModel* model;
    /* 0x48 */ struct Car* car;
} CarShadow; /* size = 0x4C (console) */

/* Number of entries of g_pilot_file_names: the 41 machines' pilots and the 4 extra models
 * (sel_machine_get_variant, ids 0x29..0x2C). */
#define CAR_PILOT_FILE_NAME_NUM 45

/* g_pilot_file_names: lower-case names of the pilots per model id ("gazelle",
 * "jody", ..., "gen", "interviewer"), used in the names of their files (e.g. sel_static.c
 * sel_rob_arc_path: "/chara/arc/<name>_sel.arc.lz"). Data of rob.c (main_rel 0x20D1C, addressed relative to
 * rob.c's data base lbl_1_data_209C0; the rob unit defines it - see g_pilot_parts). */
extern char* g_pilot_file_names[CAR_PILOT_FILE_NAME_NUM];

/* One model of a pilot's (or machine's) GMA file that driver.c draws (main_rel 0xA8270); rob.c's pilot
 * models (SelCar.parts, the same tables: SelCarPart is this type) draw their parts the same way. */
typedef struct CarPilotPart {
    /* 0x00 */ u16 unused_00; /* 0 in the data; not used by the game */
    /* 0x02 */ u16 bone;   /* 0, 5, 10 or 15 in the data: rob.c (main_rel 0x92554) puts a part that is not a prop
                              at the matrix of this bone of the body motion (0: the model's own place) */
    union {
        /* 0x04 */ const char* model_name; /* model of the pilot's GMA file ("c_hara") */
        /* 0x04 */ const char* name;       /* (the name archive.h's SelCarPart used for the same field) */
    };
    /* 0x08 */ const s8* matrix_bones; /* per matrix of the model (GmaModel.mtx_count of them): the bone
                                          (driver.c's bone id table) whose matrix it uses; NULL: the
                                          model's own matrices */
    /* 0x0C */ f32 rot_x;              /* rotation of the part in degrees (rob.c 0x92554, applied z, y, x) */
    /* 0x10 */ f32 rot_y;
    /* 0x14 */ f32 rot_z;
    /* 0x18 */ Vec pos; /* translation of the part (rob.c 0x92554, applied before the rotation) */
} CarPilotPart; /* size = 0x24 (console) */

/* g_pilot_parts: the models of each pilot (per model id, g_pilot_part_num[id]
 * entries); read by driver.c (main_rel 0xA7E60) and main_rel 0x8E7D0.
 *
 * Defined in rob.c, with the whole block below. It belongs to
 * the data of the source file rob.c (the string "rob.c" is at 0x27C00), which its functions address
 * relative to lbl_1_data_209C0. The functions main_rel 0x8E4A4-0x9594F use that same base (0x8E7D0 reads every
 * table below, 0x95950 / 0x956EC the flags) and are unit rob (tools/decomp/unit_overrides.csv: car.c ends at
 * 0x8E480). unitdb lists the block under unit driver, because driver.c is the only direct user. rob.c defines
 * the whole block with its initial values (main_rel .data):
 *   0x2135C-0x22A1B  s8 arrays (CarPilotPart.matrix_bones)
 *   0x22A1C-0x24EF7  model names ("BODY", "FACE", "HANDL", "HANDR", "KATAATE", ..., "c_hara") and the
 *                    CarPilotPart arrays of table B
 *   0x24EF8-0x26673  CarPilotPart arrays of tables C (0x24EF8), D (0x259CC) and the pilots (0x26020)
 *   0x26674  u32[45] flags per model id (0x95950 tests 0x40000000 and 0x20000000)
 *   0x26728 / 0x267DC  table B: CarPilotPart* [45] / s32 [45] counts (3..21 parts: "BODY", ...)
 *   0x26890 / 0x26944  table C: CarPilotPart* [45] / s32 [45] counts (1..17, "c_hara" and others)
 *   0x269F8 / 0x26AAC  table D: CarPilotPart* [45] / s32 [45] counts (1 "c_hara" each)
 *   0x26B60 / 0x26C14  g_pilot_parts / g_pilot_part_num
 *   0x26CC8  17 x {u32 0x18000000, u32 i << 16} (dtk merges it into g_pilot_part_num; read by 0x95950) */
extern CarPilotPart* g_pilot_parts[CAR_PILOT_FILE_NAME_NUM];
/* g_pilot_part_num (first 0xB4 bytes of the dtk object): number of entries of
 * g_pilot_parts[id] (1 for every pilot). Defined in rob.c: see g_pilot_parts. */
extern s32 g_pilot_part_num[CAR_PILOT_FILE_NAME_NUM];

/* Driving state of a computer driven machine (Car.cpu; 0x88 bytes allocated by car.c main_rel
 * 0x83070). enemy_ctrl.c (enemy_control_main, the "EnemyControlMain" event) and the scripted drivers
 * (cpu_script_drive, archive.c) fill the controls; enemy_car_apply_input copies them into the machine
 * (Car.input_steer, input_pitch, input_accel, input_brake, input_strafe). The two use some fields
 * differently (the unions below). */
typedef struct CarCpu {
    /* 0x00 */ u32 flags; /* CAR_CPU_FLAG_*; bit 0x2: cpu_script_steer smooths `heading` */
    union {
        /* 0x04 */ f32 heading; /* scripted drivers: angle of the machine to the course in 1/2048 turns (+-16) */
        /* 0x04 */ f32 steer_input; /* the steering (Car.input_steer); enemy_ctrl.c: +-level param ENEMY_PARAM_STEER */
    };
    /* 0x08 */ f32 pitch; /* the pitch input (Car.input_pitch, -1..1); enemy_ctrl.c only sets it while
                             the machine is airborne (CAR_FLAG_AIRBORNE) */
    /* 0x0C */ f32 accel; /* 0..1.3 */
    /* 0x10 */ f32 brake; /* 0..1 */
    union {
        /* 0x14 */ f32 steer;  /* scripted drivers: -1..1: 10 * (target - lateral position) */
        /* 0x14 */ f32 strafe; /* the strafe input (Car.input_strafe) */
    };
    /* 0x18 */ f32 target_lateral; /* enemy_ctrl.c: lateral position to drive to (course widths, +-0.5 the
                                      edges) */
    union {
        /* 0x1C */ f32 target;  /* scripted drivers: lateral position to drive to, in CarCourse.half_width
                                   units */
        /* 0x1C */ f32 lateral; /* enemy_ctrl.c: the machine's lateral position (CarCourse.lateral divided by
                                   the width of the course, CarCourse.surface_width) */
    };
    /* 0x20 */ f32 prev_lateral; /* `lateral` of the previous frame */
    union { /* one member: the union keeps its accesses' aliasing (and so the code) as they were */
        /* 0x24 */ f32 margin; /* enemy_ctrl.c: how far from the line the steering starts (0..20, from the
                                  machine's personality and the level); the scripted drivers (archive.c) clear it
                                  around enemy_ctrl 0xC4ABC and restore it after */
    };
    /* 0x28 */ u8 state;       /* CAR_CPU_STATE_* */
    /* 0x29 */ u8 next_state;  /* the rank state the machine changes to when state_delay runs out */
    /* 0x2A */ u8 target_car;  /* the machine overtaken / attacked (CAR_CPU_NO_CAR: none) */
    /* 0x2B */ u8 area;        /* index of the course area (ColiSurfaceArea) driven to, 0xFF: none */
    /* 0x2C */ u8 state_delay; /* frames until the rank state changes */
    /* 0x2D */ u8 hit_count;   /* CAR_CPU_STATE_RECOVER: hits taken (up to 10) */
    /* 0x2E */ u8 keep_line_timer; /* CAR_CPU_FLAG_KEEP_LINE: frames left (180 after the start) */
    /* 0x2F */ u8 state_timer;     /* frames left in CAR_CPU_STATE_RECOVER / OVERTAKE / ATTACK */
    /* 0x30 */ u8 blink;           /* counts the frames of the accelerator blinking (odd: off) */
    /* 0x31 */ u8 line;            /* the driving line followed (0..3, EnemyCtrl.lines) */
    /* 0x32 */ u8 mode; /* scripted behaviour: cpu_script_drive 1..0x21, cpu_script_follow 0x22..0x24 */
    /* 0x33 */ u8 saved_line;   /* the line before a change of course branch, 0xFF: none */
    /* 0x34 */ u8 request_line; /* a line to change to (0xFF: none) */
    /* 0x35 */ u8 avoid_timer;  /* CAR_CPU_STATE_AVOID: frames left (120) */
    /* 0x36 */ u8 area_kind;    /* ColiSurfaceArea.kind of `area`, 0xFF: none */
    /* 0x37 */ u8 start_delay;  /* frames the machine waits after the start signal (0xFF: not drawn yet) */
    /* 0x38 */ u8 personality;  /* index of the machine's EnemyPersonality (the machine id, custom machines
                                   0..3) */
    /* 0x39 */ u8 area_delay;   /* frames until the next course area may be chosen */
    /* 0x3A */ u8 start_timer;  /* 0xFF at the start, counted down: no boosting while it runs */
    /* 0x3B */ u8 pad_3B;
    /* 0x3C */ s32 node; /* the track node at the machine (the search hint of main_rel 0x214C4) */
    /* 0x40 */ s32 heap; /* the heap current when the record was allocated (car.c 0x854D4 makes it current
                            again while it frees the record) */
    /* 0x44 */ f32 last_distance; /* CarCourse.lap_distance of the previous frame */
    /* 0x48 */ u8 unused_48[0x40]; /* not used by the game */
} CarCpu; /* size = 0x88 */

/* CarCpu.flags (enemy_ctrl.c) */
#define CAR_CPU_FLAG_SCRIPT_DRIVE 0x00000001u  /* driven by cpu_script_drive */
#define CAR_CPU_FLAG_SCRIPT_FOLLOW 0x00000002u /* driven by cpu_script_follow */
#define CAR_CPU_FLAG_NO_OVERTAKE 0x00000004u   /* never overtakes or attacks */
#define CAR_CPU_FLAG_NO_PIT 0x00000008u        /* never drives to the pit areas */
#define CAR_CPU_FLAG_NO_BOOST 0x00000010u      /* never boosts */
#define CAR_CPU_FLAG_SLOW 0x00004000u      /* EnemyPersonality: 0.9 x the acceleration in the rank states */
#define CAR_CPU_FLAG_FAST 0x00008000u      /* EnemyPersonality: 1.1 x the acceleration in the rank states */
#define CAR_CPU_FLAG_OFF_LINE 0x00010000u  /* the machine is on another course branch than its line */
#define CAR_CPU_FLAG_BOOST_WAIT 0x00020000u /* a boost is due once the running one has ended */
#define CAR_CPU_FLAG_TURNING 0x00040000u   /* far from the line: steering (hysteresis 20 / 8) */
#define CAR_CPU_FLAG_ANGLED 0x00080000u    /* the machine is turned against the course (hysteresis) */
#define CAR_CPU_FLAG_SPIN 0x00100000u      /* asks for the spin attack (Car flag CAR_FLAG_SPIN_ATTACK) */
#define CAR_CPU_FLAG_BOOSTER 0x00200000u   /* Car.boost_strength > 15: boosts more often */
#define CAR_CPU_FLAG_SLOW_STEER 0x00400000u /* Car.strafe_thrust_angle < 21: steers later */
#define CAR_CPU_FLAG_ALWAYS_BRAKE 0x00800000u /* Car.drift_factor > 1.6: CAR_CPU_FLAG_BRAKE every frame */
/* Car.drift_factor > 1.0: scraping a wall (car_any_point_scraping) only blinks the accelerator while the machine is
 * also hit (car flags 0x03800000) */
#define CAR_CPU_FLAG_SCRAPE_OK 0x01000000u
#define CAR_CPU_FLAG_RANK_RESET 0x02000000u /* take the rank state at once */
#define CAR_CPU_FLAG_TO_PIT 0x04000000u    /* low on energy: on the way to a pit area */
#define CAR_CPU_FLAG_KEEP_LINE 0x08000000u /* keeps its lateral position (after the start) */
#define CAR_CPU_FLAG_AREA 0x10000000u      /* drives to a course area (CarCpu.area) */
#define CAR_CPU_FLAG_START 0x20000000u     /* waiting for the start */
#define CAR_CPU_FLAG_BRAKE 0x40000000u     /* asks for Car flag CAR_FLAG_BRAKE */
#define CAR_CPU_FLAG_BOOST 0x80000000u     /* asks for a boost (Car flag CAR_FLAG_ACTION_Y) */

/* CarCpu.state */
#define CAR_CPU_STATE_LEADING 0  /* ahead of the players' best machine: slows down the further it leads */
#define CAR_CPU_STATE_RACING 1   /* between the players' machines */
#define CAR_CPU_STATE_CHASING 2  /* behind the players' last machine: speeds up the further it is behind */
#define CAR_CPU_STATE_AVOID 3    /* turned away from the course: back to the middle */
#define CAR_CPU_STATE_RECOVER 4  /* was hit */
#define CAR_CPU_STATE_OVERTAKE 5 /* passes CarCpu.target_car */
#define CAR_CPU_STATE_ATTACK 6   /* drives into CarCpu.target_car */

/* CarCpu.target_car: none */
#define CAR_CPU_NO_CAR 0x63

/* A race time as car.c keeps it in CarCourse (car_course_update counts it up, clamped to 99:59.999;
 * car_time_copy, car_time_clear). */
typedef struct CarTime {
    /* 0x0 */ u32 frames; /* counted up to CAR_TIME_FRAMES_MAX (100 minutes at 60 frames per second) */
    /* 0x4 */ f32 frac;   /* fraction of a frame (carried into frames at 1.0) */
    /* 0x8 */ u8 min;     /* 99 once frames reached the limit */
    /* 0x9 */ u8 sec;     /* 59 once frames reached the limit */
    /* 0xA */ u16 msec;   /* 999 once frames reached the limit */
} CarTime; /* size = 0xC */

/* CarTime.frames limit: 100 minutes. */
#define CAR_TIME_FRAMES_MAX 0x57E40u

/* Entries of CarCourse.seg_nodes / seg_node_t: one per course segment the collision search can find
 * (ColiWork.segs, COLI_WORK_SEG_NUM). */
#define CAR_COURSE_SEG_NUM 4

/* Where a machine is on the course (Car.course; main_rel 0x8627C returns it for a machine). Updated every frame
 * by car_course_update. */
typedef struct CarCourse {
    /* The course segment under the machine: a copy of the ColiSegment (stcoli.h, same layout) the collision search
     * found nearest to the machine (car_course_update). */
    /* 0x000 */ Mtx mtx;        /* frame of the segment at the machine */
    /* 0x030 */ Vec scale;      /* scale.y / scale.x: the curvature of a half pipe (car_course_measure) */
    /* 0x03C */ f32 flat_width; /* stadium cross-section: width of the flat bottom/top */
    /* 0x040 */ f32 height;     /* stadium cross-section: distance between the flat bottom and top */
    /* 0x044 */ Vec origin;
    /* 0x050 */ Vec forward; /* course direction at the machine */
    /* 0x05C */ Vec up;      /* course up vector at the machine */
    /* 0x068 */ f32 half_width; /* ColiSegment.width */
    /* 0x06C */ f32 arc;        /* round cross-sections: the part of the full circle the surface covers */
    /* 0x070 */ Vec center;
    /* 0x07C */ u32 seg_flags; /* COLI_SEG_FLAG_* of the track segment under the machine (live_camera.c
                                  cuts to other shots in round tubes) */
    /* -- end of the ColiSegment copy -- */
    /* 0x080 */ s32 research; /* non-zero: car_course_update searches the track node anew from the machine's
                                 position (and takes it as the previous position) */
    /* 0x084 */ f32 surface_width; /* the width of the course surface across at the machine, measured along its
                                      cross-section (car_course_measure); cpu_script_follow steers 4.0 / surface_width
                                      off the centre, enemy_ctrl.c divides the lateral position by it */
    /* 0x088 */ s32 seg_count; /* ColiWork.seg_count of the last search */
    /* 0x08C */ s32 seg_index; /* the found segment nearest to the machine (its index in ColiWork.segs) */
    /* 0x090 */ s32* track_node; /* points at the track node (sector) the machine is on (nodes or alt_nodes; phys.c
                                    compares it with the sector of a physics object); one entry per branch */
    /* 0x094 */ f32* track_t;    /* points at the position within that node (node_t or alt_node_t) */
    /* 0x098 */ s32 branch_count; /* checkpoints (parallel branches) of the track node */
    /* 0x09C */ s32 containing_nodes[CAR_COURSE_SEG_NUM]; /* per branch: the track node when that checkpoint of it
                                                             holds the machine (coli_track_node_contains), else -1;
                                                             stcoli.c passes the list to coli_course_hit */
    /* 0x0AC */ Vec search_pos;  /* the position nodes[] were searched from */
    union { /* one member: the union keeps its accesses' aliasing (and so the code) as they were */
        /* 0x0B8 */ s32 nodes[CAR_COURSE_SEG_NUM]; /* the track node per branch, followed from the previous frame;
                                                     nodes[0]: the track node the machine is on (negative: none;
                                                     background.c takes the background area mask of its segment) */
    };
    /* 0x0C8 */ f32 node_t[CAR_COURSE_SEG_NUM];
    /* 0x0D8 */ s32 alt_nodes[CAR_COURSE_SEG_NUM]; /* the track node per branch searched from scratch (-1: not
                                                      found; then track_node points at nodes) */
    /* 0x0E8 */ f32 alt_node_t[CAR_COURSE_SEG_NUM];
    /* 0x0F8 */ f32 distance; /* distance driven along the course (with the laps on courses that are not loops) */
    /* 0x0FC */ f32 lap_length; /* the length of the course (ColiCourse.length[0]) */
    /* 0x100 */ f32 lap_distance; /* distance along the course within the lap (car_get_lap_distance): live_camera.c
                                     changes the shot on course 0xB between 1800 and 9350 */
    /* 0x104 */ u16 angle;   /* yaw of the machine against the course (0x10000 = one turn) */
    /* 0x106 */ u8 pad_106[2];
    /* 0x108 */ f32 lateral; /* lateral position on the course (0: the centre line) */
    /* 0x10C */ s32 wrong_way; /* the machine drives the wrong way: set after 30 frames facing backwards, cleared when
                                  reverse_count is back at 0 (car_course_update);
                                  sound.c (main_rel 0xA4BC8) plays 0xA9061800 while wrong_way and wrong_way_changed
                                  are both non-zero */
    /* 0x110 */ s32 wrong_way_changed; /* wrong_way changed this frame */
    /* 0x114 */ s8 reverse_count;      /* frames facing backwards, 0..30 (wrong_way at 30, cleared at 0) */
    union { /* one member: the union keeps its accesses' aliasing (and so the code) as they were */
        /* 0x115 */ u8 rank; /* place in the race, 0: first (car_rank_update; car_get_course_rank); car_marker.c
                                floats icon 1..3 (efcmdl models 1, 2, 5) over the machine for ranks 0..2 (story mode:
                                only with g_race_mode.show_ranks) */
    };
    /* 0x116 */ u8 unk_116;  /* only cleared (coli_car_course_reset); read by car_get_course_unk_116 and copied into
                                GamePlayerTimes at the goal */
    /* 0x117 */ u8 best_lap; /* the lap (0-based) of best_lap_time */
    /* 0x118 */ s32 laps_done;      /* the laps completed (car_get_lap); bg_aur.c starts its elevators when the first
                                       screen's machine has laps_done + 1 == 3 */
    /* 0x11C */ s32 line_crossings; /* the start/goal line crossings (-1..10000; backwards crossings count down);
                                       laps_done follows it upwards */
    /* 0x120 */ s32 seg_nodes[CAR_COURSE_SEG_NUM]; /* the track node of each found course segment (the node list of
                                                     coli_course_hit; car_place_on_track sets all to its node) */
    /* 0x130 */ f32 seg_node_t[CAR_COURSE_SEG_NUM]; /* the position within it */
    /* 0x140 */ s32 safe_node;   /* the track node of the last safe position (car_course_update: Car.ground_node; -1
                                    after a reset); background.c uses it instead of nodes[0] while Car.respawn_timer is
                                    non-zero */
    /* 0x144 */ f32 safe_node_t; /* the position within track node safe_node (car.c 0x85F90) */
    /* 0x148 */ Vec safe_pos; /* the last safe position (where car.c 0x85F90 placed the machine; car_course_update) */
    /* 0x154 */ s32 safe_laps_done; /* laps_done / line_crossings at the last safe position. car_place_on_track: while
                                       laps_done and line_crossings are not above safe_laps_done and
                                       safe_line_crossings they are set to them; otherwise the machine is placed 5
                                       into the course */
    /* 0x158 */ s32 safe_line_crossings;
    /* 0x15C */ u32 gates_left; /* the lap gates of the course still to pass in this lap (coli_course_cross_gate: bit
                                   0x80000000 >> i for gate i); -1 at the start of a lap */
    /* 0x160 */ CarTime lap_times[9];  /* [0] the time of the current lap (counted up by car_course_update), [1..8]
                                          the earlier laps (car_time_copy) */
    /* 0x1CC */ CarTime best_lap_time; /* the best lap time (the lap best_lap) */
    /* 0x1D8 */ CarTime total_time;    /* the time of the completed laps (car_rank_update ranks the finished machines
                                          by it) */
    /* 0x1E4 */ CarTime race_time;     /* the race time: total_time + lap_times[0] */
    /* 0x1F0 */ Vec prev_pos;          /* the machine's position at the previous update (the line crossing tests;
                                          car_course_update keeps it with CAR_FLAG2_PHYSICS_RAN and after research) */
} CarCourse; /* size = 0x1FC (console; the title module's operation.c copies 0x1FC bytes) */

/* Two kinds of records a machine points at (Car.track_queries, Car.curve_cache; allocated by car.c). The title
 * module's operation.c restores them from its demo files. */
/* The track query of one of the machine's four collision probes (Car.track_queries[i]: wall corner i sweeps with it,
 * coli_car_hit_corner; contact point i searches the ground with it through ColiWork.car_query): a ColiTrackQuery and
 * its two ColiTrackInfo records (stcoli.c main_rel 0x235C8 points the query at them). */
typedef struct CarTrackQuery {
    /* 0x00 */ ColiTrackQuery query; /* info = &infos[0], prev = &infos[1] */
    /* 0x08 */ ColiTrackInfo infos[2];
} CarTrackQuery; /* size = 0xC0 (console) */

/* The curve key cache of the machine's track searches (Car.curve_cache: passed to every coli_course_hit of the
 * machine; cleared by stcoli.c main_rel 0x23610). */
typedef ColiCurveCache CarCurveCache; /* size = 0x194 (console) */

/* One racer of the race as a replay stores it (g_car_racer_entries; filled from the replay header by the
 * title module's operation.c and the replay module, read by car.c main_rel 0x85934). */
typedef struct CarRacerEntry {
    /* 0x0 */ u8 recorded; /* 1: the replay holds the racer's machine (operation.c then reads the rest) */
    /* 0x1 */ u8 machine;  /* machine id (6 bits in the replay) */
    /* 0x2 */ u8 color;    /* colour variant (2 bits) */
    /* 0x3 */ u8 slider;   /* the machine's acceleration / top speed setting (7 bits in the replay; replay_mode.c
                              and operation.c copy it to GameRacerMachine.slider) */
    /* 0x4 */ u8 grid_racer; /* replays: the racer on grid position <index of the entry> (car_grid_place_all) */
} CarRacerEntry; /* size = 0x5 */

/* Entries of g_car_racer_entries (the dtk object is 0xA8 bytes: 33 entries and 3 padding bytes). */
#define CAR_RACER_ENTRY_NUM 33

/* g_car_racer_entries */
extern CarRacerEntry g_car_racer_entries[CAR_RACER_ENTRY_NUM];

/* One of the four points a machine rests on (Car.contact_points; their positions in the machine's frame come from
 * CarParam): each hangs on a spring to the course below it (coli_car_point_suspension), grips the ground sideways
 * (coli_car_point_grip) and pushes the machine at its point (stride 0x5C). */
typedef struct CarContactPoint {
    /* 0x00 */ u32 flags;     /* CAR_CONTACT_FLAG_* */
    /* 0x04 */ f32 unk_04;    /* only cleared (coli_car_init); nothing reads it */
    /* 0x08 */ Vec local_pos; /* the point in the machine's frame (car_place_on_track drops the machine onto the
                                 course surface found below the four points) */
    /* 0x14 */ Vec prev_pos; /* effect_car.c: the scrape sparks are spread from it to pos */
    /* 0x20 */ Vec pos;      /* effect_car.c: where the scrape sparks and the boost arcs start */
    /* 0x2C */ Vec spring_dir; /* the direction the spring pushes along: the surface normal below the point while it
                                  touches, (0, 1, 0) while it does not (coli_car_point_suspension); then the normal of
                                  the four points' plane for a point with ground (coli_car_ground_contact); the
                                  machine's up vector after a reset */
    /* 0x38 */ Vec normal; /* effect_car.c: the sparks lose their velocity along it (the surface touched) */
    /* 0x44 */ f32 spring_depth; /* how far the ground reaches into the spring (at most its reach), 0 while the point
                                    does not touch; the point hangs spring_len - spring_depth below local_pos */
    /* 0x48 */ f32 spring_len;   /* 1.7 (coli_car_init): the spring reaches 2 * spring_len times 0.1 .. 0.5 (the more
                                    the longer the machine drives, Car.drive_frames) */
    /* 0x4C */ Vec force; /* the push of the point this frame: spring_dir * spring_force, plus the side grip force of
                             coli_car_point_grip, which adds it to the momentum and as a torque at local_pos */
    /* 0x58 */ f32 spring_force; /* the spring's push (coli_car_point_suspension): the spring less its damping, both
                                    times the mass / 1200, plus a stop beyond the full reach (0.5 * the mass * the
                                    depth gained in the frame); 0 while the point does not touch */
} CarContactPoint; /* size = 0x5C */

/* CarContactPoint.flags */
/* the point does not reach the ground (coli_car_point_suspension); effect_car.c: no sparks or arcs from it */
#define CAR_CONTACT_FLAG_OFF 0x2u
/* the point slides sideways (coli_car_point_grip, coli_car_update_slide_flags): its grip is the slide grip;
 * effect_car.c's scrape sparks, sound.c's scrape sound */
#define CAR_CONTACT_FLAG_SCRAPE 0x4u
/* no course found below the point, or it did not look (with CAR_CONTACT_FLAG_NO_PROBE, or not touching while
 * Car.ground_proximity is 0): its normal becomes (0, 1, 0) */
#define CAR_CONTACT_FLAG_NO_GROUND 0x8u
/* set on every point while CAR_FLAG_STRAFING (the strafe input passed 0.3 and the steering was not let go below 0.1,
 * coli_car_update_slide_flags); a point with it that does not slide has the side slip limit 20 instead of
 * Car.grip_limit (coli_car_point_grip), until its side slip falls below Car.slide_grip_limit */
#define CAR_CONTACT_FLAG_STRAFE 0x10u
/* coli_car_hit_walls: the wall corners' track tests stopped the points' search of the course (Car.no_probe_hold); the
 * point does not look for it */
#define CAR_CONTACT_FLAG_NO_PROBE 0x20u

/* One of the four corners a machine hits the course walls with (Car.wall_corners; their positions in the machine's
 * frame come from CarParam): coli_car_hit_corner sweeps each corner against the walls every frame (one kind-4 effect
 * of effect_car.c per corner). */
typedef struct CarWallCorner {
    /* 0x00 */ Vec local_pos;   /* the point in the machine's frame (the wall collision corners of CarParam,
                                   stcoli.c main_rel 0x2277C) */
    /* 0x0C */ Vec sweep_start; /* where the corner's sweep against the walls starts (coli_car_hit_corner; corner 0's
                                   also the body's sweep, coli_car_hit_walls): the machine's position from the start
                                   of the physics frame (coli_car_pre_update), the corner's position of the frame's
                                   wall test after it (coli_car_post_update); (0, 0.1, 0) of the machine after a
                                   reset, (0, 1, 0) of Car.respawn_to_mtx when a respawn puts the machine down */
    /* 0x18 */ Vec pos;         /* where the kind-4 effect is */
    /* 0x24 */ Vec impulse;     /* 4 * its length is the strength of the collision sparks */
} CarWallCorner; /* size = 0x30 */

/* One machine of the race (s_cars points at the array; main_rel 0x86254 returns machine
 * i). A field the game does not use is unused_<offset>. */
typedef struct Car {
    /* 0x000 */ u32 flags;
    /* 0x004 */ s16 index;   /* number of the machine */
    /* 0x006 */ union { /* one member: the union keeps its accesses' aliasing (and so the code) as they were */
        s16 machine; /* machine id (CarModelParams.machine; >= SEL_MACHINE_NUM: a custom machine, see
                        car_get_custom_machine); the scripted drivers (archive.c) set it for a moment around
                        enemy_control_main */
    };
    /* 0x008 */ f32 mass; /* the momentum divided by it is the velocity (speed = 216 * |momentum| / mass km/h; phys.c
                             collisions); CAR_PARAM_WEIGHT, shown as the weight in kg. The fields up to 0x038 and
                             0x220-0x23C are copied from the machine's CarParam by coli_car_set_param */
    /* 0x00C */ f32 grip_limit;         /* a contact point's sideways slip above it slides (coli_car_point_grip);
                                           CAR_PARAM_GRIP_LIMIT */
    /* 0x010 */ f32 side_grip_strength; /* the side grip force is the slip times mass times it (below 0.1 a soft
                                           response that grows with the speed and the steering);
                                           CAR_PARAM_SIDE_GRIP_STRENGTH */
    /* 0x014 */ f32 turn_torque; /* the steering's turning torque per unit of input_steer (coli_car_steer_torque);
                                    CAR_PARAM_TURN_TORQUE */
    /* 0x018 */ f32 strafe_turn_torque;  /* the extra turning torque per unit of input_steer times input_strafe (less
                                            while contact points slide); CAR_PARAM_STRAFE_TURN_TORQUE */
    /* 0x01C */ f32 strafe_thrust_angle; /* degrees the thrust turns per unit of input_strafe (with steer_thrust_angle,
                                            at most 45 in all); CAR_PARAM_STRAFE_THRUST_ANGLE; enemy_ctrl.c: below 21
                                            the computer steers later */
    /* 0x020 */ f32 steer_thrust_angle;  /* degrees the thrust turns per unit of input_steer;
                                            CAR_PARAM_STEER_THRUST_ANGLE */
    /* 0x024 */ f32 slide_spin_damping;  /* a sliding contact point cancels its part of the spin times it
                                            (coli_car_point_grip); CAR_PARAM_SLIDE_SPIN_DAMPING */
    /* 0x028 */ f32 slide_grip_limit;    /* the grip limit of a sliding contact point; CAR_PARAM_SLIDE_GRIP_LIMIT */
    /* 0x02C */ f32 drift_factor;        /* moving sideways, (1 - forward share squared) times it (at most 1) cuts the
                                            throttle level lost (coli_car_apply_drive); CAR_PARAM_DRIFT_FACTOR;
                                            enemy_ctrl.c sets CAR_CPU_FLAG_SCRAPE_OK above 1.0 and
                                            CAR_CPU_FLAG_ALWAYS_BRAKE above 1.6 */
    /* 0x030 */ f32 damage_factor;       /* the energy a hit takes is the damage times it; CAR_PARAM_DAMAGE_FACTOR */
    /* 0x034 */ f32 camera_turn_follow;  /* camera.c: how fast the view turns after the machine, times this
                                            (car_get_camera_turn_follow); CAR_PARAM_CAMERA_TURN_FOLLOW */
    /* 0x038 */ f32 camera_up_follow;    /* camera.c: how fast the view's up vector follows, times this
                                            (car_get_camera_up_follow); CAR_PARAM_CAMERA_UP_FOLLOW */
    /* 0x03C */ char name[0x20]; /* custom machines: the name of the part combination (cars_create) */
    /* 0x05C */ u8 unused_05C[0x20]; /* not used by the game; fzc_file.c copies it */
    /* 0x07C */ Vec pos;
    /* 0x088 */ Vec prev_pos; /* position in the previous frame (phys.c sweeps the machine from it to pos) */
    /* 0x094 */ Vec momentum; /* velocity times mass (phys.c: the collision with a physics object divides it
                                by mass and writes the new velocity back times mass) */
    union {
        struct {
            /* 0x0A0 */ u8 angular_momentum_x_bytes[4]; /* the bytes of angular_momentum.x (face.c takes a pseudo-random
                                                           tilt of the HUD face from their bits) */
            /* 0x0A4 */ f32 angular_momentum_y;         /* the yaw part: driver.c leans the pilot by 57.3 *
                                                           -angular_momentum_y / inertia_y degrees; car_pose_fsting
                                                           turns a part of the Fire Stingray by it */
            /* 0x0A8 */ f32 angular_momentum_z;
        };
        /* 0x0A0 */ Vec angular_momentum; /* in the machine's frame: torques add to it (coli_car_add_torque), divided
                                             by inertia per axis it turns the machine (coli_car_apply_spin); the story
                                             module (STORY_ACT_CAR_RESET) keeps it, with momentum, speed and
                                             throttle_level, across main_rel 0x25004 */
    };
    union {
        /* 0x0AC */ Vec inertia; /* per axis of the machine's frame, x and z: 52 / 16, y: 45 / 16 times the mass
                                    (stcoli.c main_rel 0x2277C); divides angular_momentum */
        struct {
            /* 0x0AC */ f32 inertia_x;
            /* 0x0B0 */ f32 inertia_y;
            /* 0x0B4 */ f32 inertia_z;
        };
    };
    union {
        struct {
            /* 0x0B8 */ f32 local_momentum_x; /* driver.c: local_momentum_x / mass turns the pilot's chest */
            /* 0x0BC */ f32 local_momentum_y; /* game.c main_rel 0x32A40: the force feedback's landing strength
                                                 (WheelFfbInput.local_momentum_y) */
            /* 0x0C0 */ f32 local_momentum_z; /* driver.c: local_momentum_z / mass below -1.85 tilts the pilot's chest
                                                 and head */
        };
        /* 0x0B8 */ Vec local_momentum; /* the momentum in the machine's frame (stcoli.c main_rel 0x289B4, every
                                           frame before the physics) */
    };
    /* 0x0C4 */ f32 local_push_x; /* the pushes on the machine across it, in its frame (hits by other machines, the
                                     walls, the mines); falls by a fifth every frame; leans the drawn body sideways
                                     (coli_car_update_body_mtx) */
    /* 0x0C8 */ f32 local_push_z; /* the same along the machine, plus a share of the thrust; falls by a tenth every
                                     frame; pitches the drawn body and, while a boost runs, lifts it (boost_lift) */
    /* 0x0CC */ Vec steer_frame_momentum; /* the momentum in the machine's frame turned by the thrust angle, y cleared
                                             (coli_car_pre_update); its forward share gives the drift
                                             (coli_car_apply_drive) */
    /* 0x0D8 */ f32 max_speed; /* the highest speed of the race in km/h (a jump of more than 80 above 1700 does not
                                  count; coli_car_post_update); game.c main_rel 0x32A40 stores it as the
                                  player's g_game_player_speed at the goal, GameRacerResult.max_speed */
    /* 0x0DC */ f32 start_boost_charge; /* grows with the accelerator before the start (CAR_FLAG_HELD), falls by 2
                                           per frame without it; a machine still charged at the start leaves with
                                           throttle level 1.0 (coli_car_drive_force) */
    /* 0x0E0 */ Vec unk_0E0;            /* only cleared (coli_car_reset); nothing reads it */
    /* 0x0EC */ Mtx orientation;        /* orientation of the machine (car.c puts pos into the translation column of
                                           matrix A itself; car_get_orientation) */
    /* 0x11C */ Mtx prev_orientation;   /* the orientation of the previous frame (coli_car_pre_update) */
    /* 0x14C */ Mtx body_mtx;  /* transform of the drawn body (coli_car_update_body_mtx: the orientation leaned,
                                  pitched and lifted; car_get_transform); driver.c seats the pilot with it */
    /* 0x17C */ f32 speed;     /* km/h */
    /* 0x180 */ f32 air_pitch; /* the pitch of the machine in the air in degrees, -50..60 (0 on the ground);
                                  sound.c (main_rel 0xA4268) sets the pitch of SE slot 6 from it */
    /* 0x184 */ f32 energy;    /* 0..energy_max; hits take damage times damage_factor, a running boost burns it; below
                                  25 the machine glows red (pulsing faster below 15; car_set_glow_color) */
    /* 0x188 */ s16 camera_course_lock; /* never set in this version (only cleared by coli_car_reset, so always 0).
                                           camera.c reads it as a switch (car_get_camera_course_lock): while it is
                                           not 0 the chase camera does not turn after the machine and takes the
                                           course's up vector at the machine instead of the machine's own */
    /* 0x18A */ u8 boost_timer; /* frames left of the running boost (the boost button sets 60 times boost_duration;
                                   coli_car_drive_force); car_pose_rainp opens the Rainbow Phoenix's wings over 89
                                   frames of it (44 with CAR_FLAG_DASH_BOOST or CAR_FLAG_DASH_START) while
                                   CAR_FLAG_BOOSTING or CAR_FLAG_ACTION_Y is set */
    /* 0x18B */ u8 boost_burn_timer[1]; /* frames a boost of the boost button still burns energy (one byte; an array
                                           for game.c) */
    /* 0x18C */ f32 boost_lift; /* while a boost runs it follows the forward push (local_push_z) up to 0.3, else it
                                   falls back; lifts the drawn body (coli_car_update_body_mtx) */
    /* 0x190 */ s32 spin_attack_turn; /* the spin attack's remaining turn (0x10000 a full turn, four in all;
                                         coli_car_update_attacks); face.c (during the race) rolls the pilot's HUD face
                                         by (s16)spin_attack_turn (negated while spin_attack_dir is set) */
    /* 0x194 */ s16 spin_attack_step; /* the spin attack's turn per frame (0x1000, slowing down to 0x50 over the last
                                         two turns) */
    /* 0x196 */ u8 spin_attack_dir;   /* the spin attack's direction: 0 when it started with input_steer above 0, else
                                         1 */
    /* 0x197 */ u8 brake_frames;      /* frames the brake is held (up to 30, 0 when it is let go; with CAR_FLAG_NO_INPUT
                                         it counts on to 60, then the machine brakes; coli_car_drive_force);
                                         car_input_strafe_ramp: braking sets CAR_FLAG_BRAKE only while it is below 30 */
    /* 0x198 */ Vec wall_push_max;    /* the largest positive wall pushes of the frame along the machine's axes, turned
                                         into world space (coli_car_hit_walls) */
    /* 0x1A4 */ Vec wall_push_min;    /* the same for the negative pushes */
    /* 0x1B0 */ Vec wall_push;        /* wall_push_max + wall_push_min: the walls' push on the machine in the frame
                                         (coli_car_wall_response moves the machine by it; its length decides the
                                         bounce) */
    /* 0x1BC */ Vec ground_up;        /* the up direction of the ground below the machine: the course's normal there
                                         (coli_car_probe_ground; (0, 1, 0) without ground), the contact normal while the
                                         machine touches it (coli_car_update), the machine's up after a reset;
                                         car_get_up; phys.c splits the direction from a physics object to the machine
                                         into the parts along and across it */
    /* 0x1C8 */ f32 ground_proximity; /* 20 minus the distance down to the course below (about 19.2 on the ground; 0
                                         without ground; coli_car_probe_ground); car_course_update: above 0 (with
                                         CAR_FLAG2_PHYSICS_RAN) the track node is taken from ground_node */
    /* 0x1CC */ s32 ground_node;     /* the track node of the course below the machine (coli_car_probe_ground; negative:
                                        none; car_course_update takes it as the searched node and records it as the last
                                        safe position CarCourse.safe_node) */
    /* 0x1D0 */ f32 ground_node_t;   /* the position within track node ground_node */
    /* 0x1D4 */ Vec ground_point;    /* the point of the course found below the machine (coli_car_probe_ground; the
                                        machine's position without ground), moved along with the machine
                                        (coli_car_move_ground_point); after a reset the point (0, -0.1, 0) of the
                                        machine in world space (stcoli.c main_rel 0x22F90) */
    /* 0x1E0 */ Vec frame_start_pos; /* pos at the start of the physics frame (coli_car_pre_update; the position after a
                                        reset); nothing reads it */
    /* 0x1EC */ f32 strafe_bank_sum; /* grows by 8 * input_strafe - 5 * strafe_bank every frame
                                        (coli_car_apply_drive) */
    /* 0x1F0 */ f32 strafe_bank;     /* strafe_bank_sum / 20: the strafing's bank of the drawn body (Car.strafe_roll,
                                        coli_car_update_body_mtx) */
    /* 0x1F4 */ f32 input_pitch;  /* the controls of the frame (car_calc_event: PadControlF of the player, 0 for
                                    the computer machines; enemy_ctrl.c sets them for those) */
    /* 0x1F8 */ f32 input_strafe; /* -1..1 */
    /* 0x1FC */ f32 input_steer;  /* -1..1 (PadControlF.steer); driver.c turns the pilot's hands on the wheel by -60 *
                                     input_steer degrees and rolls the head by -30 * input_steer */
    /* 0x200 */ f32 input_accel; /* 0..1 */
    /* 0x204 */ f32 input_brake; /* 0..1 */
    /* 0x208 */ f32 unk_208;     /* set to 200.0 by coli_car_reset (stcoli.c main_rel 0x22F90) and at the end of
                                    coli_car_update; nothing reads it */
    /* 0x20C */ f32 prev_input_steer; /* input_steer of the previous frame (coli_car_steer_torque keeps it);
                                         car_input_strafe_ramp compares the two */
    /* 0x210 */ u16 race_score;    /* the race score: the knock-outs (coli_car_ko_bonus) and a boost while another one
                                      runs (coli_car_add_boost_points) add to it, at the goal half the energy left and
                                      bonuses less the wall hits (coli_car_goal_score); game.c main_rel 0x2E928: the
                                      race's GameRacerResult.weighted_score is (race_score + twice the race points)
                                      times a placing factor */
    /* 0x212 */ u8 attack_kos;     /* the knock-outs of the running spin or side attack (0 without one;
                                      coli_car_update_attacks); each new one is worth attack_kos times 10 points of
                                      race_score (15 while a boost runs) */
    /* 0x213 */ u8 wall_hits;      /* the wall hits of the race, one per frame with a hit (up to 180; a scrape along
                                      a side does not count; coli_car_wall_response), taken from race_score at the
                                      goal; game.c main_rel 0x2E3B4: each one costs 5 of the safe driving pilot
                                      points */
    /* 0x214 */ u16 respawn_timer; /* counts the frames of a respawn down from 180 (270 for some falls) after the
                                      machine left the course (coli_car_post_update, coli_car_update_respawn);
                                      background.c: non-zero selects CarCourse.safe_node as the machine's track node */
    /* 0x216 */ u8 wall_bounce_timer; /* 20 after a bounce off a wall above 400 km/h, counting down (coli_car_update);
                                         while it runs a wall hit takes less of the throttle level (and of a
                                         player's energy) and bounces less, the side grip is softer, and from 6 up
                                         the contact points add no torque */
    /* 0x217 */ u8 boost_count; /* the boosts of the race made with the boost button (up to 100); game.c main_rel
                                   0x2E3B4: the booster pilot points count it from GameSettings.booster_points_from
                                   on */
    /* 0x218 */ u32 flags3;     /* a third flag word (car_get_flags3); bit 0x08000000: effect.c lets the effects that
                                    hold on to the machine (EFFECT_FLAG_HOLD) go, sound.c fades a sound */
    /* 0x21C */ u32 ground_seg_flags; /* the flags of the track segment found below the machine (coli_car_probe_ground;
                                         0 without ground) */
    /* 0x220 */ f32 acceleration;     /* the accelerator adds 40 times it (/ 348) to the throttle level
                                         (coli_car_drive_force); CAR_PARAM_ACCELERATION after the balance slider; the
                                         story scripts set it too (story_script_action) */
    /* 0x224 */ f32 throttle_level;   /* the drive level: the accelerator raises it, the brake and throttle_decay lower
                                         it, and it loses more the nearer it gets to 36 + 40 * top_speed + 2 *
                                         boost_level (coli_car_drive_force); car_get_throttle_level (camera.c main_rel
                                         0x739C) */
    /* 0x228 */ f32 boost_level;      /* grows by boost_strength with each boost and falls every frame; raises the level
                                         the throttle level settles at */
    /* 0x22C */ f32 top_speed;        /* the throttle level loses more the nearer it gets to 36 + 40 times it (plus 2 *
                                         boost_level); CAR_PARAM_TOP_SPEED after the balance slider */
    /* 0x230 */ f32 boost_strength;   /* 0.57 times CAR_PARAM_BOOST_STRENGTH; added to boost_level per boost;
                                         enemy_ctrl.c: above 15 the computer boosts more often */
    /* 0x234 */ f32 boost_duration;   /* seconds of a boost (60 times it frames; half with CAR_FLAG_DASH_START);
                                         CAR_PARAM_BOOST_DURATION */
    /* 0x238 */ f32 side_drag;        /* the throttle level lost per unit of sideways motion (coli_car_drive_force);
                                         CAR_PARAM_SIDE_DRAG */
    /* 0x23C */ f32 throttle_decay;   /* taken from the throttle level every frame; CAR_PARAM_THROTTLE_DECAY */
    /* 0x240 */ u8 throttle_fade_frame; /* the frame of the throttle fade (coli_car_drive_force: the throttle level
                                           times 1 - 0.6 t^2, t = throttle_fade_frame / (3 * throttle_fade_len)); 0
                                           after a reset */
    /* 0x241 */ u8 throttle_fade_len; /* the length of the throttle fade in frames (0: none); the game code only clears
                                         it (fzc_file.c copies it from a machine state file), so a fade runs only when a
                                         loaded state carries one */
    /* 0x242 */ u8 pad_242[2];
    /* 0x244 */ CarContactPoint contact_points[4];
    /* 0x3B4 */ CarWallCorner wall_corners[4]; /* one kind-4 effect each (effect_car.c) */
    /* 0x474 */ s8 player;           /* the controller port of the player who drives the machine (cars_create), -1: the
                                        computer drives it (-1 from coli_car_init on, and after car_hand_to_cpu: the
                                        debug keys, game.c at the goal); car_get_player; car_models_create counts the
                                        players' machines; car_emblem_view_setup takes the player's custom machine with
                                        it. phys.c: objects with PHYS_FLAG_COLI_P_CAR only collide with machines whose
                                        player is not -1 */
    /* 0x475 */ s8 camera_index;     /* the camera (screen) that follows the machine, -1: none (cars_create sets the
                                        screen slot; car_get_camera_index; live_camera.c and camera.c main_rel 0x6C88
                                        set 0 on the machine they follow and -1 on the one they left) */
    /* 0x476 */ u8 grip_hold_timer; /* grip_hold_len when the accelerator is pressed with the throttle above 0.1 on the
                                       ground, then counted down (coli_car_update_slide_flags); while it runs the
                                       contact points have the side slip limit 20 instead of grip_limit and the full
                                       side grip strength (coli_car_point_grip) */
    /* 0x477 */ u8 grip_hold_len;    /* CarParam.byte_params[CAR_PARAM_BYTE_GRIP_HOLD_LEN] (coli_car_set_param) */
    /* 0x478 */ f32 drag; /* the air drag of the frame (coli_car_apply_drag: 8 * speed^2, taken off the momentum; less
                             with the nose down in the air; 0 at rest); the body shakes by it
                             (coli_car_update_body_mtx); face.c (during the race): scales the random tilt of the pilot's
                             HUD face */
    /* 0x47C */ u32 frames_since_reset; /* 0 at a reset, + 1 every physics frame (coli_car_pre_update); nothing reads
                                           it */
    /* 0x480 */ u8 side_attack_timer;   /* the side attack (CAR_FLAG_SIDE_ATTACK, coli_car_update_attacks): 6 when it
                                           starts, counted down, the attack ends at 1 (set to 1 when a machine or wall
                                           hit of the frame before or the accelerator below 0.5 ends it early), 0
                                           without one; coli_car_apply_drive pushes the machine sideways at 6;
                                           CAR_FLAG_SPIN_ATTACK is cleared while it is not 0 */
    /* 0x481 */ u8 drive_frames; /* frames the machine has driven (+ 1 to 255 while CAR_FLAG_STARTED): 1 at the first
                                    accelerator press, 90 when coli_car_place starts it with a speed, 60 after a
                                    respawn, 0 after a reset. 0: the contact points do not grip (coli_car_update); below
                                    30 a spin kick every 6 frames, from 30 to 89 the turning is stopped
                                    (coli_car_update); below 90 the hover bob and lift settle and the contact points'
                                    springs reach further (coli_car_update_body_mtx, coli_car_point_suspension); above
                                    60 the spin attack (Z, car.c), the wall bounce only with CAR_FLAG_WALL_HIT and the
                                    up alignment after it (coli_car_wall_response) and the pitch in the air
                                    (coli_car_update_pitch) */
    /* 0x482 */ u8 ko_count;     /* the machines it destroyed in the race (coli_car_ko_bonus; car_get_ko_count, the
                                    result screens, the story mode); 0 only at a full reset */
    /* 0x483 */ u8 air_frames;   /* frames (at most 180) with all contact points off the ground (CAR_FLAG_AIRBORNE,
                                    coli_car_pre_update), 0 on landing; above 10 CAR_FLAG_AIRBORNE_LONG; above 60 the
                                    nose tips down faster (coli_car_update_pitch) */
    /* 0x484 */ CarCpu* cpu;
    /* 0x488 */ CarTrackQuery* track_queries[4];
    /* 0x498 */ CarCurveCache* curve_cache;
    /* 0x49C */ CarCourse* course;
    /* 0x4A0 */ Vec effect_point;    /* the point (0, 0.5, 0.5) of the machine in world space (car_update_effect_point);
                                        effect.c and effect_car.c start effects there (car_get_effect_point) */
    /* 0x4AC */ f32 last_damage;     /* the energy the last hit took (coli_car_damage, coli_car_wall_response,
                                        coli_car_hit_mines); while the machine flashes (car_set_glow_color) the flash is
                                        this bright (0.2..0.4) */
    /* 0x4B0 */ s16 strafe_roll;     /* the body's roll from the strafe (coli_car_update_body_mtx): an s16 angle of
                                        strafe_thrust_angle / 15 * -5 * strafe_bank * the speed (in 1000 km/h) degrees,
                                        added to the roll from the yaw spin; sound.c (main_rel 0xA3654): |strafe_roll|
                                        >= 100 above 100 km/h starts effect 0xA9091B00, below 100 stops it */
    /* 0x4B2 */ u8 dash_boost_count; /* + 1 (at most 100) for every dash plate boost (coli_car_drive_force with
                                        CAR_FLAG_DASH_START: coli_car_touch_zones sets it on a dash plate,
                                        coli_car_pre_update drops it after the first frame on one); the goal score
                                        gives 25 when it is 0 */
    /* 0x4B3 */ u8 retire_noted;     /* 1 once the machine is off the course or out of energy (coli_car_should_respawn:
                                        the announcement sound plays then for a player's machine a camera follows,
                                        outside some race kinds); 0 after a reset */
    /* 0x4B4 */ Vec ahead_dir; /* (10000, 0, 0) at the start of every physics frame (coli_car_pre_update); the direction
                                  (machine frame, normalised) to the first machine in front of it (z below -0.1)
                                  among those coli_car_collide_cars finds near enough to hit it in the frame (a later
                                  one only when it is less than 1 away, the length of the stored direction); while
                                  ahead_lock_timer runs only the machine ahead_index sets it. Read only to start the
                                  lock */
    /* 0x4C0 */ u8 ahead_lock_timer; /* 60 when ahead_dir holds a machine (length below 200) after the collisions and
                                        the machine is on the course with energy left (coli_car_post_update), then
                                        counted down (coli_car_pre_update) */
    /* 0x4C1 */ u8 ahead_index;       /* the index of the machine ahead_dir points at; 0xFF after a reset; read only by
                                         coli_car_watch_car_ahead */
    /* 0x4C2 */ u8 respawn_count;     /* + 1 per respawn (coli_car_update_respawn); 0 only at a full reset. game.c
                                         main_rel 0x2E3B4: the safe driving pilot points by it (1000 for 0, then -300,
                                         -400, -500; -1000 from 6 on) */
    /* 0x4C3 */ u8 strafe_tap; /* double tap detection of car_input_strafe_ramp: high nibble the direction
                                 (0x10 left, 0x20 right) of the last tap, low nibble a counter */
    /* 0x4C4 */ u8 unk_4C4;
    /* 0x4C5 */ u8 car_hit_grace_timer; /* 6 after a frame with a machine collision (CAR_FLAG_CAR_HIT), counted down
                                           (coli_car_pre_update); no damage from machine collisions while it runs
                                           (coli_car_collide_cars) */
    /* 0x4C6 */ u16 boost_lock_timer;   /* a player's boost button (CAR_FLAG_ACTION_Y) is dropped while it runs
                                           (coli_car_drive_force: 6 after a press, kept while the button is held);
                                           after a boost above 1200 km/h at least (speed - 1200) / 60 (at most 10) */
    /* 0x4C8 */ Vec car_hit_sweep_start; /* the position at the start of the physics frame (coli_car_pre_update; the
                                            position after a reset): coli_car_collide_cars sweeps the machine's sphere
                                            from it to pos */
    /* 0x4D4 */ f32 body_yaw_target; /* 0.75 * -(input_steer * steer_thrust_angle), degrees (coli_car_apply_drive); 0
                                        after a reset */
    /* 0x4D8 */ f32 body_yaw; /* while CAR_FLAG_STARTED (and not CAR_FLAG2_WRECK_BODY) it follows body_yaw_target by
                                 0.05 a frame and the body turns about y by it, in degrees (coli_car_update_body_mtx);
                                 camera.c turns by 0.4 of it */
    /* 0x4DC */ f32 boost_burn_factor; /* a running boost burns 1/6 * boost_burn_factor energy a frame
                                          (coli_car_drive_force); 1 after a reset; game.c main_rel 0x331EC (the catch-up
                                          of GameSettings flag 0x20000): 1.0 - 0.2 * the lead distance factor of the
                                          player's machine */
    /* 0x4E0 */ u16 wreck_kick_frames; /* 0: no wreck. A machine out of energy (CAR_FLAG_NO_INPUT, without
                                          CAR_FLAG_OUT_OF_RACE / CAR_FLAG_NOT_PLAYER / CAR_FLAG_RESTORE,
                                          coli_car_post_update) is a wreck: coli_car_wreck_kick sets 2 at the first
                                          kick, then + 1 per kick (only frames not in the air) to 240; while it is not 0
                                          coli_car_post_update runs coli_car_wreck_update. With CAR_FLAG_NO_INPUT: below
                                          120 coli_car_drive_force gives no force, the side grip is (it - 4) / 100 of
                                          itself, at most 0.05 (coli_car_point_grip), and the drag fades in from 4 to
                                          104 (coli_car_apply_drag); after 30 the body turns toward the course up
                                          (coli_car_wreck_kick); below 60 wreck_spin adds to wreck_turn; effect_car.c:
                                          below 50, a sliding machine without input also throws debris */
    /* 0x4E2 */ u8 pad_4E2[2];
    /* 0x4E4 */ Vec wreck_turn; /* the wreck's spin added up (coli_car_wreck_update, while wreck_kick_frames is below
                                   60); the body turns by it / the inertia about z, y and x (coli_car_update_body_mtx);
                                   0 after a reset */
    /* 0x4F0 */ Vec wreck_spin; /* the wreck's spin: the angular momentum plus the torque of the kick
                                   (coli_car_wreck_kick); 0 after a reset */
    /* 0x4FC */ u32 ground_zone_flags; /* the zone flags of the course below the machine (ColiWork.zone_flags,
                                          coli_car_probe_ground; 0 without one); coli_car_touch_zones acts on its
                                          bits */
    /* 0x500 */ Vec last_hit_push; /* the impulse of the last machine collision (coli_car_collide_cars) or the wall push
                                      of the last wall bounce (coli_car_wall_response); nothing reads it */
    /* 0x50C */ u8 ground_branch;  /* the track branch all four contact points are on (coli_car_ground_contact; kept
                                      while they differ); 4 after a reset; coli_car_hit_walls adds the bit 0x80000000 >>
                                      it to the flags of the wall corners' course tests on course 24 (while it is below
                                      4) and on track node ranges of courses 8, 16 and 28 */
    /* 0x50D */ u8 wreck_frames;   /* + 1 every wreck frame (coli_car_wreck_update) up to 60 (game mode 9) or 240; there
                                      a wreck that is not in the air stops and is drawn as the crash model from then on
                                      (SEL_MACHINE_MODEL_FLAG_WRECK); 0 after a reset. car_models_budget_lod: from
                                      0xF0 on the machine is drawn with model slot 3 (and counts 50 microseconds);
                                      game.c: 0xEF (without CAR_FLAG2_FALLEN) gives the wheel's
                                      WHEEL_FFB_INPUT_JOLT_B */
    /* 0x50E */ u8 cpu_takeover;   /* 1 when car_hand_to_cpu hands the machine to the computer: enemy_car_init then
                                      clears it instead of setting CAR_CPU_FLAG_START; cars_create clears it */
    /* 0x50F */ u8 no_probe_hold;  /* coli_car_hit_walls: 1 (on the ground, not in the air) once a track query's
                                      previous result has not all of the flags 0xF0000000; while it is 1 the contact
                                      points get CAR_CONTACT_FLAG_NO_PROBE; 0 when ground_proximity is 0 or the machine
                                      is in the air off COLI_SEG_FLAG_ROUND_CLOSED / ROUND_OPEN surfaces */
    /* 0x510 */ f32 car_hit_radius;    /* the radius of the machine's sphere against other machines
                                          (coli_car_collide_cars; with CAR_FLAG_NON_RACER 0.8 * it * the machine scale);
                                          2.0 after a reset */
    /* 0x514 */ u32 car_hit_skip_mask; /* bit 0x80000000 >> i: no collision response with machine i
                                          (coli_car_collide_cars) until the two are apart (the bit is cleared then); all
                                          bits set by the reset, every frame of a respawn and respawn_no_hit_timer
                                          after it */
    /* 0x518 */ f32 respawn_t;         /* 0..1: how far the respawn move has taken the machine from respawn_from_mtx to
                                          respawn_to_mtx (position lerp, rotation slerp; coli_car_update_respawn); +
                                          respawn_t_step every frame; 0 at the start of the move and after a reset */
    /* 0x51C */ f32 respawn_t_step;    /* added to respawn_t every frame of the move; it grows by 0.00049382716 a frame,
                                          except while respawn_timer is 60..104, where it shrinks by it */
    /* 0x520 */ Mtx respawn_from_mtx;  /* the orientation and position at the start of the respawn move (respawn_timer
                                          150; after a reset the reset transform); read during the move and when the
                                          machine is put down (coli_car_update_respawn) */
    /* 0x550 */ Mtx respawn_from_body_mtx; /* body_mtx at the start of the respawn move (after a reset the reset body
                                              transform); the body turns from it during the move; when the machine is
                                              put down the body gets it back just before the reset there replaces
                                              both */
    /* 0x580 */ f32 side_grip_force;       /* the sum of the contact points' side grip forces of the frame
                                              (coli_car_point_grip, 0.6 of a sliding point's), 0 at the start of the
                                              frame; 0.02 of it with CAR_FLAG_AIRBORNE_LONG, 0.04 while strafing
                                              (coli_car_update); game.c main_rel 0x32A40: the force feedback's steer
                                              force (WheelFfbInput.side_grip_force) */
    /* 0x584 */ f32 coli_radius; /* radius of the course collision sphere (stcoli.c coli_course_hit) */
    /* 0x588 */ f32 half_width;  /* the largest |x| of the wall corners' local positions, at least 1 (coli_car_init);
                                    coli_course_hit copies it to ColiWork.car_half_width */
    /* 0x58C */ u32 flags2;      /* the second flag word, CAR_FLAG2_* (car_get_flags2) */
    /* 0x590 */ u8 control_mode; /* how the player's controls are read (car_calc_event: 1 direct, 2/3 with
                                   g_car_strafe_ramp the strafe ramp, 4 always the ramp, else none); game.c
                                   sets it (main_rel 0x3BB0) */
    /* 0x591 */ u8 unk_591;
    /* 0x592 */ u8 ko_frames; /* 1 at a knock-out while it is 0 (coli_car_ko_bonus), then + 1 every frame to 120 and
                                 back to 0 (coli_car_pre_update); nothing else reads it */
    /* 0x593 */ u8 no_damage_timer; /* 60 when a hit destroys the machine (coli_car_damage, coli_car_wall_response,
                                       coli_car_hit_mines), counted down (coli_car_pre_update); no damage while it
                                       runs */
    /* 0x594 */ Mtx respawn_to_mtx;  /* the transform on the track centre the respawn move takes the machine to
                                        (car_place_on_track_center at respawn_timer 150, coli_car_update_respawn); after
                                        a reset the reset transform; camera.c puts the eye behind it */
    /* 0x5C4 */ Quaternion body_rotation; /* the body's rotation against the machine (body_yaw, the roll from the strafe
                                             and the yaw spin, the pitch from local_push_z and the roll from
                                             local_push_x, the hover bob's roll), turned 0.2 a frame toward the new one
                                             (coli_car_update_body_mtx; not while CAR_FLAG2_WRECK_BODY); (0, 0, 0, 1)
                                             after a reset */
    /* 0x5D4 */ f32 bob_level; /* the size of the hover bob: (2 - throttle_level) / 2 (0 above 2; less over the first 90
                                  drive_frames), followed by 0.05 a frame (coli_car_update_body_mtx); 0 after a reset */
    /* 0x5D8 */ u8 respawn_no_hit_timer; /* 60 every frame of a respawn, then counted down: car_hit_skip_mask stays all
                                            set while it runs (coli_car_update_respawn) */
    /* 0x5D9 */ u8 fallen_frames; /* game.c main_rel 0x32200 (game_car_stopped): frames counted (at most 60) for a
                                     player's machine that stopped racing with CAR_FLAG2_FALLEN (it fell off the
                                     course, coli_car_fall_off, or into a destroying surface, coli_car_destroy); after
                                     60 its player's bit in s_game_players_fallen; 0 after a reset */
    /* 0x5DA */ u16 energy_max;   /* the maximum energy: 100 (coli_car_init); the energy is kept at most at it, a hit
                                     takes at most 1.01 of it, a reset fills it, a respawn gives at least half of it;
                                     the story scripts set it and fill energy up to it (story_script_action) */
    /* 0x5DC */ u8 unused_5DC[4]; /* not used by the game */
    /* 0x5E0 */ Mtx view_orientation; /* the machine's orientation turned about x by the pitch of its contact points
                                         (coli_car_update_view_orientation, at every body update and the reset); read
                                         only by camera.c, which eases its machine orientation toward it
                                         (car_get_view_orientation) */
    /* 0x610 */ f32 side_attack; /* CAR_FLAG_SIDE_ATTACK: its strength (-1..1) */
    /* 0x614 */ s8 side_attack_dir; /* CAR_FLAG_SIDE_ATTACK: 1 right, -1 left */
    /* 0x615 */ u8 unused_615[7];   /* not used by the game */
    /* 0x61C */ u32 ground_hit_flags; /* the flags of the course hit below the machine (ColiWork.hits[3].flags,
                                         coli_car_probe_ground; 0 without one); coli_car_hit_walls tests
                                         COLI_SEG_FLAG_ROUND_CLOSED / ROUND_OPEN */
} Car; /* size = 0x620 (console) */

/* One racer of g_car_race_info. */
typedef struct CarRaceInfoEntry {
    /* 0x0 */ struct CustomMachine* custom; /* the racer's custom machine (the winning module's mode 0xE:
                                               car.c 0x82C70 shows its emblems) */
    /* 0x4 */ u8 pilot;     /* the racer's pilot (0..40; the interview module interviews entries[0]) */
    /* 0x5 */ u8 machine;   /* the racer's machine (>= 41: a custom machine, `custom`) */
    /* 0x6 */ u8 color_bit; /* 1 << colour variant of the machine */
    /* 0x7 */ u8 unused_7;  /* not used by the game */
} CarRaceInfoEntry; /* size = 0x8 (console) */

#define CAR_RACE_INFO_ENTRY_NUM 31

/* g_car_race_info (0x198 bytes, car.c .bss): race information also read by the winning
 * module. A field the game does not use is unused_<offset>. */
typedef struct CarRaceInfo {
    /* 0x000 */ CarRaceInfoEntry entries[CAR_RACE_INFO_ENTRY_NUM];
    /* 0x0F8 */ u8 main_player_rank; /* the main player's cup rank (GameRacerResult.prev_rank; game.c main_rel
                                        0x2DE00 copies his result over 0xF0..0x18F on the console, natively to
                                        g_game_main_player_result, and stores this byte itself); game mode 0xE: the
                                        racer whose emblems are shown (>= 3: entries[main_player_rank] for a single
                                        racer, else the racer of each view) */
    /* 0x0F9 */ u8 result_tail[0x97]; /* the rest of the main player's GameRacerResult on the console (copied over
                                         0xF0..0x18F with main_player_rank); natively it is in
                                         g_game_main_player_result and this is not used */
    /* 0x190 */ u8 next_mode; /* the mode the interview module switches to when it ends (MD_*) */
    /* 0x191 */ u8 winning_flags; /* WINNING_RACE_INFO_VS (0x2): the multi-player podium (game.c when a VS battle
                                     ends with points; live_camera.c then uses the multi-player winning camera
                                     tables) */
    /* 0x192 */ u8 vs_players;    /* the players on the multi-player podium, 2..4 (live_camera.c table
                                     livecam_stage_50_<n>p.bin; the winning module's debug menu "SEQ: GC VS" cycles
                                     it through 1..4) */
    /* 0x193 */ u8 unused_193; /* not used by the game */
    /* 0x194 */ u8 racer_at_rank[4]; /* the player on each place of the Grand Prix (game.c stores it with the entries
                                        when a cup ends with the winning scene) */
} CarRaceInfo; /* size = 0x198 (console) */

extern CarRaceInfo g_car_race_info;

/* Car.flags bits (car_get_flags). At the start of every frame coli_car_pre_update (stcoli.c) clears the bits that
 * hold for one frame: CAR_FLAG_AIRBORNE, CAR_FLAG_AIRBORNE_LONG, CAR_FLAG_LANDED, CAR_FLAG_NEW_LAP,
 * CAR_FLAG_BURNER_FLASH, CAR_FLAG_BURNER_FLASH_LONG, CAR_FLAG_DASH_START and CAR_FLAG_JUST_FELL; at its end
 * coli_car_update clears CAR_FLAG_BRAKE, CAR_FLAG_ACCEL_PRESSED, CAR_FLAG_WALL_HIT, CAR_FLAG_WALL_PUSH and
 * CAR_FLAG_CAR_HIT. */
/* the machine is restored: when it falls off the course or runs out of energy it is put back on the course
 * (coli_car_should_respawn lets coli_car_post_update start Car.respawn_timer only with it or, off the course, with
 * CAR_FLAG_FINISHED) instead of being lost: a player's machine without energy is not kicked as a wreck, the
 * machine does not explode or throw debris (effect_car.c) and its camera does not change to the fall camera.
 * game.c sets it every frame with the menus' "Restore" setting (GAME_SETTINGS_FLAG_RESTORE), when the machine's
 * result is stored at the goal, and at the race result for a machine whose result is stored; car_calc_event sets
 * it while the race rules are off (car_set_race_rules(0), which nothing calls in this version); the arcade
 * sequences of winning.c set it. A reset clears it; the reset at the end of a respawn keeps it */
#define CAR_FLAG_RESTORE 0x00000001u
/* all four contact points are off the ground this frame (coli_car_pre_update): no object is touched, the camera
 * drifts and sinks, car_course_update does not record the last safe position */
#define CAR_FLAG_AIRBORNE 0x00000002u
/* airborne for more than 10 frames (Car.air_frames; coli_car_pre_update): 0.02 x the side grip force; the ghost
 * recording keeps the frames around its first 3 frames (ghost.c) */
#define CAR_FLAG_AIRBORNE_LONG 0x00000004u
/* spin attack requested (Z with the stick out, or the strafe input of both sides) */
#define CAR_FLAG_SPIN_ATTACK 0x00000008u
/* the first frame on the ground after frames in the air (coli_car_pre_update): the landing sparks, the yaw
 * inertia of a landing, a wall push in that frame shakes the controller; a fast machine makes the ghost recording
 * keep the frame */
#define CAR_FLAG_LANDED 0x00000010u
/* a boost runs (coli_car_drive_force sets it while Car.boost_timer runs and clears it when the boost ends): the
 * boost flame and arcs, the burners' boost state, the wider camera; the wings of the Rainbow Phoenix open */
#define CAR_FLAG_BOOSTING 0x00000020u
/* the player's PAD_CONTROL_ACTION_Y was pressed this frame */
#define CAR_FLAG_ACTION_Y 0x00000040u
/* the machine gets no controls (all inputs 0) */
#define CAR_FLAG_NO_INPUT 0x00000080u
/* CAR_PARAM_BYTE_FLAG_NO_SCRAPE_CAMERA of the machine's parameters (CarParam.byte_params[CAR_PARAM_BYTE_FLAGS];
 * coli_car_set_param sets or clears it): the chase camera does not turn toward the direction the machine moves in
 * while a contact point scrapes (camera.c, its only reader) */
#define CAR_FLAG_NO_SCRAPE_CAMERA 0x00000100u
/* not a player's machine (set with CAR_FLAG_CPU; sound.c: the first machine without it is the leader) */
#define CAR_FLAG_NOT_PLAYER 0x00000200u
/* the machine has started to drive: set by the first accelerator input above 0.3 (coli_car_drive_force, which
 * starts Car.drive_frames), by a hit of another machine (both machines), by a placement with speed
 * (coli_car_place), at the end of a respawn, for a ghost and for the racers of the arcade sequences (winning.c).
 * With it Car.drive_frames counts, the machine steers, yaws its body and is kicked into its start spin; story mode
 * places such a machine 1.0 high instead of 0.1 (car_place_on_course) */
#define CAR_FLAG_STARTED 0x00000400u
/* car_course_update: the machine is far from (or 200 below) the checkpoints of the track nodes around its own (it
 * fell off the course) */
#define CAR_FLAG_OFF_COURSE 0x00000800u
/* braking (brake input above 0.1, or the strafe input of both sides) */
#define CAR_FLAG_BRAKE 0x00001000u
/* PAD_CONTROL_ACCEL_FULL was pressed this frame */
#define CAR_FLAG_ACCEL_PRESSED 0x00002000u
/* strafing (|Car.input_strafe| > 0.3; cleared when |Car.input_steer| < 0.1; coli_car_update_slide_flags) */
#define CAR_FLAG_STRAFING 0x00004000u
/* the machine is held in place: before the start (car_hold_all sets it for every machine, car_release_all clears
 * it when the race starts; the arcade sequences of winning.c do the same) and during the last 20 frames of a
 * respawn. While it is set the machine gets no steering, pitch, brake or strafe input and no attack or boost
 * (coli_car_pre_update), its speed is 0, the accelerator charges Car.start_boost_charge instead of driving, and
 * the computer waits for its start delay (enemy_ctrl.c) */
#define CAR_FLAG_HELD 0x00008000u
/* the machine crossed the goal after its last lap (coli_car_goal_score sets it and gives the finish points): no
 * goal check any more (car_update_event); car_get_alpha does not fade the machine near the camera */
#define CAR_FLAG_FINISHED 0x00010000u
/* side attack requested (Car.side_attack, side_attack_dir) */
#define CAR_FLAG_SIDE_ATTACK 0x00020000u
/* car_course_update: the machine started a new lap */
#define CAR_FLAG_NEW_LAP 0x00040000u
/* the burners flash for 30 frames (burner.c; sound.c's sound_car_state_se plays 0xA9091400 with it; and spawn an
 * effect of kind 6 at each burner on a single screen that follows the machine): set in a frame with
 * CAR_FLAG_ACCEL_PRESSED (coli_car_update) and when a charged start boost is released; never while CAR_FLAG_HELD */
#define CAR_FLAG_BURNER_FLASH 0x00080000u
/* like CAR_FLAG_BURNER_FLASH for 60 frames, and the burners flare more (BURNER_STATE_FLASH): set when a charged
 * start boost is released (coli_car_drive_force) and by the arcade sequences of winning.c */
#define CAR_FLAG_BURNER_FLASH_LONG 0x00100000u
/* the running boost came from a dash plate: set by the touch of a dash plate (coli_car_touch_zones), cleared when
 * a boost of the boost button starts, when the boost ends and by a wall hit. With it a boost on top of a running
 * one earns 20 points instead of 10, the pitch input is not doubled, and the boost is cut to half a boost's length
 * when the energy runs out; the wings of the Rainbow Phoenix open in 44 frames instead of 89 */
#define CAR_FLAG_DASH_BOOST 0x00200000u
/* the first frame on a dash plate (set by the touch, cleared again when the machine was on a plate in the frame
 * before): coli_car_drive_force starts the dash boost; the arcs restart, the camera widens, the wheel bumps */
#define CAR_FLAG_DASH_START 0x00400000u
/* hit a wall this frame (coli_car_wall_response: a push with a hit of coli_car_hit_walls; also set when the machine
 * falls off, coli_car_fall_off): the machine's glow flashes, a side attack ends, a dash boost ends; the replay
 * marks the frame */
#define CAR_FLAG_WALL_HIT 0x00800000u
/* pushed out by a wall this frame without a hit of coli_car_hit_walls (coli_car_wall_response): no collision
 * sparks */
#define CAR_FLAG_WALL_PUSH 0x01000000u
/* hit another machine this frame (coli_car_collide_cars sets it on both): the machine's glow flashes, a side
 * attack ends */
#define CAR_FLAG_CAR_HIT 0x02000000u
/* driven by the computer (Car.cpu, enemy_ctrl.c) */
#define CAR_FLAG_CPU 0x04000000u
/* the machine is out of the race for good: game.c sets it for a player's machine that stopped racing
 * (game_car_stopped) and stcoli.c for a machine without energy that came to a stop (coli_car_post_update). No
 * goal check (car_update_event), no lap distance, ranked behind the racing machines (CAR_RANK_GROUP_STOPPED) */
#define CAR_FLAG_OUT_OF_RACE 0x08000000u
/* the race is over for the machine without a finish (game.c: for a player's machine when the time limit ran out,
 * game_car_hook and game_car_is_out; for every machine with GAME_SETTINGS_FLAG_ALL_OUT; cleared while time is
 * left): it is never put back on the course (coli_car_should_respawn), touches no zones, a respawn ends at once, and
 * the HUD shows
 * no course-out countdown */
#define CAR_FLAG_RACE_OVER 0x10000000u
/* not one of the racers (never set in this version; only a loaded .fzc machine file could bring it): always ranked
 * last (CAR_RANK_GROUP_LAST), car_update_event does not record its position, car_set_glow_color leaves its colours
 * alone, other machines collide with 0.8 x its size, and with a rolling start it gets no accelerator */
#define CAR_FLAG_NON_RACER 0x20000000u
/* the machine fell off the course or into a destroying surface in this frame (coli_car_fall_off, coli_car_destroy;
 * for one frame, the lasting state is CAR_FLAG2_FALLEN): with CAR_FLAG_RESTORE the respawn starts at once
 * (coli_car_should_respawn, Car.respawn_timer 180); without it the machine explodes (effect_car.c) */
#define CAR_FLAG_JUST_FELL 0x40000000u
/* CAR_PARAM_BYTE_FLAG_02 of CarParam.byte_params[CAR_PARAM_BYTE_FLAGS] (coli_car_set_param sets or clears it);
 * nothing reads it */
#define CAR_FLAG_80000000 0x80000000u

/* Car.flags2 bits (car_get_flags2). */
/* the machine was in a pit area during the race (set with CAR_FLAG3_PIT; the only bit coli_car_reset(car, FALSE)
 * keeps): no 40 points at the goal (coli_car_goal_score) and no 1000 special points in the result (game.c) */
#define CAR_FLAG2_USED_PIT 0x00000001u
/* the machine was thrown up: set by the push of a jump plate (coli_car_apply_drive, CAR_FLAG3_JUMP_PLATE) and by
 * a kick of a wreck (coli_car_wreck_kick), cleared on the ground. While it is set no jump plate is touched again
 * and the steering does not pitch the machine */
#define CAR_FLAG2_LAUNCHED 0x00000002u
/* the strafe input was read through car_input_strafe_ramp this frame */
#define CAR_FLAG2_STRAFE_RAMP 0x00000004u
/* coli_car_update ran the machine's physics this frame (clear while a respawn moves the machine instead):
 * car_update_event then runs the wall response and the rest of the frame for it, coli_car_post_update does
 * nothing without it */
#define CAR_FLAG2_PHYSICS_RAN 0x00000008u
/* the machine fell off the course or into a destroying surface (coli_car_fall_off, coli_car_destroy, which do
 * their work only once by it; CAR_FLAG_JUST_FELL marks the frame). No collisions with other machines, no wreck
 * state, game.c counts Car.fallen_frames and takes the machine out of the race, bg_cas.c draws no emblems on it */
#define CAR_FLAG2_FALLEN 0x00000010u
/* the wreck was kicked for more than 30 frames (Car.wreck_kick_frames; coli_car_wreck_kick): the kick turns
 * Car.body_mtx towards the course up vector itself and coli_car_update_body_mtx keeps that matrix */
#define CAR_FLAG2_WRECK_BODY 0x00000020u
/* Time Attack: the run no longer counts (game.c game_car_update / game_car_hook make the race a plain one): set
 * before the goal when the energy is above 100 or above the last frame's, or when a boost burns at exactly 100
 * energy outside a pit area */
#define CAR_FLAG2_TIME_ATTACK_VOID 0x00000040u
/* the machine is a wreck: out of energy it came to a stop (coli_car_post_update, coli_car_wreck_update; set with
 * SEL_MACHINE_MODEL_FLAG_WRECK of its model): more fire, smoke and debris (effect_car.c) */
#define CAR_FLAG2_WRECK 0x00000080u
/* the frame the machine became a wreck (set with CAR_FLAG2_WRECK, cleared by the next coli_car_pre_update): the
 * explosion of effect_car.c */
#define CAR_FLAG2_WRECK_EXPLODE 0x00000100u
/* CAR_FLAG3_DAMAGE of this frame came from walls (coli_car_hit_walls, or three contact points on walls in
 * coli_car_ground_contact; cleared by the next coli_car_pre_update): a machine without controls then falls off
 * (coli_car_post_update calls coli_car_fall_off) */
#define CAR_FLAG2_WALL_DAMAGE 0x00000200u

/* Car.flags3 bits (car_get_flags3): what the machine touches this frame. coli_car_pre_update clears the word and
 * coli_car_touch_zones sets the bits from the objects touched (coli_course_touch_objects kinds) and the zone flags
 * of the ground (Car.ground_zone_flags). */
/* a damaging surface (object kind 0x80 or zone 0x20000; also the walls, see CAR_FLAG2_WALL_DAMAGE):
 * coli_car_post_update damages the machine by 1/3 every frame */
#define CAR_FLAG3_DAMAGE 0x02000000u
/* a jump plate (object kind 0x10): an upward push of 1.13 x the speed (coli_car_apply_drive) */
#define CAR_FLAG3_JUMP_PLATE 0x04000000u
/* a pit area (object kind 0x2 or zone 0x100000; not for a machine without controls): the energy refills by 1.11
 * per frame (coli_car_pre_update); the repair glow and flares (effect_car.c) */
#define CAR_FLAG3_PIT 0x08000000u
/* a dash plate (object kind 0x8; set with CAR_FLAG_DASH_BOOST | CAR_FLAG_DASH_START) */
#define CAR_FLAG3_DASH_PLATE 0x10000000u
/* dirt (object kind 0x40 or zone 0x40000; not while CAR_FLAG_BOOSTING): twice the side grip, 5 x the grip of the
 * drive force, the body jitters, the dirt patches of effect_car.c (ET_CAR_DIRT), the wheel rumbles */
#define CAR_FLAG3_DIRT 0x20000000u
/* hit a mine (coli_car_hit_mines; nothing reads it) */
#define CAR_FLAG3_MINE_HIT 0x40000000u
/* a slippery surface (object kind 0x20 or zone 0x80000): 0.003 x the side grip (coli_car_point_grip) */
#define CAR_FLAG3_SLIPPERY 0x80000000u

/* The strafe tap state (Car.strafe_tap) of car_input_strafe_ramp. */
#define CAR_STRAFE_TAP_LEFT 0x10
#define CAR_STRAFE_TAP_RIGHT 0x20
#define CAR_STRAFE_TAP_DIR_MASK 0xF0
#define CAR_STRAFE_TAP_COUNT_MASK 0x0F
#define CAR_STRAFE_TAP_WINDOW 0xA /* the counter a new tap starts with; a second tap while it is below 9
                                     is a side attack */

/* Model slot (SelMachineModel.model_slot) that draws nothing (car_model_select_lod: too small or not visible). */
#define CAR_LOD_NONE 5

/* The per-machine hook car.c calls with the machine (main_rel 0x83858; game.c installs main_rel
 * 0x331EC with car_set_hook). */
typedef void (*CarHookFunc)(Car* car);

/* A colour patch of a machine's material (g_car_color_patches; the lists end with mat_id -1). Only the car
 * colour change module (fze.car_colchg.rel) uses them: it edits `color` and blinks it while a patch is chosen. */
typedef struct CarColorPatch {
    /* 0x0 */ s16 mat_id; /* the material; -1 ends the list */
    /* 0x2 */ u8 pad_2[2];
    /* 0x4 */ u32 unused_4; /* not used by the game (0xRRGGBBxx: the same value as color in every list) */
    /* 0x8 */ u32 color; /* 0xRRGGBBxx */
} CarColorPatch; /* size = 0xC */

/* g_car_color_patches (main_rel .data 0x1FB6C, 82 pointers, in car.c's .data after the pose functions): per
 * machine a list of colour patches (main_rel .data 0x1F644-0x1FB6B, for each machine its set 0 list, then its
 * set 1 list). Only set 0 is used (the car_colchg module); most lists are empty, set 0 of machine 0x0F has
 * {3, 0, 0} and of machine 0x11 has patches 0..12 (all 0), set 1 of machine 0x0F {3, 0xFF000000, 0xFF000000}
 * and of 0x11 patches 0..12 (0xFFFFFF00). Defined in car.c with its lists. */
#define CAR_COLOR_PATCH_SET_NUM 2
extern CarColorPatch* g_car_color_patches[CAR_COLOR_PATCH_SET_NUM][CARDATA_MACHINE_NUM];

/* ---- car.c functions (main_rel 0x7F254-) ---- */
struct CarEmblemSet* car_emblem_load(struct CustomMachine* custom, s16 mask);
void car_emblem_free(struct SelMachineModel* model);
SelCustomView* car_get_emblem_view(u8 index);
char* car_get_display_name(s16 machine, s16 language, char* buf);
char* car_get_file_name(s16 machine, char* buf, s32 common);
char* car_get_tpl_name(s16 machine, char* buf, u8 color, s32 common);
void car_model_free(struct SelMachineModel* model);
void car_model_unload(struct SelMachineModel* model);
void car_models_free(struct SelMachineModel* models, s8 count);
void car_models_free_all(struct SelMachineModel* models);
u32 car_models_get_file_size(CarModelParams* params, s8 count);
void car_model_preload(CarModelParams* params);
void car_preload_common_tex(void);
void car_preload_crash_model(void);
void car_model_params_init(s8 machine, CarModelParams* params);
void car_model_params_init_cpu(s16 machine, CarModelParams* params);
void car_model_params_init_player(s16 machine, CarModelParams* params);
void car_gma_bind_common_tex(Gma* gma);
void car_get_common_file_name(s16 machine, char* buf);
void car_model_load(CarModelParams* params, struct SelMachineModel* model);
void car_model_load_ex(CarModelParams* params, struct SelMachineModel* model, s32 keep_copies);
void car_models_load(struct SelMachineModel* models, CarModelParams* params, s8 count);
s16 car_model_load_from_archive(s16 machine, s32 cpu, s32 common, struct SelMachineModel* model);
void car_model_free_archive(s16 archive, struct SelMachineModel* model);
void car_emblem_load_models(CarEmblemSet* set, s16 machine, s16 mask);
void car_emblem_free_models(CarEmblemSet* set);
void car_model_change_color(struct SelMachineModel* model, s16 cur, s16 color);
void car_model_change_color_bits(struct SelMachineModel* model, u8 cur_bit, u8 color_bit);
s8 car_model_get_part_count(struct SelMachineModel* model, s8 slot);
s32 car_get_gma_mask(s32 kind);
void car_set_hook(CarHookFunc func);
void car_hold_all(void);
void car_release_all(void);
void car_get_port_players(s8* out);
void car_set_player(u8 player, s8 port, s8 slot);
void car_models_load_race(CarModelParams* params, u32 count, s32 from_archives);
void car_models_create(EventList* calc_list, EventList* draw_list, CarModelParams* params, u32 count,
                       s32 from_archives);
void car_emblem_view_setup(EventList* list, u8 index, struct SelMachineModel* model, SelCustomView* views,
                           u8 player_num);

/* ---- car.c functions (main_rel 0x82EDC-0x864E8) ---- */
struct GameSettings; /* main/game_c.h */

/* A function car_update_event calls with the race set-up (main_rel 0x8B8A4 / 0x8B9B8). */
typedef void (*CarSettingsFunc)(struct GameSettings* settings);

CarParam* car_get_param(s16 port, s16 machine, CarParam* out);
Car* cars_create(EventList* calc_list, EventList* draw_list, CarModelParams* params, u32 count);
void car_events_init(struct GameSettings* settings, EventList* list, CarHookFunc update_func);
void car_set_race_rules(s32 on);
void car_input_strafe_ramp(Car* car);
void car_calc_event(void* arg);
void car_update_effect_point(Car* car);
s8 car_model_select_lod(struct SelMachineModel* model, f32 scale);
f32 car_model_get_screen_size(struct SelMachineModel* model, s16 slot, u8 custom, f32 scale);
s8 car_model_find_slot(struct SelMachineModel* model, s8 dir, s8 slot, u8* skipped);
s8 car_model_find_slot_near(struct SelMachineModel* model, s8 slot);
f32 car_model_get_alpha(struct SelMachineModel* model);
s8 car_model_get_lod(struct SelMachineModel* model);
s8 car_is_facing_camera(Car* car);
struct CustomMachine* car_get_custom_machine(Car* car);
u8 car_get_debug_cpu_car(s16 port);
s16 car_get_crash_model_index(s16 machine, s16 count);
void car_disp_event(void* arg);
void car_update_event(void* arg);
void cars_free(void);
void car_models_destroy(void);
void cars_destroy(void);
void car_set_grid_settings(struct GameSettings* settings);
int car_grid_compare(const void* a, const void* b);
void car_grid_place_all(f32 speed);
void car_grid_mtx(s32 grid_pos, f32 start_width);
void car_place(Car* car, f32 speed);
void car_place_on_course(Car* car, s32 node, f32 speed, f32 x, f32 y, f32 z);
void car_grid_place_all_still(void);
void car_grid_place_all_speed(f32 speed);
void cars_cpu_reset(void);
s32 car_get_main_player(void);
Car* car_get_cars(void);
Car* car_get(s32 index);
CarCourse* car_get_course(s32 index);
void car_get_up(s32 index, Vec* out);
void car_get_pos(s32 index, Vec* out);
void car_get_orientation(s32 index, Mtx out);
void car_get_view_orientation(s32 index, Mtx out);
void car_get_transform(s32 index, Mtx out);

/* ---- car.c functions (main_rel 0x864E8-0x8A168) ---- */

/* A function that poses the extra part models of one machine (SelMachineModel.part_mtxs; car.c's table of them per
 * machine id, called by car_model_draw). */
typedef void (*CarPoseFunc)(struct SelMachineModel* model);

u32 car_get_flags(s32 index);
u32 car_get_flags2(s32 index);
u32 car_get_flags3(s32 index);
f32 car_get_speed(s32 index);
f32 car_get_throttle_level(s32 index);
f32 car_get_camera_turn_follow(s32 index);
f32 car_get_camera_up_follow(s32 index);
void car_get_prev_pos(s32 index, Vec* out);
u8 car_get_num(void);
u8 car_get_camera_index(s32 index);
u16 car_get_respawn_timer(s32 index);
u8 car_get_player(s32 index);
s8 car_get_machine(s8 index);
s8 car_find_player_car(s8 player);
s32 car_any_point_scraping(s32 index);
void car_get_effect_point(s32 index, Vec* out);
f32 car_get_energy(s32 index);
u8 car_get_course_rank(s32 index);
u8 car_get_grid_pos(s32 index);
s16 car_get_camera_course_lock(s32 index);
struct SelMachineModel* car_model_find_machine(s8 machine);
struct SelMachineModel* car_model_get(s8 index);
/* port: the measured model draw times all set to one value (the state log, docs/TESTING.md) */
void car_set_lod_costs(u16 cost);
/* port (0.4.0, development check "!expect-lod-costs"): the entries of the measured draw times table that are not 0,
 * and the largest one (microseconds) */
void car_port_lod_cost_stats(u32* nonzero, u32* largest);
/* port (0.4.0, the shadow quality option): every machine's shadow texture is drawn again at the next frame (by the
 * game's own CarShadowPreRend event, shadowmap.c), e.g. after the player changed the shadow quality; nothing without
 * machines. Not in the original. */
void car_port_shadows_redraw(void);
struct SelMachineModel* car_model_find_player(s8 player);
void car_get_course_forward(s32 index, Vec* out);
void car_get_course_up(s32 index, Vec* out);
u8 car_get_ko_count(s32 index);
f32 car_get_alpha(Car* car);
void car_set_glow_color(Car* car);
void car_flash_timers_clear(void);
void car_model_draw(struct SelMachineModel* model, s8 slot, struct SelMachineModel* src, s16 posed, u8 color,
                    f32 alpha);
void car_model_draw_body(struct SelMachineModel* model, s8 slot, f32 alpha);
void car_model_draw_parts(struct SelMachineModel* model, const struct SelMachineModel* src, s8 slot, s32 opaque,
                          f32 alpha);
void car_model_draw_parts_alpha(struct SelMachineModel* model, const struct SelMachineModel* src, s8 slot, f32 alpha);
void car_model_draw_parts_opaque(struct SelMachineModel* model, const struct SelMachineModel* src, s8 slot, f32 alpha);
void car_model_pose_parts_rest(struct SelMachineModel* model, const struct SelMachineModel* src);
void car_pose_rgaze(struct SelMachineModel* model);
void car_pose_wcat(struct SelMachineModel* model);
void car_pose_gfox(struct SelMachineModel* model);
void car_pose_itiger(struct SelMachineModel* model);
void car_pose_fsting(struct SelMachineModel* model);

void car_pose_wgoose(struct SelMachineModel* model);
void car_pose_bfalcon(struct SelMachineModel* model);
void car_pose_dclaw(struct SelMachineModel* model);
void car_pose_gstar(struct SelMachineModel* model);
void car_pose_lwy(struct SelMachineModel* model);
void car_pose_mwolf(struct SelMachineModel* model);
void car_pose_spira(struct SelMachineModel* model);
void car_pose_danc(struct SelMachineModel* model);
void car_pose_arobin(struct SelMachineModel* model);
void car_pose_bfang(struct SelMachineModel* model);
void car_pose_sphan(struct SelMachineModel* model);
void car_pose_gpan(struct SelMachineModel* model);
void car_pose_hspeed(struct SelMachineModel* model);
void car_pose_sang(struct SelMachineModel* model);
void car_pose_kmete(struct SelMachineModel* model);
void car_pose_qmete(struct SelMachineModel* model);
void car_pose_tnori(struct SelMachineModel* model);
void car_pose_nthun(struct SelMachineModel* model);
void car_pose_wboar(struct SelMachineModel* model);
void car_pose_hhawk(struct SelMachineModel* model);
void car_pose_wwasp(struct SelMachineModel* model);
void car_pose_mty(struct SelMachineModel* model);
void car_pose_mhurr(struct SelMachineModel* model);
void car_pose_cbear(struct SelMachineModel* model);
void car_pose_bbull(struct SelMachineModel* model);
void car_pose_darks(struct SelMachineModel* model);
void car_pose_fats(struct SelMachineModel* model);
void car_pose_scarp(struct SelMachineModel* model);
void car_pose_pinks(struct SelMachineModel* model);
void car_pose_mgull(struct SelMachineModel* model);
void car_pose_srat(struct SelMachineModel* model);
void car_pose_smoon(struct SelMachineModel* model);
void car_pose_prabbit(struct SelMachineModel* model);
void car_pose_gtaxi(struct SelMachineModel* model);
void car_pose_rrock(struct SelMachineModel* model);
void car_pose_rainp(struct SelMachineModel* model);
void car_time_copy(CarTime* dst, const CarTime* src);
void car_time_clear(CarTime* time);
void car_place_on_track(Car* car, const f32* x, const f32* z);
void car_place_on_track_center(Car* car);

/* ---- car.c functions (main_rel 0x8A190-0x8E480; car.c ends at 0x8E4A4, the code after it is rob.c) ---- */
struct AvdispMatCallbackArgs; /* dol/avdisp_mat.h */

/* Number of pairs of machines (CAR_RACER_MAX * (CAR_RACER_MAX - 1) / 2): the entries of the per-pair tables of
 * car_rank_update (car_pair_get_distance, car_pair_get_lateral). */
#define CAR_PAIR_NUM 435

/* car_pilot_get_flags: the flags of a pilot (0..40). */
#define CAR_PILOT_FLAG_DEFAULT 0x80000000u /* unlocked from the start (progress_unlock_default_pilots) */
#define CAR_PILOT_FLAG_SHOWN 0x40000000u   /* shown on the machine maps while still locked (car_pilot_is_shown) */
#define CAR_PILOT_FLAG_SHOP 0x20000000u    /* sold in the shop from a new game on (progress_add_default_pilots) */
#define CAR_PILOT_FLAG_AX 0x10000000u      /* an F-Zero AX pilot (progress_add_ax_pilots, bg_aur.c) */

void car_course_update_simple(Car* car, s32 reset);
void car_course_update(Car* car, s32 reset, struct GameSettings* settings);
void car_rank_reset(void);
void car_rank_init(struct GameSettings* settings);
void car_rank_update(struct GameSettings* settings);
u8 car_get_players_best_rank(void);
u8 car_get_players_worst_rank(void);
f32 car_get_players_best_distance(void);
f32 car_get_players_worst_distance(void);
f32 car_get_course_forward_x(s32 index);
f32 car_get_course_forward_y(s32 index);
f32 car_get_course_forward_z(s32 index);
f32 car_get_course_up_x(s32 index);
f32 car_get_course_up_y(s32 index);
f32 car_get_course_up_z(s32 index);
f32 car_get_course_half_width(s32 index);
s32 car_get_lap(s32 index);
s32 car_get_seg_count(s32 index);
s32 car_get_seg_index(s32 index);
s32 car_get_track_node(s32 index);
f32 car_get_track_t(s32 index);
s32 car_get_followed_node(s32 index);
s32 car_get_searched_node(s32 index);
f32 car_get_distance(s32 index);
f32 car_get_lap_length(s32 index);
f32 car_get_lap_distance(s32 index);
u8 car_get_rank(s32 index);
u8 car_get_course_unk_116(s32 index);
u16 car_get_course_angle(s32 index);
f32 car_get_lateral(s32 index);
s32 car_get_lap_progress(s32 index);
f32 car_get_input_pitch(s32 index);
f32 car_get_input_strafe(s32 index);
f32 car_get_input_steer(s32 index);
f32 car_get_input_accel(s32 index);
f32 car_get_input_brake(s32 index);
u32 car_get_cpu_flags(s32 index);
s32 car_get_cpu_mode(s32 index);
Car* car_get_cars_debug(void);
s16* car_debug_ptr_machine(void);
f32* car_debug_ptr_pos_x(void);
f32* car_debug_ptr_pos_y(void);
f32* car_debug_ptr_pos_z(void);
s8* car_debug_ptr_num(void);
u8* car_debug_ptr_unk_1FFDC(void);
s8* car_debug_ptr_model_machine(void);
s32* car_debug_ptr_model_tex_size(void);
f32* car_debug_ptr_model_tex_pct(void);
s32* car_debug_ptr_model_gma_size(void);
f32* car_debug_ptr_model_gma_pct(void);
f32 car_pair_get_lateral(u32 a, u32 b);
f32 car_pair_get_distance(u32 a, u32 b);
void car_debug_print_tpl(Tpl* tpl);
void car_debug_draw_model_tex(GmaModel* model, s8 tex_index, s16 x, s16 y, u32 frame_rgba, f32 size);
void car_view_init(CarView* view, u16 width, u16 height);
void car_view_alloc_tex(CarView* view);
void car_view_free_tex(CarView* view);
s32 car_view_render(CarView* view, CarViewDrawFunc draw, void* arg);
s32 car_view_render_no_copy(CarView* view, CarViewDrawFunc draw, void* arg);
s32 car_view_render_ex(CarView* view, CarViewDrawFunc draw, void* arg, s32 copy);
s32 car_view_render_sprite(CarView* view, FontSprite* sprite, CarViewDrawFunc draw, void* arg);
u32 car_pilot_get_flags(s16 pilot);
s16 car_pilot_get_price(s16 pilot);
s32 car_pilot_is_selectable(s16 pilot);
s32 car_pilot_is_shown(s16 pilot);
s16 car_pilot_count_shown(void);
void car_hand_to_cpu(Car* car);
void cars_hand_players_to_cpu(void);
void car_debug_return_players(void);
/* car_set_debug_keys: CAR_DEBUG_KEYS_ON (any non-zero value in the original) turns the original's debug keys on (X
 * on controller 2 hands the players' machines to the computer, and the computer's back). The machines are handled
 * from the last to the first, so in a race with computer rivals the original cannot hand them back: the first rival
 * returns them and player 1's machine, handled last, takes the same key press and goes to the computer again.
 * CAR_DEBUG_KEYS_RETURN_ONLY (port extension for development scripts, never set by the game) lets the key only hand
 * the machines back. */
#define CAR_DEBUG_KEYS_ON 1
#define CAR_DEBUG_KEYS_RETURN_ONLY 2
u8 car_get_debug_keys(void);
void car_set_debug_keys(u8 on);
void car_models_measure_lod(void);
void car_models_budget_lod(void);
void car_model_lod_step_down(struct SelMachineModel* model, u32* total, s32 index);
void car_story_models_load(void);
void car_story_models_free(void);
void car_story_models_draw(Mtx mtx);
void car_model_mat_callback(struct AvdispMatCallbackArgs* args);
void car_model_set_mat_color(struct SelMachineModel* model, s32 color);
void car_model_mat_callback_set(struct SelMachineModel* model);
void car_model_mat_callback_clear(void);

#endif
