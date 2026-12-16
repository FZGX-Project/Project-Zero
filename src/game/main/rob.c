/* rob.c - the pilot models of the machine set-up screen and of the menu modules (main.rel 0x8E4A4-0x981C4):
 * loading, motion slots, drawing and the debug viewer. See main/rob.h. */
/* Subsystem document: docs/game/pilots.md */
/* clang-format off */
#include "game.h"
#include "main/rob.h"
#include "dol/avdisp.h"
#include "dol/avload.h"
#include "dol/avsystem.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/screen.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/accessory.h"
#include "main/camera.h"
#include "main/driver.h"
#include "main/font.h"
#include "main/game_c.h"
#include "main/load.h"
#include "main/prog.h"
#include "main/sound.h"
#include "winning/winning.h"
#include "cri/cri_adxt.h"
/* clang-format on */

/* ================================================================================================
 * Data (.data 0x209C0-0x27DDF; rob.c addresses all of it relative to its first object). Tables of
 * the pilots per model id, the parts of their models, the prop motions; the format strings and model
 * names the code uses directly are literals in the code.
 * The strings from 0x27D70 on (motion names, the lip file names) are literals in the code.
 * ============================================================================================== */

/* Short upper-case names of the pilots per model id. */
/* 0x20B14 */ char* g_pilot_short_names[SEL_PILOT_NAME_NUM] = {
    "GAZELLE", "JODY", "STEWART", "BABA", "GOROH", "PICO", "FALCON", "OCTMAN", "EAD", "JAMES", "BILLY", "KATE",
    "ZODA", "JACK", "REX", "GORDON", "GUSTER", "BEASTMAN", "LEON", "ARROW", "MRS", "SHIO", "NEELSEN", "MICHAEL",
    "BLOOD", "TANAKA", "DRAQ", "ROGER", "CLASH", "SHADOW", "BOSS", "DON", "DIGIBOY", "DAI", "SPADE", "DAIGOROH",
    "PRISIA", "LILY", "PJ", "QQQ", "SHERLOCK", "GOMA", "SAN", "GEN", "INTERVIEWER",
};

/* Lower-case names of the pilots per model id, used in the names of their files. */
/* 0x20D1C */ char* g_pilot_file_names[CAR_PILOT_FILE_NAME_NUM] = {
    "gazelle", "jody", "stewart", "baba", "goroh", "pico", "falcon", "octman", "ead", "james", "billy", "kate",
    "zoda", "jack", "rex", "gordon", "guster", "beastman", "leon", "arrow", "mrs", "shio", "neelsen", "michael",
    "blood", "tanaka", "draq", "roger", "clash", "shadow", "boss", "don", "digiboy", "dai", "spade", "daigoroh",
    "prisia", "lily", "pj", "qqq", "sherlock", "goma", "san", "gen", "interviewer",
};

/* The display names in Japanese (Shift-JIS). */
/* 0x21078 */ char* g_pilot_names_jp[SEL_PILOT_NAME_NUM] = {
    "\x83}\x83" "C\x83" "e\x83" "B\x81[ \x83K\x83[\x83\x8B", "\x83W\x83\x87\x83" "f\x83" "B \x83T\x83}\x81[",
    "\x83h\x83N\x83^\x81[ \x83X\x83`\x83\x85\x83\x8F\x81[\x83g", "\x83o\x83o",
    "\x83T\x83\x80\x83\x89\x83" "C \x83S\x83\x8D\x81[", "\x83s\x83R",
    "\x83L\x83\x83\x83v\x83" "e\x83\x93 \x83t\x83@\x83\x8B\x83R\x83\x93", "\x83I\x83N\x83g\x83}\x83\x93",
    "\x83~\x83X\x83^\x81[ \x83" "C\x81[\x81" "E\x83G\x83" "C\x81" "E\x83" "f\x83" "B",
    "\x83W\x83" "F\x81[\x83\x80\x83Y \x83}\x83N\x83\x89\x83" "E\x83h", "\x83r\x83\x8A\x81[",
    "\x83P\x83" "C\x83g \x83" "A\x83\x8C\x83\x93", "\x83]\x81[\x83_",
    "\x83W\x83\x83\x83" "b\x83N \x83\x8C\x83r\x83\x93", "\x83o\x83" "C\x83I \x83\x8C\x83" "b\x83N\x83X",
    "\x83U \x83X\x83J\x83\x8B", "\x83" "A\x83\x93\x83g\x83j\x83I \x83K\x83X\x83^\x81[",
    "\x83r\x81[\x83X\x83g\x83}\x83\x93", "\x83\x8C\x83I\x83\x93", "\x83X\x81[\x83p\x81[ \x83" "A\x83\x8D\x81[",
    "\x83~\x83Z\x83X \x83" "A\x83\x8D\x81[", "\x83S\x83}\x81[\x81\x95\x83V\x83I\x81[",
    "\x83V\x83\x8B\x83o\x81[ \x83j\x81[\x83\x8B\x83Z\x83\x93",
    "\x83}\x83" "C\x83P\x83\x8B \x83`\x83" "F\x81[\x83\x93",
    "\x83u\x83\x89\x83" "b\x83h \x83t\x83@\x83\x8B\x83R\x83\x93", "\x83W\x83\x87\x83\x93 \x83^\x83i\x83J",
    "\x83h\x83\x89\x83N", "\x83\x8D\x83W\x83\x83\x81[ \x83o\x83X\x83^\x81[",
    "\x83h\x83N\x83^\x81[ \x83N\x83\x89\x83" "b\x83V\x83\x85", "\x83u\x83\x89\x83" "b\x83N \x83V\x83\x83\x83h\x81[",
    "\x83" "f\x83X\x83{\x81[\x83\x93", "\x83h\x83\x93 \x83W\x81[\x83j\x81[", "\x83" "f\x83W \x83{\x81[\x83" "C",
    "\x83_\x83" "C\x81" "E\x83T\x83\x93\x81" "E\x83Q\x83\x93", "\x83X\x83y\x81[\x83h",
    "\x83_\x83" "C\x83S\x83\x8D\x81[", "\x83v\x83\x8A\x83\x93\x83V\x83" "A", "\x83\x8A\x83\x8A\x81[",
    "\x83s\x81[\x83W\x83" "F\x83" "C", "\x83L\x83\x85\x81[\x83X\x83\x8A\x81[",
    "\x83t\x83" "F\x83j\x83" "b\x83N\x83X", "\x83S\x83}\x81[", "\x83T\x83\x93", "\x83Q\x83\x93",
    "\x83" "C\x83\x93\x83^\x83r\x83\x85\x83\x8F\x81[",
};

/* The display names. */
/* 0x212A8 */ char* g_pilot_names[SEL_PILOT_NAME_NUM] = {
    "MIGHTY GAZELLE", "JODY SUMMER", "Dr. STEWART", "BABA", "SAMURAI GOROH", "PICO", "CAPTAIN FALCON", "OCTOMAN",
    "Mr. EAD", "JAMES McCLOUD", "BILLY", "KATE ALEN", "ZODA", "JACK LEVIN", "BIO REX", "THE SKULL",
    "ANTONIO GUSTER", "BEASTMAN", "LEON", "SUPER ARROW", "Mrs. ARROW", "GOMAR & SHIOH", "SILVER NEELSEN",
    "MICHAEL CHAIN", "BLOOD FALCON", "JOHN TANAKA", "DRAQ", "ROGER BUSTER", "Dr. CLASH", "BLACK SHADOW",
    "DEATHBORN", "DON GENIE", "DIGI-BOY", "DAI SAN GEN", "SPADE", "DAIGOROH", "PRINCIA", "LILY", "PJ", "QQQ",
    "PHOENIX", "GOMAR", "SAN", "GEN", "INTERVIEWER",
};

/* ---- Bones of the matrices of the pilot models (CarPilotPart.matrix_bones; 0x2135C-0x22A1B) ---- */
/* 0x2135C */ static const s8 s_rob_bones_hi_arrow_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x21384 */ static const s8 s_rob_bones_hi_arrow_face[28] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 16, 17, 18, 12, 13, 14, 29, 30, 31, 32, 33, 34, 35, 36, 39, 40, 43, 44, 0
};
/* 0x213A0 */ static const s8 s_rob_bones_hi_arrow_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x213B0 */ static const s8 s_rob_bones_hi_arrow_owl[20] = {
    2, 5, 8, 11, 14, 15, 17, 19, 20, 22, 27, 30, 34, 35, 36, 37, 41, 42, 43, 44
};
/* 0x213C4 */ static const s8 s_rob_bones_1000_arrow_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x213D4 */ static const s8 s_rob_bones_500_arrow_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x213E4 */ static const s8 s_rob_bones_100_arrow_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x213EC */ static const s8 s_rob_bones_hi_baba_body[40] = {
    1, 3, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 1, 3, 5, 6, 7, 8, 11, 12, 13, 16, 23,
    24, 26, 27, 18, 19, 21, 22, 0, 0
};
/* 0x21414 */ static const s8 s_rob_bones_hi_baba_face[32] = {
    0, 1, 3, 4, 5, 7, 8, 9, 10, 12, 13, 14, 16, 17, 18, 29, 30, 31, 32, 33, 34, 35, 36, 38, 39, 40, 41, 42, 43, 44,
    45, 0
};
/* 0x21434 */ static const s8 s_rob_bones_hi_baba_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x21444 */ static const s8 s_rob_bones_1000_baba_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x21454 */ static const s8 s_rob_bones_500_baba_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x21464 */ static const s8 s_rob_bones_100_baba_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x2146C */ static const s8 s_rob_bones_hi_beastman_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x21494 */ static const s8 s_rob_bones_hi_beastman_face[32] = {
    0, 1, 3, 4, 5, 7, 8, 9, 10, 16, 17, 18, 12, 13, 14, 29, 30, 31, 32, 33, 34, 35, 36, 38, 39, 40, 41, 42, 43, 44,
    45, 0
};
/* 0x214B4 */ static const s8 s_rob_bones_hi_beastman_handl[16] = {
    0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};
/* 0x214C4 */ static const s8 s_rob_bones_1000_beastman_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x214D4 */ static const s8 s_rob_bones_500_beastman_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x214E4 */ static const s8 s_rob_bones_100_beastman_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x214EC */ static const s8 s_rob_bones_hi_billy_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x21514 */ static const s8 s_rob_bones_hi_billy_face[40] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 12, 13, 14, 16, 17, 18, 29, 30, 31, 32, 33, 34, 35, 36, 38, 39, 40, 41, 42, 43, 44,
    45, 25, 26, 27, 21, 22, 23, 0, 0, 0
};
/* 0x2153C */ static const s8 s_rob_bones_hi_billy_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x2154C */ static const s8 s_rob_bones_1000_billy_c_hara[16] = {
    1, 5, 7, 8, 10, 12, 13, 15, 16, 23, 24, 26, 18, 19, 21, 0
};
/* 0x2155C */ static const s8 s_rob_bones_500_billy_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x2156C */ static const s8 s_rob_bones_100_billy_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x21574 */ static const s8 s_rob_bones_hi_blood_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 18, 19,
    21, 22, 23, 24, 26, 27, 0, 0, 0
};
/* 0x2159C */ static const s8 s_rob_bones_hi_blood_face[28] = {
    0, 1, 3, 4, 5, 7, 8, 9, 10, 16, 17, 18, 12, 13, 14, 43, 44, 39, 40, 34, 35, 36, 30, 31, 32, 0, 0, 0
};
/* 0x215B8 */ static const s8 s_rob_bones_hi_blood_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x215C8 */ static const s8 s_rob_bones_1000_blood_c_hara[16] = {
    1, 3, 5, 7, 8, 10, 12, 13, 15, 16, 18, 19, 21, 23, 24, 26
};
/* 0x215D8 */ static const s8 s_rob_bones_500_blood_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 3, 5, 7, 8, 10, 12, 13, 15
};
/* 0x215E8 */ static const s8 s_rob_bones_100_blood_c_hara[8] = {1, 3, 5, 7, 8, 12, 13, 16};
/* 0x215F0 */ static const s8 s_rob_bones_hi_boss_body[40] = {
    1, 11, 12, 13, 6, 7, 8, 5, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 0, 1, 11, 12, 13, 6, 7, 8, 5, 16, 18, 19,
    21, 22, 23, 24, 26, 27, 0, 0, 0
};
/* 0x21618 */ static const s8 s_rob_bones_hi_boss_face[16] = {
    0, 30, 31, 32, 34, 35, 36, 44, 40, 19, 25, 26, 27, 21, 22, 23
};
/* 0x21628 */ static const s8 s_rob_bones_hi_boss_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x21638 */ static const s8 s_rob_bones_1000_boss_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 12, 13, 15, 7, 8, 10, 3, 5
};
/* 0x21648 */ static const s8 s_rob_bones_500_boss_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 12, 13, 15, 7, 8, 10, 3, 5
};
/* 0x21658 */ static const s8 s_rob_bones_100_boss_c_hara[8] = {16, 1, 12, 13, 7, 8, 3, 5};
/* 0x21660 */ static const s8 s_rob_bones_hi_clash_body[72] = {
    1, 11, 12, 13, 5, 6, 7, 8, 29, 30, 32, 37, 38, 33, 34, 35, 36, 40, 41, 43, 46, 47, 44, 45, 48, 49, 16, 18, 19,
    21, 22, 23, 24, 26, 27, 0, 1, 11, 12, 13, 5, 6, 7, 8, 29, 30, 32, 37, 38, 33, 34, 35, 36, 40, 41, 43, 46, 47,
    44, 45, 48, 49, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0
};
/* 0x216A8 */ static const s8 s_rob_bones_hi_clash_face[24] = {
    0, 1, 3, 4, 5, 7, 8, 9, 10, 12, 13, 14, 16, 17, 18, 25, 26, 27, 21, 22, 23, 0, 0, 0
};
/* 0x216C0 */ static const s8 s_rob_bones_hi_clash_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x216D0 */ static const s8 s_rob_bones_1000_clash_c_hara[20] = {
    16, 18, 19, 21, 23, 24, 26, 1, 12, 13, 15, 5, 7, 8, 10, 29, 30, 40, 41, 0
};
/* 0x216E4 */ static const s8 s_rob_bones_500_clash_c_hara[20] = {
    16, 18, 19, 21, 23, 24, 26, 1, 12, 13, 15, 5, 7, 8, 10, 29, 30, 40, 41, 0
};
/* 0x216F8 */ static const s8 s_rob_bones_100_clash_c_hara[8] = {16, 1, 12, 13, 5, 7, 8, 0};
/* 0x21700 */ static const s8 s_rob_bones_hi_dai_body[40] = {
    1, 3, 5, 11, 12, 13, 6, 7, 8, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 1, 3, 5, 11, 12, 13, 6, 7, 8, 16, 18,
    19, 21, 22, 23, 24, 26, 27, 0, 0
};
/* 0x21728 */ static const s8 s_rob_bones_hi_dai_face[36] = {
    0, 1, 3, 4, 5, 7, 8, 9, 16, 17, 18, 12, 13, 14, 19, 25, 26, 27, 21, 22, 23, 43, 44, 45, 39, 40, 41, 34, 35, 36,
    30, 31, 32, 0, 0, 0
};
/* 0x2174C */ static const s8 s_rob_bones_hi_dai_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x2175C */ static const s8 s_rob_bones_1000_dai_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 3, 5, 12, 13, 7, 8, 0, 0
};
/* 0x2176C */ static const s8 s_rob_bones_1000_dai_handl[16] = {0, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0};
/* 0x2177C */ static const s8 s_rob_bones_500_dai_c_hara[16] = {
    1, 3, 5, 12, 13, 15, 7, 8, 10, 16, 18, 19, 21, 23, 24, 26
};
/* 0x2178C */ static const s8 s_rob_bones_100_dai_c_hara[12] = {1, 5, 12, 13, 7, 8, 16, 18, 23, 0, 0, 0};
/* 0x21798 */ static const s8 s_rob_bones_hi_daigoroh_body[40] = {
    1, 5, 11, 12, 13, 6, 7, 8, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 0, 1, 5, 11, 12, 13, 6, 7, 8, 16, 18, 19,
    21, 22, 23, 24, 26, 27, 0, 0, 0
};
/* 0x217C0 */ static const s8 s_rob_bones_hi_daigoroh_face[40] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 12, 13, 14, 16, 17, 18, 25, 26, 27, 21, 22, 23, 29, 30, 31, 32, 33, 34, 35, 36, 38,
    39, 40, 41, 42, 43, 44, 45, 47, 48, 0
};
/* 0x217E8 */ static const s8 s_rob_bones_hi_daigoroh_handl[16] = {
    0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};
/* 0x217F8 */ static const s8 s_rob_bones_hi_daigoroh_katana[4] = {1, 0, 0, 0};
/* 0x217FC */ static const s8 s_rob_bones_1000_daigoroh_c_hara[20] = {
    16, 18, 19, 21, 22, 23, 24, 26, 27, 1, 5, 12, 13, 15, 7, 8, 10, 0, 0, 0
};
/* 0x21810 */ static const s8 s_rob_bones_500_daigoroh_c_hara[20] = {
    16, 18, 19, 21, 22, 23, 24, 26, 27, 1, 5, 12, 13, 14, 7, 8, 9, 0, 0, 0
};
/* 0x21824 */ static const s8 s_rob_bones_100_daigoroh_c_hara[12] = {16, 18, 23, 1, 5, 12, 13, 7, 8, 0, 0, 0};
/* 0x21830 */ static const s8 s_rob_bones_hi_digiboy_body[48] = {
    1, 6, 7, 8, 11, 12, 13, 3, 5, 16, 18, 19, 21, 22, 29, 30, 32, 23, 24, 26, 27, 0, 0, 0, 1, 6, 7, 8, 11, 12, 13,
    3, 5, 16, 18, 19, 21, 22, 29, 30, 32, 23, 24, 26, 27, 0, 0, 0
};
/* 0x21860 */ static const s8 s_rob_bones_hi_digiboy_face[24] = {
    0, 1, 3, 4, 5, 7, 8, 9, 10, 16, 17, 18, 12, 13, 14, 21, 22, 23, 25, 26, 27, 0, 0, 0
};
/* 0x21878 */ static const s8 s_rob_bones_hi_digiboy_handl[16] = {
    0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};
/* 0x21888 */ static const s8 s_rob_bones_1000_digiboy_c_hara[20] = {
    1, 7, 8, 10, 12, 13, 15, 5, 16, 18, 19, 21, 29, 30, 31, 23, 24, 26, 0, 0
};
/* 0x2189C */ static const s8 s_rob_bones_500_digiboy_c_hara[20] = {
    1, 7, 8, 10, 12, 13, 15, 5, 16, 18, 19, 21, 29, 30, 31, 23, 24, 26, 0, 0
};
/* 0x218B0 */ static const s8 s_rob_bones_100_digiboy_c_hara[8] = {1, 7, 8, 12, 13, 5, 16, 0};
/* 0x218B8 */ static const s8 s_rob_bones_hi_don_body[32] = {
    1, 6, 7, 8, 11, 12, 13, 16, 18, 19, 21, 22, 23, 24, 26, 27, 1, 6, 7, 8, 11, 12, 13, 16, 18, 19, 21, 22, 23, 24,
    26, 27
};
/* 0x218D8 */ static const s8 s_rob_bones_hi_don_face[40] = {
    0, 1, 3, 4, 5, 7, 8, 9, 10, 12, 13, 14, 16, 17, 18, 29, 30, 31, 32, 33, 34, 35, 36, 42, 43, 44, 45, 38, 39, 40,
    41, 25, 26, 27, 21, 22, 23, 0, 0, 0
};
/* 0x21900 */ static const s8 s_rob_bones_hi_don_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x21910 */ static const s8 s_rob_bones_hi_don_stick[4] = {1, 0, 0, 0};
/* 0x21914 */ static const s8 s_rob_bones_1000_don_c_hara[16] = {
    1, 5, 7, 8, 10, 12, 13, 15, 16, 18, 19, 21, 23, 24, 26, 0
};
/* 0x21924 */ static const s8 s_rob_bones_500_don_c_hara[16] = {
    1, 5, 7, 8, 10, 12, 13, 15, 16, 18, 19, 21, 23, 24, 26, 0
};
/* 0x21934 */ static const s8 s_rob_bones_100_don_c_hara[8] = {1, 5, 7, 8, 12, 13, 16, 0};
/* 0x2193C */ static const s8 s_rob_bones_hi_draq_body[40] = {
    1, 5, 7, 8, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 29, 32, 33, 0, 0, 1, 5, 7, 8, 12, 13, 16, 23, 24, 26,
    27, 18, 19, 21, 22, 29, 32, 33, 0, 0
};
/* 0x21964 */ static const s8 s_rob_bones_hi_draq_face[28] = {
    0, 1, 3, 4, 5, 7, 8, 9, 12, 13, 14, 16, 17, 18, 29, 30, 31, 32, 33, 34, 35, 36, 39, 40, 41, 43, 44, 45
};
/* 0x21980 */ static const s8 s_rob_bones_hi_draq_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x21990 */ static const s8 s_rob_bones_1000_draq_c_hara[20] = {
    16, 23, 24, 26, 18, 19, 21, 29, 32, 1, 3, 5, 7, 8, 10, 12, 13, 15, 0, 0
};
/* 0x219A4 */ static const s8 s_rob_bones_500_draq_c_hara[20] = {
    16, 23, 24, 26, 18, 19, 21, 29, 32, 1, 3, 5, 7, 8, 10, 12, 13, 15, 0, 0
};
/* 0x219B8 */ static const s8 s_rob_bones_100_draq_c_hara[8] = {16, 1, 5, 7, 8, 10, 12, 13};
/* 0x219C0 */ static const s8 s_rob_bones_hi_ead_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x219E8 */ static const s8 s_rob_bones_hi_ead_face[28] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 12, 13, 14, 16, 17, 18, 21, 22, 23, 25, 26, 27, 30, 31, 32, 34, 35, 36, 0
};
/* 0x21A04 */ static const s8 s_rob_bones_hi_ead_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x21A14 */ static const s8 s_rob_bones_1000_ead_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 3, 5, 7, 8, 10, 12, 13, 15
};
/* 0x21A24 */ static const s8 s_rob_bones_500_ead_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x21A34 */ static const s8 s_rob_bones_100_ead_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x21A3C */ static const s8 s_rob_bones_hi_falcon_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 18, 19,
    21, 22, 23, 24, 26, 27, 0, 0, 0
};
/* 0x21A64 */ static const s8 s_rob_bones_hi_falcon_face[28] = {
    0, 1, 3, 4, 5, 7, 8, 9, 10, 16, 17, 18, 12, 13, 14, 43, 44, 45, 39, 40, 41, 34, 35, 36, 30, 31, 32, 0
};
/* 0x21A80 */ static const s8 s_rob_bones_hi_falcon_handl[16] = {
    0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};
/* 0x21A90 */ static const s8 s_rob_bones_1000_falcon_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 3, 5, 7, 8, 10, 12, 13, 15
};
/* 0x21AA0 */ static const s8 s_rob_bones_500_falcon_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 3, 5, 7, 8, 10, 12, 13, 15
};
/* 0x21AB0 */ static const s8 s_rob_bones_100_falcon_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x21AB8 */ static const s8 s_rob_bones_hi_gazelle_body[32] = {
    1, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 1, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19,
    21, 22
};
/* 0x21AD8 */ static const s8 s_rob_bones_hi_gazelle_face[4] = {0, 47, 48, 0};
/* 0x21ADC */ static const s8 s_rob_bones_hi_gazelle_handl[16] = {
    0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};
/* 0x21AEC */ static const s8 s_rob_bones_1000_gazelle_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x21AFC */ static const s8 s_rob_bones_500_gazelle_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x21B0C */ static const s8 s_rob_bones_100_gazelle_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x21B14 */ static const s8 s_rob_bones_hi_gen_body[40] = {
    1, 3, 5, 11, 12, 13, 6, 7, 8, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 1, 3, 5, 11, 12, 13, 6, 7, 8, 16, 18,
    19, 21, 22, 23, 24, 26, 27, 0, 0
};
/* 0x21B3C */ static const s8 s_rob_bones_hi_gen_face[36] = {
    0, 1, 3, 4, 5, 7, 8, 9, 16, 17, 18, 12, 13, 14, 19, 25, 26, 27, 21, 22, 23, 43, 44, 45, 39, 40, 41, 34, 35, 36,
    30, 31, 32, 0, 0, 0
};
/* 0x21B60 */ static const s8 s_rob_bones_hi_gen_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x21B70 */ static const s8 s_rob_bones_1000_gen_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 3, 5, 12, 13, 7, 8, 0, 0
};
/* 0x21B80 */ static const s8 s_rob_bones_1000_gen_handl[16] = {0, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0};
/* 0x21B90 */ static const s8 s_rob_bones_500_gen_c_hara[16] = {
    1, 3, 5, 12, 13, 15, 7, 8, 10, 16, 18, 19, 21, 23, 24, 26
};
/* 0x21BA0 */ static const s8 s_rob_bones_100_gen_c_hara[12] = {1, 5, 12, 13, 7, 8, 16, 18, 23, 0, 0, 0};
/* 0x21BAC */ static const s8 s_rob_bones_hi_goma_body[40] = {
    1, 5, 11, 12, 13, 6, 7, 8, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 5, 11, 12, 13, 6, 7, 8, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x21BD4 */ static const s8 s_rob_bones_hi_goma_face[28] = {
    0, 16, 17, 18, 12, 13, 14, 1, 3, 4, 5, 7, 8, 9, 43, 44, 45, 39, 40, 41, 34, 35, 36, 30, 31, 32, 0, 0
};
/* 0x21BF0 */ static const s8 s_rob_bones_hi_goma_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x21C00 */ static const s8 s_rob_bones_1000_goma_c_hara[16] = {
    1, 3, 5, 12, 13, 7, 8, 16, 23, 24, 26, 18, 19, 21, 0, 0
};
/* 0x21C10 */ static const s8 s_rob_bones_1000_goma_handl[16] = {0, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0};
/* 0x21C20 */ static const s8 s_rob_bones_500_goma_c_hara[16] = {
    1, 3, 5, 12, 13, 15, 7, 8, 10, 16, 23, 24, 26, 18, 19, 21
};
/* 0x21C30 */ static const s8 s_rob_bones_100_goma_c_hara[8] = {1, 5, 12, 13, 7, 8, 16, 0};
/* 0x21C38 */ static const s8 s_rob_bones_hi_gordon_body[40] = {
    1, 3, 5, 7, 8, 10, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 3, 5, 7, 8, 10, 12, 13, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x21C60 */ static const s8 s_rob_bones_hi_gordon_face[28] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 15, 16, 17, 18, 11, 12, 13, 14, 19, 25, 26, 27, 21, 22, 23, 47, 48, 0, 0
};
/* 0x21C7C */ static const s8 s_rob_bones_hi_gordon_handl[16] = {
    0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};
/* 0x21C8C */ static const s8 s_rob_bones_1000_gordon_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x21C9C */ static const s8 s_rob_bones_500_gordon_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x21CAC */ static const s8 s_rob_bones_100_gordon_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x21CB4 */ static const s8 s_rob_bones_hi_goroh_body[40] = {
    1, 11, 12, 13, 6, 7, 8, 3, 5, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 1, 11, 12, 13, 6, 7, 8, 3, 5, 16, 18,
    19, 21, 22, 23, 24, 26, 27, 0, 0
};
/* 0x21CDC */ static const s8 s_rob_bones_hi_goroh_face[24] = {
    0, 1, 3, 4, 5, 7, 8, 9, 10, 12, 13, 14, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 0, 0
};
/* 0x21CF4 */ static const s8 s_rob_bones_hi_goroh_handl[20] = {
    0, 13, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0, 0, 0
};
/* 0x21D08 */ static const s8 s_rob_bones_1000_goroh_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 12, 13, 15, 7, 8, 10, 3, 5
};
/* 0x21D18 */ static const s8 s_rob_bones_500_goroh_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 12, 13, 15, 7, 8, 10, 3, 5
};
/* 0x21D28 */ static const s8 s_rob_bones_100_goroh_c_hara[8] = {16, 1, 12, 13, 7, 8, 5, 0};
/* 0x21D30 */ static const s8 s_rob_bones_hi_guster_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x21D58 */ static const s8 s_rob_bones_hi_guster_face[24] = {
    0, 1, 3, 4, 5, 7, 8, 9, 10, 16, 17, 18, 12, 13, 14, 25, 26, 27, 21, 22, 23, 0, 0, 0
};
/* 0x21D70 */ static const s8 s_rob_bones_hi_guster_handl[16] = {
    0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};
