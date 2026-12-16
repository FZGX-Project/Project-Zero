/* car_marker.c - the markers of the race screens: the arrow pointing at the machine right behind,
 * the plates over the other players' machines and the ghosts' names (main.rel 0x128F10-0x12A28F).
 * See car_marker.h. */
/* Subsystem document: docs/game/machines.md */
/* clang-format off */
#include "game.h"
#include "main/car_marker.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/main.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/main_data.h"
#include "main/_prolog.h"
#include "main/alloc.h"
#include "main/bitmap.h"
#include "main/burner.h"
#include "main/car.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/ghost.h"
#include "main/prog.h"
#include "main/bg_lig.h"
#include "main/camera.h"
#include "main/replay.h"
/* clang-format on */

/* g_language value of the Japanese version (the ghost name "開発者" is kept then). */
#define CAR_MARKER_LANGUAGE_JAPANESE 5

/* .bss 0x89760: the chaser of each screen (machine index; 0 when there is none). */
static s32 s_car_marker_chaser[CAR_MARKER_SCREEN_NUM];
/* .bss 0x89770: its distance (main_rel 0x8CAF4: negative = behind; 0 when there is none). */
static f32 s_car_marker_chaser_dist[CAR_MARKER_SCREEN_NUM];
/* port: frame interpolation (car_marker_draw's arrow; presentation only, the game never reads them): per screen, the
 * main-loop pass (g_main_loop_count) of the last arrow drawn while interpolation was on, its chaser and whether it
 * followed the chaser's projection then (in front of the camera, not at a limit of its range). */
static u32 s_car_marker_port_arrow_loop[CAR_MARKER_SCREEN_NUM] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
static s32 s_car_marker_port_arrow_chaser[CAR_MARKER_SCREEN_NUM];
static BOOL s_car_marker_port_arrow_follows[CAR_MARKER_SCREEN_NUM];
/* .bss 0x89780 (a 0x20-byte object; only the first byte is used): when set, the plates over the
 * players' machines show the player names (main_rel 0xD66BC) instead of the player icons. Cleared
 * by car_marker_init, set nowhere in the retail program. */
static u8 s_car_marker_show_names;

/* The name shown for the developer ghost.
 * port: a string literal of .rodata 0x80FC on the console; car_marker_draw_plate writes a 0 at
 * name[0x10] (on the console into the pooled zero vector that follows it, .rodata 0x8108, which stays
 * 0), so it is a writable array of 0x11 bytes here. */
static char s_car_marker_staff_ghost[0x11] = "Staff\nGhost";

static void car_marker_name_set_ortho(FontSprite* sprite, FontVertex* vertices);
static void car_marker_name_draw(FontOrderNode* order_node);