/* 0x21D80 */ static const s8 s_rob_bones_1000_guster_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x21D90 */ static const s8 s_rob_bones_500_guster_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x21DA0 */ static const s8 s_rob_bones_100_guster_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x21DA8 */ static const s8 s_rob_bones_hi_interviewer_body[20] = {
    1, 3, 5, 6, 7, 8, 11, 12, 13, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0
};
/* 0x21DBC */ static const s8 s_rob_bones_hi_interviewer_face[20] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 15, 16, 17, 18, 11, 12, 13, 14, 0, 0, 0
};
/* 0x21DD0 */ static const s8 s_rob_bones_hi_interviewer_handl[16] = {
    0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};
/* 0x21DE0 */ static const s8 s_rob_bones_1000_interviewer_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x21DF0 */ static const s8 s_rob_bones_500_interviewer_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x21E00 */ static const s8 s_rob_bones_100_interviewer_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x21E08 */ static const s8 s_rob_bones_hi_jack_body[40] = {
    1, 5, 11, 12, 13, 6, 7, 8, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 0, 1, 5, 11, 12, 13, 6, 7, 8, 16, 18, 19,
    21, 22, 23, 24, 26, 27, 0, 0, 0
};
/* 0x21E30 */ static const s8 s_rob_bones_hi_jack_face[36] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 12, 13, 14, 16, 17, 18, 25, 26, 27, 21, 22, 23, 47, 48, 34, 35, 36, 30, 31, 32, 43,
    44, 45, 39, 40, 41, 0
};
/* 0x21E54 */ static const s8 s_rob_bones_hi_jack_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x21E64 */ static const s8 s_rob_bones_1000_jack_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 3, 5, 12, 13, 15, 7, 8, 10
};
/* 0x21E74 */ static const s8 s_rob_bones_500_jack_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 3, 5, 12, 13, 15, 7, 8, 10
};
/* 0x21E84 */ static const s8 s_rob_bones_100_jack_c_hara[8] = {16, 1, 3, 5, 12, 13, 7, 8};
/* 0x21E8C */ static const s8 s_rob_bones_hi_james_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 18, 19,
    21, 22, 23, 24, 26, 27, 0, 0, 0
};
/* 0x21EB4 */ static const s8 s_rob_bones_hi_james_face[24] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 16, 17, 18, 12, 13, 14, 21, 22, 23, 25, 26, 27, 0, 0, 0
};
/* 0x21ECC */ static const s8 s_rob_bones_hi_james_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x21EDC */ static const s8 s_rob_bones_1000_james_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 3, 5, 7, 8, 10, 12, 13, 15
};
/* 0x21EEC */ static const s8 s_rob_bones_500_james_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 3, 5, 7, 8, 10, 12, 13, 15
};
/* 0x21EFC */ static const s8 s_rob_bones_100_james_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x21F04 */ static const s8 s_rob_bones_hi_jody_body[40] = {
    1, 5, 11, 12, 13, 6, 7, 8, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 0, 1, 5, 11, 12, 13, 6, 7, 8, 16, 18, 19,
    21, 22, 23, 24, 26, 27, 0, 0, 0
};
/* 0x21F2C */ static const s8 s_rob_bones_hi_jody_face[36] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 12, 13, 14, 16, 17, 18, 25, 26, 27, 21, 22, 23, 30, 31, 32, 34, 35, 36, 39, 40, 41,
    43, 44, 45, 48, 47, 0
};
/* 0x21F50 */ static const s8 s_rob_bones_hi_jody_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x21F60 */ static const s8 s_rob_bones_1000_jody_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 5, 12, 13, 15, 7, 8, 10, 0
};
/* 0x21F70 */ static const s8 s_rob_bones_500_jody_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 5, 12, 13, 15, 7, 8, 10, 0
};
/* 0x21F80 */ static const s8 s_rob_bones_100_jody_c_hara[8] = {16, 1, 5, 12, 13, 7, 8, 0};
/* 0x21F88 */ static const s8 s_rob_bones_hi_kate_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x21FB0 */ static const s8 s_rob_bones_hi_kate_face[36] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 12, 13, 14, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 47, 48, 30, 31, 32, 34, 35, 36,
    39, 40, 41, 43, 44, 45
};
/* 0x21FD4 */ static const s8 s_rob_bones_hi_kate_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x21FE4 */ static const s8 s_rob_bones_1000_kate_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x21FF4 */ static const s8 s_rob_bones_500_kate_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x22004 */ static const s8 s_rob_bones_100_kate_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x2200C */ static const s8 s_rob_bones_hi_leon_body[48] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 29, 32, 35, 36, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12,
    13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 29, 32, 35, 36, 0, 0, 0
};
/* 0x2203C */ static const s8 s_rob_bones_hi_leon_face[28] = {
    0, 1, 8, 9, 3, 4, 5, 10, 12, 13, 14, 16, 17, 18, 47, 48, 34, 35, 36, 30, 31, 32, 43, 44, 45, 39, 40, 0
};
/* 0x22058 */ static const s8 s_rob_bones_hi_leon_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x22068 */ static const s8 s_rob_bones_1000_leon_c_hara[20] = {
    16, 23, 24, 26, 29, 32, 35, 36, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x2207C */ static const s8 s_rob_bones_500_leon_c_hara[20] = {
    16, 23, 24, 26, 29, 32, 35, 36, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x22090 */ static const s8 s_rob_bones_100_leon_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x22098 */ static const s8 s_rob_bones_hi_lily_body[40] = {
    1, 6, 7, 8, 11, 12, 13, 3, 5, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 1, 6, 7, 8, 11, 12, 13, 3, 5, 16, 18,
    19, 21, 22, 23, 24, 26, 27, 0, 0
};
/* 0x220C0 */ static const s8 s_rob_bones_hi_lily_face[40] = {
    0, 1, 7, 8, 9, 3, 4, 5, 47, 48, 43, 44, 45, 39, 40, 41, 21, 22, 23, 25, 26, 27, 10, 15, 16, 17, 18, 11, 12, 13,
    14, 33, 34, 35, 36, 29, 30, 31, 32, 0
};
/* 0x220E8 */ static const s8 s_rob_bones_hi_lily_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x220F8 */ static const s8 s_rob_bones_1000_lily_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 7, 8, 10, 12, 13, 15, 5, 0
};
/* 0x22108 */ static const s8 s_rob_bones_500_lily_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 7, 8, 10, 12, 13, 15, 5, 0
};
/* 0x22118 */ static const s8 s_rob_bones_100_lily_c_hara[8] = {16, 1, 7, 8, 12, 13, 5, 0};
/* 0x22120 */ static const s8 s_rob_bones_hi_michael_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x22148 */ static const s8 s_rob_bones_hi_michael_face[24] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 12, 13, 14, 16, 17, 18, 21, 22, 23, 25, 26, 27, 0, 0, 0
};
/* 0x22160 */ static const s8 s_rob_bones_hi_michael_handl[16] = {
    0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};
/* 0x22170 */ static const s8 s_rob_bones_1000_michael_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x22180 */ static const s8 s_rob_bones_500_michael_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x22190 */ static const s8 s_rob_bones_100_michael_c_hara[8] = {1, 5, 7, 8, 12, 13, 16, 0};
/* 0x22198 */ static const s8 s_rob_bones_hi_mrs_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x221C0 */ static const s8 s_rob_bones_hi_mrs_face[36] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 12, 13, 14, 16, 17, 18, 21, 22, 23, 25, 26, 27, 47, 48, 30, 31, 32, 34, 35, 36, 39,
    40, 41, 43, 44, 45, 0
};
/* 0x221E4 */ static const s8 s_rob_bones_hi_mrs_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x221F4 */ static const s8 s_rob_bones_1000_mrs_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x22204 */ static const s8 s_rob_bones_500_mrs_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x22214 */ static const s8 s_rob_bones_100_mrs_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x2221C */ static const s8 s_rob_bones_hi_neelsen_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 18, 19,
    21, 22, 23, 24, 26, 27, 0, 0, 0
};
/* 0x22244 */ static const s8 s_rob_bones_hi_neelsen_face[32] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 16, 17, 18, 12, 13, 14, 19, 25, 26, 27, 21, 22, 23, 33, 34, 35, 36, 29, 30, 31, 32,
    0, 0
};
/* 0x22264 */ static const s8 s_rob_bones_hi_neelsen_handl[16] = {
    0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};
/* 0x22274 */ static const s8 s_rob_bones_hi_neelsen_stick[4] = {1, 0, 0, 0};
/* 0x22278 */ static const s8 s_rob_bones_1000_neelsen_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x22288 */ static const s8 s_rob_bones_500_neelsen_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x22298 */ static const s8 s_rob_bones_100_neelsen_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x222A0 */ static const s8 s_rob_bones_hi_octman_body[56] = {
    16, 23, 24, 26, 27, 18, 19, 21, 22, 43, 46, 47, 38, 41, 42, 1, 12, 13, 15, 7, 8, 10, 28, 31, 32, 33, 36, 37, 16,
    23, 24, 26, 27, 18, 19, 21, 22, 43, 46, 47, 38, 41, 42, 1, 12, 13, 15, 7, 8, 10, 28, 31, 32, 33, 36, 37
};
/* 0x222D8 */ static const s8 s_rob_bones_hi_octman_face[28] = {
    0, 3, 4, 5, 7, 8, 9, 12, 13, 14, 16, 17, 18, 30, 31, 32, 34, 35, 36, 43, 44, 45, 39, 40, 41, 0, 0, 0
};
/* 0x222F4 */ static const s8 s_rob_bones_1000_octman_c_hara[28] = {
    1, 12, 13, 15, 7, 8, 10, 5, 28, 31, 32, 33, 36, 37, 16, 23, 24, 26, 18, 19, 21, 43, 46, 47, 38, 41, 42, 0
};
/* 0x22310 */ static const s8 s_rob_bones_500_octman_c_hara[28] = {
    1, 12, 13, 15, 7, 8, 10, 5, 28, 31, 32, 33, 36, 37, 16, 23, 24, 26, 18, 19, 21, 43, 46, 47, 38, 41, 42, 0
};
/* 0x2232C */ static const s8 s_rob_bones_100_octman_c_hara[8] = {1, 12, 13, 7, 8, 5, 16, 0};
/* 0x22334 */ static const s8 s_rob_bones_hi_pico_body[40] = {
    1, 11, 12, 13, 6, 7, 8, 3, 5, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 1, 11, 12, 13, 6, 7, 8, 3, 5, 16, 18,
    19, 21, 22, 23, 24, 26, 27, 0, 0
};
/* 0x2235C */ static const s8 s_rob_bones_hi_pico_face[4] = {0, 1, 10, 0};
/* 0x22360 */ static const s8 s_rob_bones_hi_pico_handl[20] = {
    0, 13, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0, 0, 0
};
/* 0x22374 */ static const s8 s_rob_bones_1000_pico_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 12, 13, 15, 7, 8, 10, 5, 0
};
/* 0x22384 */ static const s8 s_rob_bones_500_pico_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 12, 13, 15, 7, 8, 10, 5, 0
};
/* 0x22394 */ static const s8 s_rob_bones_100_pico_c_hara[12] = {16, 18, 23, 1, 12, 13, 7, 8, 5, 0, 0, 0};
/* 0x223A0 */ static const s8 s_rob_bones_hi_pj_body[20] = {
    1, 6, 7, 8, 11, 12, 13, 5, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 0
};
/* 0x223B4 */ static const s8 s_rob_bones_hi_pj_op[24] = {
    1, 0, 0, 0, 1, 6, 7, 8, 11, 12, 13, 5, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 0
};
/* 0x223CC */ static const s8 s_rob_bones_hi_pj_face[4] = {0, 1, 10, 0};
/* 0x223D0 */ static const s8 s_rob_bones_hi_pj_handl[12] = {0, 14, 15, 16, 4, 5, 6, 10, 11, 12, 0, 0};
/* 0x223DC */ static const s8 s_rob_bones_1000_pj_c_hara[16] = {
    1, 7, 8, 10, 12, 13, 15, 5, 16, 18, 19, 21, 23, 24, 26, 0
};
/* 0x223EC */ static const s8 s_rob_bones_500_pj_c_hara[16] = {
    1, 7, 8, 10, 12, 13, 15, 5, 16, 18, 19, 21, 23, 24, 26, 0
};
/* 0x223FC */ static const s8 s_rob_bones_100_pj_c_hara[8] = {1, 7, 8, 12, 13, 5, 16, 0};
/* 0x22404 */ static const s8 s_rob_bones_hi_prisia_body[40] = {
    1, 5, 11, 12, 13, 6, 7, 8, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 0, 1, 5, 11, 12, 13, 6, 7, 8, 16, 18, 19,
    21, 22, 23, 24, 26, 27, 0, 0, 0
};
/* 0x2242C */ static const s8 s_rob_bones_hi_prisia_face[40] = {
    0, 1, 3, 4, 5, 7, 8, 9, 10, 16, 17, 18, 12, 13, 14, 21, 22, 23, 25, 26, 27, 34, 35, 36, 29, 30, 31, 32, 42, 43,
    44, 45, 38, 39, 40, 41, 48, 47, 0, 0
};
/* 0x22454 */ static const s8 s_rob_bones_hi_prisia_handl[16] = {
    0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};
/* 0x22464 */ static const s8 s_rob_bones_1000_prisia_c_hara[16] = {
    1, 5, 12, 13, 15, 7, 8, 10, 16, 18, 19, 21, 23, 24, 26, 0
};
/* 0x22474 */ static const s8 s_rob_bones_500_prisia_c_hara[16] = {
    1, 5, 12, 13, 15, 7, 8, 10, 16, 18, 19, 21, 23, 24, 26, 0
};
/* 0x22484 */ static const s8 s_rob_bones_100_prisia_c_hara[8] = {16, 1, 5, 12, 13, 7, 8, 0};
/* 0x2248C */ static const s8 s_rob_bones_hi_qqq_body[32] = {
    1, 3, 7, 8, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 1, 3, 7, 8, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21,
    22, 0
};
/* 0x224AC */ static const s8 s_rob_bones_hi_qqq_face[8] = {0, 1, 18, 14, 46, 0, 0, 0};
/* 0x224B4 */ static const s8 s_rob_bones_hi_qqq_handl[4] = {0, 14, 10, 0};
/* 0x224B8 */ static const s8 s_rob_bones_1000_qqq_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x224C8 */ static const s8 s_rob_bones_500_qqq_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x224D8 */ static const s8 s_rob_bones_100_qqq_c_hara[12] = {16, 23, 18, 1, 5, 7, 8, 9, 12, 13, 14, 0};
/* 0x224E4 */ static const s8 s_rob_bones_hi_rex_body[48] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 29, 32, 35, 38, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12,
    13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 29, 32, 35, 38, 0, 0, 0
};
/* 0x22514 */ static const s8 s_rob_bones_hi_rex_face[12] = {0, 1, 10, 12, 13, 14, 16, 17, 18, 0, 0, 0};
/* 0x22520 */ static const s8 s_rob_bones_hi_rex_handl[8] = {0, 14, 15, 4, 5, 10, 11, 12};
/* 0x22528 */ static const s8 s_rob_bones_1000_rex_c_hara[20] = {
    16, 23, 24, 26, 18, 19, 21, 29, 32, 35, 38, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x2253C */ static const s8 s_rob_bones_500_rex_c_hara[20] = {
    16, 23, 24, 26, 18, 19, 21, 29, 32, 35, 38, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x22550 */ static const s8 s_rob_bones_100_rex_c_hara[12] = {16, 29, 32, 35, 1, 5, 7, 8, 12, 13, 0, 0};
/* 0x2255C */ static const s8 s_rob_bones_hi_roger_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x22584 */ static const s8 s_rob_bones_hi_roger_face[40] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 16, 17, 18, 12, 13, 14, 47, 48, 29, 30, 31, 32, 33, 34, 35, 36, 38, 39, 40, 41, 42,
    43, 44, 45, 25, 26, 27, 21, 22, 23, 0
};
/* 0x225AC */ static const s8 s_rob_bones_hi_roger_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x225BC */ static const s8 s_rob_bones_1000_roger_c_hara[16] = {
    1, 5, 7, 8, 10, 12, 13, 15, 16, 23, 24, 26, 18, 19, 21, 0
};
/* 0x225CC */ static const s8 s_rob_bones_500_roger_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x225DC */ static const s8 s_rob_bones_100_roger_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x225E4 */ static const s8 s_rob_bones_hi_san_body[40] = {
    1, 3, 5, 11, 12, 13, 6, 7, 8, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 1, 3, 5, 11, 12, 13, 6, 7, 8, 16, 18,
    19, 21, 22, 23, 24, 26, 27, 0, 0
};
/* 0x2260C */ static const s8 s_rob_bones_hi_san_face[36] = {
    0, 1, 3, 4, 5, 7, 8, 9, 16, 17, 18, 12, 13, 14, 19, 25, 26, 27, 21, 22, 23, 43, 44, 45, 39, 40, 41, 34, 35, 36,
    30, 31, 32, 0, 0, 0
};
/* 0x22630 */ static const s8 s_rob_bones_hi_san_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x22640 */ static const s8 s_rob_bones_1000_san_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 3, 5, 12, 13, 7, 8, 0, 0
};
/* 0x22650 */ static const s8 s_rob_bones_1000_san_handl[16] = {0, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0};
/* 0x22660 */ static const s8 s_rob_bones_500_san_c_hara[16] = {
    1, 3, 5, 12, 13, 15, 7, 8, 10, 16, 18, 19, 21, 23, 24, 26
};
/* 0x22670 */ static const s8 s_rob_bones_100_san_c_hara[12] = {1, 5, 12, 13, 7, 8, 16, 18, 23, 0, 0, 0};
/* 0x2267C */ static const s8 s_rob_bones_hi_shadow_body[40] = {
    1, 11, 12, 13, 6, 7, 8, 5, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 11, 12, 13, 6, 7, 8, 5, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x226A4 */ static const s8 s_rob_bones_hi_shadow_face[28] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 16, 17, 18, 12, 13, 14, 34, 35, 36, 30, 31, 32, 39, 40, 41, 43, 44, 45, 0
};
/* 0x226C0 */ static const s8 s_rob_bones_hi_shadow_handl[20] = {
    0, 13, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0, 0, 0
};
/* 0x226D4 */ static const s8 s_rob_bones_1000_shadow_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 12, 13, 15, 7, 8, 10, 5, 0
};
/* 0x226E4 */ static const s8 s_rob_bones_500_shadow_c_hara[16] = {
    1, 12, 13, 15, 7, 8, 10, 5, 16, 23, 24, 26, 18, 19, 21, 0
};
/* 0x226F4 */ static const s8 s_rob_bones_100_shadow_c_hara[8] = {1, 12, 13, 7, 8, 5, 16, 0};
/* 0x226FC */ static const s8 s_rob_bones_hi_sherlock_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x22724 */ static const s8 s_rob_bones_hi_sherlock_face[32] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 12, 13, 14, 16, 17, 18, 38, 39, 40, 41, 42, 43, 44, 45, 29, 30, 31, 32, 33, 34, 35,
    36, 0
};
/* 0x22744 */ static const s8 s_rob_bones_hi_sherlock_handl[16] = {
    0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};
/* 0x22754 */ static const s8 s_rob_bones_1000_sherlock_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x22764 */ static const s8 s_rob_bones_500_sherlock_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 5, 7, 8, 10, 12, 13, 15, 0
};
/* 0x22774 */ static const s8 s_rob_bones_100_sherlock_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x2277C */ static const s8 s_rob_bones_hi_shio_body[40] = {
    1, 6, 7, 8, 5, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 6, 7, 8, 5, 11, 12, 13, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x227A4 */ static const s8 s_rob_bones_hi_shio_face[28] = {
    0, 15, 16, 17, 18, 11, 12, 13, 14, 1, 3, 4, 5, 7, 8, 9, 34, 35, 36, 30, 31, 32, 43, 44, 45, 39, 40, 41
};
/* 0x227C0 */ static const s8 s_rob_bones_hi_shio_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x227D0 */ static const s8 s_rob_bones_1000_shio_c_hara[16] = {
    1, 7, 8, 3, 5, 12, 13, 16, 23, 24, 26, 18, 19, 21, 0, 0
};
/* 0x227E0 */ static const s8 s_rob_bones_1000_shio_handl[16] = {0, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0};
/* 0x227F0 */ static const s8 s_rob_bones_500_shio_c_hara[16] = {
    1, 7, 8, 10, 3, 5, 12, 13, 15, 16, 23, 24, 26, 18, 19, 21
};
/* 0x22800 */ static const s8 s_rob_bones_100_shio_c_hara[8] = {1, 7, 8, 3, 5, 12, 13, 16};
/* 0x22808 */ static const s8 s_rob_bones_hi_spade_body[20] = {
    1, 11, 12, 13, 3, 5, 6, 7, 8, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0
};
/* 0x2281C */ static const s8 s_rob_bones_hi_spade_card_joker01[24] = {
    1, 0, 0, 0, 1, 11, 12, 13, 3, 5, 6, 7, 8, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0
};
/* 0x22834 */ static const s8 s_rob_bones_hi_spade_face[24] = {
    0, 25, 26, 27, 21, 22, 23, 39, 40, 41, 43, 44, 45, 30, 31, 32, 34, 35, 36, 46, 48, 47, 0, 0
};
/* 0x2284C */ static const s8 s_rob_bones_hi_spade_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x2285C */ static const s8 s_rob_bones_1000_spade_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 12, 13, 15, 3, 5, 7, 8, 10
};
/* 0x2286C */ static const s8 s_rob_bones_500_spade_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 12, 13, 15, 3, 5, 7, 8, 10
};
/* 0x2287C */ static const s8 s_rob_bones_100_spade_c_hara[8] = {16, 1, 12, 13, 5, 7, 8, 0};
/* 0x22884 */ static const s8 s_rob_bones_hi_stewart_body[40] = {
    1, 11, 12, 13, 6, 7, 8, 3, 5, 16, 18, 19, 21, 22, 23, 24, 26, 27, 0, 0, 1, 11, 12, 13, 6, 7, 8, 3, 5, 16, 18,
    19, 21, 22, 23, 24, 26, 27, 0, 0
};
/* 0x228AC */ static const s8 s_rob_bones_hi_stewart_face[32] = {
    0, 1, 3, 4, 5, 7, 8, 9, 10, 12, 13, 14, 16, 17, 18, 20, 21, 22, 23, 24, 25, 26, 27, 33, 34, 35, 36, 29, 30, 31,
    32, 0
};
/* 0x228CC */ static const s8 s_rob_bones_hi_stewart_handl[16] = {
    0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};
/* 0x228DC */ static const s8 s_rob_bones_1000_stewart_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 12, 13, 15, 7, 8, 10, 5, 0
};
/* 0x228EC */ static const s8 s_rob_bones_500_stewart_c_hara[16] = {
    16, 18, 19, 21, 23, 24, 26, 1, 12, 13, 15, 7, 8, 10, 5, 0
};
/* 0x228FC */ static const s8 s_rob_bones_100_stewart_c_hara[8] = {16, 1, 12, 13, 7, 8, 5, 0};
/* 0x22904 */ static const s8 s_rob_bones_hi_tanaka_body[40] = {
    1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 5, 6, 7, 8, 11, 12, 13, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x2292C */ static const s8 s_rob_bones_hi_tanaka_face[32] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 16, 17, 18, 12, 13, 14, 19, 25, 26, 27, 21, 22, 23, 29, 30, 31, 32, 33, 34, 35, 36,
    0, 0
};
/* 0x2294C */ static const s8 s_rob_bones_hi_tanaka_handl[16] = {
    0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12
};
/* 0x2295C */ static const s8 s_rob_bones_hi_tanaka_meka[8] = {2, 11, 12, 6, 7, 0, 0, 0};
/* 0x22964 */ static const s8 s_rob_bones_1000_tanaka_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 3, 5, 7, 8, 10, 12, 13, 15
};
/* 0x22974 */ static const s8 s_rob_bones_500_tanaka_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 3, 5, 7, 8, 10, 12, 13, 15
};
/* 0x22984 */ static const s8 s_rob_bones_100_tanaka_c_hara[8] = {16, 1, 5, 7, 8, 12, 13, 0};
/* 0x2298C */ static const s8 s_rob_bones_hi_zoda_body[40] = {
    1, 11, 12, 13, 6, 7, 8, 5, 16, 23, 24, 26, 27, 18, 19, 21, 22, 0, 0, 0, 1, 11, 12, 13, 6, 7, 8, 5, 16, 23, 24,
    26, 27, 18, 19, 21, 22, 0, 0, 0
};
/* 0x229B4 */ static const s8 s_rob_bones_hi_zoda_face[36] = {
    0, 1, 7, 8, 9, 3, 4, 5, 10, 16, 17, 18, 12, 13, 14, 19, 25, 26, 27, 21, 22, 23, 43, 44, 45, 39, 40, 41, 34, 35,
    36, 30, 31, 32, 48, 47
};
/* 0x229D8 */ static const s8 s_rob_bones_hi_zoda_handl[16] = {0, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
/* 0x229E8 */ static const s8 s_rob_bones_1000_zoda_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 12, 13, 15, 7, 8, 10, 3, 5
};
/* 0x229F8 */ static const s8 s_rob_bones_500_zoda_c_hara[16] = {
    16, 23, 24, 26, 18, 19, 21, 1, 12, 13, 15, 7, 8, 10, 3, 5
};
/* 0x22A08 */ static const s8 s_rob_bones_100_zoda_c_hara[8] = {16, 1, 12, 13, 7, 8, 5, 0};
/* 0x22A10 */ static const s8 s_rob_bones_hi_gazelle_board[4] = {1, 0, 0, 0};
/* 0x22A14 */ static const s8 s_rob_bones_hi_jody_kataate_r[2] = {12, 0};
/* 0x22A18 */ static const s8 s_rob_bones_hi_jody_kataate_l[4] = {7, 0, 0, 0};

/* ---- The parts of the pilot models (0x22A4C-0x26673): per model set and model id ---- */
/* 0x22A4C */ static CarPilotPart s_rob_parts_hi_falcon[6] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_falcon_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_falcon_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_falcon_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_falcon_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"KATAATE"}, s_rob_bones_hi_jody_kataate_r, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x22B24 */ static CarPilotPart s_rob_parts_hi_boss[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_boss_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_boss_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_boss_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_boss_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x22BD8 */ static CarPilotPart s_rob_parts_hi_goroh[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_goroh_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_goroh_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_goroh_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_goroh_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x22C8C */ static CarPilotPart s_rob_parts_hi_pico[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_pico_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_pico_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_pico_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_pico_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x22D40 */ static CarPilotPart s_rob_parts_hi_stewart[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_stewart_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_stewart_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_stewart_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_stewart_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x22E0C */ static CarPilotPart s_rob_parts_hi_jody[7] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_jody_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_jody_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_jody_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_jody_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"KATAATE_R"}, s_rob_bones_hi_jody_kataate_r, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"KATAATE_L"}, s_rob_bones_hi_jody_kataate_l, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x22F08 */ static CarPilotPart s_rob_parts_hi_jack[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_jack_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_jack_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_jack_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_jack_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x22FBC */ static CarPilotPart s_rob_parts_hi_octman[3] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_octman_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_octman_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23028 */ static CarPilotPart s_rob_parts_hi_clash[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_clash_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_clash_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_clash_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_clash_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x230DC */ static CarPilotPart s_rob_parts_hi_draq[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_draq_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_draq_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_draq_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_draq_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23198 */ static CarPilotPart s_rob_parts_hi_neelsen[6] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_neelsen_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_neelsen_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_neelsen_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_neelsen_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_STICK"}, s_rob_bones_hi_neelsen_stick, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23270 */ static CarPilotPart s_rob_parts_hi_roger[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_roger_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_roger_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_roger_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_roger_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23324 */ static CarPilotPart s_rob_parts_hi_beastman[7] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_beastman_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_beastman_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_beastman_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_beastman_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"KATAATE_R"}, s_rob_bones_hi_jody_kataate_r, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"KATAATE_L"}, s_rob_bones_hi_jody_kataate_l, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23428 */ static CarPilotPart s_rob_parts_hi_tanaka[6] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_tanaka_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_tanaka_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_tanaka_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_tanaka_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_MEKA"}, s_rob_bones_hi_tanaka_meka, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23500 */ static CarPilotPart s_rob_parts_hi_baba[7] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_baba_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_baba_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_baba_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_baba_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"KATAATE_R"}, s_rob_bones_hi_jody_kataate_r, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"KATAATE_L"}, s_rob_bones_hi_jody_kataate_l, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x235FC */ static CarPilotPart s_rob_parts_hi_kate[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_kate_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_kate_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_kate_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_kate_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x236B8 */ static CarPilotPart s_rob_parts_hi_arrow[6] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_arrow_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_arrow_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_arrow_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_arrow_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_OWL"}, s_rob_bones_hi_arrow_owl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23790 */ static CarPilotPart s_rob_parts_hi_leon[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_leon_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_leon_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_leon_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_leon_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23844 */ static CarPilotPart s_rob_parts_hi_gordon[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_gordon_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_gordon_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_gordon_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_gordon_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x238F8 */ static CarPilotPart s_rob_parts_hi_michael[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_michael_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_michael_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_michael_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_michael_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x239AC */ static CarPilotPart s_rob_parts_hi_guster[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_guster_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_guster_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_guster_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_guster_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23A60 */ static CarPilotPart s_rob_parts_hi_james[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_james_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_james_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_james_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_james_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23B14 */ static CarPilotPart s_rob_parts_hi_blood[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_blood_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_blood_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_blood_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_blood_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23BC8 */ static CarPilotPart s_rob_parts_hi_shadow[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_shadow_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_shadow_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_shadow_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_shadow_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23C7C */ static CarPilotPart s_rob_parts_hi_mrs[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_mrs_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_mrs_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_mrs_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_mrs_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23D30 */ static CarPilotPart s_rob_parts_hi_goma[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_goma_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_goma_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_goma_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_goma_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23DE4 */ static CarPilotPart s_rob_parts_hi_shio[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_shio_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_shio_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_shio_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_shio_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23E98 */ static CarPilotPart s_rob_parts_hi_ead[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_ead_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_ead_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_ead_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_ead_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x23F4C */ static CarPilotPart s_rob_parts_hi_zoda[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_zoda_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_zoda_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_zoda_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_zoda_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24000 */ static CarPilotPart s_rob_parts_hi_billy[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_billy_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_billy_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_billy_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_billy_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x240B4 */ static CarPilotPart s_rob_parts_hi_gazelle[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_gazelle_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_gazelle_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_gazelle_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_gazelle_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24168 */ static CarPilotPart s_rob_parts_hi_rex[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_rex_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_rex_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_rex_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_rex_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2421C */ static CarPilotPart s_rob_parts_hi_prisia[7] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_prisia_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_prisia_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_prisia_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_prisia_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"KATAATE_R"}, s_rob_bones_hi_jody_kataate_r, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"KATAATE_L"}, s_rob_bones_hi_jody_kataate_l, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24320 */ static CarPilotPart s_rob_parts_hi_daigoroh[6] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_daigoroh_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_daigoroh_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_daigoroh_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_daigoroh_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_KATANA"}, s_rob_bones_hi_daigoroh_katana, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x243F8 */ static CarPilotPart s_rob_parts_hi_qqq[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_qqq_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_qqq_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_qqq_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_qqq_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x244AC */ static CarPilotPart s_rob_parts_hi_digiboy[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_digiboy_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_digiboy_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_digiboy_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_digiboy_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24560 */ static CarPilotPart s_rob_parts_hi_don[6] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_don_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_don_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_don_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_don_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_STICK"}, s_rob_bones_hi_don_stick, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2463C */ static CarPilotPart s_rob_parts_hi_pj[6] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_pj_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_pj_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_pj_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_pj_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_OP"}, s_rob_bones_hi_pj_op, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24714 */ static CarPilotPart s_rob_parts_hi_dai[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_dai_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_dai_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_dai_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_dai_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x247C8 */ static CarPilotPart s_rob_parts_hi_san[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_san_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_san_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_san_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_san_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2487C */ static CarPilotPart s_rob_parts_hi_gen[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_gen_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_gen_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_gen_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_gen_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24930 */ static CarPilotPart s_rob_parts_hi_lily[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_lily_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_lily_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_lily_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_lily_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24A94 */ static CarPilotPart s_rob_parts_hi_spade[21] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_spade_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_spade_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_spade_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_spade_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_JOKER01"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_JOKER02"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_JOKER03"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_JOKER04"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_ACE01"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_ACE02"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_ACE03"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_ACE04"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL01"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL02"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL03"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL04"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL05"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL06"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL07"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL08"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24D88 */ static CarPilotPart s_rob_parts_hi_sherlock[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_sherlock_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_sherlock_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_sherlock_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_sherlock_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24E3C */ static CarPilotPart s_rob_parts_hi_interviewer[5] = {
    {0, 0, {"BODY"}, s_rob_bones_hi_interviewer_body, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 5, {"FACE"}, s_rob_bones_hi_interviewer_face, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_hi_interviewer_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_hi_interviewer_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BOARD"}, s_rob_bones_hi_gazelle_board, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24EF8 */ static CarPilotPart s_rob_parts_1000_falcon[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_falcon_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24F1C */ static CarPilotPart s_rob_parts_1000_boss[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_boss_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24F40 */ static CarPilotPart s_rob_parts_1000_goroh[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_goroh_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24F64 */ static CarPilotPart s_rob_parts_1000_pico[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_pico_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24F88 */ static CarPilotPart s_rob_parts_1000_stewart[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_stewart_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24FAC */ static CarPilotPart s_rob_parts_1000_jody[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_jody_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24FD0 */ static CarPilotPart s_rob_parts_1000_octman[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_octman_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x24FF4 */ static CarPilotPart s_rob_parts_1000_clash[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_clash_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25018 */ static CarPilotPart s_rob_parts_1000_draq[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_draq_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2503C */ static CarPilotPart s_rob_parts_1000_jack[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_jack_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25060 */ static CarPilotPart s_rob_parts_1000_neelsen[2] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_neelsen_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_STICK"}, s_rob_bones_hi_neelsen_stick, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x250A8 */ static CarPilotPart s_rob_parts_1000_roger[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_roger_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x250CC */ static CarPilotPart s_rob_parts_1000_beastman[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_beastman_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x250F0 */ static CarPilotPart s_rob_parts_1000_tanaka[2] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_tanaka_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_MEKA"}, s_rob_bones_hi_tanaka_meka, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25138 */ static CarPilotPart s_rob_parts_1000_baba[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_baba_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2515C */ static CarPilotPart s_rob_parts_1000_kate[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_kate_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25180 */ static CarPilotPart s_rob_parts_1000_leon[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_leon_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x251A4 */ static CarPilotPart s_rob_parts_1000_arrow[2] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_arrow_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_OWL"}, s_rob_bones_hi_arrow_owl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x251EC */ static CarPilotPart s_rob_parts_1000_gordon[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_gordon_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25210 */ static CarPilotPart s_rob_parts_1000_michael[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_michael_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25234 */ static CarPilotPart s_rob_parts_1000_guster[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_guster_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25258 */ static CarPilotPart s_rob_parts_1000_james[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_james_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2527C */ static CarPilotPart s_rob_parts_1000_blood[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_blood_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x252A0 */ static CarPilotPart s_rob_parts_1000_shadow[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_shadow_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x252C4 */ static CarPilotPart s_rob_parts_1000_mrs[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_mrs_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x252E8 */ static CarPilotPart s_rob_parts_1000_goma[3] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_goma_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_1000_goma_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_1000_goma_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25354 */ static CarPilotPart s_rob_parts_1000_shio[3] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_shio_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_1000_shio_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_1000_shio_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x253C0 */ static CarPilotPart s_rob_parts_1000_ead[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_ead_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x253E4 */ static CarPilotPart s_rob_parts_1000_zoda[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_zoda_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25408 */ static CarPilotPart s_rob_parts_1000_gazelle[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_gazelle_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2542C */ static CarPilotPart s_rob_parts_1000_billy[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_billy_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25450 */ static CarPilotPart s_rob_parts_1000_rex[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_rex_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25474 */ static CarPilotPart s_rob_parts_1000_prisia[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_prisia_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25498 */ static CarPilotPart s_rob_parts_1000_daigoroh[2] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_daigoroh_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_KATANA"}, s_rob_bones_hi_daigoroh_katana, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x254E0 */ static CarPilotPart s_rob_parts_1000_qqq[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_qqq_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25504 */ static CarPilotPart s_rob_parts_1000_digiboy[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_digiboy_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25528 */ static CarPilotPart s_rob_parts_1000_don[2] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_don_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_STICK"}, s_rob_bones_hi_don_stick, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25570 */ static CarPilotPart s_rob_parts_1000_pj[2] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_pj_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_OP"}, s_rob_bones_hi_pj_op, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x255B8 */ static CarPilotPart s_rob_parts_1000_dai[3] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_dai_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_1000_dai_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_1000_dai_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25624 */ static CarPilotPart s_rob_parts_1000_san[3] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_san_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_1000_san_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_1000_san_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25690 */ static CarPilotPart s_rob_parts_1000_gen[3] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_gen_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 10, {"HANDL"}, s_rob_bones_1000_gen_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 15, {"HANDR"}, s_rob_bones_1000_gen_handl, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x256FC */ static CarPilotPart s_rob_parts_1000_lily[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_lily_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25720 */ static CarPilotPart s_rob_parts_1000_spade[17] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_spade_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_JOKER01"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_JOKER02"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_JOKER03"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_JOKER04"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_ACE01"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_ACE02"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_ACE03"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_CARD_ACE04"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL01"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL02"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL03"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL04"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL05"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL06"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL07"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
    {0, 0, {"_BALL08"}, s_rob_bones_hi_spade_card_joker01, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25984 */ static CarPilotPart s_rob_parts_1000_sherlock[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_sherlock_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x259A8 */ static CarPilotPart s_rob_parts_1000_interviewer[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_1000_interviewer_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x259CC */ static CarPilotPart s_rob_parts_500_falcon[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_falcon_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x259F0 */ static CarPilotPart s_rob_parts_500_boss[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_boss_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25A14 */ static CarPilotPart s_rob_parts_500_goroh[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_goroh_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25A38 */ static CarPilotPart s_rob_parts_500_pico[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_pico_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25A5C */ static CarPilotPart s_rob_parts_500_stewart[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_stewart_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25A80 */ static CarPilotPart s_rob_parts_500_jody[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_jody_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25AA4 */ static CarPilotPart s_rob_parts_500_octman[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_octman_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25AC8 */ static CarPilotPart s_rob_parts_500_clash[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_clash_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25AEC */ static CarPilotPart s_rob_parts_500_draq[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_draq_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25B10 */ static CarPilotPart s_rob_parts_500_jack[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_jack_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25B34 */ static CarPilotPart s_rob_parts_500_neelsen[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_neelsen_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25B58 */ static CarPilotPart s_rob_parts_500_roger[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_roger_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25B7C */ static CarPilotPart s_rob_parts_500_beastman[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_beastman_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25BA0 */ static CarPilotPart s_rob_parts_500_tanaka[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_tanaka_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25BC4 */ static CarPilotPart s_rob_parts_500_baba[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_baba_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25BE8 */ static CarPilotPart s_rob_parts_500_kate[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_kate_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25C0C */ static CarPilotPart s_rob_parts_500_leon[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_leon_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25C30 */ static CarPilotPart s_rob_parts_500_arrow[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_arrow_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25C54 */ static CarPilotPart s_rob_parts_500_gordon[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_gordon_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25C78 */ static CarPilotPart s_rob_parts_500_michael[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_michael_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25C9C */ static CarPilotPart s_rob_parts_500_guster[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_guster_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25CC0 */ static CarPilotPart s_rob_parts_500_james[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_james_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25CE4 */ static CarPilotPart s_rob_parts_500_blood[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_blood_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25D08 */ static CarPilotPart s_rob_parts_500_shadow[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_shadow_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25D2C */ static CarPilotPart s_rob_parts_500_mrs[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_mrs_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25D50 */ static CarPilotPart s_rob_parts_500_goma[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_goma_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25D74 */ static CarPilotPart s_rob_parts_500_shio[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_shio_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25D98 */ static CarPilotPart s_rob_parts_500_ead[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_ead_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25DBC */ static CarPilotPart s_rob_parts_500_zoda[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_zoda_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25DE0 */ static CarPilotPart s_rob_parts_500_gazelle[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_gazelle_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25E04 */ static CarPilotPart s_rob_parts_500_billy[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_billy_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25E28 */ static CarPilotPart s_rob_parts_500_rex[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_rex_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25E4C */ static CarPilotPart s_rob_parts_500_prisia[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_prisia_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25E70 */ static CarPilotPart s_rob_parts_500_daigoroh[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_daigoroh_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25E94 */ static CarPilotPart s_rob_parts_500_qqq[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_qqq_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25EB8 */ static CarPilotPart s_rob_parts_500_digiboy[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_digiboy_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25EDC */ static CarPilotPart s_rob_parts_500_don[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_don_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25F00 */ static CarPilotPart s_rob_parts_500_pj[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_pj_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25F24 */ static CarPilotPart s_rob_parts_500_dai[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_dai_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25F48 */ static CarPilotPart s_rob_parts_500_san[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_san_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25F6C */ static CarPilotPart s_rob_parts_500_gen[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_gen_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25F90 */ static CarPilotPart s_rob_parts_500_lily[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_lily_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25FB4 */ static CarPilotPart s_rob_parts_500_spade[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_spade_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25FD8 */ static CarPilotPart s_rob_parts_500_sherlock[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_sherlock_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x25FFC */ static CarPilotPart s_rob_parts_500_interviewer[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_500_interviewer_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26020 */ static CarPilotPart s_rob_parts_100_falcon[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_falcon_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26044 */ static CarPilotPart s_rob_parts_100_boss[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_boss_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26068 */ static CarPilotPart s_rob_parts_100_goroh[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_goroh_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2608C */ static CarPilotPart s_rob_parts_100_pico[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_pico_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x260B0 */ static CarPilotPart s_rob_parts_100_stewart[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_stewart_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x260D4 */ static CarPilotPart s_rob_parts_100_jody[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_jody_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x260F8 */ static CarPilotPart s_rob_parts_100_octman[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_octman_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2611C */ static CarPilotPart s_rob_parts_100_clash[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_clash_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26140 */ static CarPilotPart s_rob_parts_100_draq[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_draq_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26164 */ static CarPilotPart s_rob_parts_100_jack[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_jack_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26188 */ static CarPilotPart s_rob_parts_100_neelsen[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_neelsen_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x261AC */ static CarPilotPart s_rob_parts_100_roger[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_roger_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x261D0 */ static CarPilotPart s_rob_parts_100_beastman[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_beastman_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x261F4 */ static CarPilotPart s_rob_parts_100_tanaka[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_tanaka_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26218 */ static CarPilotPart s_rob_parts_100_baba[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_baba_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2623C */ static CarPilotPart s_rob_parts_100_kate[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_kate_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26260 */ static CarPilotPart s_rob_parts_100_leon[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_leon_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26284 */ static CarPilotPart s_rob_parts_100_arrow[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_arrow_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x262A8 */ static CarPilotPart s_rob_parts_100_gordon[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_gordon_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x262CC */ static CarPilotPart s_rob_parts_100_michael[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_michael_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x262F0 */ static CarPilotPart s_rob_parts_100_guster[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_guster_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26314 */ static CarPilotPart s_rob_parts_100_james[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_james_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26338 */ static CarPilotPart s_rob_parts_100_blood[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_blood_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2635C */ static CarPilotPart s_rob_parts_100_shadow[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_shadow_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26380 */ static CarPilotPart s_rob_parts_100_mrs[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_mrs_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x263A4 */ static CarPilotPart s_rob_parts_100_goma[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_goma_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x263C8 */ static CarPilotPart s_rob_parts_100_shio[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_shio_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x263EC */ static CarPilotPart s_rob_parts_100_ead[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_ead_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26410 */ static CarPilotPart s_rob_parts_100_zoda[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_zoda_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26434 */ static CarPilotPart s_rob_parts_100_gazelle[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_gazelle_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26458 */ static CarPilotPart s_rob_parts_100_billy[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_billy_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2647C */ static CarPilotPart s_rob_parts_100_rex[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_rex_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x264A0 */ static CarPilotPart s_rob_parts_100_prisia[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_prisia_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x264C4 */ static CarPilotPart s_rob_parts_100_daigoroh[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_daigoroh_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x264E8 */ static CarPilotPart s_rob_parts_100_qqq[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_qqq_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2650C */ static CarPilotPart s_rob_parts_100_digiboy[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_digiboy_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26530 */ static CarPilotPart s_rob_parts_100_don[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_don_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26554 */ static CarPilotPart s_rob_parts_100_pj[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_pj_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26578 */ static CarPilotPart s_rob_parts_100_dai[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_dai_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2659C */ static CarPilotPart s_rob_parts_100_san[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_san_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x265C0 */ static CarPilotPart s_rob_parts_100_gen[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_gen_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x265E4 */ static CarPilotPart s_rob_parts_100_lily[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_lily_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26608 */ static CarPilotPart s_rob_parts_100_spade[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_spade_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x2662C */ static CarPilotPart s_rob_parts_100_sherlock[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_sherlock_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};
/* 0x26650 */ static CarPilotPart s_rob_parts_100_interviewer[1] = {
    {0, 0, {"c_hara"}, s_rob_bones_100_interviewer_c_hara, 0.0f, 0.0f, 0.0f, {0.0f, 0.0f, 0.0f}},
};

/* 0x26674 */ static const u32 s_rob_pilot_flags[ROB_PILOT_NUM] = {
    0xF4000000u, 0xFC000000u, 0xF4000000u, 0xF4000000u, 0xF4000000u, 0xF4000000u, 0xF4000000u, 0xB4000000u,
    0xF4000000u, 0xF4000000u, 0xF4000000u, 0xFC000000u, 0xF4000000u, 0xFC000000u, 0xF4000000u, 0xF4000000u,
    0xF4000000u, 0xF4000000u, 0xFC000000u, 0xF4000000u, 0xFC000000u, 0xF4000000u, 0xF4000000u, 0xF4000000u,
    0xF4000000u, 0xF4000000u, 0xF4000000u, 0xFC000000u, 0xF4000000u, 0xF4000000u, 0xF4000000u, 0xF4000000u,
    0xF4000000u, 0xF4000000u, 0xF4000000u, 0xFC000000u, 0xFC000000u, 0xFC000000u, 0xF4000000u, 0xF4000000u,
    0xF4000000u, 0xF4000000u, 0xF4000000u, 0xF4000000u, 0xF0000000u,
};

/* 0x26728 */ static CarPilotPart* const s_rob_parts_hi[ROB_PILOT_NUM] = {
    s_rob_parts_hi_gazelle, s_rob_parts_hi_jody, s_rob_parts_hi_stewart, s_rob_parts_hi_baba, s_rob_parts_hi_goroh,
    s_rob_parts_hi_pico, s_rob_parts_hi_falcon, s_rob_parts_hi_octman, s_rob_parts_hi_ead, s_rob_parts_hi_james,
    s_rob_parts_hi_billy, s_rob_parts_hi_kate, s_rob_parts_hi_zoda, s_rob_parts_hi_jack, s_rob_parts_hi_rex,
    s_rob_parts_hi_gordon, s_rob_parts_hi_guster, s_rob_parts_hi_beastman, s_rob_parts_hi_leon,
    s_rob_parts_hi_arrow, s_rob_parts_hi_mrs, s_rob_parts_hi_shio, s_rob_parts_hi_neelsen, s_rob_parts_hi_michael,
    s_rob_parts_hi_blood, s_rob_parts_hi_tanaka, s_rob_parts_hi_draq, s_rob_parts_hi_roger, s_rob_parts_hi_clash,
    s_rob_parts_hi_shadow, s_rob_parts_hi_boss, s_rob_parts_hi_don, s_rob_parts_hi_digiboy, s_rob_parts_hi_dai,
    s_rob_parts_hi_spade, s_rob_parts_hi_daigoroh, s_rob_parts_hi_prisia, s_rob_parts_hi_lily, s_rob_parts_hi_pj,
    s_rob_parts_hi_qqq, s_rob_parts_hi_sherlock, s_rob_parts_hi_goma, s_rob_parts_hi_san, s_rob_parts_hi_gen,
    s_rob_parts_hi_interviewer,
};
/* 0x267DC */ static const s32 s_rob_part_num_hi[ROB_PILOT_NUM] = {
    5, 7, 5, 7, 5, 5, 6, 3, 5, 5, 5, 5, 5, 5, 5, 5,
    5, 7, 5, 6, 5, 5, 6, 5, 5, 6, 5, 5, 5, 5, 5, 6,
    5, 5, 21, 6, 7, 5, 6, 5, 5, 5, 5, 5, 5,
};
/* 0x26890 */ static CarPilotPart* const s_rob_parts_1000[ROB_PILOT_NUM] = {
    s_rob_parts_1000_gazelle, s_rob_parts_1000_jody, s_rob_parts_1000_stewart, s_rob_parts_1000_baba,
    s_rob_parts_1000_goroh, s_rob_parts_1000_pico, s_rob_parts_1000_falcon, s_rob_parts_1000_octman,
    s_rob_parts_1000_ead, s_rob_parts_1000_james, s_rob_parts_1000_billy, s_rob_parts_1000_kate,
    s_rob_parts_1000_zoda, s_rob_parts_1000_jack, s_rob_parts_1000_rex, s_rob_parts_1000_gordon,
    s_rob_parts_1000_guster, s_rob_parts_1000_beastman, s_rob_parts_1000_leon, s_rob_parts_1000_arrow,
    s_rob_parts_1000_mrs, s_rob_parts_1000_shio, s_rob_parts_1000_neelsen, s_rob_parts_1000_michael,
    s_rob_parts_1000_blood, s_rob_parts_1000_tanaka, s_rob_parts_1000_draq, s_rob_parts_1000_roger,
    s_rob_parts_1000_clash, s_rob_parts_1000_shadow, s_rob_parts_1000_boss, s_rob_parts_1000_don,
    s_rob_parts_1000_digiboy, s_rob_parts_1000_dai, s_rob_parts_1000_spade, s_rob_parts_1000_daigoroh,
    s_rob_parts_1000_prisia, s_rob_parts_1000_lily, s_rob_parts_1000_pj, s_rob_parts_1000_qqq,
    s_rob_parts_1000_sherlock, s_rob_parts_1000_goma, s_rob_parts_1000_san, s_rob_parts_1000_gen,
    s_rob_parts_1000_interviewer,
};
/* 0x26944 */ static const s32 s_rob_part_num_1000[ROB_PILOT_NUM] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 2, 1, 3, 2, 1, 1, 2, 1, 1, 1, 1, 1, 2,
    1, 3, 17, 2, 1, 1, 2, 1, 1, 3, 3, 3, 1,
};
/* 0x269F8 */ static CarPilotPart* const s_rob_parts_500[ROB_PILOT_NUM] = {
    s_rob_parts_500_gazelle, s_rob_parts_500_jody, s_rob_parts_500_stewart, s_rob_parts_500_baba,
    s_rob_parts_500_goroh, s_rob_parts_500_pico, s_rob_parts_500_falcon, s_rob_parts_500_octman,
    s_rob_parts_500_ead, s_rob_parts_500_james, s_rob_parts_500_billy, s_rob_parts_500_kate, s_rob_parts_500_zoda,
    s_rob_parts_500_jack, s_rob_parts_500_rex, s_rob_parts_500_gordon, s_rob_parts_500_guster,
    s_rob_parts_500_beastman, s_rob_parts_500_leon, s_rob_parts_500_arrow, s_rob_parts_500_mrs,
    s_rob_parts_500_shio, s_rob_parts_500_neelsen, s_rob_parts_500_michael, s_rob_parts_500_blood,
    s_rob_parts_500_tanaka, s_rob_parts_500_draq, s_rob_parts_500_roger, s_rob_parts_500_clash,
    s_rob_parts_500_shadow, s_rob_parts_500_boss, s_rob_parts_500_don, s_rob_parts_500_digiboy, s_rob_parts_500_dai,
    s_rob_parts_500_spade, s_rob_parts_500_daigoroh, s_rob_parts_500_prisia, s_rob_parts_500_lily,
    s_rob_parts_500_pj, s_rob_parts_500_qqq, s_rob_parts_500_sherlock, s_rob_parts_500_goma, s_rob_parts_500_san,
    s_rob_parts_500_gen, s_rob_parts_500_interviewer,
};
/* 0x26AAC */ static const s32 s_rob_part_num_500[ROB_PILOT_NUM] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
};
/* 0x26B60 */ CarPilotPart* g_pilot_parts[CAR_PILOT_FILE_NAME_NUM] = {
    s_rob_parts_100_gazelle, s_rob_parts_100_jody, s_rob_parts_100_stewart, s_rob_parts_100_baba,
    s_rob_parts_100_goroh, s_rob_parts_100_pico, s_rob_parts_100_falcon, s_rob_parts_100_octman,
    s_rob_parts_100_ead, s_rob_parts_100_james, s_rob_parts_100_billy, s_rob_parts_100_kate, s_rob_parts_100_zoda,
    s_rob_parts_100_jack, s_rob_parts_100_rex, s_rob_parts_100_gordon, s_rob_parts_100_guster,
    s_rob_parts_100_beastman, s_rob_parts_100_leon, s_rob_parts_100_arrow, s_rob_parts_100_mrs,
    s_rob_parts_100_shio, s_rob_parts_100_neelsen, s_rob_parts_100_michael, s_rob_parts_100_blood,
    s_rob_parts_100_tanaka, s_rob_parts_100_draq, s_rob_parts_100_roger, s_rob_parts_100_clash,
    s_rob_parts_100_shadow, s_rob_parts_100_boss, s_rob_parts_100_don, s_rob_parts_100_digiboy, s_rob_parts_100_dai,
    s_rob_parts_100_spade, s_rob_parts_100_daigoroh, s_rob_parts_100_prisia, s_rob_parts_100_lily,
    s_rob_parts_100_pj, s_rob_parts_100_qqq, s_rob_parts_100_sherlock, s_rob_parts_100_goma, s_rob_parts_100_san,
    s_rob_parts_100_gen, s_rob_parts_100_interviewer,
};
/* 0x26C14 */ s32 g_pilot_part_num[CAR_PILOT_FILE_NAME_NUM] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
};

/* 0x26CC8: the mirror table of the left hand's motion player (rob 0x95950): each of the 17 bones of a hand
 * takes its own keys with the rotations about x and y negated (the hand motions are made for the right hand). */
#define ROB_HAND_BONE_NUM 17
static const MotMirror s_rob_hand_mirror[ROB_HAND_BONE_NUM] = {
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 0, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 1, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 2, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 3, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 4, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 5, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 6, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 7, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 8, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 9, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 10, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 11, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 12, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 13, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 14, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 15, {0, 0}},
    {MOT_MIRROR_NEG_ROT_X | MOT_MIRROR_NEG_ROT_Y, 0, 0, 0, 16, {0, 0}},
};

/* 0x26DC0: the motions of the mouth shapes of the lip sync (SelCarLip.shape / shape_prev, rob 0x97288). */
#define ROB_LIP_SHAPE_NUM 6
static const char* const s_rob_lip_shapes[ROB_LIP_SHAPE_NUM] = {"LIP_A", "LIP_I", "LIP_U",
                                                                "LIP_E", "LIP_O", "FACE_DEF"};

/* 0x26F94 */ static const char* const s_rob_interview_voices[ROB_PILOT_NUM] = {
    "int_02", "int_03", "int_04", "int_04_fear", "int_05_fear", "int_14", "int_15", "int_16", "int_18", "int_20",
    "int_21", "int_23", "int_24", "int_27", "int_28", "int_31", "int_31", "int_33", "int_34", "int_35", "int_36",
    "int_37", "int_50", "int_51", "int_52", "int_com_1", "int_com_2", "int_com_3", "int_com_4", "int_com_5",
    "int_com_6", "int_com_7", "int_com_8", "int_com_9", "int_com_10", "int_com2_1", "int_com2_2", "int_com2_3",
    "int_com2_4", "int_com2_5", "int_com2_6", "int_com2_7", "int_com2_8", "int_com2_9", "int_com2_10",
};

/* 0x274D4 */ static const RobAcceMotion s_rob_acce_motions[66] = {
    {0, 0, "gazelle_board", "BOARD"},
    {1, 0, "jody_board", "BOARD"},
    {2, 0, "stewart_board", "BOARD"},
    {3, 0, "baba_board", "BOARD"},
    {4, 0, "goroh_board", "BOARD"},
    {5, 0, "pico_board", "BOARD"},
    {6, 0, "falcon_board", "BOARD"},
    {7, 0, "octman_board", "BOARD"},
    {8, 0, "ead_board", "BOARD"},
    {9, 0, "james_board", "BOARD"},
    {10, 0, "billy_board", "BOARD"},
    {11, 0, "kate_board", "BOARD"},
    {12, 0, "zoda_board", "BOARD"},
    {13, 0, "jack_board", "BOARD"},
    {14, 0, "rex_board", "BOARD"},
    {15, 0, "gordon_board", "BOARD"},
    {16, 0, "guster_board", "BOARD"},
    {17, 0, "beastman_board", "BOARD"},
    {18, 0, "leon_board", "BOARD"},
    {19, 0, "arrow_board", "BOARD"},
    {20, 0, "mrs_board", "BOARD"},
    {21, 0, "shio_board", "BOARD"},
    {22, 0, "neelsen_board", "BOARD"},
    {23, 0, "michael_board", "BOARD"},
    {24, 0, "blood_board", "BOARD"},
    {25, 0, "tanaka_board", "BOARD"},
    {26, 0, "draq_board", "BOARD"},
    {27, 0, "roger_board", "BOARD"},
    {28, 0, "clash_board", "BOARD"},
    {29, 0, "shadow_board", "BOARD"},
    {30, 0, "boss_board", "BOARD"},
    {31, 0, "don_board", "BOARD"},
    {32, 0, "digiboy_board", "BOARD"},
    {33, 0, "dai_board", "BOARD"},
    {34, 0, "spade_board", "BOARD"},
    {35, 0, "daigoroh_board", "BOARD"},
    {36, 0, "prisia_board", "BOARD"},
    {37, 0, "lily_board", "BOARD"},
    {38, 0, "pj_board", "BOARD"},
    {39, 0, "qqq_board", "BOARD"},
    {40, 0, "sherlock_board", "BOARD"},
    {41, 0, "goma_board", "BOARD"},
    {42, 0, "san_board", "BOARD"},
    {43, 0, "gen_board", "BOARD"},
    {25, 1, "tanaka_meka", "MEKA"},
    {19, 1, "arrow_owl", "OWL"},
    {22, 1, "neelsen_stick", "TUE"},
    {35, 1, "daigoroh_katana", "KATANA"},
    {31, 1, "don_stick", "TUE"},
    {38, 1, "pj_op", "OP"},
    {34, 1, "spade_card_ace01", "CARD_ACE01"},
    {34, 2, "spade_card_ace02", "CARD_ACE02"},
    {34, 3, "spade_card_ace03", "CARD_ACE03"},
    {34, 4, "spade_card_ace04", "CARD_ACE04"},
    {34, 5, "spade_card_joker01", "CARD_JOKER01"},
    {34, 6, "spade_card_joker02", "CARD_JOKER02"},
    {34, 7, "spade_card_joker03", "CARD_JOKER03"},
    {34, 8, "spade_card_joker04", "CARD_JOKER04"},
    {34, 9, "spade_ball01", "BALL01"},
    {34, 10, "spade_ball02", "BALL02"},
    {34, 11, "spade_ball03", "BALL03"},
    {34, 12, "spade_ball04", "BALL04"},
    {34, 13, "spade_ball05", "BALL05"},
    {34, 14, "spade_ball06", "BALL06"},
    {34, 15, "spade_ball07", "BALL07"},
    {34, 16, "spade_ball08", "BALL08"},
};
/* 0x277EC */ static const u32 s_rob_acce_motion_num = 66;

/* .rodata 0x3E48: the name parts of the files of each model set: [0] of the texture files ("%s%s%s.tpl":
 * pilot, this, colour variant; the "_3000" model set uses the full model's textures), [1] of the model and
 * archive files (rob 0x96230). */
static const char* const s_rob_set_suffixes[2][SEL_CAR_GMA_NUM] = {
    {"", "", "_1000", "_500", "_100"},
    {"", "_3000", "_1000", "_500", "_100"},
};
/* .rodata 0x3E70: the name parts of the colour variants. */
static const char* const s_rob_color_suffixes[SEL_CAR_COLOR_NUM] = {"", "_cv1", "_cv2", "_cv3"};

/* .rodata 0x3F88: SelCarAnim.state of a slot that follows no MotAsgList channel. */
static const MotAsgState s_rob_state_none = {0xFFFF, 0xFFFF, -1.0f, 0xFFFF, 0xFFFF};

/* 0x26DD8: the lip sync level (of the ".ltt" samples) that opens the mouth fully (rob 0x97288); the debug
 * viewer changes it ("VOL", 1..100). */
static f32 s_rob_lip_volume = 50.0f;
/* 0x277F0: a random seed of rob.c that is stepped when the "_BOARD" part is drawn (the value is never used). */
static u32 s_rob_board_seed = 0xC7382A7Eu;

/* ---- .bss 0x6E960-0x6E9FF ---- */
/* 0x6E960 */ static s32 s_rob_debug_cursor;    /* the debug viewer's menu line */
/* 0x6E964 */ static s32 s_rob_debug_model;     /* model id shown */
/* 0x6E968 */ static s32 s_rob_debug_gma;       /* model set shown */
/* 0x6E96C */ static s32 s_rob_debug_color;     /* colour variant shown */
/* 0x6E970 */ static s32 s_rob_debug_gray;      /* grey background */
/* 0x6E974 */ static s32 s_rob_debug_voice;     /* voice played with X */
/* 0x6E978 */ static s32 s_rob_debug_menu_open; /* the menu is open (otherwise the model list is shown) */
/* 0x6E97C */ static s32 s_rob_debug_first;     /* set by rob_debug_init, cleared by the first update */
/* 0x6E980 */ static s32 s_rob_debug_list_mode; /* the motion list mode (rob_debug_update_list) */
/* 0x6E984 */ static s32 s_rob_debug_clear_gray; /* rob_debug_set_clear_color clears the screen grey */
/* 0x6E988 */ static s16 s_rob_digiboy_wheel_rot; /* angle of DIGIBOY's wheels */
/* 0x6E98C */ static u32 s_rob_mal_acce_index;  /* the prop whose motion names rob 0x96AE8 resolves */
/* 0x6E990 */ static RobMotionList s_rob_motion_list_buf;

/* 0x27920: the debug viewer's motion list. */
static RobMotionList* s_rob_motion_list = &s_rob_motion_list_buf;
/* 0x27924: the debug viewer shows every menu line (motion slots, voices) and offers the motion list. */
static s32 s_rob_debug_all = 1;
/* 0x27AB0: DIGIBOY's wheels: the height (z of the bone matrix) of each wheel in the previous frame. */
static f32 s_rob_digiboy_wheel_z[2][2] = {{0.0f, 0.0f}, {0.0f, 0.0f}};

/* A flame of JOHN TANAKA's jets (rob 0x977BC): the model `model` of his model set at `pos` in bone 2. */
typedef struct RobFlame {
    /* 0x0 */ Vec pos;
    /* 0xC */ const char* model;
} RobFlame; /* size = 0x10 (console) */

/* 0x27CF0 */ static const RobFlame s_rob_tanaka_flames[8] = {
    {{-0.019215f, 0.004005f, 0.0265f}, "FIRE1"},  {{-0.019215f, 0.004005f, -0.0265f}, "FIRE1"},
    {{-0.019215f, -0.016995f, 0.0265f}, "FIRE2"}, {{-0.019215f, -0.016995f, -0.0265f}, "FIRE2"},
    {{0.009785f, 0.033005f, 0.013f}, "FIRE2"},    {{0.009785f, 0.033005f, -0.013f}, "FIRE2"},
    {{0.009785f, 0.046005f, 0.0165f}, "FIRE2"},   {{0.009785f, 0.046005f, -0.0165f}, "FIRE2"},
};

/* ================================================================================================
 * Code
 * ============================================================================================== */

/* The game's random numbers (main.dol's g_rand_seed; written out inline in the original). */
static inline u32 rob_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (g_rand_seed >> 16) & 0x7FFF;
}

/* The pilots made of several figures (SEL_MACHINE_VARIANT_A / _B and their extra models) load their hand
 * motions with the "_1000" model set too (written out inline in the original). */
static inline BOOL rob_has_figures(s32 model) {
    BOOL ret = FALSE;
    if (model == ROB_PILOT_SHIO || model == ROB_PILOT_GOMA || model == ROB_PILOT_DAI || model == ROB_PILOT_SAN ||
        model == ROB_PILOT_GEN) {
        ret = TRUE;
    }
    return ret;
}

/* The motion file of prop `index` of model id `model` (NULL: none; a lookup in s_rob_acce_motions written
 * out inline in the original). */
static inline const char* rob_acce_file(u32 model, u32 index) {
    const RobAcceMotion* e = s_rob_acce_motions;
    u32 i;
    for (i = 0; i < s_rob_acce_motion_num; i++, e++) {
        if (model == e->model && index == e->index) {
            return s_rob_acce_motions[i].file;
        }
    }
    return NULL;
}

/* The motion name part of prop `index` of model id `model` (NULL: none; inline in the original). */
static inline const char* rob_acce_model_name(u32 model, u32 index) {
    const RobAcceMotion* e = s_rob_acce_motions;
    u32 i;
    for (i = 0; i < s_rob_acce_motion_num; i++, e++) {
        if (model == e->model && index == e->index) {
            return s_rob_acce_motions[i].model_name;
        }
    }
    return NULL;
}

/* The archive of a model's first model set that has one (-1: none; inline in the original). */
static inline s32 rob_first_arc(const SelCar* car) {
    s32 arc = -1;
    s32 i;
    for (i = 0; i < SEL_CAR_GMA_NUM; i++) {
        if (car->arc_ids[i] != -1) {
            arc = car->arc_ids[i];
            break;
        }
    }
    return arc;
}

/* TRUE if a motion slot has its model and motion file (written out inline in the original). */
static inline BOOL rob_anim_loaded(const SelCarAnim* anim) { return anim->motion != NULL && anim->names != NULL; }

/* The entry of a MotAsgList a starting body motion writes its channel to (entry 0; inline in the original). */
static inline MotAsgEntry* rob_mal_entry(MotAsgList* mal) {
    if (mal->entry_cur < mal->entry_num) {
        return &mal->entries[mal->entry_cur];
    }
    return &mal->entries_ext[mal->entry_cur - mal->entries_ext_base];
}

/* What a body motion starting at motion `index` tells the model's MotAsgList: its channel goes into the
 * list's entry 0 (inline in the original; 0 for an unknown motion). */
static inline void rob_mal_set_body_motion(MotAsgList* mal, SelCarAnim* anim, u16 index) {
    s32 channel = rob_mal_find_track(mal, 0, mot_name_list_get(anim->motion->motions, index));
    if (channel < 0) {
        channel = 0;
    }
    mal->entry_cur = 0;
    rob_mal_entry(mal)->track_cur = (u16)channel;
}

/* Matrix A: the model's place (its position raised by y_offset, its rotation and scale; inline in the
 * original). */
static inline void rob_mtxA_place(const SelCar* car) {
    mathutil_mtxA_translate_xyz(car->pos.x, car->pos.y + car->y_offset, car->pos.z);
    mathutil_mtxA_rotate_z(car->rot_z);
    mathutil_mtxA_rotate_y(car->rot_y);
    mathutil_mtxA_rotate_x(car->rot_x);
    mathutil_mtxA_scale_s(car->scale);
}

/* Queues the files of pilot `model` for loading: its models and textures (rob_preload_models), skeletons, motion
 * files and motion assignment list "<pilot>_common.mal". Caller: winning_crowd_init. */
/* @orig main_rel 0x0008E4A4 */
void rob_preload_files(s32 model, u32 gma_mask, u32 color_mask) {
    char path[0x40];
    const char* name = g_pilot_file_names[model];
    const char* file;
    u32 i;

    rob_preload_models(model, gma_mask, color_mask);
    rob_preload_skeletons(model, gma_mask);
    /* Motion files: "<pilot>_win.mta" in the winning mode with model set 3 alone; otherwise "<pilot>_test.mta" and
     * the hand, face, lip, eye and prop files the pilot has (s_rob_pilot_flags), each when gma_mask holds a model
     * set that uses it: sets 0 or 1 (hands: also set 2 for the pilots of several figures; props: sets 0 to 2). */
    if (g_game_mode == MD_WINNING && gma_mask == ROB_MASK_BIT(3)) {
        sprintf(path, "%s_win.mta", name);
        rob_preload_motion_file(path);
    } else {
        sprintf(path, "%s_test.mta", name);
        rob_preload_motion_file(path);
        if ((gma_mask & (rob_has_figures(model) ? 0xE0000000u : 0xC0000000u)) &&
            (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_HAND)) {
            sprintf(path, "%s_hand.mta", name);
            rob_preload_motion_file(path);
        }
        if ((gma_mask & 0xC0000000u) && (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_FACE)) {
            sprintf(path, "%s_face.mta", name);
            rob_preload_motion_file(path);
        }
        if ((gma_mask & 0xC0000000u) && (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_LIP)) {
            sprintf(path, "%s_lip.mta", name);
            rob_preload_motion_file(path);
        }
        if ((gma_mask & 0xC0000000u) && (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_EYE)) {
            sprintf(path, "%s_eye.mta", name);
            rob_preload_motion_file(path);
        }
        if ((gma_mask & 0xE0000000u) && (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_ACCE)) {
            for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
                file = rob_acce_file((u32)model, i);
                /* port: the console's sprintf prints a NULL string as "" (giving ".mta": skipped) */
                sprintf(path, "%s.mta", file != NULL ? file : "");
                if (strcmp(path, ".mta") != 0) {
                    rob_preload_motion_file(path);
                }
            }
        }
    }
    sprintf(path, "%s_common.mal", name);
    rob_preload_motion_file(path);
}

/* Puts colour variant `color` (mod 4) on the textures of every model set that has that variant's textures and
 * makes it the model's colour, if color_mask holds that variant. Callers: interview_rob_create,
 * interview_prop_create, sel_disp_pilot_models, rob_debug_apply, profile_pilot_view_draw, winning_rob_update_look. */
/* @orig main_rel 0x0008E728 */
void rob_set_color(SelCar* car, u8 color) {
    s32 i;
    u8 c;

    if (car != NULL) {
        c = (u8)(color % SEL_CAR_COLOR_NUM);
        if (car->color_mask & ROB_MASK_BIT(c)) {
            for (i = 0; i < SEL_CAR_GMA_NUM; i++) {
                if (car->gmas[i] != NULL && car->tpls[i][c] != NULL) {
                    avload_gma_init_textures(car->gmas[i], car->tpls[i][c]);
                }
            }
            car->color = c;
        }
    }
}

/* .rodata 0x3E8C / 0x3F4C: a motion slot before anything is loaded into it. */
static const SelCarAnim s_rob_anim_zero;

/* Sets `car` up as pilot `model`: masks, place and part lists, then loads its models and textures, skeletons,
 * motion files and motion assignment list and starts the first motions. The files come from the archive of its
 * first model set that has one, otherwise from the disc. Callers: rob_create, rob_create_from_disc. */
/* @orig main_rel 0x0008E7D0 */
void rob_setup(SelCar* car, s32 model, u32 gma_mask, u32 color_mask) {
    char path[0x48];
    const char* name = g_pilot_file_names[model];
    const char* file;
    s32 arc;
    s32 i;
    u32 j;

    car->active = 1;
    arc = rob_first_arc(car);
    if (arc != -1) {
        archive_set_enabled(1);
        ArchiveSetCurrent(arc);
    } else {
        archive_set_enabled(0);
    }
    /* gma_mask 0 means model set 0. gma_index = the first model set in gma_mask (0..4) and color = the first colour
     * variant in color_mask (0..3); a mask with none of them becomes set 0 / variant 0 alone. */
    if (gma_mask == 0) {
        gma_mask = ROB_MASK_BIT(0);
    }
    car->mal = NULL;
    car->mal_file = NULL;
    car->unk_024 = 0;
    car->hand_rest = 0;
    car->flags = 0;
    car->model = model;
    if (gma_mask >> 31) {
        car->gma_index = 0;
    } else if ((gma_mask >> 30) & 1) {
        car->gma_index = 1;
    } else if ((gma_mask >> 29) & 1) {
        car->gma_index = 2;
    } else if ((gma_mask >> 28) & 1) {
        car->gma_index = 3;
    } else if ((gma_mask >> 27) & 1) {
        car->gma_index = 4;
    } else {
        car->gma_index = 0;
        gma_mask = ROB_MASK_BIT(0);
    }
    car->gma_mask = gma_mask;
    if (color_mask >> 31) {
        car->color = 0;
    } else if ((color_mask >> 30) & 1) {
        car->color = 1;
    } else if ((color_mask >> 29) & 1) {
        car->color = 2;
    } else if ((color_mask >> 28) & 1) {
        car->color = 3;
    } else {
        color_mask = ROB_MASK_BIT(0);
        car->color = 0;
    }
    car->color_mask = color_mask;
    car->gma_index_prev = car->gma_index;
    /* No rotation, at the origin, y_offset 0, scale 1. Part lists per model set: 0 and 1 s_rob_parts_hi,
     * 2 s_rob_parts_1000, 3 s_rob_parts_500, 4 g_pilot_parts. */
    car->rot_z = 0;
    car->rot_x = 0;
    car->rot_y = 0;
    car->pos = (Vec){0.0f, 0.0f, 0.0f};
    car->y_offset = 0.0f;
    car->scale = 1.0f;
    for (i = 0; i < SEL_CAR_GMA_NUM; i++) {
        switch (i) {
            case 0:
                car->parts[i] = s_rob_parts_hi[model];
                car->part_counts[i] = s_rob_part_num_hi[model];
                break;
            case 1:
                car->parts[i] = s_rob_parts_hi[model];
                car->part_counts[i] = s_rob_part_num_hi[model];
                break;
            case 2:
                car->parts[i] = s_rob_parts_1000[model];
                car->part_counts[i] = s_rob_part_num_1000[model];
                break;
            case 3:
                car->parts[i] = s_rob_parts_500[model];
                car->part_counts[i] = s_rob_part_num_500[model];
                break;
            case 4:
                car->parts[i] = g_pilot_parts[model];
                car->part_counts[i] = g_pilot_part_num[model];
                break;
            default:
                car->parts[i] = NULL;
                car->part_counts[i] = 0;
                break;
        }
        car->gmas[i] = NULL;
        car->tpls[i][0] = NULL;
        car->tpls[i][1] = NULL;
        car->tpls[i][2] = NULL;
        car->tpls[i][3] = NULL;
    }
    /* Models and textures, then empty motion slots and their skeletons (rob_load_skeletons). */
    rob_load_models(car, gma_mask, color_mask);
    car->anim = s_rob_anim_zero;
    car->hand_r = s_rob_anim_zero;
    car->hand_l = s_rob_anim_zero;
    car->face = s_rob_anim_zero;
    car->lip = s_rob_anim_zero;
    car->eye = s_rob_anim_zero;
    for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
        car->acce[i] = s_rob_anim_zero;
    }
    rob_load_skeletons(car);

    /* the motion files */
    if (g_game_mode == MD_WINNING && gma_mask == ROB_MASK_BIT(3)) {
        sprintf(path, "%s_win.mta", name);
    } else {
        sprintf(path, "%s_test.mta", name);
    }
    rob_anim_load_motion_file(&car->anim, path);
    /* The hand, face, lip, eye and prop files as in rob_preload_files; hand_l plays the motions of hand_r's file. A
     * prop file is loaded only into a slot that has a motion player from its skeleton. */
    if ((gma_mask & (rob_has_figures(model) ? 0xE0000000u : 0xC0000000u)) &&
        (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_HAND)) {
        sprintf(path, "%s_hand.mta", name);
        rob_anim_load_motion_file(&car->hand_r, path);
        car->hand_l.names = car->hand_r.names;
        if (car->hand_l.motion != NULL && car->hand_l.names != NULL) {
            mot_model_set_motions(car->hand_l.motion, car->hand_l.names);
        }
    }
    if ((gma_mask & 0xC0000000u) && (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_FACE)) {
        sprintf(path, "%s_face.mta", name);
        rob_anim_load_motion_file(&car->face, path);
    }
    if ((gma_mask & 0xC0000000u) && (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_LIP)) {
        sprintf(path, "%s_lip.mta", name);
        rob_anim_load_motion_file(&car->lip, path);
    }
    if ((gma_mask & 0xC0000000u) && (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_EYE)) {
        sprintf(path, "%s_eye.mta", name);
        rob_anim_load_motion_file(&car->eye, path);
    }
    if ((gma_mask & 0xE0000000u) && (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_ACCE)) {
        for (j = 0; j < SEL_CAR_ACCE_NUM; j++) {
            if (car->acce[j].motion != NULL) {
                file = rob_acce_file((u32)car->model, j);
                /* port: the console's sprintf prints a NULL string as "" (giving ".mta": skipped) */
                sprintf(path, "%s.mta", file != NULL ? file : "");
                if (strcmp(path, ".mta") != 0) {
                    rob_anim_load_motion_file(&car->acce[j], path);
                }
            }
        }
    }
    /* The motion assignment list keeps the other slots in step with the body motion. */
    sprintf(path, "%s_common.mal", name);
    rob_load_mal(car, path);

    /* the first motions */
    /* Body motion 0; hands "TE_R" / "TE_RM", face "FACE", lips "LIP", eyes "EYE", props "ACCE", each only in a
     * slot that has its model and motion file. */
    if (rob_anim_loaded(&car->anim)) {
        rob_anim_set(car, &car->anim, 0);
    }
    if (rob_anim_loaded(&car->hand_r)) {
        rob_anim_set_by_name(car, &car->hand_r, "TE_R");
    }
    if (rob_anim_loaded(&car->hand_l)) {
        rob_anim_set_by_name(car, &car->hand_l, "TE_RM");
    }
    if (rob_anim_loaded(&car->face)) {
        rob_anim_set_by_name(car, &car->face, "FACE");
    }
    if (rob_anim_loaded(&car->lip)) {
        rob_anim_set_by_name(car, &car->lip, "LIP");
    }
    if (rob_anim_loaded(&car->eye)) {
        rob_anim_set_by_name(car, &car->eye, "EYE");
    }
    for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
        if (rob_anim_loaded(&car->acce[i])) {
            rob_anim_set_by_name(car, &car->acce[i], "ACCE");
        }
    }
    /* The accessories, an empty lip sync and blink timer; the archive is switched off again if it was used. */
    accessory_create(car);
    /* port: the console clears the 0x30 bytes of the lip sync state; natively it is larger (pointers) */
    mem_set_fast(&car->lip_sync, 0, sizeof(car->lip_sync));
    car->blink_timer = 0;
    car->tex_scroll[0] = 0;
    car->tex_scroll[1] = 0;
    car->slot = 0; /* the byte at 0x4C4: the top byte of tex_scroll[2] (archive.h keeps that aliasing natively) */
    if (arc != -1) {
        archive_set_enabled(0);
    }
}

/* Loads pilot `model`'s archive "/chara/arc/<pilot>_sel[_3000|_1000|_500].arc.lz" of each model set 0..3 in
 * gma_mask (none for the interviewer), cutting the textures of the other colour variants out of it when color_mask
 * holds one variant, then sets `car` up (rob_setup). A mask 0 means model set 0 / colour variant 0. */
/* @orig main_rel 0x0008F198 */
void rob_create(SelCar* car, s32 model, u32 gma_mask, u32 color_mask) {
    char path[0x48];
    const char* name = g_pilot_file_names[model];
    s32 size_orig;
    s32 size;
    u8* dst;
    u8* src;
    u32 len;
    s32 i;
    s32 c;

    if (gma_mask == 0) {
        gma_mask = ROB_MASK_BIT(0);
    }
    if (color_mask == 0) {
        color_mask = ROB_MASK_BIT(0);
    }
    car->arc_ids[0] = -1;
    car->arc_ids[1] = -1;
    car->arc_ids[2] = -1;
    car->arc_ids[3] = -1;
    car->arc_ids[4] = -1;
    for (i = 0; i < SEL_CAR_GMA_NUM; i++) {
        if (!(gma_mask & ROB_MASK_BIT(i)) || model == ROB_PILOT_INTERVIEWER || i == 4) {
            continue;
        }
        strcpy(path, "/chara/arc/");
        strcat(path, name);
        strcat(path, "_sel");
        switch (i) {
            case 1:
                strcat(path, "_3000");
                break;
            case 2:
                strcat(path, "_1000");
                break;
            case 3:
                strcat(path, "_500");
                break;
            case 4:
                strcat(path, "_100");
                break;
        }
        strcat(path, ".arc.lz");
        car->arc_ids[i] = archive_alloc(path);
        if (car->arc_ids[i] == -1) {
            continue;
        }
        /* with a single colour variant only its textures stay in the archive: the others are cut out
           and the memory block of the archive shrinks */
        if (color_mask == ROB_MASK_BIT(0) || color_mask == ROB_MASK_BIT(1) || color_mask == ROB_MASK_BIT(2) ||
            color_mask == ROB_MASK_BIT(3)) {
            archive_set_enabled(1);
            ArchiveSetCurrent(car->arc_ids[i]);
            archive_change_dir("chara");
            size = heap_get_block_size(archive_get_data(car->arc_ids[i]));
            size_orig = size;
            /* The kept variant's file moves to where variant 0's file starts (when it is another variant) and the
             * archive's memory block shrinks by the lengths of the three cut files. */
            sprintf(path, "%s%s%s.tpl", name, s_rob_set_suffixes[0][i], s_rob_color_suffixes[0]);
            dst = archive_get_file_addr(path);
            for (c = 0; c < SEL_CAR_COLOR_NUM; c++) {
                sprintf(path, "%s%s%s.tpl", name, s_rob_set_suffixes[0][i], s_rob_color_suffixes[c]);
                src = archive_get_file_addr(path);
                len = archive_get_file_length(path);
                if (!(color_mask & ROB_MASK_BIT(c))) {
                    size -= len;
                } else {
                    if (dst != src) {
                        mem_copy_fast(dst, src, len);
                        DCFlushRange(dst, len);
                    }
                    dst += len;
                }
            }
            if (size_orig != size) {
                heap_resize(archive_get_data(car->arc_ids[i]), size);
            }
            archive_change_dir("..");
            archive_set_enabled(0);
        }
    }
    rob_setup(car, model, gma_mask, color_mask);
}

/* Sets `car` up as pilot `model` with no archives, so rob_setup reads its files from the disc. Callers:
 * interview_prop_create, sel_rob_init, sel_robs_create, winning_rob_create, winning_crowd_rob_add. */
/* @orig main_rel 0x0008F45C */
void rob_create_from_disc(SelCar* car, s32 model, u32 gma_mask, u32 color_mask) {
    car->arc_ids[0] = -1;
    car->arc_ids[1] = -1;
    car->arc_ids[2] = -1;
    car->arc_ids[3] = -1;
    car->arc_ids[4] = -1;
    rob_setup(car, model, gma_mask, color_mask);
}

/* Frees what rob_create / rob_create_from_disc set up: ends the lip sync, frees the accessories, models,
 * skeletons, motion files, motion assignment list and archives, and marks the model inactive; nothing for a model
 * that is not active. */
/* @orig main_rel 0x0008F494 */
void rob_free(SelCar* car) {
    s32 arc;
    s32 i;

    if (car->active != 0) {
        arc = rob_first_arc(car);
        if (arc != -1) {
            archive_set_enabled(1);
            ArchiveSetCurrent(arc);
        } else {
            archive_set_enabled(0);
        }
        rob_voice_end(car);
        accessory_free_car_checked(car);
        rob_free_models(car);
        rob_free_skeletons(car);
        rob_free_motions(car);
        GXInvalidateTexAll();
        for (i = 0; i < SEL_CAR_GMA_NUM; i++) {
            if (car->arc_ids[i] != -1) {
                ArchiveFreeARC(car->arc_ids[i]);
                car->arc_ids[i] = -1;
            }
        }
        if (arc != -1) {
            archive_set_enabled(0);
        }
        car->active = 0;
    }
}

/* Frees the motion files of the motion slots and the motion assignment list. Caller: rob_free. */
/* @orig main_rel 0x0008F5A4 */
void rob_free_motions(SelCar* car) {
    u32 i;

    /* (hand_l shares the motion file of hand_r) */
    rob_anim_free_motion_file(&car->anim);
    rob_anim_free_motion_file(&car->hand_r);
    rob_anim_free_motion_file(&car->face);
    rob_anim_free_motion_file(&car->lip);
    rob_anim_free_motion_file(&car->eye);
    for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
        rob_anim_free_motion_file(&car->acce[i]);
    }
    rob_free_mal(car);
}

/* A motion slot that follows channel `channel` of the model's MotAsgList: restarts the slot's motion when
 * the report of the channel changes, then poses it (written out inline in the original). */
static inline void rob_anim_follow(SelCar* car, SelCarAnim* anim, s32 channel) {
    MotAsgState st;

    mot_asg_list_get_state(car->mal, channel, &st);
    if (anim->state.motion != st.motion || anim->state.flags != st.flags || anim->state.t != st.t) {
        rob_anim_set(car, anim, st.motion != 0 ? (u16)(st.motion - 1) : 0);
        anim->state = st;
    }
    if (anim->state.flags & 2) {
        mot_model_update(anim->motion);
    } else {
        mot_model_pose_between(anim->motion, 0, 100, st.t);
    }
}

/* Advances a model's motion slots (body with its MotAsgList, hands, face, props, lips, eyes) and its accessories;
 * nothing while SEL_CAR_FLAG_NO_UPDATE is set. The "RobExec" event of interview_prop_create, sel_robs_create,
 * pilotpoint_garage_load_models, profile_driver_update, winning_rob_create and winning_crowd_rob_add; called
 * directly by interview_rob_place, rob_debug_update, rob_debug_update_list and sel_magcard_data_update. */
/* @orig main_rel 0x0008F62C */
void rob_update(void* arg) {
    SelCar* car = arg;
    u8 acce_follow[SEL_CAR_ACCE_NUM];
    Vec look_at;
    MotModel* body;
    SelCarMotion* motion;
    const char* body_name;
    f32 weight;
    u32 i;

    if (car == NULL || (car->flags & SEL_CAR_FLAG_NO_UPDATE)) {
        return;
    }
    /* A body motion that looped in its last step (MOT_PLAY_LOOPED) moves the model's x and z to its root. */
    if (car->anim.motion->flags & 4) {
        rob_update_root(car);
    }
    /* the props whose current motion is named after the body motion run frame by frame with it */
    for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
        if (rob_anim_loaded(&car->acce[i])) {
            body_name = mot_name_list_get(car->anim.names, car->anim.index);
            if (strstr(mot_name_list_get(car->acce[i].names, car->acce[i].index), body_name) != NULL) {
                acce_follow[i] = 1;
                continue;
            }
        }
        acce_follow[i] = 0;
    }
    for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
        if (acce_follow[i] && car->acce[i].motion != NULL && car->acce[i].names != NULL) {
            car->acce[i].motion->frame = car->anim.motion->frame;
        }
    }

    /* the body: the MotAsgList, the head looking at look_at */
    if (rob_anim_loaded(&car->anim)) {
        mot_asg_list_update(car->mal);
        /* SEL_CAR_FLAG_LOOK: mot_model_bone_turn_to turns the head (bone 5 of the list's driving model) with look_at
         * taken into the model's own space by the rigid inverse of its place (rob_mtxA_place). */
        if (car->flags & SEL_CAR_FLAG_LOOK) {
            body = car->mal->drive_model;
            mathutil_mtxA_push();
            mathutil_mtxA_from_identity();
            rob_mtxA_place(car);
            mathutil_mtxA_rigid_inv_tf_point(&car->look_at, &look_at);
            mot_model_bone_turn_to(body, 5, &look_at);
            mathutil_mtxA_pop();
        }
    }

    /* the hands */
    if (rob_anim_loaded(&car->hand_r)) {
        if (car->hand_r.hold != 0) {
            mot_model_update(car->hand_r.motion);
            car->hand_r.state = s_rob_state_none;
        } else {
            rob_anim_follow(car, &car->hand_r, 1);
        }
    }
    if (rob_anim_loaded(&car->hand_l)) {
        if (car->hand_l.hold != 0) {
            mot_model_update(car->hand_l.motion);
            car->hand_l.state = s_rob_state_none;
        } else {
            rob_anim_follow(car, &car->hand_l, 0);
        }
    }

    /* the face ("FACE_LAUGH" stops one frame before its end) */
    if (rob_anim_loaded(&car->face)) {
        if (strcmp(mot_name_list_get(car->face.names, car->face.index), "FACE_LAUGH") == 0) {
            motion = car->face.motion;
            if (motion->frame >= motion->frame_end - 1.0f) {
                motion->frame = motion->frame_end - 1.0f;
            }
        }
        if (car->face.hold != 0) {
            mot_model_update(car->face.motion);
            car->face.state = s_rob_state_none;
        } else {
            rob_anim_follow(car, &car->face, 2);
        }
    }

    /* the props */
    for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
        if (acce_follow[i] && car->acce[i].motion != NULL && car->acce[i].names != NULL) {
            mot_model_update(car->acce[i].motion);
        }
    }

    /* the lips: the lip sync while it is active; otherwise their own motion while lip.hold is set (a "<name>_LIP"
       motion was found, or the debug viewer stepped the lip motion), else the MotAsgList */
    if (car->lip_sync.active &&
        (!rob_anim_loaded(&car->lip) || (car->lip_sync.active && car->lip_sync.pos >= car->lip_sync.count - 1))) {
        rob_voice_end(car);
    }
    if (car->lip_sync.active) {
        rob_lip_update(car);
    }
    if (rob_anim_loaded(&car->lip)) {
        if (car->lip_sync.active) {
            if (car->lip_sync.blend > 0.0f) {
                weight = car->lip.motion->blend_step;
                car->lip.motion->blend_step = 100.0f * (1.0f - car->lip_sync.blend);
                mot_model_update(car->lip.motion);
                car->lip.motion->blend_step = 1.0f + weight;
            } else {
                car->lip.motion->blend_step = car->lip.motion->blend_length;
                mot_model_update(car->lip.motion);
            }
        } else if (car->lip.hold != 0) {
            mot_model_update(car->lip.motion);
            car->lip.state = s_rob_state_none;
        } else {
            rob_anim_follow(car, &car->lip, 3);
        }
    }

    /* the eyes: blink after a random wait (except in the set-up screen and during the lip sync, where the
       eye motion just plays) */
    if (rob_anim_loaded(&car->eye)) {
        /* blink_timer counts down once per call. At 0 the eye motion plays on during the lip sync and in MD_SEL, else
         * it is posed at its start frame; when its playback reports a loop (MOT_PLAY_LOOPED), a new wait of 0..180
         * calls is drawn. */
        if (car->blink_timer != 0) {
            car->blink_timer--;
        } else {
            if (car->lip_sync.active || g_game_mode == MD_SEL) {
                mot_model_update(car->eye.motion);
            } else {
                mot_model_pose_between(car->eye.motion, car->eye.motion->start, car->eye.motion->end, 0.0f);
            }
            if (car->eye.motion->flags & 4) {
                car->blink_timer = (u32)(s32)(180.0f * ((f32)(s32)rob_rand() / 32767.0f));
            }
        }
    }
    /* The accessories unless SEL_CAR_FLAG_NO_ACCESSORY; gma_index_prev keeps this call's model set. */
    if (!(car->flags & SEL_CAR_FLAG_NO_ACCESSORY)) {
        accessory_update(car);
    }
    car->gma_index_prev = car->gma_index;
}

/* Debug viewer: prints a line for a motion slot that has its model and motion file: ">" when `selected`, the slot's
 * kind, its motion number, frame / length and motion name. Caller: rob_debug_update. */
/* @orig main_rel 0x0008FE74 */
void rob_debug_print_anim(SelCar* car, SelCarAnim* anim, s32 selected) {
    const char* label = ""; /* port: not set in the original for a slot that is not one of car's */
    s32 i;

    if (anim->motion == NULL || anim->names == NULL) {
        return;
    }
    if (anim == &car->anim) {
        label = "body ";
    } else if (anim == &car->hand_r) {
        label = "handr";
    } else if (anim == &car->hand_l) {
        label = "handl";
    } else if (anim == &car->face) {
        label = "face ";
    } else if (anim == &car->lip) {
        label = "lip  ";
    } else if (anim == &car->eye) {
        label = "eye  ";
    } else {
        for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
            if (anim == &car->acce[i]) {
                label = "acce ";
                break;
            }
        }
    }
    print_printf(selected ? ">" : " ");
    print_set_color(0x33);
    print_printf("%s", label);
    print_set_color(0xFF);
    print_printf(":[%03d]", anim->index);
    print_set_color(0xF3);
    print_printf("[%5.1f/%5.1f]", anim->motion->frame, anim->motion->frame_end);
    print_set_color(0xFF);
    print_printf("%s \n", mot_name_list_get(anim->names, anim->index));
}

/* Non-zero while the debug viewer's menu is open; nothing calls it. */
/* @orig main_rel 0x000900B4 */
s32 rob_debug_is_menu_open(void) { return s_rob_debug_menu_open; }

/* Resets the debug viewer: menu closed, normal mode, cursor, model, model set, colour and voice 0, slot lines on,
 * black background, empty motion list. Nothing calls it. */
/* @orig main_rel 0x000900C4 */
void rob_debug_init(void) {
    s_rob_debug_first = 1;
    s_rob_debug_menu_open = 0;
    s_rob_debug_list_mode = 0;
    s_rob_debug_cursor = 0;
    s_rob_debug_model = 0;
    s_rob_debug_gma = 0;
    s_rob_debug_color = 0;
    s_rob_debug_all = 1;
    s_rob_debug_gray = 0;
    s_rob_debug_voice = 0;
    rob_motion_list_clear(s_rob_motion_list);
}

/* The debug viewer, X: plays the chosen voice (written out inline in both modes of the original). */
static inline void rob_debug_play_voice(SelCar* car) {
    char voice[0x40];

    strcpy(voice, "");
    if (car->model != ROB_PILOT_INTERVIEWER) {
        sprintf(voice, "%s_%d", g_pilot_file_names[s_rob_debug_model % ROB_PILOT_NUM], s_rob_debug_voice % 16 + 1);
    } else {
        strcpy(voice, s_rob_interview_voices[s_rob_debug_voice]);
    }
    rob_voice_play(car, voice);
}

/* The debug viewer: loads the chosen model in place of the current one (written out inline in both modes of
 * the original). The motions would be kept for the same model, which never happens here (the callers only
 * come here for another model). */
static inline void rob_debug_reload(SelCar* car) {
    u16 acce_index[SEL_CAR_ACCE_NUM] = {0};
    u16 body = 0;
    u16 hand_r = 0;
    u16 hand_l = 0;
    u16 face = 0;
    u16 lip = 0;
    u16 eye = 0;
    BOOL keep = car->model == s_rob_debug_model;
    u32 i;

    if (keep) {
        if (rob_anim_loaded(&car->anim)) {
            body = car->anim.index;
        }
        if (rob_anim_loaded(&car->hand_r)) {
            hand_r = car->hand_r.index;
        }
        if (rob_anim_loaded(&car->hand_l)) {
            hand_l = car->hand_l.index;
        }
        if (rob_anim_loaded(&car->face)) {
            face = car->face.index;
        }
        if (rob_anim_loaded(&car->lip)) {
            lip = car->lip.index;
        }
        if (rob_anim_loaded(&car->eye)) {
            eye = car->eye.index;
        }
        for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
            if (rob_anim_loaded(&car->acce[i])) {
                acce_index[i] = car->acce[i].index;
            }
        }
    }
    /* All five model sets and all four colour variants (masks 0xF8000000 / 0xF0000000). */
    rob_free(car);
    rob_create(car, s_rob_debug_model, 0xF8000000u, 0xF0000000u);
    if (keep) {
        if (rob_anim_loaded(&car->anim)) {
            rob_anim_set(car, &car->anim, body);
        }
        if (rob_anim_loaded(&car->hand_r)) {
            rob_anim_set(car, &car->hand_r, hand_r);
        }
        if (rob_anim_loaded(&car->hand_l)) {
            rob_anim_set(car, &car->hand_l, hand_l);
        }
        if (rob_anim_loaded(&car->face)) {
            rob_anim_set(car, &car->face, face);
        }
        if (rob_anim_loaded(&car->lip)) {
            rob_anim_set(car, &car->lip, lip);
        }
        if (rob_anim_loaded(&car->eye)) {
            rob_anim_set(car, &car->eye, eye);
        }
        for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
            if (rob_anim_loaded(&car->acce[i])) {
                rob_anim_set(car, &car->acce[i], acce_index[i]);
            }
        }
    }
}

/* The debug viewer: applies the chosen model, model set and colour and prints the settings (written out
 * inline in both modes of the original). */
static inline void rob_debug_apply(SelCar* car, CameraState* camera) {
    MotAsgState st0;
    MotAsgState st;

    s_rob_debug_clear_gray = (s_rob_debug_gray != 0);
    if (s_rob_debug_model != car->model) {
        rob_debug_reload(car);
    }
    if (s_rob_debug_gma != car->gma_index) {
        car->gma_index = s_rob_debug_gma;
    }
    if (s_rob_debug_color != car->color) {
        rob_set_color(car, (u8)s_rob_debug_color);
    }
    /* (the reports are not used) */
    mot_asg_list_get_state(car->mal, 0, &st0);
    mot_asg_list_get_state(car->mal, 1, &st);
    mot_asg_list_get_state(car->mal, 2, &st);
    mot_asg_list_get_state(car->mal, 3, &st);
    mot_asg_list_get_state(car->mal, 4, &st);
    mot_asg_list_get_state(car->mal, 5, &st);

    print_locate(1, 3);
    print_printf(s_rob_debug_cursor == 0 ? ">" : " ");
    print_set_color(0xC3);
    print_printf("[%s] \n", g_pilot_short_names[s_rob_debug_model]);
    print_set_color(0xFF);
    print_printf(s_rob_debug_cursor == 1 ? ">" : " ");
    print_printf("[%s] \n", s_rob_debug_gma == 0   ? "HI"
                            : s_rob_debug_gma == 1 ? "3000"
                            : s_rob_debug_gma == 2 ? "1000"
                            : s_rob_debug_gma == 3 ? "500"
                                                   : "100");
    print_printf(s_rob_debug_cursor == 2 ? ">" : " ");
    print_printf("chara_col : [%d]\n", s_rob_debug_color);
    print_printf(s_rob_debug_cursor == 3 ? ">" : " ");
    print_printf("char_disp : [%s]\n", s_rob_debug_all != 0 ? "OFF" : "ON");
    print_printf(s_rob_debug_cursor == 4 ? ">" : " ");
    print_printf("bg_color  : [%s]\n", s_rob_debug_gray != 0 ? "GRAY" : "BLACK");
    print_printf(s_rob_debug_cursor == 5 ? ">" : " ");
    print_printf("perspect  : [%4.1f]\n", camera->fovy);
}

/* The debug viewer: steps the motion of a slot by `d` (the slot then keeps its own motion; written out
 * inline in the original). */
static inline void rob_debug_step_motion(SelCar* car, SelCarAnim* anim, s32 d) {
    BOOL changed;
    s32 n;
    s32 next;
    u16 cur;

    if (anim->motion != NULL && anim->names != NULL) {
        n = (u16)anim->names->count;
        cur = anim->index;
        next = (cur + d + n) % n;
        if (cur != next) {
            rob_anim_set(car, anim, (u16)next);
            changed = TRUE;
        } else {
            changed = FALSE;
        }
        if (changed) {
            anim->hold = 1;
        }
    }
}

/* The debug viewer: the model list shown while the menu is closed (written out inline in the original). */
static inline void rob_debug_print_models(s32 y) {
    u32 i;
    u32 model;

    print_locate(1, y);
    print_set_color(0xF3);
    print_printf(">[%2d]%s \n", s_rob_debug_model, g_pilot_short_names[s_rob_debug_model]);
    print_set_color(0xFF);
    for (i = 1; i < 20; i++) {
        print_locate(1, (s16)(i + y));
        model = (s_rob_debug_model + i) % ROB_PILOT_NUM;
        print_printf(" [%2d]%s \n", (s32)model, g_pilot_short_names[model]);
    }
}

/* The debug viewer of the models; nothing calls it. A opens and B closes its menu, X plays the chosen voice (a
 * model with a lip slot); with the menu open, holding Y moves the camera toward a view that fits the model
 * (rob_debug_camera_fit). With the list mode chosen, the open menu is rob_debug_update_list's. */
/* @orig main_rel 0x0009012C */
void rob_debug_update(SelCar* car) {
    CameraState* camera;
    s32 line_num;
    s32 d;
    u16 cur;
    s32 n;
    s32 next;
    f32 volume;
    u32 i;

    camera = camera_get_state();
    if (s_rob_debug_menu_open && s_rob_debug_list_mode) {
        rob_debug_update_list(car);
        return;
    }
    if (s_rob_debug_first) {
        s_rob_debug_first = 0;
    }
    /* Menu lines: 0 model, 1 model set, 2 colour, 3 s_rob_debug_all, 4 grey background, 5 camera fovy, 6 body
     * motion, 7 / 8 hands, 9 face, 10 eyes, 11 lips, 12 voice, 13 lip volume, 14..33 props; 0..5 while
     * s_rob_debug_all is 0. */
    line_num = s_rob_debug_all ? 34 : 6;
    if (rob_anim_loaded(&car->lip) && (g_pad_buttons[0].pressed & PAD_BUTTON_X)) {
        rob_debug_play_voice(car);
    }
    if (s_rob_debug_menu_open && (g_pad_buttons_all.pressed & PAD_BUTTON_B)) {
        s_rob_debug_cursor = 0;
        s_rob_debug_menu_open = 0;
    }
    if (!s_rob_debug_menu_open && (g_pad_buttons_all.pressed & PAD_BUTTON_A)) {
        s_rob_debug_cursor = 0;
        s_rob_debug_menu_open = 1;
    }

    /* up / down: the menu line (skipping the lines of slots that are not loaded) */
    if (!s_rob_debug_menu_open) {
        d = 0;
    } else if (g_pad_buttons_all.repeat & PAD_BUTTON_UP) {
        d = -1;
    } else if (g_pad_buttons_all.repeat & PAD_BUTTON_DOWN) {
        d = 1;
    } else {
        d = 0;
    }
    while (d != 0) {
        s_rob_debug_cursor = (s_rob_debug_cursor + (d + line_num)) % line_num;
        switch (s_rob_debug_cursor) {
            case 0:
            case 1:
            case 2:
            case 3:
            case 4:
            case 5:
            case 6:
                d = 0;
                break;
            case 7:
                if (rob_anim_loaded(&car->hand_r)) {
                    d = 0;
                }
                break;
            case 8:
                if (rob_anim_loaded(&car->hand_l)) {
                    d = 0;
                }
                break;
            case 9:
                if (rob_anim_loaded(&car->face)) {
                    d = 0;
                }
                break;
            case 10:
                if (rob_anim_loaded(&car->eye)) {
                    d = 0;
                }
                break;
            case 11:
            case 12:
            case 13:
                if (rob_anim_loaded(&car->lip)) {
                    d = 0;
                }
                break;
            default:
                if (rob_anim_loaded(&car->acce[s_rob_debug_cursor - 14])) {
                    d = 0;
                }
                break;
        }
    }

    /* left / right: the value of the line (menu closed: up / down pick the model, left / right switch to
       the motion list mode) */
    d = 0;
    if (s_rob_debug_menu_open) {
        if (g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) {
            d = 1;
        } else if (g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) {
            d = -1;
        }
    } else {
        if (g_pad_buttons_all.repeat & PAD_BUTTON_DOWN) {
            d = 1;
        } else if (g_pad_buttons_all.repeat & PAD_BUTTON_UP) {
            d = -1;
        }
        if ((g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) || (g_pad_buttons_all.repeat & PAD_BUTTON_LEFT)) {
            s_rob_debug_list_mode ^= 1;
        }
    }
    /* Model, model set and colour wrap around; fovy stays in 30..55; the motion lines step their slot's motion;
     * the voice wraps at 45 for the interviewer, else at 16; the volume stays in 1..100. */
    if (d != 0) {
        switch (s_rob_debug_cursor) {
            case 0:
                s_rob_debug_model = (s_rob_debug_model + (d + ROB_PILOT_NUM)) % ROB_PILOT_NUM;
                break;
            case 1:
                s_rob_debug_gma = (s_rob_debug_gma + (d + SEL_CAR_GMA_NUM)) % SEL_CAR_GMA_NUM;
                break;
            case 2:
                s_rob_debug_color = (s_rob_debug_color + (d + SEL_CAR_COLOR_NUM)) % SEL_CAR_COLOR_NUM;
                break;
            case 3:
                s_rob_debug_all = (s_rob_debug_all + 1) % 2;
                break;
            case 4:
                s_rob_debug_gray = (s_rob_debug_gray + 1) % 2;
                break;
            case 5:
                camera->fovy = camera->fovy + (f32)d;
                if (camera->fovy > 55.0f) {
                    camera->fovy = 55.0f;
                }
                if (camera->fovy < 30.0f) {
                    camera->fovy = 30.0f;
                }
                break;
            case 6:
                n = (u16)car->anim.names->count;
                cur = car->anim.index;
                next = (cur + d + n) % n;
                if (cur != next) {
                    rob_anim_set(car, &car->anim, (u16)next);
                }
                break;
            case 7:
                rob_debug_step_motion(car, &car->hand_r, d);
                break;
            case 8:
                rob_debug_step_motion(car, &car->hand_l, d);
                break;
            case 9:
                rob_debug_step_motion(car, &car->face, d);
                break;
            case 10:
                rob_debug_step_motion(car, &car->eye, d);
                break;
            case 11:
                rob_debug_step_motion(car, &car->lip, d);
                break;
            case 12:
                if (car->model == ROB_PILOT_INTERVIEWER) {
                    s_rob_debug_voice = (s_rob_debug_voice + (d + ROB_PILOT_NUM)) % ROB_PILOT_NUM;
                } else {
                    s_rob_debug_voice = (s_rob_debug_voice + (d + 16)) % 16;
                }
                break;
            case 13:
                volume = s_rob_lip_volume + (f32)d;
                s_rob_lip_volume = (volume < 1.0f) ? 1.0f : ((volume > 100.0f) ? 100.0f : volume);
                break;
            default:
                rob_debug_step_motion(car, &car->acce[s_rob_debug_cursor - 14], d);
                break;
        }
    }

    /* Menu closed: the model list and the mode line, and no rob_update. */
    if (!s_rob_debug_menu_open) {
        rob_debug_print_models(4);
        print_locate(15, 4);
        print_set_color(0xF3);
        print_printf(s_rob_debug_list_mode ? "-> List Play   (LR button)" : "-> Normal Play (LR button)");
        print_set_color(0xFF);
        return;
    }

    /* Menu open: the choices applied and printed, the slots printed while s_rob_debug_all is set, the model
     * updated and put back at the origin. */
    rob_debug_apply(car, camera);
    if (s_rob_debug_all) {
        rob_debug_print_anim(car, &car->anim, s_rob_debug_cursor == 6);
        rob_debug_print_anim(car, &car->hand_r, s_rob_debug_cursor == 7);
        rob_debug_print_anim(car, &car->hand_l, s_rob_debug_cursor == 8);
        rob_debug_print_anim(car, &car->face, s_rob_debug_cursor == 9);
        rob_debug_print_anim(car, &car->eye, s_rob_debug_cursor == 10);
        rob_debug_print_anim(car, &car->lip, s_rob_debug_cursor == 11);
        if (rob_anim_loaded(&car->lip)) {
            print_printf(s_rob_debug_cursor == 12 ? ">" : " ");
            if (car->model == ROB_PILOT_INTERVIEWER) {
                print_printf("[%s] \n", s_rob_interview_voices[s_rob_debug_voice]);
            } else {
                print_printf("[%s_%d] \n", g_pilot_file_names[s_rob_debug_model], s_rob_debug_voice % 16 + 1);
            }
            print_printf(s_rob_debug_cursor == 13 ? ">" : " ");
            print_printf("VOL : %4.2f \n", s_rob_lip_volume);
        }
        for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
            if (rob_anim_loaded(&car->acce[i])) {
                rob_debug_print_anim(car, &car->acce[i], (u32)s_rob_debug_cursor == i + 14);
            }
        }
    }
    rob_update(car);
    car->pos.x = 0.0f;
    car->pos.y = 0.0f;
    car->pos.z = 0.0f;
    if (g_pad_buttons_all.held & PAD_BUTTON_Y) {
        rob_debug_camera_fit(car);
    }
}

/* The debug viewer in the motion list mode; caller: rob_debug_update, while its menu is open in that mode. The menu
 * builds a list of up to ROB_MOTION_LIST_MAX body motions with blend frames, played while the next entry is
 * "[END]". */
/* @orig main_rel 0x000913FC */
void rob_debug_update_list(SelCar* car) {
    RobMotionList* list;
    CameraState* camera;
    s32 line_num;
    s32 d;
    s32 total;
    BOOL play;
    u16 n;
    u32 i;

    camera = camera_get_state();
    if (s_rob_debug_first) {
        s_rob_debug_first = 0;
    }
    /* Menu lines: 0..5 as in rob_debug_update, then two per list entry (motion, blend frames) and one for the next
     * entry; 0..5 while s_rob_debug_all is 0. */
    if (s_rob_debug_all) {
        line_num = s_rob_motion_list->count * 2 + 7;
    } else {
        line_num = 6;
    }
    if (rob_anim_loaded(&car->lip) && (g_pad_buttons[0].pressed & PAD_BUTTON_X)) {
        rob_debug_play_voice(car);
    }
    /* B: removes the last motion of the list, or closes the menu when the list is empty */
    if (s_rob_debug_menu_open && (g_pad_buttons_all.pressed & PAD_BUTTON_B) && s_rob_motion_list->count == 0) {
        s_rob_debug_cursor = 0;
        s_rob_debug_menu_open = 0;
    } else if (s_rob_debug_menu_open && (g_pad_buttons_all.pressed & PAD_BUTTON_B) &&
               s_rob_motion_list->count != 0) {
        s_rob_motion_list->motion[s_rob_motion_list->count - 1] = 0;
        s_rob_motion_list->blend[s_rob_motion_list->count - 1] = 0.0f;
        s_rob_motion_list->length[s_rob_motion_list->count - 1] = 0.0f;
        s_rob_motion_list->count--;
    }
    if (!s_rob_debug_menu_open && (g_pad_buttons_all.pressed & PAD_BUTTON_A)) {
        s_rob_debug_cursor = 0;
        s_rob_debug_menu_open = 1;
    }
    if (!s_rob_debug_menu_open) {
        d = 0;
    } else if (g_pad_buttons_all.repeat & PAD_BUTTON_UP) {
        d = -1;
    } else if (g_pad_buttons_all.repeat & PAD_BUTTON_DOWN) {
        d = 1;
    } else {
        d = 0;
    }
    s_rob_debug_cursor = (s_rob_debug_cursor + (d + line_num)) % line_num;
    d = 0;
    if (s_rob_debug_menu_open) {
        if (g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) {
            d = 1;
        } else if (g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) {
            d = -1;
        }
    } else {
        if (g_pad_buttons_all.repeat & PAD_BUTTON_DOWN) {
            d = 1;
        } else if (g_pad_buttons_all.repeat & PAD_BUTTON_UP) {
            d = -1;
        }
    }
    /* Lines 0..5: model (which also clears the list), model set, colour, s_rob_debug_all, grey background, fovy
     * kept in 30..55. */
    if (d != 0) {
        switch (s_rob_debug_cursor) {
            case 0:
                s_rob_debug_model = (s_rob_debug_model + (d + ROB_PILOT_NUM)) % ROB_PILOT_NUM;
                rob_motion_list_clear(s_rob_motion_list);
                break;
            case 1:
                s_rob_debug_gma = (s_rob_debug_gma + (d + SEL_CAR_GMA_NUM)) % SEL_CAR_GMA_NUM;
                break;
            case 2:
                s_rob_debug_color = (s_rob_debug_color + (d + SEL_CAR_COLOR_NUM)) % SEL_CAR_COLOR_NUM;
                break;
            case 3:
                s_rob_debug_all = (s_rob_debug_all + 1) % 2;
                break;
            case 4:
                s_rob_debug_gray = (s_rob_debug_gray + 1) % 2;
                break;
            case 5:
                camera->fovy = camera->fovy + (f32)d;
                if (camera->fovy > 55.0f) {
                    camera->fovy = 55.0f;
                }
                if (camera->fovy < 30.0f) {
                    camera->fovy = 30.0f;
                }
                break;
        }
    }
    if (!s_rob_debug_menu_open) {
        rob_debug_print_models(3);
        return;
    }

    rob_debug_apply(car, camera);

    /* the list: per entry its motion and blend frames */
    print_locate(1, 11);
    for (i = 0; i < s_rob_motion_list->count; i++) {
        list = s_rob_motion_list;
        if ((u32)s_rob_debug_cursor == 6 + 2 * i) {
            /* On an entry's motion line, left / right step its motion (wrapping), set the body to it and restart the
             * list (time and total 0); on its blend line they take 1 frame off (only above 0) or add 1 (only below
             * 1000). */
            if (g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) {
                total = car->anim.names->count & 0x7FFFFFFF;
                list->motion[i] = (u16)((list->motion[i] + total - 1) % total);
            } else if (g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) {
                total = car->anim.names->count & 0x7FFFFFFF;
                list->motion[i] = (u16)((list->motion[i] + total + 1) % total);
            }
            if ((g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) || (g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT)) {
                s_rob_motion_list->time = 0.0f;
                s_rob_motion_list->total = 0.0f;
                rob_anim_set(car, &car->anim, s_rob_motion_list->motion[i]);
            }
        } else if ((u32)s_rob_debug_cursor == 7 + 2 * i) {
            if (g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) {
                if (list->blend[i] > 0.0f) {
                    list->blend[i] = list->blend[i] - 1.0f;
                }
            } else if (g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) {
                if (list->blend[i] < 1000.0f) {
                    list->blend[i] = list->blend[i] + 1.0f;
                }
            }
        }
        print_printf((u32)s_rob_debug_cursor == 6 + 2 * i ? ">" : " ");
        if (i == s_rob_motion_list->current) {
            print_set_color(0xF3);
        }
        print_printf("[%s]\n", mot_name_list_get(car->anim.names, s_rob_motion_list->motion[i]));
        print_set_color(0xFF);
        print_printf((u32)s_rob_debug_cursor == 7 + 2 * i ? ">" : " ");
        print_printf("   \x1F %4.1lf\n", s_rob_motion_list->blend[i]);
    }

    /* the next entry: left / right pick its motion (the motion count: "[END]"), A adds it */
    list = s_rob_motion_list;
    if (s_rob_debug_cursor == list->count * 2 + 6) {
        n = 0xFFFF;
        if (g_pad_buttons_all.pressed & PAD_BUTTON_A) {
            n = (u16)car->anim.names->count;
            if (list->count < ROB_MOTION_LIST_MAX && n != list->motion[list->count]) {
                list->count++;
            }
        } else if (g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) {
            n = (u16)car->anim.names->count;
            list->motion[list->count] = (u16)((list->motion[list->count] + (n + 1) - 1) % (n + 1));
        } else if (g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT) {
            n = (u16)car->anim.names->count;
            list->motion[list->count] = (u16)((list->motion[list->count] + (n + 1) + 1) % (n + 1));
        }
        if ((g_pad_buttons_all.repeat & PAD_BUTTON_LEFT) || (g_pad_buttons_all.repeat & PAD_BUTTON_RIGHT)) {
            if (n != s_rob_motion_list->motion[s_rob_motion_list->count]) {
                rob_anim_set(car, &car->anim, s_rob_motion_list->motion[s_rob_motion_list->count]);
            }
        }
    }
    /* The list plays (rob_motion_list_start, then _update) while the next entry is "[END]" and the list is not
     * empty, else its time and total are 0. The model is updated and put back at the origin; holding Y moves the
     * camera toward a view that fits it. */
    list = s_rob_motion_list;
    print_printf(s_rob_debug_cursor == list->count * 2 + 6 ? ">" : " ");
    total = car->anim.names->count & 0x7FFFFFFF;
    if (total != list->motion[list->count]) {
        if ((u32)g_frame_counter % 60 > 20) {
            print_printf("[%s]\n", mot_name_list_get(car->anim.names, list->motion[list->count]));
        }
        play = FALSE;
    } else {
        print_printf("[END]\n");
        play = TRUE;
    }
    if (s_rob_motion_list->count == 0) {
        play = FALSE;
    }
    print_locate(1, 10);
    if (play) {
        if (s_rob_motion_list->total == 0.0f) {
            rob_motion_list_start(car, s_rob_motion_list);
        } else {
            rob_motion_list_update(car, s_rob_motion_list);
        }
        print_printf("TOTAL[%5.1lf/%5.1lf]", s_rob_motion_list->time, s_rob_motion_list->total);
    } else {
        s_rob_motion_list->time = 0.0f;
        s_rob_motion_list->total = 0.0f;
        print_printf("TOTAL[-----/-----]");
    }
    rob_update(car);
    rob_motion_list_advance(s_rob_motion_list);
    car->pos.x = 0.0f;
    car->pos.y = 0.0f;
    car->pos.z = 0.0f;
    if (g_pad_buttons_all.held & PAD_BUTTON_Y) {
        rob_debug_camera_fit(car);
    }
}

/* Debug viewer: the screen's clear colour becomes grey (0x40, 0x40, 0x40) while the grey background is chosen,
 * else it is left alone. Nothing calls it. */
/* @orig main_rel 0x000924CC */
void rob_debug_set_clear_color(void) {
    GXColor color;

    if (s_rob_debug_clear_gray) {
        color = (GXColor){0x40, 0x40, 0x40, 0xFF};
        screen_set_clear_color(&color);
    }
}

/* Draws a model without the view test (rob_draw_ex, clip 0). Callers: sel_disp_pilot_models,
 * pilotpoint_draw_rob_preview, profile_pilot_view_draw. */
/* @orig main_rel 0x0009250C */
void rob_draw(SelCar* car) { rob_draw_ex(car, 0); }

/* Draws a model with the view test (rob_draw_ex, clip 1). The "RobDispClip" event of interview_rob_create,
 * winning_rob_create and winning_crowd_rob_add; called directly by interview_prop_draw. */
/* @orig main_rel 0x00092530 */
void rob_draw_clipped(void* arg) { rob_draw_ex(arg, 1); }

/* The name of the prop motion that goes with a part: "<body motion>_TUE" for "_STICK", otherwise
 * "<body motion><part name>" (written out inline in the original). */
static inline void rob_part_motion_name(char* buf, const SelCar* car, const SelCarPart* part) {
    if (strcmp(part->name, "_STICK") == 0) {
        sprintf(buf, "%s_TUE", mot_name_list_get(car->anim.names, car->anim.index));
    } else {
        sprintf(buf, "%s%s", mot_name_list_get(car->anim.names, car->anim.index), part->name);
    }
}

/* DIGIBOY's wheels at the matrix of `bone`: two wheels at the offsets `wheels`, turned by how far the bone
 * moved up or down since the last frame (written out twice in the original). */
static inline void rob_draw_digiboy_wheels(SelCar* car, Gma* gma, struct MotBone* bones, s32 bone, const Vec* wheels,
                                           f32* prev_z) {
    MathutilScratch* lc = mathutil_scratch();
    Vec pos;
    s32 i;

    for (i = 0; i < 2; i++) {
        mathutil_mtxA_from_mtxB_translate(&car->pos);
        mathutil_mtxA_mult_right(bones[bone].mtx);
        pos.x = lc->mtxa[0][3];
        pos.y = lc->mtxa[1][3];
        pos.z = lc->mtxa[2][3];
        mathutil_mtxA_translate(&wheels[i]);
        mathutil_mtxA_rotate_x(s_rob_digiboy_wheel_rot);
        gxutil_load_mtxa();
        f32 d = pos.z - prev_z[i];
        prev_z[i] = pos.z;
        s_rob_digiboy_wheel_rot = (s16)(s_rob_digiboy_wheel_rot - (s32)(65535.0f * d));
        objput_draw_model(avload_find_model(gma, "SYARIN_R_F"));
    }
}

/* Draws the parts of the model set gma_index of a model, then its accessories and the extra models of GUSTER,
 * DAIGOROH and DIGIBOY; nothing with SEL_CAR_FLAG_HIDDEN. With `clip`, a part that is not a prop and fails the
 * view test is skipped and the accessories are drawn with accessory_draw_visible. Callers: rob_draw,
 * rob_draw_clipped. */
/* @orig main_rel 0x00092554 */
void rob_draw_ex(SelCar* car, s32 clip) {
    char motion_name[0x100];
    char model_name[0x100];
    char prop_name[0x100];
    MtxPtr* mtx_ptrs;
    Gma* gma;
    const SelCarPart* part;
    GmaModel* model;
    GmaTexture* tex;
    SelCarMotion* skel = NULL; /* port: not set in the original before the first skinned part */
    SelCarMotion* lip;
    SelCarMotion* eye;
    struct MotBone* bones;
    BOOL is_prop;
    BOOL special;
    BOOL found;
    BOOL visible;
    BOOL draw_now;
    u32 k;
    u32 t;
    s32 i;
    s32 j = 0; /* port: not set in the original for a model without parts */
    s32 m;
    s32 frame;
    s32 bucket;
    f32 v;
    f32 off;
    u8 b;

    objput_set_color_add_rgba(0.0f, 0.0f, 0.0f, 0.0f);
    if (car->flags & SEL_CAR_FLAG_HIDDEN) {
        return;
    }
    mtx_ptrs = avdisp_get_mtx_ptrs();
    gma = car->gmas[car->gma_index];
    for (i = 0; i < car->part_counts[car->gma_index]; i++) {
        part = &car->parts[car->gma_index][i];

        /* props ("_BOARD", "_STICK", ...) are drawn only while a prop slot plays the prop motion that goes with
           the body motion (rob_part_motion_name); a "_KATANA" part also during the "INT_" body motions while any
           prop slot is loaded */
        is_prop = TRUE;
        special = FALSE;
        if (strcmp(part->name, "_STICK") == 0 || strcmp(part->name, "_MEKA") == 0 || strcmp(part->name, "_OWL") == 0 ||
            strcmp(part->name, "_KATANA") == 0 || strcmp(part->name, "_OP") == 0 ||
            strstr(part->name, "_CARD_JOKER") != NULL || strstr(part->name, "_CARD_ACE") != NULL ||
            strstr(part->name, "_BALL") != NULL) {
            special = TRUE;
        }
        if (!special && strstr(part->name, "_BOARD") == NULL) {
            is_prop = FALSE;
        }
        found = FALSE;
        for (j = 0; j < SEL_CAR_ACCE_NUM; j++) {
            if (car->acce[j].motion != NULL && car->acce[j].names != NULL && is_prop) {
                rob_part_motion_name(motion_name, car, part);
                if (strcmp(mot_name_list_get(car->acce[j].names, car->acce[j].index), motion_name) == 0) {
                    found = TRUE;
                }
                if (strncmp(mot_name_list_get(car->anim.names, car->anim.index), "INT_", 4) == 0 &&
                    strstr(part->name, "_KATANA") != NULL) {
                    found = TRUE;
                }
            }
        }
        if (!found && is_prop) {
            continue;
        }

        /* the model ("_CARD_JOKER01".. / "_CARD_ACE01".. / "_BALL01".. share one model without the number) */
        if (strstr(part->name, "_CARD_JOKER") != NULL || strstr(part->name, "_CARD_ACE") != NULL ||
            strstr(part->name, "_BALL") != NULL) {
            strncpy(model_name, part->name, strlen(part->name) - 2);
            model_name[strlen(part->name) - 2] = '\0';
            model = avload_find_model(gma, model_name);
        } else {
            model = avload_find_model(gma, part->name);
        }
        if (model == NULL) {
            continue;
        }

        /* its place: a part that is not a prop sits at the matrix of its bone */
        mathutil_mtxA_from_mtxB();
        rob_mtxA_place(car);
        mathutil_mtxA_push();
        if (is_prop) {
            visible = TRUE;
        } else {
            visible = FALSE;
            mathutil_mtxA_mult_right(car->anim.motion->bones[part->bone].mtx);
        }
        visible = (view_frustum_test_sphere(&model->center, model->radius) != 0 || visible) ? TRUE : FALSE;
        if (part->bone != 0) {
            mathutil_mtx_stack_drop();
        } else {
            mathutil_mtxA_pop();
        }
        mathutil_mtxA_translate(&part->pos);
        mathutil_mtxA_rotate_z((s16)(s32)(182.04445f * part->rot_z));
        mathutil_mtxA_rotate_y((s16)(s32)(182.04445f * part->rot_y));
        mathutil_mtxA_rotate_x((s16)(s32)(182.04445f * part->rot_x));

        /* its matrices */
        if (strstr(part->name, "KATANA") != NULL &&
            strstr(mot_name_list_get(car->anim.names, car->anim.index), "INT_") != NULL) {
            /* during the interview motions the katana is in the hand */
            avdisp_use_model_mtxs(model, NULL);
            mathutil_mtxA_mult_right(car->anim.motion->bones[1].mtx);
            mathutil_mtxA_translate_xyz(0.2025f, 0.065f, 0.085f);
            mathutil_mtxA_rotate_z(-0x8000);
            mathutil_mtxA_rotate_y(0x560B);
            mathutil_mtxA_rotate_x(-0x8000);
        } else if ((model->flags & (GMA_MODEL_SKIN | GMA_MODEL_DEFORM)) && part->matrix_bones != NULL) {
            /* the skeleton the part's matrices come from */
            if (strstr(part->name, "BODY") != NULL || strstr(part->name, "c_hara") != NULL) {
                skel = car->anim.motion;
            } else if (strstr(part->name, "HANDL") != NULL) {
                skel = car->hand_l.motion;
            } else if (strstr(part->name, "HANDR") != NULL) {
                skel = car->hand_r.motion;
            } else if (is_prop) {
                rob_part_motion_name(prop_name, car, part);
                for (j = 0; j < SEL_CAR_ACCE_NUM; j++) {
                    if (car->acce[j].motion != NULL && car->acce[j].names != NULL &&
                        strcmp(mot_name_list_get(car->acce[j].names, car->acce[j].index), prop_name) == 0) {
                        skel = car->acce[j].motion;
                        break;
                    }
                }
            } else {
                skel = car->face.motion;
            }
            /* the face takes the mouth bones (1..18) from the lip motion during the lip sync outside MD_SEL, and
               the eye bones (28..48) from the eye motion in MD_SEL or during the lip sync; else from the face motion */
            if (g_game_mode == MD_SEL) {
                lip = NULL;
                eye = car->eye.motion;
            } else if (car->lip_sync.active) {
                lip = car->lip.motion;
                eye = car->eye.motion;
            } else {
                lip = NULL;
                eye = NULL;
            }
            for (m = 0; m < model->mtx_count; m++) {
                b = (u8)part->matrix_bones[m];
                if (lip != NULL && skel == car->face.motion && b >= 1 && b <= 18) {
                    mtx_ptrs[m] = lip->bones[b].mtx;
                } else if (eye != NULL && skel == car->face.motion && b >= 28 && b <= 48) {
                    mtx_ptrs[m] = eye->bones[b - 27].mtx;
                } else {
                    mtx_ptrs[m] = skel->bones[b].mtx;
                }
            }
        } else if (model->flags & (GMA_MODEL_SKIN | GMA_MODEL_DEFORM)) {
            avdisp_use_model_mtxs(model, NULL);
        }

        /* A "KATAATE" part gets its matrices but is never drawn. */
        if (strstr(part->name, "KATAATE") != NULL) {
            continue;
        }
        if (clip && !visible) {
            continue;
        }
        gxutil_load_mtxa();
        if (strcmp(part->name, "_BOARD") != 0 || (car->flags & SEL_CAR_FLAG_PLAIN)) {
            objput_draw_model(model);
        } else {
            /* the board: its textures with a texture matrix scroll (each by its own speed) */
            s_rob_board_seed = s_rob_board_seed * 0x676A4B6Bu + 0x33CBu; /* (the number is not used) */
            objput_enable_custom_tex_mtx(0);
            tex = gma_model_textures(model);
            for (t = 0; t < model->tex_count; t++, tex++) {
                if (!(tex->flags & GMA_TEX_TEX_MTX)) {
                    continue;
                }
                k = (tex->tev_modes >> GMA_TEX_MTX_SHIFT) & GMA_TEX_MTX_MASK;
                v = (f32)(car->tex_scroll[k] % 1000) / 1000.0f;
                if (t == 1) {
                    car->tex_scroll[k] += (s32)rob_rand() % 2 + 18;
                } else {
                    car->tex_scroll[k] += (s32)rob_rand() % 2 + 30;
                }
                objput_set_tex_translate((s32)k, 0.0f, v);
            }
            objput_enable_custom_tex_mtx(1);
            objput_queue_model(model);
            objput_enable_custom_tex_mtx(0);
        }
        if (car->flags & SEL_CAR_FLAG_PLAIN) {
            avdisp_use_model_mtxs(model, NULL);
        }
        if (car->model == ROB_PILOT_TANAKA && strcmp(part->name, "_MEKA") == 0) {
            rob_draw_tanaka_flames(car, skel);
        }
    }
    if (clip) {
        accessory_draw_visible(car);
    } else {
        accessory_draw(car);
    }

    /* GUSTER: his headgear changes during the interview motion "INT_14" */
    if (car->model == ROB_PILOT_GUSTER && (car->gma_index == 0 || car->gma_index == 1)) {
        draw_now = TRUE;
        if (strncmp(mot_name_list_get(car->anim.names, car->anim.index), "INT_14", 6) == 0) {
            frame = (s32)car->anim.motion->frame;
            if (frame >= 0 && frame < 72) {
                model = avload_find_model(car->gmas[car->gma_index], "GUSTER_HELMET");
            } else if (frame >= 72 && frame < 164) {
                model = avload_find_model(car->gmas[car->gma_index], "GUSTER_MOHI");
                draw_now = FALSE;
            } else if (frame >= 164 && frame < 234) {
                model = avload_find_model(car->gmas[car->gma_index], "GUSTER_AFRO");
                draw_now = FALSE;
            } else if (frame >= 234 && frame < 330) {
                model = NULL;
            } else if (frame >= 330 && frame < 460) {
                model = avload_find_model(car->gmas[car->gma_index], "GUSTER_HELMET");
            } else {
                model = avload_find_model(car->gmas[car->gma_index], "GUSTER_MOHI_D");
                draw_now = FALSE;
            }
        } else {
            model = avload_find_model(car->gmas[car->gma_index], "GUSTER_HELMET");
        }
        if (model != NULL) {
            bones = car->anim.motion->bones;
            mathutil_mtxA_from_mtxB();
            rob_mtxA_place(car);
            mathutil_mtxA_mult_right(bones[5].mtx);
            off = (f32)(0.05 * 0.0f);
            mathutil_mtxA_translate_xyz(off, off, off);
            mathutil_mtxA_rotate_z(0);
            mathutil_mtxA_rotate_y(0);
            mathutil_mtxA_rotate_x(0);
            gxutil_load_mtxa();
            bucket = sprite_order_bucket_index(sprite_order_bucket_pos(&model->center));
            if (draw_now) {
                objput_draw_model(model);
            } else {
                /* (j: what the loops over the props above left in it) */
                objput_queue_model_at(model, bucket + j);
            }
        }
    }

    /* DAIGOROH: a figure in his hand during the interview motion "INT_15" */
    if (car->model == ROB_PILOT_DAIGOROH && car->gma_index == 0 &&
        strncmp(mot_name_list_get(car->anim.names, car->anim.index), "INT_15", 6) == 0) {
        frame = (s32)car->anim.motion->frame;
        model = avload_find_model(car->gmas[car->gma_index], "GOROH_FIGURE");
        if (model != NULL && frame >= 86 && frame <= 357) {
            bones = car->anim.motion->bones;
            mathutil_mtxA_from_mtxB();
            rob_mtxA_place(car);
            mathutil_mtxA_mult_right(bones[15].mtx);
            mathutil_mtxA_translate_xyz(0.05f, 0.005f, -0.0175f);
            mathutil_mtxA_rotate_z(-0x2000);
            mathutil_mtxA_rotate_y(-0x293E);
            mathutil_mtxA_rotate_x(0xB60);
            gxutil_load_mtxa();
            objput_draw_model(model);
        }
    }

    /* DIGIBOY: four wheels at his feet (bones 21 and 26) */
    if (car != NULL && car->model == ROB_PILOT_DIGIBOY) {
        Vec wheels_21[2] = {{0.004585f, -0.05806f, -0.072865f}, {0.004585f, -0.05806f, 0.02932f}};
        Vec wheels_26[2] = {{-0.004585f, -0.05806f, -0.072865f}, {-0.004585f, -0.05806f, 0.02932f}};
        if (car->gma_index == 0 || car->gma_index == 1) {
            gma = car->gmas[car->gma_index];
            rob_draw_digiboy_wheels(car, gma, car->anim.motion->bones, 21, wheels_21, s_rob_digiboy_wheel_z[0]);
            rob_draw_digiboy_wheels(car, gma, car->anim.motion->bones, 26, wheels_26, s_rob_digiboy_wheel_z[1]);
        }
    }
}

/* Starts motion `index` in slot `anim` (mot_model_set_motion). For the body slot it first moves the model's x and
 * z to the root, sets the body channel of its MotAsgList (if any) and starts the matching sub-motions
 * (rob_anim_set_sub). */
/* @orig main_rel 0x000933D8 */
void rob_anim_set(SelCar* car, SelCarAnim* anim, u16 index) {
    MotAsgList* mal;

    if (anim == &car->anim) {
        mal = car->mal;
        rob_update_root(car);
        if (mal != NULL) {
            rob_mal_set_body_motion(mal, anim, index);
        }
        rob_anim_set_sub(car, mot_name_list_get(anim->names, index));
    }
    mot_model_set_motion(anim->motion, NULL, index);
    anim->index = index;
}

/* rob_anim_set with the motion named `name` in the slot's motion list, motion 0 if there is none. */
/* @orig main_rel 0x000934CC */
void rob_anim_set_by_name(SelCar* car, SelCarAnim* anim, const char* name) {
    s32 index = mot_name_list_find(anim->motion->motions, name);

    if (index == -1) {
        index = 0;
    }
    rob_anim_set(car, anim, (u16)index);
}

/* rob_anim_set blending from the current pose over `blend` frames (the body of rob_anim_blend_by_name,
 * written out inline in its other users). */
static inline void rob_anim_blend_index(SelCar* car, SelCarAnim* anim, u16 index, f32 blend) {
    MotAsgList* mal;
    u16 flags = 0;

    if (anim == &car->anim) {
        mal = car->mal;
        if (mal != NULL) {
            rob_mal_set_body_motion(mal, anim, index);
        }
        rob_anim_blend_sub(car, mot_name_list_get(anim->names, index), blend);
    }
    if (blend > 50.0f) {
        flags = (u16)(flags | 0xC0);
    } else {
        flags = (u16)(flags | 0x60);
    }
    mot_model_blend_motion(anim->motion, 0, index, (u16)(s32)blend, flags);
    anim->index = index;
}

/* rob_anim_blend_index with the motion named `name` (motion 0 if there is none): the change blends over `blend`
 * frames. All callers are in interview.c. */
/* @orig main_rel 0x000935E4 */
void rob_anim_blend_by_name(SelCar* car, SelCarAnim* anim, const char* name, f32 blend) {
    s32 index = mot_name_list_find(anim->motion->motions, name);

    if (index == -1) {
        index = 0;
    }
    rob_anim_blend_index(car, anim, (u16)index, blend);
}

/* The motion `motion` of slot `anim` if it has one (the slot then keeps it), otherwise its motion 0
 * (written out inline in the original). */
static inline void rob_anim_set_named(SelCar* car, SelCarAnim* anim, const char* motion) {
    s32 index = mot_name_list_find(anim->motion->motions, motion);

    if (index != -1) {
        rob_anim_set(car, anim, (u16)index);
        anim->hold = 1;
    } else {
        rob_anim_set(car, anim, 0);
        anim->hold = 0;
    }
}

/* The face, lip, eye and prop motions that go with body motion `name`: "<name>_FACE" ("INT_FACE_TEST" for
 * an interview motion without its own face motion), "<name>_LIP", "<name>_EYE", "<name>_<prop>" (written
 * out inline in rob_anim_set_sub and rob_anim_blend_sub). */
static inline void rob_anim_set_sub_face(SelCar* car, const char* name) {
    char motion[0x40];
    char prop[0x40];
    const char* prop_name;
    u32 i;

    if (rob_anim_loaded(&car->face)) {
        sprintf(motion, "%s_FACE", name);
        if (strstr(name, "INT") != NULL && car->model != ROB_PILOT_INTERVIEWER &&
            mot_name_list_find(car->face.motion->motions, motion) == -1) {
            sprintf(motion, "INT_FACE_TEST"); /* (the original passes an unused argument "") */
        }
        rob_anim_set_named(car, &car->face, motion);
    }
    if (rob_anim_loaded(&car->lip)) {
        sprintf(motion, "%s_LIP", name);
        rob_anim_set_named(car, &car->lip, motion);
    }
    if (rob_anim_loaded(&car->eye)) {
        sprintf(motion, "%s_EYE", name);
        rob_anim_set_named(car, &car->eye, motion);
    }
    for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
        if (!rob_anim_loaded(&car->acce[i])) {
            continue;
        }
        prop_name = rob_acce_model_name((u32)car->model, i);
        strcpy(prop, prop_name != NULL ? prop_name : ""); /* port: a NULL name would crash the console */
        if (prop[0] != '\0') {
            sprintf(motion, "%s_%s", name, prop);
            rob_anim_set_named(car, &car->acce[i], motion);
        }
    }
}

/* Starts the hand motions that go with body motion `name` ("<name>_TE_RM" / "<name>_TE_R", else "TE_RM" / "TE_R",
 * else motion 0), then the face, lip, eye and prop motions (rob_anim_set_sub_face). Caller: rob_anim_set. */
/* @orig main_rel 0x00093734 */
void rob_anim_set_sub(SelCar* car, const char* name) {
    char motion[0x40];
    s32 index;

    /* the hands: "<name>_TE_RM" / "<name>_TE_R", otherwise the hand motions "TE_RM" / "TE_R" */
    if (rob_anim_loaded(&car->hand_l)) {
        sprintf(motion, "%s_TE_RM", name);
        index = mot_name_list_find(car->hand_l.motion->motions, motion);
        if (index != -1) {
            rob_anim_set(car, &car->hand_l, (u16)index);
            car->hand_l.hold = 1;
        } else {
            strcpy(motion, "TE_RM");
            index = mot_name_list_find(car->hand_l.motion->motions, motion);
            if (index == -1) {
                rob_anim_set(car, &car->hand_l, 0);
                car->hand_l.hold = 0;
            } else {
                rob_anim_set(car, &car->hand_l, (u16)index);
                car->hand_l.hold = 1;
            }
        }
    }
    if (rob_anim_loaded(&car->hand_r)) {
        sprintf(motion, "%s_TE_R", name);
        index = mot_name_list_find(car->hand_r.motion->motions, motion);
        if (index != -1) {
            rob_anim_set(car, &car->hand_r, (u16)index);
            car->hand_r.hold = 1;
        } else {
            strcpy(motion, "TE_R");
            index = mot_name_list_find(car->hand_r.motion->motions, motion);
            if (index == -1) {
                index = 0;
            }
            rob_anim_set(car, &car->hand_r, (u16)index);
            car->hand_r.hold = 0;
        }
    }
    rob_anim_set_sub_face(car, name);
}

/* rob_anim_set_sub with the hand motions blended over `blend` frames (rob_anim_blend_index); the same choice of
 * motions. Caller: rob_anim_blend_index. */
/* @orig main_rel 0x000943F8 */
void rob_anim_blend_sub(SelCar* car, const char* name, f32 blend) {
    char motion[0x40];
    s32 index;

    if (rob_anim_loaded(&car->hand_l)) {
        sprintf(motion, "%s_TE_RM", name);
        index = mot_name_list_find(car->hand_l.motion->motions, motion);
        if (index != -1) {
            rob_anim_blend_index(car, &car->hand_l, (u16)index, blend);
            car->hand_l.hold = 1;
        } else {
            strcpy(motion, "TE_RM");
            index = mot_name_list_find(car->hand_l.motion->motions, motion);
            if (index == -1) {
                index = 0;
            }
            rob_anim_blend_index(car, &car->hand_l, (u16)index, blend);
            car->hand_l.hold = 0;
        }
    }
    if (rob_anim_loaded(&car->hand_r)) {
        sprintf(motion, "%s_TE_R", name);
        index = mot_name_list_find(car->hand_r.motion->motions, motion);
        if (index != -1) {
            rob_anim_blend_index(car, &car->hand_r, (u16)index, blend);
            car->hand_r.hold = 1;
        } else {
            strcpy(motion, "TE_R");
            index = mot_name_list_find(car->hand_r.motion->motions, motion);
            if (index == -1) {
                index = 0;
            }
            rob_anim_blend_index(car, &car->hand_r, (u16)index, blend);
            car->hand_r.hold = 0;
        }
    }
    /* the face, lips, eyes and props switch without blending */
    rob_anim_set_sub_face(car, name);
}

/* The name of slot `anim`'s current motion (NULL without a slot). Callers: accessory_mant_flutter,
 * accessory_shadow_mant_update, accessory_boss_mant_update, accessory_sherlok_mant_u_update,
 * accessory_shoulder_pad_update, rob_draw_tanaka_flames. */
/* @orig main_rel 0x000950E8 */
const char* rob_anim_get_name(const SelCarAnim* anim) {
    if (anim == NULL) {
        return NULL;
    }
    return mot_name_list_get(anim->names, anim->index);
}

/* 1 once the slot's motion frame has reached its length (frame >= frame_end), else 0; 0 without a slot. Callers:
 * sel_play_wait_motion, sel_decide_motion_poll, profile_driver_input. */
/* @orig main_rel 0x00095120 */
s32 rob_anim_is_done(const SelCarAnim* anim) {
    if (anim == NULL) {
        return 0;
    }
    if (anim->motion->frame >= anim->motion->frame_end) {
        return 1;
    }
    return 0;
}

/* Sets the model's x and z (car->pos) to those of bone 0 as rob_mtxA_place places the posed skeleton; y is
 * kept, matrix A saved and restored. Callers: rob_update, rob_anim_set (before the body animation's motion
 * changes). */
/* @orig main_rel 0x00095158 */
void rob_update_root(SelCar* car) {
    f32 x;
    f32 z;

    mathutil_mtxA_push();
    mathutil_mtxA_from_identity();
    rob_mtxA_place(car);
    mathutil_mtxA_mult_right(car->anim.motion->bones[0].mtx);
    x = g_mtxa[0][3];
    z = g_mtxa[2][3];
    mathutil_mtxA_pop();
    car->pos.x = x;
    car->pos.z = z;
}

/* Empties the debug viewer's motion list (every field 0). Callers: rob_debug_init, rob_debug_update_list. */
/* @orig main_rel 0x00095210 */
void rob_motion_list_clear(RobMotionList* list) { mem_set_fast(list, 0, sizeof(*list)); }

/* Starts the debug viewer's motion list: each entry's length in frames is read by setting the body to its motion
 * (total = their sum), then entry 0 plays from time 0. Caller: rob_debug_update_list. */
/* @orig main_rel 0x00095238 */
void rob_motion_list_start(SelCar* car, RobMotionList* list) {
    u32 i;

    list->current = 0;
    list->time = 0.0f;
    list->total = 0.0f;
    for (i = 0; i < list->count; i++) {
        rob_anim_set(car, &car->anim, list->motion[i]);
        list->total = list->total + car->anim.motion->frame_end;
        list->length[i] = car->anim.motion->frame_end;
    }
    rob_anim_set(car, &car->anim, list->motion[0]);
}

/* Switches the body to the list entry that `time` falls in, if it is not the current one, blending over the
 * previous entry's blend frames (entry 0: over the body's blend_length as it is). Caller: rob_debug_update_list. */
/* @orig main_rel 0x0009550C */
void rob_motion_list_update(SelCar* car, RobMotionList* list) {
    f32 t = list->time;
    u32 i;

    for (i = 0; i < list->count; i++) {
        t = t - list->length[i];
        if (t < 0.0f) {
            if (list->current == i) {
                return;
            }
            if (i != 0) {
                car->anim.motion->blend_step = 0.0f;
                car->anim.motion->blend_length = list->blend[i - 1];
            }
            rob_anim_blend_index(car, &car->anim, list->motion[i], car->anim.motion->blend_length);
            list->current = (u8)i;
            return;
        }
    }
}

/* Adds 1 to the list's time, taking total off once it reaches total. Caller: rob_debug_update_list. */
/* @orig main_rel 0x000956B8 */
void rob_motion_list_advance(RobMotionList* list) {
    list->time = list->time + 1.0f;
    if (list->time >= list->total) {
        list->time = list->time - list->total;
    }
}

/* Queues the skeleton files (directory "motion") of pilot `model` for loading: "<pilot>.skl", and the hand (right
 * and left), face, lip, eye and prop skeletons under the same model-set and s_rob_pilot_flags conditions as their
 * motion files in rob_preload_files. Caller: rob_preload_files. */
/* @orig main_rel 0x000956EC */
void rob_preload_skeletons(s32 model, u32 gma_mask) {
    char path[0x40];
    const char* name = g_pilot_file_names[model];
    const char* file;
    u32 i;

    archive_change_dir("motion");
    sprintf(path, "%s.skl", name);
    load_request_file(path, 1);
    if ((gma_mask & (rob_has_figures(model) ? 0xE0000000u : 0xC0000000u)) &&
        (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_HAND)) {
        sprintf(path, "%s_handr.skl", name);
        load_request_file(path, 1);
        sprintf(path, "%s_handl.skl", name);
        load_request_file(path, 1);
    }
    if ((gma_mask & 0xC0000000u) && (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_FACE)) {
        sprintf(path, "%s_face.skl", name);
        load_request_file(path, 1);
    }
    if ((gma_mask & 0xC0000000u) && (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_LIP)) {
        sprintf(path, "%s_lip.skl", name);
        load_request_file(path, 1);
    }
    if ((gma_mask & 0xC0000000u) && (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_EYE)) {
        sprintf(path, "%s_eye.skl", name);
        load_request_file(path, 1);
    }
    if ((gma_mask & 0xE0000000u) && (s_rob_pilot_flags[model] & ROB_PILOT_FLAG_ACCE)) {
        for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
            file = rob_acce_file((u32)model, i);
            /* port: the console's sprintf prints a NULL string as "" (giving ".skl": skipped) */
            sprintf(path, "%s.skl", file != NULL ? file : "");
            if (strcmp(path, ".skl") != 0) {
                load_request_file(path, 1);
            }
        }
    }
    archive_change_dir("..");
}

/* Sets up the motion player of a motion slot from its skeleton file (written out inline in the original).
 * port: the console block is the 0x70-byte MotModel and 0x18C bytes per bone (the bone count is the first
 * big-endian u16 of the ".skl" file); natively the native structures. */
static inline void rob_anim_create_motion(SelCarAnim* anim, s32 line) {
    anim->motion =
        alloc_calloc(g_main_heap, sizeof(MotModel) + read_be_u16(anim->skl) * sizeof(MotBone), "rob.c", line);
    mot_model_init(anim->motion, (MotBone*)(anim->motion + 1), anim->skl);
}

/* Loads the skeleton (".skl") files of the model's motion slots, chosen by gma_mask and s_rob_pilot_flags as in
 * rob_preload_skeletons less some props, and sets up their motion players; hand_l poses mirrored with
 * s_rob_hand_mirror. Caller: rob_setup. */
/* @orig main_rel 0x00095950 */
void rob_load_skeletons(SelCar* car) {
    char path[0x40];
    const char* name = g_pilot_file_names[car->model];
    u32 gma_mask = car->gma_mask;
    const char* file;
    u32 i;

    archive_change_dir("motion");
    sprintf(path, "%s.skl", name);
    archive_alloc_read(path, &car->anim.skl);
    rob_anim_create_motion(&car->anim, 2784);
    if ((gma_mask & (rob_has_figures(car->model) ? 0xE0000000u : 0xC0000000u)) &&
        (s_rob_pilot_flags[car->model] & ROB_PILOT_FLAG_HAND)) {
        sprintf(path, "%s_handr.skl", name);
        if (archive_alloc_read(path, &car->hand_r.skl)) {
            rob_anim_create_motion(&car->hand_r, 2799);
        }
        sprintf(path, "%s_handl.skl", name);
        if (archive_alloc_read(path, &car->hand_l.skl)) {
            rob_anim_create_motion(&car->hand_l, 2806);
            mot_model_set_mirror(car->hand_l.motion, s_rob_hand_mirror);
            car->hand_l.motion->state |= MOT_MODEL_MIRROR;
        }
    }
    if ((gma_mask & 0xC0000000u) && (s_rob_pilot_flags[car->model] & ROB_PILOT_FLAG_FACE)) {
        sprintf(path, "%s_face.skl", name);
        if (archive_alloc_read(path, &car->face.skl)) {
            rob_anim_create_motion(&car->face, 2819);
        }
    }
    if ((gma_mask & 0xC0000000u) && (s_rob_pilot_flags[car->model] & ROB_PILOT_FLAG_LIP)) {
        sprintf(path, "%s_lip.skl", name);
        if (archive_alloc_read(path, &car->lip.skl)) {
            rob_anim_create_motion(&car->lip, 2829);
        }
    }
    if ((gma_mask & 0xC0000000u) && (s_rob_pilot_flags[car->model] & ROB_PILOT_FLAG_EYE)) {
        sprintf(path, "%s_eye.skl", name);
        if (archive_alloc_read(path, &car->eye.skl)) {
            rob_anim_create_motion(&car->eye, 2839);
        }
    }
    /* Props in MD_SEL with 4 players and model set 2: none for ARROW, only 1, 5, 9, 11, 13 and 15 for SPADE.
     * "san_board", "gen_board" and "goma_board" get no skeleton. */
    if ((gma_mask & 0xE0000000u) && (s_rob_pilot_flags[car->model] & ROB_PILOT_FLAG_ACCE)) {
        for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
            if (car->model == ROB_PILOT_SPADE && car->gma_index == 2 && g_game_mode == MD_SEL &&
                g_race_setup.player_count == 4) {
                /* 4 players: one card of each kind and four balls */
                if (i != 1 && i != 5 && i != 9 && i != 11 && i != 13 && i != 15) {
                    continue;
                }
            } else if (car->model == ROB_PILOT_SPADE && car->gma_index == 1 && g_game_mode == MD_WINNING) {
                /* the aces always, the others only if not all four podium racers are SPADE */
                if (!(i >= 1 && i <= 4) && winning_get_spade_count() == 4) {
                    continue;
                }
            } else if (car->model == ROB_PILOT_ARROW && car->gma_index == 2 && g_game_mode == MD_SEL &&
                       g_race_setup.player_count == 4) {
                continue;
            }
            file = rob_acce_file((u32)car->model, i);
            /* port: the console's sprintf prints a NULL string as "" (giving ".skl": skipped) */
            sprintf(path, "%s.skl", file != NULL ? file : "");
            if (strcmp(path, "san_board.skl") == 0 || strcmp(path, "gen_board.skl") == 0 ||
                strcmp(path, "goma_board.skl") == 0) {
                car->acce[i].motion = NULL;
            } else if (strcmp(path, ".skl") != 0) {
                if (archive_alloc_read_try(path, &car->acce[i].skl)) {
                    rob_anim_create_motion(&car->acce[i], 2864);
                }
            }
        }
    }
    archive_change_dir("..");
}

/* Frees a motion slot's skeleton file and motion player (written out inline in the original). */
static inline void rob_anim_free_motion(SelCarAnim* anim, s32 line) {
    if (anim->skl != NULL) {
        archive_free(anim->skl);
        anim->skl = NULL;
    }
    if (anim->motion != NULL) {
        alloc_free(g_main_heap, anim->motion, "rob.c", line);
        anim->motion = NULL;
    }
}

/* Frees the skeleton files and motion players of all the motion slots. Caller: rob_free. */
/* @orig main_rel 0x00095EF0 */
void rob_free_skeletons(SelCar* car) {
    u32 i;

    rob_anim_free_motion(&car->anim, 2884);
    rob_anim_free_motion(&car->hand_r, 2889);
    rob_anim_free_motion(&car->hand_l, 2891);
    rob_anim_free_motion(&car->face, 2893);
    rob_anim_free_motion(&car->lip, 2895);
    rob_anim_free_motion(&car->eye, 2897);
    for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
        rob_anim_free_motion(&car->acce[i], 2900);
    }
}

/* Queues the file `path` of directory "motion" for loading. Caller: rob_preload_files. */
/* @orig main_rel 0x00096130 */
void rob_preload_motion_file(const char* path) {
    archive_change_dir("motion");
    load_request_file(path, 1);
    archive_change_dir("..");
}

/* Loads the motion file `path` (directory "motion") into the slot and gives it to the slot's model. */
/* @orig main_rel 0x0009617C */
void rob_anim_load_motion_file(SelCarAnim* anim, const char* path) {
    void* file = NULL;
    MotNameList* list = NULL;
    BOOL ok;

    archive_change_dir("motion");
    /* port: the console reads the file straight into anim->names (NULL when it is not in the archive) and
     * relocates it in place; natively the native motion list is built from it (mot_mta_load, main/mta_file.h)
     * and the file is released again */
    ok = archive_alloc_read(path, &file);
    if (ok) {
        list = mot_mta_load(file, archive_get_read_length(path));
        archive_free(file);
    }
    anim->names = list;
    if (ok) {
        mot_name_list_relocate(list);
        mot_model_set_motions(anim->motion, anim->names);
    }
    archive_change_dir("..");
}

/* Frees the motion file of a slot (hand_l shares the one of hand_r and is not freed). */
/* @orig main_rel 0x000961F0 */
void rob_anim_free_motion_file(SelCarAnim* anim) {
    if (anim->names != NULL) {
        /* port: the native motion list of mot_mta_load is always freed; the console frees the file with
         * archive_free, which does nothing in archive mode (the file lies in the archive) */
        mot_mta_free(anim->names);
        anim->names = NULL;
    }
}

/* The archive `arc` becomes the current one (-1: the disc; written out inline in the original). */
static inline void rob_select_arc(s32 arc) {
    if (arc != -1) {
        archive_set_enabled(1);
        ArchiveSetCurrent(arc);
    } else {
        archive_set_enabled(0);
    }
}

/* Loads (with `preload`: queues) pilot `model`'s textures of each colour variant in color_mask and the model of each
 * model set in gma_mask (directory "chara"); a set's model only when one of its texture files was found. When
 * loading, the archive of the first model set that has one is current again at the end. Callers: rob_load_models,
 * rob_preload_models. */
/* @orig main_rel 0x00096230 */
void rob_load_models_ex(SelCar* car, s32 model, u32 gma_mask, u32 color_mask, BOOL preload) {
    char path[0x40];
    s32 loaded[SEL_CAR_GMA_NUM][SEL_CAR_COLOR_NUM] = {{0}};
    const char* name = g_pilot_file_names[model];
    s32 arc;
    s32 i;
    s32 c;

    for (i = 0; i < SEL_CAR_GMA_NUM; i++) {
        if (!(gma_mask & ROB_MASK_BIT(i))) {
            continue;
        }
        /* the textures of each colour variant */
        for (c = 0; c < SEL_CAR_COLOR_NUM; c++) {
            if (!(color_mask & ROB_MASK_BIT(c))) {
                continue;
            }
            /* an archive loaded for a single colour variant keeps its textures under the name of variant 0
               (rob_create) */
            if (!preload && car->arc_ids[i] != -1 &&
                (color_mask == ROB_MASK_BIT(0) || color_mask == ROB_MASK_BIT(1) || color_mask == ROB_MASK_BIT(2) ||
                 color_mask == ROB_MASK_BIT(3))) {
                sprintf(path, "%s%s%s.tpl", name, s_rob_set_suffixes[0][i], s_rob_color_suffixes[0]);
            } else {
                sprintf(path, "%s%s%s.tpl", name, s_rob_set_suffixes[0][i], s_rob_color_suffixes[c]);
            }
            if (preload) {
                archive_change_dir("chara");
                loaded[i][c] = load_request_file(path, 1) >= 0;
                archive_change_dir("..");
            } else {
                rob_select_arc(car->arc_ids[i]);
                archive_change_dir("chara");
                car->tpls[i][c] = archive_load_tpl(path);
                loaded[i][c] = car->tpls[i][c] != NULL;
                archive_change_dir("..");
            }
            /* no such variant: the plain textures of the model set */
            if (!loaded[i][c]) {
                sprintf(path, "%s%s.tpl", name, s_rob_set_suffixes[0][i]);
                if (preload) {
                    archive_change_dir("chara");
                    loaded[i][c] = load_request_file(path, 1) >= 0;
                    archive_change_dir("..");
                } else {
                    rob_select_arc(car->arc_ids[i]);
                    archive_change_dir("chara");
                    car->tpls[i][c] = archive_load_tpl(path);
                    loaded[i][c] = car->tpls[i][c] != NULL;
                    archive_change_dir("..");
                }
            }
        }
        /* the models, with the textures of the first colour variant found */
        for (c = 0; c < SEL_CAR_COLOR_NUM; c++) {
            if (loaded[i][c] != 0) {
                sprintf(path, "%s%s.gma", name, s_rob_set_suffixes[1][i]);
                if (preload) {
                    archive_change_dir("chara");
                    load_request_file(path, 1);
                    archive_change_dir("..");
                } else {
                    rob_select_arc(car->arc_ids[i]);
                    archive_change_dir("chara");
                    car->gmas[i] = archive_load_model(path, car->tpls[i][c]);
                    archive_change_dir("..");
                }
                break;
            }
        }
    }
    if (!preload) {
        arc = rob_first_arc(car);
        rob_select_arc(arc);
    }
}

/* rob_load_models_ex loading the files of the model's own pilot (car->model). Caller: rob_setup. */
/* @orig main_rel 0x00096630 */
void rob_load_models(SelCar* car, u32 gma_mask, u32 color_mask) { rob_load_models_ex(car, car->model, gma_mask, color_mask, FALSE); }

/* rob_load_models_ex only queueing the files (no SelCar). Caller: rob_preload_files. */
/* @orig main_rel 0x00096664 */
void rob_preload_models(s32 model, u32 gma_mask, u32 color_mask) { rob_load_models_ex(NULL, model, gma_mask, color_mask, TRUE); }

/* Frees the textures and models of every model set (from its archive if it has one), then makes the archive of
 * the first model set that has one current again. Caller: rob_free. */
/* @orig main_rel 0x000966A0 */
void rob_free_models(SelCar* car) {
    s32 arc;
    s32 i;
    s32 c;

    for (i = 0; i < SEL_CAR_GMA_NUM; i++) {
        for (c = 0; c < SEL_CAR_COLOR_NUM; c++) {
            if (car->tpls[i][c] != NULL) {
                if (car->arc_ids[i] != -1) {
                    ArchiveSetCurrent(car->arc_ids[i]);
                }
                avload_free_tpl(car->tpls[i][c]);
                car->tpls[i][c] = NULL;
            }
        }
        if (car->gmas[i] != NULL) {
            if (car->arc_ids[i] != -1) {
                ArchiveSetCurrent(car->arc_ids[i]);
            }
            avload_free_gma(car->gmas[i]);
            car->gmas[i] = NULL;
        }
    }
    arc = rob_first_arc(car);
    if (arc != -1) {
        ArchiveSetCurrent(arc);
    }
}

/* Reads the motion assignment file `path` (directory "motion") into a MotAsgList, gives it the body slot's
 * skeleton, motion player and motion names and the pilot number, and resolves the motion names of its channels
 * 0-1 (hands), 2 (face), 3 (lips), 4 (eyes) and 5 (once per prop slot). Caller: rob_setup. */
/* @orig main_rel 0x000967A8 */
void rob_load_mal(SelCar* car, const char* path) {
    u32 i;

    archive_change_dir("motion");
    archive_alloc_read(path, &car->mal_file);
    car->mal = mot_asg_list_create(car->mal_file);
    car->mal->skl = car->anim.skl;
    car->mal->drive_model = car->anim.motion;
    car->mal->pilot_model = (u8)car->model;
    mot_asg_list_set_motions(car->mal, car->anim.names);
    mot_asg_list_resolve_motions(car->mal, 0, rob_mal_resolve_hand, car);
    mot_asg_list_resolve_motions(car->mal, 1, rob_mal_resolve_hand, car);
    mot_asg_list_resolve_motions(car->mal, 2, rob_mal_resolve_face, car);
    mot_asg_list_resolve_motions(car->mal, 3, rob_mal_resolve_lip, car);
    mot_asg_list_resolve_motions(car->mal, 4, rob_mal_resolve_eye, car);
    for (i = 0; i < SEL_CAR_ACCE_NUM; i++) {
        s_rob_mal_acce_index = i;
        mot_asg_list_resolve_motions(car->mal, 5, rob_mal_resolve_acce, car);
    }
    archive_change_dir("..");
}

/* Frees the motion assignment file and its MotAsgList. Caller: rob_free_motions. */
/* @orig main_rel 0x000968FC */
void rob_free_mal(SelCar* car) {
    if (car->mal_file != NULL) {
        archive_free(car->mal_file);
        car->mal_file = NULL;
    }
    if (car->mal != NULL) {
        /* the skeleton and the motion player of the body belong to the model */
        car->mal->skl = NULL;
        car->mal->drive_model = NULL;
        mot_asg_list_destroy(car->mal);
        car->mal = NULL;
    }
}

/* Resolver for the hand channels of rob_load_mal: the number + 1 of motion `name` in the hand_r slot's motion
 * file (0 when it is not there or the slot is not loaded); also stores the number of "TE_R" in hand_rest. */
/* @orig main_rel 0x00096968 */
s32 rob_mal_resolve_hand(void* arg, const char* name) {
    SelCar* car = arg;

    if (car->hand_r.motion != NULL && car->hand_r.names != NULL) {
        car->hand_rest = mot_name_list_find(car->hand_r.names, "TE_R");
        return (u16)(mot_name_list_find(car->hand_r.names, name) + 1);
    }
    car->hand_rest = 0;
    return 0;
}

/* rob_mal_resolve_hand for the face slot and its channel 2 ("FACE" into face_rest). */
/* @orig main_rel 0x000969E8 */
s32 rob_mal_resolve_face(void* arg, const char* name) {
    SelCar* car = arg;

    if (car->face.motion != NULL && car->face.names != NULL) {
        car->face_rest = mot_name_list_find(car->face.names, "FACE");
        return (u16)(mot_name_list_find(car->face.names, name) + 1);
    }
    car->face_rest = 0;
    return 0;
}

/* rob_mal_resolve_hand for the eye slot and its channel 4 ("EYE" into eye_rest). */
/* @orig main_rel 0x00096A68 */
s32 rob_mal_resolve_eye(void* arg, const char* name) {
    SelCar* car = arg;

    if (car->eye.motion != NULL && car->eye.names != NULL) {
        car->eye_rest = mot_name_list_find(car->eye.names, "EYE");
        return (u16)(mot_name_list_find(car->eye.names, name) + 1);
    }
    car->eye_rest = 0;
    return 0;
}

/* Resolver for channel 5 of rob_load_mal: rob_mal_resolve_acce_index for prop slot s_rob_mal_acce_index. */
/* @orig main_rel 0x00096AE8 */
s32 rob_mal_resolve_acce(void* arg, const char* name) { return rob_mal_resolve_acce_index(arg, name, s_rob_mal_acce_index); }

/* rob_mal_resolve_hand for prop slot `index` ("ACCE" into acce_rest[index]). Caller: rob_mal_resolve_acce. */
/* @orig main_rel 0x00096B14 */
u16 rob_mal_resolve_acce_index(SelCar* car, const char* name, u32 index) {
    SelCarAnim* acce = &car->acce[index];

    if (acce->motion != NULL && acce->names != NULL) {
        car->acce_rest[index] = mot_name_list_find(acce->names, "ACCE");
        return (u16)(mot_name_list_find(acce->names, name) + 1);
    }
    car->acce_rest[index] = 0;
    return 0;
}

/* rob_mal_resolve_hand for the lip slot and its channel 3 ("LIP" into lip_rest). */
/* @orig main_rel 0x00096BC0 */
s32 rob_mal_resolve_lip(void* arg, const char* name) {
    SelCar* car = arg;

    if (car->lip.motion != NULL && car->lip.names != NULL) {
        car->lip_rest = mot_name_list_find(car->lip.names, "LIP");
        return (u16)(mot_name_list_find(car->lip.names, name) + 1);
    }
    car->lip_rest = 0;
    return 0;
}

/* Debug drawing; nothing calls it. A chequer board of 21 x 21 unit squares in the plane y = 0 around the
 * model's x and z (cut to whole numbers, toward 0). */
/* @orig main_rel 0x00096C40 */
void rob_debug_draw_floor(SelCar* car) {
    GXColor color_light = {0x40, 0x40, 0x60, 0x80};
    GXColor color_amb = {0x00, 0x00, 0x00, 0x00};
    GXColor color_dark = {0x00, 0x20, 0x40, 0x80};
    s32 x;
    s32 z;
    s32 pass;
    s32 i;
    s32 j;
    f32 x0;
    f32 x1;
    f32 z0;
    f32 z1;

    /* Matrix B loaded as GX_PNMTX0; the colour is the material colour (no lighting, no texture), no culling. */
    mathutil_mtxA_from_mtxB();
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    x = (s32)car->pos.x;
    z = (s32)car->pos.z;
    gxutil_nop();
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_TEX0));
    gxutil_set_num_chans(1);
    gxutil_set_mat_color(color_light);
    gxutil_set_amb_color(color_amb);
    gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, 0, GX_DF_NONE, GX_AF_NONE);
    gxutil_set_num_tex_gens(0);
    gxutil_set_num_tev_stages(1);
    gxutil_set_tev_direct(GX_TEVSTAGE0);
    gxutil_set_tev_swap_mode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    gxutil_set_tev_op(GX_TEVSTAGE0, GX_PASSCLR);
    gxutil_set_cull_mode(GX_CULL_NONE);
    /* a chequer board of unit squares around the model: the light squares, then the dark ones */
    for (pass = 0; pass < 2; pass++) {
        for (i = -10; i <= 10; i++) {
            x0 = (f32)(x + i) - 0.5f;
            x1 = 0.5f + (f32)(x + i);
            for (j = -10; j <= 10; j++) {
                if ((u32)pass == (u32)((i + j) & 1)) {
                    continue;
                }
                z0 = (f32)(z + j) - 0.5f;
                z1 = 0.5f + (f32)(z + j);
                GXBegin(GX_QUADS, GX_VTXFMT7, 4);
                GXPosition3f32(x0, 0.0f, z0);
                GXTexCoord2f32(0.0f, 0.0f);
                GXPosition3f32(x1, 0.0f, z0);
                GXTexCoord2f32(1.0f, 0.0f);
                GXPosition3f32(x1, 0.0f, z1);
                GXTexCoord2f32(1.0f, 1.0f);
                GXPosition3f32(x0, 0.0f, z1);
                GXTexCoord2f32(0.0f, 1.0f);
            }
        }
        gxutil_set_mat_color(color_dark);
    }
}

/* Debug camera: rob_debug_update and rob_debug_update_list call it while their menu is open
 * (s_rob_debug_menu_open) and PAD_BUTTON_Y is held (g_pad_buttons_all). Sets the menu camera's eye and the point
 * it looks at (roll 0) from bone 0's place and the bounding-sphere radius of the BODY (else c_hara) model of the
 * shown model set (the comments below); without either model it returns at once. */
/* @orig main_rel 0x00096F20 */
void rob_debug_camera_fit(SelCar* car) {
    CameraState* camera;
    GmaModel* model;
    struct MotBone* bones;
    Vec up;
    Vec dir;
    Vec pos;
    Vec eye;
    Vec at;
    f32 fovy;
    f32 far_z;
    f32 tan_half;
    f32 x;
    f32 y;
    f32 z;

    camera = camera_get_state();
    model = avload_find_model(car->gmas[car->gma_index], "BODY");
    if (model == NULL) {
        model = avload_find_model(car->gmas[car->gma_index], "c_hara");
    }
    if (model == NULL) {
        return;
    }
    camera_state_load_view(camera);
    mathutil_mtxA_tf_vec_xyz(&up, 0.0f, 1.0f, 0.0f); /* (not used) */
    prog_get_perspective(&fovy, NULL, NULL, &far_z);
    tan_half = mathutil_tan((s16)(s32)(182.04445f * (0.5f * fovy)));

    /* the root of the skeleton in view space */
    mathutil_mtxA_push();
    bones = car->anim.motion->bones;
    rob_mtxA_place(car);
    mathutil_mtxA_mult_right(bones[0].mtx);
    x = g_mtxa[0][3];
    y = g_mtxa[1][3];
    z = g_mtxa[2][3];
    mathutil_mtxA_pop();

    /* the eye: far enough for the model's bounding sphere to fill the view, then 0.15 of the way there */
    pos.x = x;
    pos.y = y;
    pos.x = x * 0.15f;
    pos.y = y * 0.15f;
    pos.z = z + 1.25f * model->radius / tan_half;
    pos.z = pos.z * 0.15f;
    if (pos.z > far_z + (z - model->radius)) {
        pos.z = far_z + (z - model->radius);
    }
    /* The new eye and the point it looks at, back through the rigid inverse of matrix A (after the pop: the
     * menu camera's view, loaded above). */
    mathutil_mtxA_rigid_inv_tf_vec_xyz(&dir, 0.0f, 0.0f, z - pos.z);
    mathutil_mtxA_rigid_inv_tf_point(&pos, &eye);
    at.x = eye.x + dir.x;
    at.y = eye.y + dir.y;
    at.z = eye.z + dir.z;
    camera_state_set_eye_at(&eye, &at, 0);
}

/* The number of the track named `name` in entry `entry` of the list, -1 if there is none. Caller:
 * rob_mal_set_body_motion. */
/* @orig main_rel 0x00097174 */
s32 rob_mal_find_track(MotAsgList* mal, s32 entry, const char* name) {
    MotAsgEntry* e = mot_asg_list_get_entry(mal, entry);
    MotAsgTrack* track;
    s32 i;

    for (i = 0; i < e->track_num; i++) {
        track = mot_asg_list_get_track(mal, entry, i);
        if (strcmp(mal->strings + track->name, name) == 0) {
            return i;
        }
    }
    return -1;
}

/* Ends the model's lip sync and starts the one of voice `voice` (rob_lip_load). Callers:
 * interview_camera_debug_update, interview_champion_answer, interview_reporter_ask, interview_reporter_comment,
 * interview_reporter_end_voice, interview_update, rob_debug_play_voice. */
/* @orig main_rel 0x00097204 */
void rob_voice_play(SelCar* car, const char* voice) {
    rob_voice_end(car);
    (void)rob_lip_load(car, voice); /* (the original tests the result without using it) */
}

/* Clears the model's lip sync state (rob_lip_clear); voice stream 1 is stopped only when rob_lip_clear returns 0
 * (no model). Callers: interview_leave, rob_free, rob_update, rob_voice_play. */
/* @orig main_rel 0x0009724C */
void rob_voice_end(SelCar* car) {
    if (rob_lip_clear(car) == 0) {
        ADXT_Stop(g_sound_streams->adxt[1]);
    }
}

/* The mouth shape (bits 29-31) and the level (bits 0-28, times 65536) of sample `pos` of the lip sync's ".ltt"
 * file (port: the file stays big-endian). */
static inline s32 rob_lip_sample_shape(const SelCarLip* lip, s32 pos) {
    return (s32)(read_be_u32(&lip->data[pos]) >> 29);
}
/* The level of sample `pos` (the sample word under mask 0x1FFFFFFF). Caller: rob_lip_update, which divides it
 * by 65536. */
static inline u32 rob_lip_sample_level(const SelCarLip* lip, s32 pos) {
    return read_be_u32(&lip->data[pos]) & 0x1FFFFFFFu;
}

/* The motion name of mouth shape `shape`. */
static inline const char* rob_lip_shape_name(s32 shape) {
    /* port: the table has 6 entries (the console would read past it for the shapes 6 and 7, which the files do
       not use) */
    if (shape < 0 || shape >= ROB_LIP_SHAPE_NUM) {
        return "";
    }
    return s_rob_lip_shapes[shape];
}

/* The motion number of mouth shape `shape` in the lip slot's motion file (0 if it has none; written out inline
 * in the original). */
static inline u16 rob_lip_shape_motion(SelCar* car, s32 shape) {
    s32 index = mot_name_list_find(car->lip.motion->motions, rob_lip_shape_name(shape));

    if (index == -1) {
        index = 0;
    }
    return (u16)index;
}

/* Advances the lip sync of a voice by one step. The first call starts the voice's ".ahx" file on stream
 * g_sound_streams->adxt[1]; each later one takes the next ".ltt" sample until the last and poses the lip motion
 * of its mouth shape at frame 100 x level, blended from the previous shape in the first steps after a shape
 * change (while lip->blend is above 0). Caller: rob_update, while the lip sync is active. */
/* @orig main_rel 0x00097288 */
void rob_lip_update(SelCar* car) {
    char path[0x40];
    SelCarLip* lip = &car->lip_sync;
    MotRange range_prev;
    MotRange range;
    MotRange range_face;
    u16 index;
    s32 frame;
    s32 n;
    s32 i;
    f32 level;
    f32 v;

    car->lip.hold = 0;
    if (lip->start) {
        /* the first sample: start the voice */
        index = rob_lip_shape_motion(car, rob_lip_sample_shape(lip, lip->pos));
        car->lip.index = index;
        mot_model_set_motion(car->lip.motion, NULL, index);
        ADXT_Stop(g_sound_streams->adxt[1]);
        if (strstr(lip->voice, "int_") != NULL) {
            sprintf(path, "snd/ahx/%s.ahx", lip->voice);
        } else if (strstr(lip->voice, "goma") != NULL || strstr(lip->voice, "shio") != NULL) {
            sprintf(path, "snd/ahx/gomar_shioh_%s.ahx", lip->voice + 5);
        } else if (strstr(lip->voice, "dai_") != NULL || strstr(lip->voice, "san") != NULL ||
                   strstr(lip->voice, "gen") != NULL) {
            sprintf(path, "snd/ahx/daisangen_%s.ahx", lip->voice + 4);
        } else {
            sprintf(path, "snd/ahx/%s.ahx", lip->voice);
        }
        ADXT_StartFname(g_sound_streams->adxt[1], path);
        lip->start = 0;
        lip->shape_prev = lip->shape = (s8)rob_lip_sample_shape(lip, lip->pos);
        lip->shape_frames = 0;
    } else if (lip->pos < lip->count - 1) {
        lip->pos++;
        /* level: the sample's level cut to 0..s_rob_lip_volume, divided by s_rob_lip_volume (0..1). */
        level = (f32)rob_lip_sample_level(lip, lip->pos) / 65536.0f;
        if (level >= 0.0f) {
            v = level > s_rob_lip_volume ? s_rob_lip_volume : level;
        } else {
            v = 0.0f;
        }
        if (lip->shape == rob_lip_sample_shape(lip, lip->pos)) {
            lip->shape_frames++;
        } else {
            /* a new mouth shape: blend into it over the frames it lasts (2..8) */
            lip->shape_frames = 1;
            lip->shape_prev = lip->shape;
            lip->level_prev = lip->level;
            lip->shape = (s8)rob_lip_sample_shape(lip, lip->pos);
            lip->blend = 0.0f;
            for (i = lip->pos; i < lip->count - 1; i++) {
                if (lip->shape != rob_lip_sample_shape(lip, i)) {
                    break;
                }
            }
            n = i - lip->pos;
            if (n < 2) {
                lip->blend_frames = 2;
            } else if (n > 8) {
                lip->blend_frames = 8;
            } else {
                lip->blend_frames = n;
            }
        }
        lip->blend = ((f32)lip->blend_frames - (f32)lip->shape_frames) / (f32)lip->blend_frames;
        if (lip->blend < 0.0f) {
            lip->blend = 0.0f;
        }
        lip->level = v / s_rob_lip_volume;
        if (lip->level < 0.0f) {
            lip->level = 0.0f;
        }
        if (lip->blend > 0.0f) {
            /* the previous shape at its level, then blended into the new one */
            index = rob_lip_shape_motion(car, lip->shape_prev);
            frame = (s32)(100.0f * lip->level_prev);
            range_prev.unk_0 = 0; /* port: not set by the original (not read) */
            range_prev.end = 0xFFFF;
            range_prev.loop = (u16)frame;
            range_prev.start = (u16)frame;
            car->lip.index = index;
            mot_model_set_motion(car->lip.motion, &range_prev, index);
            mot_model_update(car->lip.motion);
        }
        index = rob_lip_shape_motion(car, lip->shape);
        frame = (s32)(100.0f * lip->level);
        range.unk_0 = 0; /* port: not set by the original (not read) */
        range.end = 0xFFFF;
        range.loop = (u16)frame;
        range.start = (u16)frame;
        if (lip->blend <= 0.0f) {
            car->lip.index = index;
            mot_model_set_motion(car->lip.motion, &range, index);
        } else {
            car->lip.index = index;
            mot_model_blend_motion(car->lip.motion, &range, index, 100,
                       MOT_BLEND_KEEP_ROOT_X | MOT_BLEND_KEEP_ROOT_Z | MOT_BLEND_LOCAL);
        }
        /* the face opens with the level */
        if (car->face.motion != NULL && car->face.names != NULL) {
            frame = (s32)(100.0f * lip->level);
            range_face.unk_0 = 0; /* port: not set by the original (not read) */
            range_face.end = 0xFFFF;
            range_face.loop = (u16)frame;
            range_face.start = (u16)frame;
            mot_model_set_motion(car->face.motion, &range_face, car->face.index);
        }
    }
}

/* John Tanaka's eight jet flames (s_rob_tanaka_flames, on bone 2 of `motion`); rob_draw_ex calls it right after
 * it draws his _MEKA part. The comments below. */
/* @orig main_rel 0x000977BC */
void rob_draw_tanaka_flames(SelCar* car, SelCarMotion* motion) {
    Mtx tex_mtx;
    Vec v;
    s32 order[8];
    f32 depth[8];
    struct MotBone* bones = motion->bones;
    Gma* gma = car->gmas[car->gma_index];
    GmaModel* model;
    GmaTexture* tex;
    f32 scale = 1.0f;
    f32 frame;
    f32 tex_v;
    f32 d;
    s32 o;
    s32 bucket = 0; /* (set for the first flame, before it is used) */
    u32 ra;
    u32 rb;
    u32 i;
    u32 j;
    u32 t;

    /* the flames grow and shrink at fixed frames of the motions that fire the jets (no flames meanwhile) */
    if (strcmp(rob_anim_get_name(&car->anim), "WIN_3RD") == 0) {
        frame = car->anim.motion->frame;
        if (320.0f <= frame && frame <= 420.0f) {
            return;
        }
        if (315.0f <= frame && frame <= 320.0f) {
            scale = (320.0f - frame) / 5.0f;
        } else if (420.0f <= frame && frame <= 435.0f) {
            scale = 4.0f * (frame - 420.0f) / 15.0f;
        } else if (435.0f <= frame && frame <= 450.0f) {
            scale = 1.0f + 3.0f * (450.0f - frame) / 15.0f;
        }
    } else if (strcmp(rob_anim_get_name(&car->anim), "SEL_DEC") == 0) {
        /* SEL_DEC: no flames over frames 80 to 175; then scale rises to 4 at frame 195 and falls back to 1 at 215 */
        frame = car->anim.motion->frame;
        if (80.0f <= frame && frame <= 175.0f) {
            return;
        }
        if (175.0f <= frame && frame <= 195.0f) {
            scale = 4.0f * (frame - 175.0f) / 20.0f;
        } else if (195.0f <= frame && frame <= 215.0f) {
            scale = 1.0f + 3.0f * (215.0f - frame) / 20.0f;
        }
    } else if (strcmp(rob_anim_get_name(&car->anim), "WIN_1ST") == 0) {
        frame = car->anim.motion->frame;
        if (330.0f <= frame && frame <= 355.0f) {
            return;
        }
        if (355.0f <= frame && frame <= 375.0f) {
            scale = 4.0f * (frame - 355.0f) / 20.0f;
        } else if (375.0f <= frame && frame <= 390.0f) {
            scale = 1.0f + 3.0f * (390.0f - frame) / 15.0f;
        }
    } else if (strcmp(rob_anim_get_name(&car->anim), "WIN_2ND") == 0) {
        frame = car->anim.motion->frame;
        if (395.0f <= frame && frame <= 482.0f) {
            return;
        }
        if (482.0f <= frame && frame <= 500.0f) {
            scale = 4.0f * (frame - 482.0f) / 18.0f;
        } else if (500.0f <= frame && frame <= 520.0f) {
            scale = 1.0f + 3.0f * (520.0f - frame) / 20.0f;
        }
    }

    /* the view depth of each flame (bone 2 of the skeleton carries the jets) */
    for (i = 0; i < 8; i++) {
        v.x = 0.0f;
        v.y = 0.0f;
        v.z = 0.0f;
        order[i] = (s32)i;
        mathutil_mtxA_from_mtxB();
        rob_mtxA_place(car);
        mathutil_mtxA_mult_right(bones[2].mtx);
        mathutil_mtxA_translate(&s_rob_tanaka_flames[i].pos);
        gxutil_load_mtxa();
        mathutil_mtxA_tf_point(&v, &v);
        depth[i] = v.z;
    }
    /* sorted by depth, the nearest first */
    for (i = 0; i < 8; i++) {
        for (j = i; j < 8; j++) {
            if (depth[j] > depth[i]) {
                o = order[i];
                d = depth[i];
                depth[i] = depth[j];
                order[i] = order[j];
                depth[j] = d;
                order[j] = o;
            }
        }
    }
    /* each flame: its textures with GMA_TEX_TEX_MTX scrolled by a random amount, stretched by a random amount */
    for (i = 0; i < 8; i++) {
        model = avload_find_model(gma, s_rob_tanaka_flames[order[i]].model);
        tex_v = 0.5f * ((f32)(s32)rob_rand() / 32767.0f);
        tex = gma_model_textures(model);
        for (t = 0; t < model->tex_count; t++, tex++) {
            if (tex->flags & GMA_TEX_TEX_MTX) {
                objput_enable_custom_tex_mtx(1);
                mathutil_mtx_from_identity(tex_mtx);
                tex_mtx[1][3] = tex_v;
                tex_mtx[0][0] = 1.0f;
                tex_mtx[1][1] = 1.0f;
                tex_mtx[2][2] = 1.0f;
                objput_set_custom_tex_mtx(0, tex_mtx);
            }
        }
        mathutil_mtxA_from_mtxB();
        rob_mtxA_place(car);
        mathutil_mtxA_mult_right(bones[2].mtx);
        mathutil_mtxA_translate(&s_rob_tanaka_flames[order[i]].pos);
        mathutil_mtxA_sq_from_identity();
        ra = rob_rand();
        rb = rob_rand();
        mathutil_mtxA_scale_xyz(scale * (2.5f + 0.4f * ((f32)(s32)rb / 32767.0f)),
                                scale * (1.4f + 0.5f * ((f32)(s32)ra / 32767.0f)), 1.0f);
        gxutil_load_mtxa();
        if (i == 0) {
            bucket = sprite_order_bucket_index(sprite_order_bucket_pos(&model->center));
        }
        /* one ordering bucket further per flame */
        if ((u32)bucket + i < 0x1000) {
            objput_queue_model_at(model, bucket + (s32)i);
        }
    }
}

/* Opens the lip sync archive "lip/<file name of pilot `model`>.lip.arc", keeps its id in the model and returns
 * it. Caller: interview_rob_create. */
/* @orig main_rel 0x00097F1C */
s16 rob_lip_load_archive(SelCar* car, s16 model) {
    char path[0x80];

    sprintf(path, "lip/%s.lip.arc", g_pilot_file_names[model]);
    car->lip_sync.arc_id = archive_alloc(path);
    return (s16)car->lip_sync.arc_id;
}

/* Starts the lip sync of voice `voice`: reads "<voice>.ltt" from the model's lip sync archive (directory "lip/")
 * and keeps the file, its sample count (first word), a copy of the voice name and the start flags. TRUE when it
 * started or for the four voices without a lip file, FALSE without a voice or when the file is missing. Caller:
 * rob_voice_play. */
/* @orig main_rel 0x00097F80 */
u8 rob_lip_load(SelCar* car, const char* voice) {
    char path[0x40];
    void* file = NULL;
    char* copy;
    u32 len;

    if (voice == NULL || strstr(voice, "") == NULL) {
        return FALSE;
    }
    sprintf(path, "%s.ltt", voice);
    /* voices without a lip file */
    if (strcmp(path, "san_12.ltt") == 0 || strcmp(path, "dai_9.ltt") == 0 || strcmp(path, "gen_8.ltt") == 0 ||
        strcmp(path, "gen_9.ltt") == 0) {
        return TRUE;
    }
    ArchiveSetCurrent(car->lip_sync.arc_id);
    archive_set_enabled(1);
    archive_change_dir("lip/");
    if (!archive_alloc_read(path, &file)) {
        return FALSE;
    }
    archive_change_dir("..");
    archive_set_enabled(0);
    len = strlen(voice);
    car->lip_sync.active = 1;
    car->lip_sync.start = 1;
    car->lip_sync.file = file;
    /* port: the file stays big-endian (its samples are read with read_be_u32) */
    car->lip_sync.count = read_be_s32(file);
    car->lip_sync.data = (const u32*)file + 1;
    copy = alloc_calloc(g_main_heap, (len + 0x20) & ~0x1Fu, "rob.c", 4009);
    car->lip_sync.voice = copy;
    strcpy(car->lip_sync.voice, voice);
    return TRUE;
}

/* Frees the voice name copy and clears the lip sync state, keeping its archive id; returns 1 (0 without a
 * model). Caller: rob_voice_end. */
/* @orig main_rel 0x00098104 */
s16 rob_lip_clear(SelCar* car) {
    SelCarLip* lip;
    s32 arc_id;

    /* port: the original tests &car->lip_sync against NULL */
    if (car == NULL) {
        return 0;
    }
    lip = &car->lip_sync;
    arc_id = lip->arc_id;
    if (lip->voice != NULL) {
        alloc_free(g_main_heap, lip->voice, "rob.c", 4032);
        lip->voice = NULL;
    }
    /* port: the console clears the 0x30 bytes of the lip sync state; natively it is larger (pointers) */
    mem_set_fast(lip, 0, sizeof(*lip));
    lip->arc_id = arc_id;
    return 1;
}

/* Frees lip sync archive `arc_id`; 1 if it did, 0 for -1 (none). Caller: interview_robs_free. */
/* @orig main_rel 0x0009818C */
s32 rob_lip_free_archive(s16 arc_id) {
    if (arc_id != -1) {
        ArchiveFreeARC(arc_id);
        return 1;
    }
    return 0;
}