/* v limited to lo..hi (the inlined clamps of car_marker_draw: NaN stays NaN). */
static inline f32 car_marker_clamp(f32 v, f32 lo, f32 hi) {
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

/* Clears the chaser of every screen and s_car_marker_show_names (game_setup_racers). */
/* @orig main_rel 0x00128F10 */
void car_marker_init(void) {
    s32 i;

    for (i = 0; i < CAR_MARKER_SCREEN_NUM; i++) {
        s_car_marker_chaser[i] = 0;
        s_car_marker_chaser_dist[i] = 0.0f;
    }
    s_car_marker_show_names = 0;
}

/* Once per frame (the "Check" event of game.c): the chaser of every screen. */
/* @orig main_rel 0x00128F54 */
void car_marker_update(void) {
    s32 racer_num = (s8)car_get_num(); /* sign-extended (extsb) by the original */
    u8 screen_num = camera_get_view_num();
    BOOL found;
    s16 self;
    f32 dist;
    u32 screen;
    u32 i;

    for (screen = 0; screen < screen_num; screen++) {
        self = camera_get_target(screen);
        if (self == -1) {
            /* A screen that follows no machine has no chaser. */
            s_car_marker_chaser[screen] = 0;
            s_car_marker_chaser_dist[screen] = 0.0f;
            continue;
        }
        found = FALSE;
        /* The nearest of the machines at least 4.8 behind the screen's machine. */
        for (i = 0; i < (u32)racer_num; i++) {
            if ((u32)self == i) {
                continue;
            }
            dist = car_pair_get_distance(self, i);
            if (dist > -4.8f) {
                continue;
            }
            if (!found) {
                s_car_marker_chaser_dist[screen] = dist;
                found = TRUE;
                s_car_marker_chaser[screen] = i;
            }
            if (dist > s_car_marker_chaser_dist[screen]) {
                s_car_marker_chaser[screen] = i;
                s_car_marker_chaser_dist[screen] = dist;
            }
        }
        if (!found) {
            s_car_marker_chaser[screen] = 0;
            s_car_marker_chaser_dist[screen] = 0.0f;
        }
    }
}

/* port: the frame interpolation of the arrow (docs/FRAMERATE.md "Tags (0.2.0)"; not in the original, nothing changes
 * in the game): how far the arrow moves on the screen for each unit the chaser's projected x (sx, -1..1 across the
 * screen's area) moves, as a part of what the chaser itself moves there (half the width of the screen's area in the
 * 640-wide screen per unit) - the weight of its 2D anchor. 0 when the arrow sits at a limit of its range (it does not
 * follow then) or the layout has no place for it. The cases are car_marker_draw's. */
static f32 car_marker_port_arrow_weight(u32 mode, u8 screen, f32 sx, f32 x) {
    f32 k;    /* arrow units per unit of sx */
    f32 half; /* half the width of the screen's area */
    f32 at;   /* the arrow's x before car_marker_draw's limits */

    switch (mode) {
        case 0:
            k = 20.0f, half = 320.0f, at = 320.0f;
            break;
        case 1:
            if (screen > 1) {
                return 0.0f;
            }
            k = 90.0f, half = 320.0f, at = 320.0f;
            break;
        case 2:
            if (screen > 1) {
                return 0.0f;
            }
            k = 10.0f, half = 160.0f, at = screen == 0 ? 160.0f : 480.0f;
            break;
        case 3:
        case 4:
        case 5:
            if (screen > 2) {
                return 0.0f;
            }
            if (screen == mode - 3) { /* the screen at the top */
                k = 20.0f, half = 320.0f, at = 320.0f;
            } else {
                k = 10.0f, half = 160.0f;
                at = screen == (mode == 3 ? 1 : 0) ? 160.0f : 480.0f; /* the left one below, the right one */
            }
            break;
        case 6:
        case 8:
            if (screen > 3) {
                return 0.0f;
            }
            k = 20.0f, half = 160.0f, at = (screen & 1) == 0 ? 160.0f : 480.0f;
            break;
        default:
            return 0.0f;
    }
    if (fabsf(at + k * sx - x) > 0.01f) {
        return 0.0f;
    }
    return k / half;
}

/* The arrow: shown when the chaser is at most 100 behind, within 40 to the side on the course and the
 * own machine faces along the course (+-0x3000), unless one of the two machines has one of some
 * state flags or the own machine is last. It sits at the bottom of the screen's area (x follows the
 * chaser's projected side position), points towards the chaser and grows from 0.5 to 1.0 as it comes
 * closer. camera_get_mode gives the split-screen layout. */
/* @orig main_rel 0x0012907C */
void car_marker_draw(void) {
    FontSprite sprite;
    Vec pos;
    Vec view;
    f32 fovy;
    f32 aspect;
    CarCourse* course;
    MtxPtr m;
    f32 dist;
    f32 lateral;
    f32 d;
    f32 inv_tan;
    f32 inv_aspect;
    f32 s;
    f32 sx;
    f32 sy;
    f32 x;
    f32 y;
    f32 scale;
    f32 size;
    s32 chaser;
    s32 racer_num;
    s16 self;
    s16 angle;
    u8 screen;
    Vec port_anchor; /* port: frame interpolation (car_marker_port_arrow_weight) */
    f32 port_weight;
    BOOL port_follows;
    BOOL port_followed;

    screen = camera_get_current_view();
    dist = s_car_marker_chaser_dist[screen];
    chaser = s_car_marker_chaser[screen];
    self = camera_get_target(screen);
    if (camera_is_chase_view(screen) == 0) {
        return;
    }
    car_marker_draw_plates();
    if (dist < -100.0f) {
        return;
    }
    if (0.0f == dist) {
        return;
    }
    if (car_get_flags(self) & (CAR_FLAG_NO_INPUT | CAR_FLAG_OFF_COURSE | CAR_FLAG_FINISHED)) {
        return;
    }
    if (car_get_flags(chaser) & (CAR_FLAG_NO_INPUT | CAR_FLAG_OFF_COURSE | CAR_FLAG_OUT_OF_RACE)) {
        return;
    }
    racer_num = game_get_ranked_racer_num();
    if ((u8)car_get_course_rank(self) + 1 >= racer_num) {
        return;
    }
    lateral = car_get_course(chaser)->lateral;
    course = car_get_course(self);
    d = lateral - course->lateral;
    angle = (s16)course->angle;
    scale = 1.0f;
    if (d > 40.0f) {
        return;
    }
    if (d < -40.0f) {
        return;
    }
    if (angle > 0x3000) {
        return;
    }
    if (angle < -0x3000) {
        return;
    }

    /* the chaser's position (0.2 above it) in view space and on the screen (-1..1) */
    prog_get_perspective(&fovy, &aspect, &fovy, &fovy);
    inv_tan = prog_get_inv_tan_half_fovy();
    inv_aspect = 1.0f / aspect;
    car_get_pos(chaser, &pos);
    mathutil_mtxA_from_mtxB_translate(&pos);
    mathutil_mtxA_sq_from_identity();
    m = mathutil_scratch()->mtxa;
    m[0][3] = ppc_fmadds(m[0][1], 0.2f, m[0][3]);
    m[1][3] = ppc_fmadds(m[1][1], 0.2f, m[1][3]);
    m[2][3] = ppc_fmadds(m[2][1], 0.2f, m[2][3]);
    view.x = m[0][3];
    view.y = m[1][3];
    view.z = m[2][3];
    port_anchor = view; /* port: (car_marker_port_arrow_weight) */
    if (view.z > -1.0f) {
        view.z = -1.0f;
    }
    s = -1.0f / view.z;
    sy = s * (view.y * inv_tan);
    sx = inv_aspect * (s * (view.x * inv_tan));

    /* the place of the arrow in the screen's area of the 640x480 screen */
    x = 0.0f; /* port: the console leaves x unset for a layout / screen pair below that has no case */
    y = 445.0f;
    switch (camera_get_mode()) {
        case 0: /* one screen */
            x = car_marker_clamp(320.0f + 20.0f * sx, 15.0f, 625.0f);
            break;
        case 1: /* two screens, one above the other */
            if (screen == 0) {
                x = car_marker_clamp(320.0f + 90.0f * sx, 15.0f, 625.0f);
                y = 225.0f;
            } else if (screen == 1) {
                x = car_marker_clamp(320.0f + 90.0f * sx, 15.0f, 625.0f);
            }
            break;
        case 2: /* two screens side by side */
            x = 10.0f * sx;
            if (screen == 0) {
                x = car_marker_clamp(x + 160.0f, 18.0f, 302.0f);
            } else if (screen == 1) {
                x = car_marker_clamp(x + 480.0f, 338.0f, 622.0f);
            }
            break;
        case 3: /* three screens: 0 at the top, 1 and 2 below */
            if (screen == 0) {
                x = car_marker_clamp(320.0f + 20.0f * sx, 15.0f, 625.0f);
                y = 225.0f;
            } else if (screen == 1) {
                x = car_marker_clamp(160.0f + 10.0f * sx, 10.0f, 310.0f);
                scale = 0.5f;
            } else if (screen == 2) {
                x = car_marker_clamp(480.0f + 10.0f * sx, 330.0f, 630.0f);
                scale = 0.5f;
            }
            break;
        case 4: /* three screens: 1 at the top, 0 and 2 below */
            if (screen == 1) {
                x = car_marker_clamp(320.0f + 20.0f * sx, 15.0f, 625.0f);
                y = 225.0f;
            } else if (screen == 0) {
                x = car_marker_clamp(160.0f + 10.0f * sx, 10.0f, 310.0f);
                scale = 0.5f;
            } else if (screen == 2) {
                x = car_marker_clamp(480.0f + 10.0f * sx, 330.0f, 630.0f);
                scale = 0.5f;
            }
            break;
        case 5: /* three screens: 2 at the top, 0 and 1 below */
            if (screen == 2) {
                x = car_marker_clamp(320.0f + 20.0f * sx, 15.0f, 625.0f);
                y = 225.0f;
            } else if (screen == 0) {
                x = car_marker_clamp(160.0f + 10.0f * sx, 10.0f, 310.0f);
                scale = 0.5f;
            } else if (screen == 1) {
                x = car_marker_clamp(480.0f + 10.0f * sx, 330.0f, 630.0f);
                scale = 0.5f;
            }
            break;
        case 6: /* four screens */
        case 8:
            scale = 0.5f;
            x = 20.0f * sx;
            if (screen == 0) {
                x = car_marker_clamp(x + 160.0f, 10.0f, 310.0f);
                y = 225.0f;
            } else if (screen == 1) {
                x = car_marker_clamp(x + 480.0f, 330.0f, 630.0f);
                y = 225.0f;
            } else if (screen == 2) {
                x = car_marker_clamp(x + 160.0f, 10.0f, 310.0f);
            } else if (screen == 3) {
                x = car_marker_clamp(x + 480.0f, 330.0f, 630.0f);
            }
            break;
        default:
            break;
    }

    /* the direction to the chaser (the view position brought into the 0.8 square first) */
    size = fabsf(sx) > fabsf(sy) ? fabsf(sx) : fabsf(sy);
    if (size > 0.8f) {
        size = 0.8f / size;
        view.y = view.y * size;
        view.x = view.x * size;
    }
    angle = (s16)(mathutil_atan2(view.y - 0.2f * size, view.x) + 0x4000);

    sprite = g_font_sprite_default;
    if (bitmap_is_loaded(0x94)) {
        sprite.id = BITMAP_ID(0x94, 0x4F);
    } else if (bitmap_is_loaded(0x97)) {
        sprite.id = BITMAP_ID(0x97, 0x32);
    }
    if (sprite.id == 0) {
        return;
    }
    size = car_marker_clamp(1.0504202f + -dist * -0.010504202f, 0.5f, 1.0f) * scale;
    sprite.x = x;
    sprite.y = y;
    sprite.z = 1.0f;
    sprite.rot_z = angle / 2;
    sprite.scale_x = sprite.scale_x * size;
    sprite.scale_y = sprite.scale_y * size;
    sprite.color = (GXColor){0xFF, 0x88, 0x33, 0x88};
    sprite.flags = 0xA;
    /* port: the frame interpolation's 2D anchor of the arrow (docs/FRAMERATE.md "Tags (0.2.0)"; nothing changes in the
     * game): its x follows the chaser's projected x by car_marker_port_arrow_weight - only while the chaser is in front
     * of the camera (behind it the arrow's x is no projection: it stays as drawn). Along x only (weight 0 along y): the
     * arrow's y is fixed at the bottom of the screen's area (445 / 225), so it must not bob with the chaser's vertical
     * motion on the screen. And only when the previous game picture's arrow on this screen followed the same chaser
     * (s_car_marker_port_arrow_*): the anchor moves with the chaser's tag (0x10000 + chaser), and the previous picture
     * surely has that tag only then (the machine's own tag comes with its draw; a chaser beside or behind the camera
     * need not be drawn). Without it the chaser counted as standing still and the arrow swept in from the wrong side
     * (2 players one above the other: from the right while the game moves it out of the left limit). After a new
     * chaser, an arrow born in this frame, or one that sat at a limit or pointed at a chaser beside or behind the
     * camera, the arrow steps at 60 Hz as on the console. The chaser's tag is set whenever the arrow follows it (for
     * the next picture), the anchor only with the previous picture's. The anchor goes with the queued sprite
     * (sprite_put). Nothing while interpolation is off (fixed 60: GXPortInterpActive). */
    port_follows = FALSE;
    port_followed = FALSE;
    port_weight = 0.0f;
    if (GXPortInterpActive() && screen < CAR_MARKER_SCREEN_NUM) {
        port_weight = car_marker_port_arrow_weight(camera_get_mode(), screen, sx, x);
        port_follows = port_anchor.z < -1.0f && port_weight > 0.0f;
        port_followed = s_car_marker_port_arrow_loop[screen] + 1u == g_main_loop_count &&
                        s_car_marker_port_arrow_chaser[screen] == chaser && s_car_marker_port_arrow_follows[screen];
        s_car_marker_port_arrow_loop[screen] = g_main_loop_count;
        s_car_marker_port_arrow_chaser[screen] = chaser;
        s_car_marker_port_arrow_follows[screen] = port_follows;
        port_followed = port_followed && port_follows;
    }
    if (port_follows) {
        GXPortInterpObjectEx(0x10000u + (u32)chaser, NULL, car_get(chaser)->body_mtx, NULL, 0);
        if (port_followed) {
            GXPortInterpAnchor2DExXY(port_anchor.x, port_anchor.y, port_anchor.z, port_weight, 0.0f);
        }
    }
    sprite_put(&sprite);
    if (port_follows) {
        GXPortInterpObjectEnd();
    }
}

/* port: the frame interpolation's tag of a plate (docs/FRAMERATE.md "Tags (0.2.0)"; nothing changes in the game). A
 * plate faces the camera: car_marker_draw_plate clears the rotation of matrix A in view space, turns the plate about
 * the view axis by its machine's up direction on the screen and offsets it along that. So it is tagged with its own
 * placement in view space (IN_VIEW): the machine's or ghost's point (x, y, z) and that turn (sin s, cos c). In
 * between, the plate and its name move with the point and keep facing the camera, also while the machine spins or
 * rolls (with the machine's own matrix they swung around it and turned away). Identity: the machine's or ghost's id
 * with a key of its own (`key`), apart from its body's tag. */
static void car_marker_port_plate_tag(u32 id, const void* key, f32 x, f32 y, f32 z, f32 s, f32 c) {
    Mtx m;

    mathutil_mtx_from_identity(m);
    m[0][0] = c;
    m[0][1] = -s;
    m[1][0] = s;
    m[1][1] = c;
    m[0][3] = x;
    m[1][3] = y;
    m[2][3] = z;
    GXPortInterpObjectEx(id, key, m, NULL, GX_PORT_INTERP_IN_VIEW);
}

/* port: (above) the plate of machine `index` (`car`, its up direction `up` in the world): its point in view space =
 * matrix B (the view, as car_marker_draw_plate uses it) * its position (Car.body_mtx) and the turn that
 * car_marker_draw_plate gives it (from the up direction in view space, as there); all read only, local copies; key
 * the Car. Nothing while interpolation is off (fixed 60: GXPortInterpActive). */
static void car_marker_port_car_plate_tag(s32 index, const Car* car, const Vec* up) {
    MtxPtr view = mathutil_scratch()->mtxb;
    Vec u;
    f32 p[3];
    f32 s = 0.0f;
    f32 c = 1.0f;
    s32 r;

    if (!GXPortInterpActive()) {
        return;
    }
    for (r = 0; r < 3; r++) {
        p[r] = view[r][0] * car->body_mtx[0][3] + view[r][1] * car->body_mtx[1][3] + view[r][2] * car->body_mtx[2][3] +
               view[r][3];
    }
    u.x = view[0][0] * up->x + view[0][1] * up->y + view[0][2] * up->z;
    u.y = view[1][0] * up->x + view[1][1] * up->y + view[1][2] * up->z;
    u.z = 0.0f;
    if (fabsf(u.x) > 0.0001 || fabsf(u.y) > 0.0001) {
        mathutil_vec_normalize_len(&u);
        s = -u.x;
        c = u.y;
    }
    car_marker_port_plate_tag(0x10000u + (u32)index, car, p[0], p[1], p[2], s, c);
}

/* port: (above) the plate of ghost `g`: ghost.c's id (0x20000 + g), its point = the translation of g_ghost_mtx[g]
 * (view space, read only), no turn (a ghost's plate keeps the screen's up), key that matrix. Not when ghost.c cleared
 * the matrix (the plates of ghosts on top of each other take turns): that plate is not seen. Nothing while
 * interpolation is off (fixed 60: GXPortInterpActive). */
static void car_marker_port_ghost_tag(u32 g) {
    const f32* m = &g_ghost_mtx[g][0][0];
    s32 i;

    if (!GXPortInterpActive()) {
        return;
    }
    for (i = 0; i < 12; i++) {
        if (m[i] != 0.0f) {
            car_marker_port_plate_tag(0x20000u + g, g_ghost_mtx[g], g_ghost_mtx[g][0][3], g_ghost_mtx[g][1][3],
                                      g_ghost_mtx[g][2][3], 0.0f, 1.0f);
            return;
        }
    }
}

/* In the race (MD_GAME) and the story mode (MD_STORY) while game_get_race_state is SMD_GAME_RACE_START or
 * SMD_GAME_RACE and replay_is_playing is 0: a plate over every machine of the race that is not hidden (car
 * flags) and not the machine of the screen being drawn: a player's machine shows its player icon (efcmdl
 * models 0, 3, 4, 6; or the player name), machines with CarCourse.rank 0..2 the icons of models 1, 2, 5 (story
 * mode: only with g_race_mode.show_ranks), the own machine (game_get_rival) its marker. Then the ghosts: in
 * the story mode with g_race_mode.rival == -2 only the marker of the first one, otherwise their
 * names ("開発者" = developer becomes "Staff\nGhost" outside the Japanese version), unless a fade
 * runs. */
/* @orig main_rel 0x0012999C */
void car_marker_draw_plates(void) {
    GameSettings settings;
    char player_name[0x18];
    s32 rank_models[3] = {1, 2, 5};
    s32 player_models[4] = {0, 3, 4, 6};
    Vec up;
    Vec ghost_up;
    Vec story_up;
    Car* car;
    CarCourse* course;
    char* name;
    f32 tan_half_fovy;
    s32 show_ranks;
    s32 own_racer;
    s32 i;
    u32 g;
    s8 player;
    u8 own;

    show_ranks = 1;
    if (g_game_mode != MD_GAME && g_game_mode != MD_STORY) {
        return;
    }
    if (game_get_race_state() != SMD_GAME_RACE && game_get_race_state() != SMD_GAME_RACE_START) {
        return;
    }
    if (replay_is_playing() != 0) {
        return;
    }
    game_get_settings(&settings);
    tan_half_fovy = prog_get_tan_half_fovy();
    own_racer = game_get_rival();
    if (g_game_mode == MD_STORY) {
        show_ranks = g_race_mode.show_ranks;
    }

    for (i = 0; i < settings.racers; i++) {
        car = car_get(i);
        if (car->flags & (CAR_FLAG_NO_INPUT | CAR_FLAG_OFF_COURSE | CAR_FLAG_OUT_OF_RACE)) {
            continue;
        }
        course = car->course;
        if (car->camera_index != -1 && car->camera_index == camera_get_current_view()) {
            continue;
        }
        player = car_marker_player_racer((s8)i);
        own = (own_racer == i);
        if ((show_ranks == 0 || course->rank >= 3) && player == -1 && !own) {
            continue;
        }
        if (car->flags & CAR_FLAG_FINISHED) {
            continue;
        }
        car_get_up(i, &up);
        /* port: the frame interpolation's tag (car_marker_port_plate_tag; nothing changes in the game): the plate moves
         * with its machine's point; its sorted models and name follow through the ordering table */
        car_marker_port_car_plate_tag(i, car, &up);
        if (player != -1) {
            if (s_car_marker_show_names != 0 && (u8)ax_link_get_player_name((u8)player, player_name) != 0) {
                car_marker_draw_plate(car->body_mtx, &up, player_name, tan_half_fovy, NULL, 0, own, 0);
            } else {
                car_marker_draw_plate(car->body_mtx, &up, NULL, tan_half_fovy,
                                      g_efcmdl_gma->models[player_models[player]].model, 0, own, 0);
            }
        } else if (show_ranks != 0 && course->rank < 3) {
            car_marker_draw_plate(car->body_mtx, &up, NULL, tan_half_fovy,
                                  g_efcmdl_gma->models[rank_models[course->rank]].model, 0, own, 0);
        } else if (own) {
            car_marker_draw_plate(car->body_mtx, &up, NULL, tan_half_fovy, NULL, 0, own, 0);
        }
        GXPortInterpObjectEnd(); /* port: (above) */
    }

    if (ghost_get_visible() != 0 && g_game_mode == MD_STORY && g_race_mode.rival == -2) {
        story_up.x = 0.0f;
        story_up.y = 1.0f;
        story_up.z = 0.0f;
        car_marker_port_ghost_tag(0); /* port: frame interpolation (above) */
        car_marker_draw_plate(g_ghost_mtx[0], &story_up, NULL, tan_half_fovy, NULL, 1, 1, 0);
        GXPortInterpObjectEnd(); /* port: (above) */
        return;
    }
    if (ghost_get_visible() != 0) {
        ghost_up.x = 0.0f;
        ghost_up.y = 1.0f;
        ghost_up.z = 0.0f;
        if (fade_is_active() != 0) {
            return;
        }
        for (g = 0; g < (u32)ghost_get_count(); g++) {
            name = ghost_get_plate_text(g);
            if (g_language != CAR_MARKER_LANGUAGE_JAPANESE && strstr(name, "\x8A\x4A\x94\xAD\x8E\xD2") != NULL) {
                name = s_car_marker_staff_ghost;
            }
            car_marker_port_ghost_tag(g); /* port: frame interpolation (above) */
            car_marker_draw_plate(g_ghost_mtx[g], &ghost_up, name, tan_half_fovy, NULL, 1, 0, 0);
            GXPortInterpObjectEnd(); /* port: (above) */
        }
    }
}

/* Draws one plate above `mtx` (car_marker_draw_plates: the players' icons or names, the rank and own markers, the
 * story ghost's and the ghosts' plates; winning.c: the players' icons): the plate, with `own` the own marker,
 * then `name` as text or `model`. */
/* @orig main_rel 0x00129D9C */
void car_marker_draw_plate(Mtx mtx, Vec* up, char* name, f32 tan_half_fovy, GmaModel* model, u8 mtx_in_view, u8 own,
                           u8 small) {
    CarMarkerName* node;
    Vec origin = {0.0f, 0.0f, 0.0f};
    f32 base;
    f32 size;
    f32 depth;
    f32 px;

    /* The base size: 0.25 for a name or a small plate, else 2. */
    if (name != NULL) {
        base = 0.25f;
    } else {
        base = 2.0f;
    }
    if (small) {
        base = 0.25f;
    }
    size = 2.0f * base;
    /* Matrix A: the view times `mtx` (`up` goes into view space too), or `mtx` itself when it is in view space
     * already; its rotation is cleared, so the plate faces the camera. */
    if (!mtx_in_view) {
        mathutil_mtxA_from_mtxB();
        mathutil_mtxA_tf_vec(up, up);
        mathutil_mtxA_mult_right(mtx);
    } else {
        mathutil_mtxA_from_mtx(mtx);
    }
    mathutil_mtxA_sq_from_identity();
    /* The plate is turned about the view axis until `up` points up on the screen, then lifted by 1.5. */
    if (fabsf(up->x) > 0.0001 || fabsf(up->y) > 0.0001) {
        up->z = 0.0f;
        mathutil_vec_normalize_len(up);
        mathutil_mtxA_rotate_z_sin_cos(-up->x, up->y);
    }
    mathutil_mtxA_translate_xyz(0.0f, 1.5f, 0.0f);
    mathutil_mtxA_scale_s(base);

    /* keep the plate between 32 and 128 pixels high on the screen */
    depth = -g_mtxa[2][3];
    depth = depth * tan_half_fovy;
    px = 240.0f / depth * size;
    if (px < 32.0f) {
        size = depth * (32.0f / size / 240.0f);
    } else if (px > 128.0f) {
        size = depth * (128.0f / size / 240.0f);
    } else {
        size = 1.0f;
    }
    mathutil_mtxA_scale_s(size);
    if (small) {
        mathutil_mtxA_translate_xyz(0.0f, -4.0f, 0.0f);
    }
    mathutil_mtxA_translate_xyz(0.0f, 1.0f, 0.0f);
    /* The plate (efcmdl model 7). */
    gxutil_load_mtxa();
    objput_draw_model_sorted(g_efcmdl_gma->models[7].model);
    /* With `own` the own marker (efcmdl model 9); without a model nothing more then. */
    if (own) {
        mathutil_mtxA_translate_xyz(0.0f, 1.0f, 0.0f);
        mathutil_mtxA_sq_from_identity();
        mathutil_mtxA_scale_s(base);
        mathutil_mtxA_scale_s(size);
        gxutil_load_mtxa();
        objput_draw_model_sorted(g_efcmdl_gma->models[9].model);
        mathutil_mtxA_translate_xyz(0.0f, 0.4f, 0.0f);
        if (model == NULL) {
            return;
        }
    }
    mathutil_mtxA_translate_xyz(0.0f, 1.0f, 0.0f);
    mathutil_mtxA_sq_from_identity();
    mathutil_mtxA_scale_s(base);
    mathutil_mtxA_scale_s(size);
    /* queue the name text into the ordering table, or draw the model */
    if (name != NULL) {
        name[0x10] = '\0';
        node = sprite_work_alloc(sizeof(CarMarkerName));
        if (node == NULL) {
            return;
        }
        mathutil_mtxA_to_mtx(node->mtx);
        node->scale = 1.0f / size;
        node->node.draw = car_marker_name_draw;
        strcpy(node->name, name);
        sprite_order_insert(sprite_order_bucket_pos(&origin), node);
    } else {
        gxutil_load_mtxa();
        objput_draw_model_sorted(model);
    }
}

/* Projection of the name texts: 640x480 orthographic, depth test on (the vertex function of the name's
 * glyph sprites; its arguments are not used). */
/* @orig main_rel 0x0012A080 */
static void car_marker_name_set_ortho(FontSprite* sprite, FontVertex* vertices) {
    Mtx44 proj;

    (void)sprite;
    (void)vertices;

    C_MTXOrtho(proj, 0.0f, 480.0f, 0.0f, 640.0f, 0.1f, 90000.0f);
    prog_port_display_projection(proj); /* port: ultrawide (prog.h) */
    gxutil_set_projection(proj, GX_ORTHOGRAPHIC);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE);
}

/* Draws a queued name (font 5; "STAFF" in yellow) centred at the projected position of its plate,
 * at a depth from the plate's view depth, scaled with the plate (at least 0.5). */
/* @orig main_rel 0x0012A0E0 */
static void car_marker_name_draw(FontOrderNode* order_node) {
    CarMarkerName* node = (CarMarkerName*)order_node;
    Vec pos;
    MtxPtr m;
    f32 tan_half_fovy;
    f32 z;

    sprite_push_wide();
    sprite_set_wide_center(0x140);
    tan_half_fovy = prog_get_tan_half_fovy();
    mathutil_mtxA_from_mtx(node->mtx);
    font_print_reset();
    font_print_set_font(5);
    if (strcmp(node->name, "STAFF") == 0) {
        font_print_set_color((GXColor){0xFF, 0xFF, 0x10, 0xFF});
    }
    m = mathutil_scratch()->mtxa;
    z = m[2][3];
    pos.x = m[0][3];
    pos.y = m[1][3];
    pos.z = z;
    font_print_set_z(-(f32)(-90000.1 - 9000.0 / z));
    mathutil_project_point(&pos, &pos, tan_half_fovy);
    font_print_set_pos(pos.x, pos.y);
    font_print_set_vertex_func(car_marker_name_set_ortho);
    font_print_set_shadow();
    font_print_set_align(0x11);
    if (node->scale < 0.5f) {
        node->scale = 0.5f;
    }
    font_print_set_alpha(0.8f);
    font_print_set_scale(2.0f * node->scale, 2.0f * node->scale);
    font_print_set_gap(0.0f, 0.0f);
    /* port: the frame interpolation's 2D anchor (docs/FRAMERATE.md "Tags (0.2.0)"; nothing changes in the game): the
     * name's glyphs (queued sprites) move on the screen with its plate's point (view space; the plate's machine or
     * ghost, current again through the ordering table) */
    GXPortInterpAnchor2D(node->mtx[0][3], node->mtx[1][3], node->mtx[2][3]);
    font_print(node->name);
    GXPortInterpAnchor2DEnd(); /* port: (above) */
    sprite_pop_wide();
}

/* `racer` when a player drives it, else -1 (car_marker_draw_plates). */
/* @orig main_rel 0x0012A24C */
s8 car_marker_player_racer(s8 racer) {
    if ((s8)car_get_player(racer) == -1) {
        return -1;
    }
    return racer;
}
