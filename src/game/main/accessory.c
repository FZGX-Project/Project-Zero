/* accessory.c - vertex physics of the pilots' clothes and hair on the pilot models of the machine
 * set-up screen (main.rel). See accessory.h. */
/* Subsystem document: docs/game/pilots.md */
/* clang-format off */
#include "game.h"
#include "main/accessory.h"
#include "dol/avdisp.h"
#include "dol/avload.h"
#include "dol/gxutil.h"
#include "dol/mathutil.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/driver.h"
#include "main/light.h"
#include "main/motasglist.h"
#include "main/spline.h"
/* clang-format on */

/* Gravity of the simulated nodes: 9.8 / 3600 per frame squared (downwards), and half of it (the
 * position step of one frame). */
#define ACC_G 0x1.64cea0p-9f       /* 0.0027222224f */
#define ACC_G_HALF 0x1.64cea0p-10f /* 0.0013611112f */
/* The half step as a double constant (some update functions compute in double precision). */
#define ACC_G_HALF_D 0x1.64ce9f49f49f4p-10

/* The local helpers of this file (defined below in address order). */
static Accessory* accessory_alloc(void);
static void accessory_free_car(SelCar* car);
static void accessory_free(Accessory* acc);
static void accessory_place_nodes(Accessory* acc);
static void accessory_draw_mode(SelCar* car, s32 cull);
static void accessory_build_nodes(Accessory* acc);
static void accessory_write_vertices(Accessory* acc);

/* ------------------------------------------------------------------------------------------------
 * .data (main_rel 0x3F510-0x4052F; the strings from 0x40530 on are literals)
 * --------------------------------------------------------------------------------------------- */

/* 0x3F510: lights of the capes (light descriptors, see light.h): accessory_draw_mode loads the first
 * one for "..._MANT" models, the second for "SPADE_MANT", and the menu light afterwards. */
/* clang-format off */
static LightDesc s_accessory_light_mant = {{0.0f, 0.0f, 0.0f}, {2.0f, -1.0f, -1.5f},
    {0x87, 0x87, 0x87, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* 0x3F544 */
static LightDesc s_accessory_light_spade = {{0.0f, 0.0f, 0.0f}, {2.0f, -1.0f, 1.5f},
    {0x87, 0x87, 0x87, 0xFF}, {0xFF, 0xFF, 0xFF, 0xFF}, GX_DA_OFF, {0}, 0.0f, 0.95f, GX_SP_OFF, {0}, 90.0f};
/* clang-format on */

/* 0x3FCAC: model name of each kind (the strings are 0x3F578-0x3FCAB). */
static const char* s_accessory_names[ACCESSORY_KIND_NUM] = {
    "GORDON_MOMO_R_vtx",   "GORDON_MOMO_L_vtx",  "GORDON_ERI_O_vtx",    "GORDON_ERI_U_vtx",     "FALCON_ERI_O_vtx",
    "FALCON_ERI_U_vtx",    "FALCON_FRONT_O_vtx", "FALCON_FRONT_U_vtx",  "FALCON_ACCESSORY_vtx", "FALCON_KATAATE_vtx",
    "JAMES_HAIR_A_vtx",    "JAMES_HAIR_B_vtx",   "JAMES_HAIR_C_vtx",    "JAMES_JACKET_vtx",     "JAMES_ACCESSORY_vtx",
    "ARROW_MANT_vtx",      "SHADOW_MANT_vtx",    "BOSS_MANT_vtx",       "BOSS_ERI_vtx",         "GUSTER_JACKET_O_vtx",
    "GUSTER_ERI_O_vtx",    "GUSTER_ERI_U_vtx",   "STEWART_SCARF_vtx",   "GOMA_SCARF_vtx",       "GOMA_KOSHI_R_vtx",
    "GOMA_KOSHI_L_vtx",    "SHIO_SCARF_vtx",     "SHIO_KOSI_R_vtx",     "SHIO_KOSI_L_vtx",      "BLOOD_SCARF_vtx",
    "BLOOD_ERI_O_vtx",     "BLOOD_ERI_U_vtx",    "BLOOD_KATAATE_2_vtx", "JODY_HAIR_A_U_vtx",    "JODY_HAIR_A_B_vtx",
    "JODY_HAIR_B_U_vtx",   "JODY_HAIR_B_B_vtx",  "JODY_HAIR_C_U_vtx",   "JODY_HAIR_C_B_vtx",    "JODY_HAIR_D_U_vtx",
    "JODY_HAIR_D_B_vtx",   "JODY_HAIR_E_U_vtx",  "JODY_HAIR_E_B_vtx",   "JODY_HAIR_F_U_vtx",    "JODY_HAIR_F_B_vtx",
    "JODY_HAIR_G_vtx",     "JODY_HAIR_H_vtx",    "JODY_HAIR_I_vtx",     "JODY_KATAATE_R_vtx",   "JODY_KATAATE_L_vtx",
    "KATE_EARRING_R_vtx",  "KATE_EARRING_L_vtx", "JACK_HAIR_A_L_vtx",   "JACK_HAIR_A_R_vtx",    "JACK_HAIR_B_L_vtx",
    "JACK_HAIR_B_R_vtx",   "JACK_HAIR_C_L_vtx",  "JACK_HAIR_C_R_vtx",   "JACK__HAIR_MID_vtx",   "EAD_HIGE_R_vtx",
    "EAD_HIGE_L_vtx",      "NEELSEN_ERI_O_vtx",  "NEELSEN_ERI_U_vtx",   "NEELSEN_MOMO_R_vtx",   "NEELSEN_MOMO_L_vtx",
    "NEELSEN_CAMERA_vtx",  "NEELSEN_JACKET_vtx", "GOROH_ERI_O_vtx",     "GOROH_ERI_U_vtx",      "GOROH_BELT_R_vtx",
    "GOROH_BELT_L_vtx",    "GOROH_JACKET_vtx",   "BABA_JACKET_vtx",     "MRS_HAIR_R_vtx",       "MRS_HAIR_MID_vtx",
    "MRS_HAIR_L_vtx",      "DON_MANT_vtx",       "SHERLOK_MANT_U_vtx",  "SHERLOK_MANT_O_vtx",   "SPADE_MANT_vtx",
    "DAI_SCARF_vtx",       "SAN_SCARF_vtx",      "GEN_SCARF_vtx",       "PRISIA_SCARF_vtx",     "PLISIA_MOMO_R_vtx",
    "PLISIA_MOMO_L_vtx",   "PLISIA_HAIR_R_vtx",  "PLISIA_HAIR_L_vtx",   "DAIGOROH_JACKET_vtx",  "DAIGOROH_BELT_R_vtx",
    "DAIGOROH_BELT_L_vtx", "DIGIBOY_MOMO_R_vtx", "DIGIBOY_MOMO_L_vtx",  "LILY_JACKET_vtx",      "LILY_ERI_vtx",
    "PJ_SUNE_R_vtx",       "PJ_SUNE_L_vtx",      "ROGER_JACKET_vtx",
};

/* 0x3FE34 (the second half of the dtk object s_accessory_names): SelCar.model of the pilot each kind
 * belongs to. */
static s32 s_accessory_models[ACCESSORY_KIND_NUM] = {
    15, 15, 15, 15, 6,  6,  6,  6,  6,  6,  9,  9,  9,  9,  9,  19, 29, 30, 30, 16, 16, 16, 2,  41, 41,
    41, 21, 21, 21, 24, 24, 24, 24, 1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,  1,
    11, 11, 13, 13, 13, 13, 13, 13, 13, 8,  8,  22, 22, 22, 22, 22, 22, 4,  4,  4,  4,  4,  3,  20, 20,
    20, 31, 40, 40, 34, 33, 42, 43, 36, 36, 36, 36, 36, 35, 35, 35, 32, 32, 37, 37, 38, 38, 27,
};

/* 0x3FFBC: the bone of the SelCar model each kind is attached to (index into SelCarMotion.bones).
 * The dtk object s_accessory_bones also holds the following tables up to 0x4052F. */
static s32 s_accessory_bones[ACCESSORY_KIND_NUM] = {
    18, 23, 1,  1,  1,  1, 1, 1,  16, 11, 5,  5, 5, 1,  16, 1,  1,  1,  1, 1,  1,  1,  1, 1,  16,
    16, 1,  16, 16, 1,  1, 1, 11, 5,  5,  5,  5, 5, 5,  5,  5,  5,  5,  5, 5,  5,  5,  5, 11, 6,
    5,  5,  5,  5,  5,  5, 5, 5,  5,  5,  5,  1, 1, 18, 23, 1,  1,  1,  1, 16, 16, 1,  1, 5,  5,
    5,  1,  1,  1,  16, 1, 1, 1,  1,  18, 23, 5, 5, 1,  16, 16, 18, 23, 1, 1,  19, 24, 1,
};

/* 0x40144: the update pass of each kind (accessory_update runs pass 0..63 in turn; accessories of one
 * pilot that interact run in a fixed order). */
static u8 s_accessory_pass[ACCESSORY_KIND_NUM] = {
    0, 1, 2, 3, 0, 1, 2, 3, 4, 5, 0,  1,  2,  3,  4,  0,  0,  0, 1, 0, 1, 2, 0, 0, 1, 2, 0, 1, 2, 0, 1, 2, 3,
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 0, 1, 0, 1, 2, 3, 4, 5, 6, 0, 1, 0, 1, 2, 3, 4,
    5, 0, 1, 2, 3, 4, 0, 0, 1, 2, 0,  0,  1,  0,  0,  0,  0,  0, 1, 2, 3, 4, 2, 3, 4, 0, 1, 0, 1, 0, 1, 0,
};

/* 0x401A8: init function of each kind (run once by accessory_create). */
static AccessoryFunc s_accessory_init_funcs[ACCESSORY_KIND_NUM] = {
    accessory_momo_init,            /* 0 GORDON_MOMO_R */
    accessory_momo_init,            /* 1 GORDON_MOMO_L */
    accessory_gordon_collar_o_init, /* 2 GORDON_ERI_O */
    accessory_gordon_collar_u_init, /* 3 GORDON_ERI_U */
    accessory_collar_o_init,        /* 4 FALCON_ERI_O */
    accessory_collar_u_init,        /* 5 FALCON_ERI_U */
    accessory_falcon_front_o_init,  /* 6 FALCON_FRONT_O */
    accessory_falcon_front_u_init,  /* 7 FALCON_FRONT_U */
    accessory_pendant_init,         /* 8 FALCON_ACCESSORY */
    accessory_shoulder_pad_init,    /* 9 FALCON_KATAATE */
    accessory_james_hair_init,      /* 10 JAMES_HAIR_A */
    accessory_james_hair_init,      /* 11 JAMES_HAIR_B */
    accessory_james_hair_init,      /* 12 JAMES_HAIR_C */
    accessory_james_jacket_init,    /* 13 JAMES_JACKET */
    accessory_pendant_init,         /* 14 JAMES_ACCESSORY */
    accessory_arrow_mant_init,      /* 15 ARROW_MANT */
    accessory_shadow_mant_init,     /* 16 SHADOW_MANT */
    accessory_boss_mant_init,       /* 17 BOSS_MANT */
    accessory_boss_collar_init,     /* 18 BOSS_ERI */
    accessory_guster_jacket_init,   /* 19 GUSTER_JACKET_O */
    accessory_collar_o_init,        /* 20 GUSTER_ERI_O */
    accessory_collar_u_init,        /* 21 GUSTER_ERI_U */
    accessory_scarf_init,           /* 22 STEWART_SCARF */
    accessory_scarf_init,           /* 23 GOMA_SCARF */
    accessory_waist_init,           /* 24 GOMA_KOSHI_R */
    accessory_waist_init,           /* 25 GOMA_KOSHI_L */
    accessory_scarf_init,           /* 26 SHIO_SCARF */
    accessory_waist_init,           /* 27 SHIO_KOSI_R */
    accessory_waist_init,           /* 28 SHIO_KOSI_L */
    accessory_scarf_init,           /* 29 BLOOD_SCARF */
    accessory_collar_o_init,        /* 30 BLOOD_ERI_O */
    accessory_collar_u_init,        /* 31 BLOOD_ERI_U */
    accessory_shoulder_pad_init,    /* 32 BLOOD_KATAATE_2 */
    accessory_jody_hair_u_init,     /* 33 JODY_HAIR_A_U */
    accessory_jody_hair_b_init,     /* 34 JODY_HAIR_A_B */
    accessory_jody_hair_u_init,     /* 35 JODY_HAIR_B_U */
    accessory_jody_hair_b_init,     /* 36 JODY_HAIR_B_B */
    accessory_jody_hair_u_init,     /* 37 JODY_HAIR_C_U */
    accessory_jody_hair_b_init,     /* 38 JODY_HAIR_C_B */
    accessory_jody_hair_u_init,     /* 39 JODY_HAIR_D_U */
    accessory_jody_hair_b_init,     /* 40 JODY_HAIR_D_B */
    accessory_jody_hair_u_init,     /* 41 JODY_HAIR_E_U */
    accessory_jody_hair_b_init,     /* 42 JODY_HAIR_E_B */
    accessory_jody_hair_u_init,     /* 43 JODY_HAIR_F_U */
    accessory_jody_hair_b_init,     /* 44 JODY_HAIR_F_B */
    accessory_jody_hair_u_init,     /* 45 JODY_HAIR_G */
    accessory_jody_hair_u_init,     /* 46 JODY_HAIR_H */
    accessory_jody_hair_u_init,     /* 47 JODY_HAIR_I */
    accessory_shoulder_pad_init,    /* 48 JODY_KATAATE_R */
    accessory_shoulder_pad_init,    /* 49 JODY_KATAATE_L */
    accessory_earring_init,         /* 50 KATE_EARRING_R */
    accessory_earring_init,         /* 51 KATE_EARRING_L */
    accessory_jack_hair_init,       /* 52 JACK_HAIR_A_L */
    accessory_jack_hair_init,       /* 53 JACK_HAIR_A_R */
    accessory_jack_hair_init,       /* 54 JACK_HAIR_B_L */
    accessory_jack_hair_init,       /* 55 JACK_HAIR_B_R */
    accessory_jack_hair_init,       /* 56 JACK_HAIR_C_L */
    accessory_jack_hair_init,       /* 57 JACK_HAIR_C_R */
    accessory_jack_hair_init,       /* 58 JACK__HAIR_MID */
    accessory_ead_beard_init,       /* 59 EAD_HIGE_R */
    accessory_ead_beard_init,       /* 60 EAD_HIGE_L */
    accessory_collar_o_init,        /* 61 NEELSEN_ERI_O */
    accessory_collar_u_init,        /* 62 NEELSEN_ERI_U */
    accessory_neelsen_momo_init,    /* 63 NEELSEN_MOMO_R */
    accessory_neelsen_momo_init,    /* 64 NEELSEN_MOMO_L */
    accessory_neelsen_camera_init,  /* 65 NEELSEN_CAMERA */
    accessory_jacket_init,          /* 66 NEELSEN_JACKET */
    accessory_collar_o_init,        /* 67 GOROH_ERI_O */
    accessory_collar_u_init,        /* 68 GOROH_ERI_U */
    accessory_scarf_init,           /* 69 GOROH_BELT_R */
    accessory_scarf_init,           /* 70 GOROH_BELT_L */
    accessory_jacket_init,          /* 71 GOROH_JACKET */
    accessory_baba_jacket_init,     /* 72 BABA_JACKET */
    accessory_mrs_hair_init,        /* 73 MRS_HAIR_R */
    accessory_mrs_hair_init,        /* 74 MRS_HAIR_MID */
    accessory_mrs_hair_init,        /* 75 MRS_HAIR_L */
    accessory_don_mant_init,        /* 76 DON_MANT */
    accessory_sherlok_mant_u_init,  /* 77 SHERLOK_MANT_U */
    accessory_sherlok_mant_o_init,  /* 78 SHERLOK_MANT_O */
    accessory_spade_mant_init,      /* 79 SPADE_MANT */
    accessory_scarf_init,           /* 80 DAI_SCARF */
    accessory_scarf_init,           /* 81 SAN_SCARF */
    accessory_scarf_init,           /* 82 GEN_SCARF */
    accessory_scarf_init,           /* 83 PRISIA_SCARF */
    accessory_momo_init,            /* 84 PLISIA_MOMO_R */
    accessory_momo_init,            /* 85 PLISIA_MOMO_L */
    accessory_plisia_hair_init,     /* 86 PLISIA_HAIR_R */
    accessory_plisia_hair_init,     /* 87 PLISIA_HAIR_L */
    accessory_daigoroh_jacket_init, /* 88 DAIGOROH_JACKET */
    accessory_scarf_init,           /* 89 DAIGOROH_BELT_R */
    accessory_scarf_init,           /* 90 DAIGOROH_BELT_L */
    accessory_digiboy_momo_init,    /* 91 DIGIBOY_MOMO_R */
    accessory_digiboy_momo_init,    /* 92 DIGIBOY_MOMO_L */
    accessory_lily_jacket_init,     /* 93 LILY_JACKET */
    accessory_lily_collar_init,     /* 94 LILY_ERI */
    accessory_momo_init,            /* 95 PJ_SUNE_R */
    accessory_momo_init,            /* 96 PJ_SUNE_L */
    accessory_jacket_init,          /* 97 ROGER_JACKET */
};

/* 0x40330: update function of each kind (run every frame by accessory_update). */
static AccessoryFunc s_accessory_update_funcs[ACCESSORY_KIND_NUM] = {
    accessory_momo_update,            /* 0 GORDON_MOMO_R */
    accessory_momo_update,            /* 1 GORDON_MOMO_L */
    accessory_gordon_collar_o_update, /* 2 GORDON_ERI_O */
    accessory_gordon_collar_u_update, /* 3 GORDON_ERI_U */
    accessory_collar_o_update,        /* 4 FALCON_ERI_O */
    accessory_collar_u_update,        /* 5 FALCON_ERI_U */
    accessory_falcon_front_o_update,  /* 6 FALCON_FRONT_O */
    accessory_falcon_front_u_update,  /* 7 FALCON_FRONT_U */
    accessory_pendant_update,         /* 8 FALCON_ACCESSORY */
    accessory_shoulder_pad_update,    /* 9 FALCON_KATAATE */
    accessory_james_hair_update,      /* 10 JAMES_HAIR_A */
    accessory_james_hair_update,      /* 11 JAMES_HAIR_B */
    accessory_james_hair_update,      /* 12 JAMES_HAIR_C */
    accessory_james_jacket_update,    /* 13 JAMES_JACKET */
    accessory_pendant_update,         /* 14 JAMES_ACCESSORY */
    accessory_arrow_mant_update,      /* 15 ARROW_MANT */
    accessory_shadow_mant_update,     /* 16 SHADOW_MANT */
    accessory_boss_mant_update,       /* 17 BOSS_MANT */
    accessory_boss_collar_update,     /* 18 BOSS_ERI */
    accessory_guster_jacket_update,   /* 19 GUSTER_JACKET_O */
    accessory_collar_o_update,        /* 20 GUSTER_ERI_O */
    accessory_collar_u_update,        /* 21 GUSTER_ERI_U */
    accessory_scarf_update,           /* 22 STEWART_SCARF */
    accessory_scarf_update,           /* 23 GOMA_SCARF */
    accessory_waist_update,           /* 24 GOMA_KOSHI_R */
    accessory_waist_update,           /* 25 GOMA_KOSHI_L */
    accessory_scarf_update,           /* 26 SHIO_SCARF */
    accessory_waist_update,           /* 27 SHIO_KOSI_R */
    accessory_waist_update,           /* 28 SHIO_KOSI_L */
    accessory_scarf_update,           /* 29 BLOOD_SCARF */
    accessory_collar_o_update,        /* 30 BLOOD_ERI_O */
    accessory_collar_u_update,        /* 31 BLOOD_ERI_U */
    accessory_shoulder_pad_update,    /* 32 BLOOD_KATAATE_2 */
    accessory_jody_hair_u_update,     /* 33 JODY_HAIR_A_U */
    accessory_jody_hair_b_update,     /* 34 JODY_HAIR_A_B */
    accessory_jody_hair_u_update,     /* 35 JODY_HAIR_B_U */
    accessory_jody_hair_b_update,     /* 36 JODY_HAIR_B_B */
    accessory_jody_hair_u_update,     /* 37 JODY_HAIR_C_U */
    accessory_jody_hair_b_update,     /* 38 JODY_HAIR_C_B */
    accessory_jody_hair_u_update,     /* 39 JODY_HAIR_D_U */
    accessory_jody_hair_b_update,     /* 40 JODY_HAIR_D_B */
    accessory_jody_hair_u_update,     /* 41 JODY_HAIR_E_U */
    accessory_jody_hair_b_update,     /* 42 JODY_HAIR_E_B */
    accessory_jody_hair_u_update,     /* 43 JODY_HAIR_F_U */
    accessory_jody_hair_b_update,     /* 44 JODY_HAIR_F_B */
    accessory_jody_hair_u_update,     /* 45 JODY_HAIR_G */
    accessory_jody_hair_u_update,     /* 46 JODY_HAIR_H */
    accessory_jody_hair_u_update,     /* 47 JODY_HAIR_I */
    accessory_shoulder_pad_update,    /* 48 JODY_KATAATE_R */
    accessory_shoulder_pad_update,    /* 49 JODY_KATAATE_L */
    accessory_earring_update,         /* 50 KATE_EARRING_R */
    accessory_earring_update,         /* 51 KATE_EARRING_L */
    accessory_jack_hair_update,       /* 52 JACK_HAIR_A_L */
    accessory_jack_hair_update,       /* 53 JACK_HAIR_A_R */
    accessory_jack_hair_update,       /* 54 JACK_HAIR_B_L */
    accessory_jack_hair_update,       /* 55 JACK_HAIR_B_R */
    accessory_jack_hair_update,       /* 56 JACK_HAIR_C_L */
    accessory_jack_hair_update,       /* 57 JACK_HAIR_C_R */
    accessory_jack_hair_update,       /* 58 JACK__HAIR_MID */
    accessory_ead_beard_update,       /* 59 EAD_HIGE_R */
    accessory_ead_beard_update,       /* 60 EAD_HIGE_L */
    accessory_collar_o_update,        /* 61 NEELSEN_ERI_O */
    accessory_collar_u_update,        /* 62 NEELSEN_ERI_U */
    accessory_neelsen_momo_update,    /* 63 NEELSEN_MOMO_R */
    accessory_neelsen_momo_update,    /* 64 NEELSEN_MOMO_L */
    accessory_neelsen_camera_update,  /* 65 NEELSEN_CAMERA */
    accessory_jacket_update,          /* 66 NEELSEN_JACKET */
    accessory_collar_o_update,        /* 67 GOROH_ERI_O */
    accessory_collar_u_update,        /* 68 GOROH_ERI_U */
    accessory_scarf_update,           /* 69 GOROH_BELT_R */
    accessory_scarf_update,           /* 70 GOROH_BELT_L */
    accessory_jacket_update,          /* 71 GOROH_JACKET */
    accessory_baba_jacket_update,     /* 72 BABA_JACKET */
    accessory_mrs_hair_update,        /* 73 MRS_HAIR_R */
    accessory_mrs_hair_update,        /* 74 MRS_HAIR_MID */
    accessory_mrs_hair_update,        /* 75 MRS_HAIR_L */
    accessory_don_mant_update,        /* 76 DON_MANT */
    accessory_sherlok_mant_u_update,  /* 77 SHERLOK_MANT_U */
    accessory_sherlok_mant_o_update,  /* 78 SHERLOK_MANT_O */
    accessory_spade_mant_update,      /* 79 SPADE_MANT */
    accessory_scarf_update,           /* 80 DAI_SCARF */
    accessory_scarf_update,           /* 81 SAN_SCARF */
    accessory_scarf_update,           /* 82 GEN_SCARF */
    accessory_scarf_update,           /* 83 PRISIA_SCARF */
    accessory_momo_update,            /* 84 PLISIA_MOMO_R */
    accessory_momo_update,            /* 85 PLISIA_MOMO_L */
    accessory_plisia_hair_update,     /* 86 PLISIA_HAIR_R */
    accessory_plisia_hair_update,     /* 87 PLISIA_HAIR_L */
    accessory_daigoroh_jacket_update, /* 88 DAIGOROH_JACKET */
    accessory_scarf_update,           /* 89 DAIGOROH_BELT_R */
    accessory_scarf_update,           /* 90 DAIGOROH_BELT_L */
    accessory_digiboy_momo_update,    /* 91 DIGIBOY_MOMO_R */
    accessory_digiboy_momo_update,    /* 92 DIGIBOY_MOMO_L */
    accessory_lily_jacket_update,     /* 93 LILY_JACKET */
    accessory_lily_collar_update,     /* 94 LILY_ERI */
    accessory_momo_update,            /* 95 PJ_SUNE_R */
    accessory_momo_update,            /* 96 PJ_SUNE_L */
    accessory_jacket_update,          /* 97 ROGER_JACKET */
};

/* 0x404B8: number of kinds (the loops read it from memory). */
static u32 s_accessory_kind_num = ACCESSORY_KIND_NUM;

/* 0x404BC: for the third model set (SelCar.gma_index 2) only these models get accessories. */
static const char* s_accessory_alt_names[ACCESSORY_ALT_KIND_NUM] = {
    "GUSTER_JACKET_O_vtx", "GOMA_SCARF_vtx",   "SHIO_SCARF_vtx",     "SHADOW_MANT_vtx",    "DAI_SCARF_vtx",
    "SAN_SCARF_vtx",       "GEN_SCARF_vtx",    "SPADE_MANT_vtx",     "BOSS_MANT_vtx",      "GOROH_BELT_R_vtx",
    "GOROH_BELT_L_vtx",    "BLOOD_SCARF_vtx",  "SHERLOK_MANT_U_vtx", "SHERLOK_MANT_O_vtx", "DAIGOROH_BELT_R_vtx",
    "DAIGOROH_BELT_L_vtx", "PRISIA_SCARF_vtx", "STEWART_SCARF_vtx",  "ARROW_MANT_vtx",
};

/* 0x40508: number of entries of s_accessory_alt_names. */
static u32 s_accessory_alt_num = ACCESSORY_ALT_KIND_NUM;

/* ------------------------------------------------------------------------------------------------
 * .bss
 * --------------------------------------------------------------------------------------------- */

/* 0x86ED0: the accessory slots. */
static Accessory s_accessory_pool[ACCESSORY_MAX];
/* 0x88B40: the wind of the current frame (accessory_get_wind; cleared by accessory_create). */
static Vec s_accessory_wind;
/* 0x88B4C: 1 while accessory_update lets an accessory settle after its bone jumped (see accessory.h). */
s32 g_accessory_settling;
/* 0x88B50: positions of the simulated nodes of one accessory, stored by its update function for a
 * second accessory of the same pilot (an under collar follows its outer collar, ...). */
static Vec s_accessory_shared_pos[ACCESSORY_SHARED_POS_MAX];
/* 0x89750 (0x10 bytes): the centroid of the nodes of the last JODY_HAIR_*_U update; the JODY_HAIR_*_B
 * hang from it. */
static Vec s_accessory_hair_center;

/* ------------------------------------------------------------------------------------------------
 * Helpers shared by the update functions (inlined in the original)
 * --------------------------------------------------------------------------------------------- */

/* The bone an accessory is attached to. */
static inline MotBone* accessory_bone(Accessory* acc) {
    return &acc->car->anim.motion->bones[s_accessory_bones[acc->kind]];
}

/* Matrix A translated along its own Z axis (an inlined mathutil helper). */
static inline void accessory_mtxA_translate_z(f32 z) {
    MtxPtr m = mathutil_scratch()->mtxa;
    m[0][3] = ppc_fmadds(m[0][2], z, m[0][3]);
    m[1][3] = ppc_fmadds(m[1][2], z, m[1][3]);
    m[2][3] = ppc_fmadds(m[2][2], z, m[2][3]);
}

/* Matrix A translated along its own X axis (an inlined mathutil helper). */
static inline void accessory_mtxA_translate_x(f32 x) {
    MtxPtr m = mathutil_scratch()->mtxa;
    m[0][3] = ppc_fmadds(m[0][0], x, m[0][3]);
    m[1][3] = ppc_fmadds(m[1][0], x, m[1][3]);
    m[2][3] = ppc_fmadds(m[2][0], x, m[2][3]);
}

/* Init: the nodes of simulated vertices (vertex flag bit 0) become free with weight -1, the others
 * pinned with weight 0. */
static void accessory_init_weights(Accessory* acc) {
    AccessoryNode* node = acc->nodes;
    u32 i;

    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & 1) {
            node->weight = -1.0f;
            node->flags = 0;
        } else {
            node->weight = 0.0f;
            node->flags = ACCESSORY_NODE_PINNED;
        }
    }
}

/* Init: moves the free nodes in front of the pinned ones. */
static void accessory_sort_pinned_last(Accessory* acc) {
    AccessoryNode* a = acc->nodes;
    AccessoryNode* b;
    u32 i;
    u32 j;

    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if ((a->flags & ACCESSORY_NODE_PINNED) && !(b->flags & ACCESSORY_NODE_PINNED)) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
}

/* Init: sorts the nodes of each group (same flags) by Z. */
static void accessory_sort_z(Accessory* acc) {
    AccessoryNode* a = acc->nodes;
    AccessoryNode* b;
    u32 i;
    u32 j;

    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags == b->flags && a->pos.z > b->pos.z) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
}

/* Init: within each group, nodes in front (Z > 0) are sorted by falling Y, nodes behind (Z < 0) by
 * rising Y. */
static void accessory_sort_y(Accessory* acc) {
    AccessoryNode* a = acc->nodes;
    AccessoryNode* b;
    u32 i;
    u32 j;

    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags == b->flags) {
                if (a->pos.y < b->pos.y && a->pos.z > 0.0f && b->pos.z > 0.0f) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                } else if (a->pos.y > b->pos.y && a->pos.z < 0.0f && b->pos.z < 0.0f) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        }
    }
}

/* Init: spreads the weights along the links from the pinned nodes (weight >= 0) into the free ones
 * (weight -1): a free node next to a node of weight w >= 0 gets -2 (w ~ 0) or -2w; then the new
 * weights are made positive. Repeats until nothing changes (at most 10001 times). */
static void accessory_spread_weights(Accessory* acc) {
    AccessoryLink* link;
    AccessoryNode* a;
    AccessoryNode* b;
    f32 w;
    u32 i;
    u16 iter = 10000;
    u8 changed;

    do {
        changed = 0;
        link = acc->links;
        for (i = 0; i < acc->link_num; i++, link++) {
            a = link->a;
            b = link->b;
            if (a->weight >= 0.0f && b->weight < 0.0f) {
                if (a->weight < 1.1920929e-07f) {
                    w = -2.0f;
                } else {
                    w = 2.0f * -a->weight;
                }
                if (a->weight > -1.0000001f || w > b->weight) {
                    b->weight = w;
                }
            } else if (b->weight >= 0.0f && a->weight < 0.0f) {
                if (b->weight < 1.1920929e-07f) {
                    w = -2.0f;
                } else {
                    w = 2.0f * -b->weight;
                }
                if (b->weight > -1.0000001f || w > a->weight) {
                    a->weight = w;
                }
            }
        }
        link = acc->links;
        for (i = 0; i < acc->link_num; i++, link++) {
            a = link->a;
            b = link->b;
            if (a->weight < -1.0000001f) {
                a->weight = -a->weight;
                changed = 1;
            } else if (b->weight < -1.0000001f) {
                b->weight = -b->weight;
                changed = 1;
            }
        }
    } while (changed != 0 && iter-- != 0);
}

/* Init: sorts all nodes by Y. */
static void accessory_sort_y_all(Accessory* acc) {
    AccessoryNode* a = acc->nodes;
    AccessoryNode* b;
    u32 i;
    u32 j;

    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->pos.y > b->pos.y) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
}

/* Init: in each row of 4 nodes, moves the node with the smallest Z to the front (the original
 * compares the first node of the row with each other node, (3 - i) times for node i). */
static void accessory_sort_rows4(Accessory* acc) {
    AccessoryNode* row = acc->nodes;
    AccessoryNode* b;
    u32 r;
    u32 i;
    u32 j;

    for (r = 0; r < acc->node_num; r += 4, row += 4) {
        b = row;
        for (i = 0; i < 4; i++, b++) {
            for (j = i + 1; j < 4; j++) {
                if (row->pos.z > b->pos.z) {
                    accessory_swap(row, b, sizeof(AccessoryNode));
                }
            }
        }
    }
}

/* Init: links each node to the next one of the same group; returns the number of links made. */
static u32 accessory_link_neighbours(Accessory* acc) {
    AccessoryNode* node = acc->nodes;
    u32 k = 0;
    u32 i;

    for (i = 0; i < acc->node_num - 1; i++, node++) {
        if (node[0].flags == node[1].flags) {
            acc->links[k].a = node;
            acc->links[k].b = node + 1;
            acc->links[k].len2 = accessory_node_dist2(node, node + 1);
            k++;
        }
    }
    return k;
}

/* Update: the reset requested by ACCESSORY_FLAG_RESET puts every node at its rest position. */
static void accessory_reset_if_requested(Accessory* acc) {
    AccessoryNode* node;
    u32 i;

    if (acc->flags & ACCESSORY_FLAG_RESET) {
        acc->flags &= ~ACCESSORY_FLAG_RESET;
        mathutil_mtxA_from_mtx(accessory_bone(acc)->mtx);
        mathutil_mtxA_push();
        node = acc->nodes;
        for (i = 0; i < acc->node_num; i++, node++) {
            mathutil_mtxA_peek();
            mathutil_mtxA_tf_point(&node->rest, &node->pos);
        }
        mathutil_mtx_stack_drop();
    }
}

/* Update: the pinned nodes follow the bone. */
static void accessory_place_pinned(Accessory* acc) {
    AccessoryNode* node = acc->nodes;
    MotBone* bone = accessory_bone(acc);
    u32 i;

    for (i = 0; i < acc->node_num; i++, node++) {
        mathutil_mtxA_from_mtx(bone->mtx);
        mathutil_mtxA_push();
        if (node->flags & ACCESSORY_NODE_PINNED) {
            mathutil_mtxA_peek();
            mathutil_mtxA_tf_point(&node->rest, &node->pos);
        }
        mathutil_mtx_stack_drop();
    }
}

/* Update: keeps every node within `max` of its rest position (the node's step is cancelled when it
 * is moved back). */
static void accessory_limit_to_rest(Accessory* acc, f32 max) {
    AccessoryNode* node = acc->nodes;
    MotBone* bone = accessory_bone(acc);
    f32 max2 = max * max;
    Vec rest;
    Vec d;
    f32 d2;
    f32 s;
    u32 i;

    for (i = 0; i < acc->node_num; i++, node++) {
        mathutil_mtxA_from_mtx(bone->mtx);
        mathutil_mtxA_tf_point(&node->rest, &rest);
        d.x = node->pos.x - rest.x;
        d.y = node->pos.y - rest.y;
        d.z = node->pos.z - rest.z;
        d2 = ppc_len2(d.x, d.y, d.z);
        if (d2 > max2) {
            s = mathutil_sqrt(max2 / d2);
            node->pos.x = rest.x + d.x * s;
            node->pos.y = rest.y + d.y * s;
            node->pos.z = rest.z + d.z * s;
            node->prev = node->pos;
        }
    }
}

/* Update: velocity = this frame's movement. */
static void accessory_update_velocities(Accessory* acc) {
    AccessoryNode* node = acc->nodes;
    u32 i;

    for (i = 0; i < acc->node_num; i++, node++) {
        node->vel.x = node->pos.x - node->prev.x;
        node->vel.y = node->pos.y - node->prev.y;
        node->vel.z = node->pos.z - node->prev.z;
    }
}

/* Update: stores the positions of the free nodes in s_accessory_shared_pos. */
static void accessory_store_shared(Accessory* acc) {
    AccessoryNode* node = acc->nodes;
    Vec* dst = s_accessory_shared_pos;
    u32 i;

    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            *dst = node->pos;
            dst++;
        }
    }
}

/* Update: stores the positions of all nodes in s_accessory_shared_pos. */
static void accessory_store_shared_all(Accessory* acc) {
    AccessoryNode* node = acc->nodes;
    Vec* dst = s_accessory_shared_pos;
    u32 i;

    for (i = 0; i < acc->node_num; i++, node++, dst++) {
        *dst = node->pos;
    }
}

/* Update: the free nodes take the positions stored by another accessory (s_accessory_shared_pos),
 * the pinned ones follow the bone. */
static void accessory_load_shared(Accessory* acc) {
    AccessoryNode* node = acc->nodes;
    MotBone* bone = accessory_bone(acc);
    Vec* src = s_accessory_shared_pos;
    u32 i;

    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & ACCESSORY_NODE_PINNED) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &node->pos);
        } else {
            node->pos = *src;
            src++;
        }
    }
}

/* Update: the link that ties free node `node` to a pinned node; returns that pinned node, or NULL.
 * Faithful to the original loop: a link with a NULL end leaves its first end as the result. */
static AccessoryNode* accessory_find_anchor(Accessory* acc, AccessoryNode* node) {
    AccessoryLink* link = acc->links;
    AccessoryNode* anchor = NULL; /* port: the original leaves it unset when there are no links */
    AccessoryNode* other;
    u32 n;

    for (n = acc->link_num; n != 0; n--, link++) {
        anchor = link->a;
        other = link->b;
        if (anchor == NULL || other == NULL) {
            continue;
        }
        if (anchor == node && (other->flags & ACCESSORY_NODE_PINNED)) {
            anchor = other;
            break;
        }
        if (other == node && (anchor->flags & ACCESSORY_NODE_PINNED)) {
            break;
        }
        anchor = NULL;
    }
    return anchor;
}

/* Update: pushes the free nodes out of a sphere (centre `center`): a node inside is moved sideways
 * around the sphere, perpendicular to the line to the pinned node it hangs from, by
 * (radius + 0.01 - distance) * 0.3, and checked again until it is outside. */
static void accessory_push_out_head(Accessory* acc, const Vec* center, f32 radius) {
    f32 radius2 = radius * radius;
    AccessoryNode* node;
    AccessoryNode* anchor;
    Vec e1;
    Vec e2;
    Vec v;
    f32 d2;
    f32 push;
    u32 i;

    for (i = 0; i < acc->node_num; i++) {
        node = &acc->nodes[i];
        if (node->flags & ACCESSORY_NODE_PINNED) {
            continue;
        }
        e1.x = node->pos.x - center->x;
        e1.y = node->pos.y - center->y;
        e1.z = node->pos.z - center->z;
        d2 = ppc_len2(e1.x, e1.y, e1.z);
        if (d2 >= radius2) {
            continue;
        }
        anchor = accessory_find_anchor(acc, node);
        if (anchor == NULL) {
            continue;
        }
        e1.x = anchor->pos.x - node->pos.x;
        e2.x = center->x - node->pos.x;
        e1.y = anchor->pos.y - node->pos.y;
        e2.y = center->y - node->pos.y;
        e1.z = anchor->pos.z - node->pos.z;
        e2.z = center->z - node->pos.z;
        mathutil_vec_normalize_len(&e1);
        mathutil_vec_normalize_len(&e2);
        /* v = the point beside the node, half-way to the anchor, off the plane of node, anchor and centre */
        v.x = ppc_fnmsubs(e1.z, e2.y, e1.y * e2.z);
        v.y = ppc_fnmsubs(e1.x, e2.z, e1.z * e2.x);
        v.z = ppc_fnmsubs(e1.y, e2.x, e1.x * e2.y);
        v.x = v.x + node->pos.x;
        v.y = v.y + node->pos.y;
        v.z = v.z + node->pos.z;
        v.x = (v.x + anchor->pos.x) * 0.5f - node->pos.x;
        v.y = (v.y + anchor->pos.y) * 0.5f - node->pos.y;
        v.z = (v.z + anchor->pos.z) * 0.5f - node->pos.z;
        mathutil_vec_normalize_len(&v);
        e2.x = ppc_fnmsubs(e1.z, v.y, e1.y * v.z);
        e2.y = ppc_fnmsubs(e1.x, v.z, e1.z * v.x);
        e2.z = ppc_fnmsubs(e1.y, v.x, e1.x * v.y);
        mathutil_vec_normalize_len(&e2);
        push = (f32)((radius + 0.01) - mathutil_sqrt(d2));
        push = (f32)(push * 0.3);
        node->pos.x = node->pos.x + e2.x * push;
        node->pos.y = node->pos.y + e2.y * push;
        node->pos.z = node->pos.z + e2.z * push;
        node->prev = node->pos;
        i--; /* check the same node again */
    }
}

/* ------------------------------------------------------------------------------------------------
 * Pool, creation, update and drawing
 * --------------------------------------------------------------------------------------------- */

/* Clears every slot of s_accessory_pool to zero (no slot belongs to a car after it); frees no block. Caller:
 * main_prolog. */
/* @orig main_rel 0x00107900 */
void accessory_init(void) { mem_set_fast(s_accessory_pool, 0, sizeof(s_accessory_pool)); }

/* Creates the accessories of `car` for its current model set car->gmas[car->gma_index] (only sets 0..2): each model
 * of the set that passes the tests below gets a slot of s_accessory_pool (when one is free) and its kind's init;
 * at the end s_accessory_wind is set to zero. Nothing is done for a NULL car, another set, a NULL set or a pilot
 * (car->model) without an entry in the kind tables. Callers: accessory_update (the model set changed), rob_setup. */
/* @orig main_rel 0x00107930 */
void accessory_create(SelCar* car) {
    Gma* gma;
    GmaModelEntry* entry;
    GmaModelEntry* entry_n;
    GmaModel* model;
    GmaModel* model_n;
    Accessory* acc;
    char name_n[256];
    s32 not_found;
    s32 allowed;
    u32 m;
    u32 j;
    u32 k;

    if (car == NULL) {
        return;
    }
    if (car->gma_index != 0 && (u32)(car->gma_index - 1) > 1) {
        return;
    }
    gma = car->gmas[car->gma_index];
    if (gma == NULL) {
        return;
    }
    /* Does the pilot have any entry in the kind tables (s_accessory_models)? */
    not_found = 1;
    for (k = 0; k < s_accessory_kind_num; k++) {
        if (car->model == s_accessory_models[k]) {
            not_found = 0;
            break;
        }
    }
    if (not_found != 0) {
        return;
    }

    /* The models of the set; a name without "_vtx" is skipped. */
    entry = gma->models;
    for (m = 0; m < gma->model_count; m++, entry++) {
        if (entry == NULL || strstr(entry->name, "_vtx") == NULL) {
            continue;
        }
        /* the three scarves of Dai San Gen are left out with four players on the set-up screen */
        if (strcmp(entry->name, "DAI_SCARF_vtx") == 0 && g_game_mode == MD_SEL && g_race_setup.player_count == 4) {
            continue;
        }
        if (strcmp(entry->name, "SAN_SCARF_vtx") == 0 && g_game_mode == MD_SEL && g_race_setup.player_count == 4) {
            continue;
        }
        if (strcmp(entry->name, "GEN_SCARF_vtx") == 0 && g_game_mode == MD_SEL && g_race_setup.player_count == 4) {
            continue;
        }
        /* The third set (gma_index 2) keeps only the names in s_accessory_alt_names. */
        if (car->gma_index == 2) {
            allowed = 0;
            for (j = 0; j < s_accessory_alt_num; j++) {
                if (strcmp(entry->name, s_accessory_alt_names[j]) == 0) {
                    allowed = 1;
                }
            }
        } else {
            allowed = 1;
        }
        if (allowed == 0) {
            continue;
        }

        /* The kind k: the first table entry with this pilot and this model name; a name not in the tables, or an
         * entry without a model, is skipped. */
        not_found = 1;
        for (k = 0; k < s_accessory_kind_num; k++) {
            if (car->model == s_accessory_models[k] && strcmp(entry->name, s_accessory_names[k]) == 0) {
                not_found = 0;
                break;
            }
        }
        if (not_found != 0) {
            continue;
        }
        model = entry->model;
        if (model == NULL) {
            continue;
        }

        /* model_n: the first model of the same set named "N_<name>", NULL when there is none. */
        model_n = NULL;
        sprintf(name_n, "N_%s", s_accessory_names[k]);
        entry_n = gma->models;
        for (j = 0; j < gma->model_count; j++, entry_n++) {
            if (car->model == s_accessory_models[k] && strcmp(entry_n->name, name_n) == 0) {
                model_n = entry_n->model;
                break;
            }
        }

        /* A free slot gets the accessory (flags ACCESSORY_FLAG_RESET, the set's index kept), then the init function
         * of its kind runs. */
        acc = accessory_alloc();
        if (acc != NULL) {
            acc->kind = k;
            acc->car = car;
            acc->model = model;
            acc->flags = ACCESSORY_FLAG_RESET;
            acc->model_n = model_n;
            acc->gma_index = car->gma_index;
        } else {
            /* port: the original calls through acc->kind of a NULL slot (the pool never runs out) */
            continue;
        }
        s_accessory_init_funcs[acc->kind](acc);
    }

    s_accessory_wind.x = 0.0f;
    s_accessory_wind.y = 0.0f;
    s_accessory_wind.z = 0.0f;
}

/* Frees the accessories of `car` (accessory_free_car); nothing for a NULL car. Callers: accessory_update (the model
 * set changed), rob_free. */
/* @orig main_rel 0x00107C4C */
void accessory_free_car_checked(SelCar* car) {
    if (car != NULL) {
        accessory_free_car(car);
    }
}

/* Runs the accessories of one pilot model (SelCar). For each pass 0 .. ACCESSORY_PASS_NUM - 1 the first slot of
 * this car whose kind runs in that pass (s_accessory_pass) runs the update function of its kind and keeps the bone
 * matrix for the next call. When car->gma_index differs from gma_index_prev, the car's accessories are freed and
 * accessory_create runs for the new gma_index (it makes none outside 0..2); nothing is updated. Caller: rob_update. */
/* @orig main_rel 0x00107C74 */
void accessory_update(SelCar* car) {
    Accessory* acc;
    MotBone* bone;
    SelCarMotion* motion;
    Vec origin_prev;
    Vec origin;
    u32 pass;
    u32 i;
    u32 k;

    if (car == NULL) {
        return;
    }
    if (car->gma_index != car->gma_index_prev) {
        car->gma_index_prev = car->gma_index;
        accessory_free_car_checked(car);
        accessory_create(car);
        return;
    }

    for (pass = 0; pass < ACCESSORY_PASS_NUM; pass++) {
        acc = s_accessory_pool;
        for (i = 0; i < ACCESSORY_MAX; i++, acc++) {
            if (acc->car == NULL || acc->car != car || pass != s_accessory_pass[acc->kind]) {
                continue;
            }
            bone = &acc->car->anim.motion->bones[s_accessory_bones[acc->kind]];
            g_accessory_settling = 0;
            motion = car->anim.motion;
            if (fabsf(motion->frame - motion->frame_prev) <= 1.1920928955078125e-07 /* FLT_EPSILON */) {
                /* the motion stands still: if the bone moved far since the last update (a new pose was
                 * set), put the nodes on the bone and let them settle for 60 steps */
                origin.x = 0.0f;
                origin.y = 0.0f;
                origin.z = 0.0f;
                origin_prev = origin;
                mathutil_mtxA_from_mtx(bone->mtx);
                mathutil_mtxA_tf_point(&origin, &origin);
                mathutil_mtxA_from_mtx(acc->bone_mtx);
                mathutil_mtxA_tf_point(&origin_prev, &origin_prev);
                origin.x = origin.x - origin_prev.x;
                origin.y = origin.y - origin_prev.y;
                origin.z = origin.z - origin_prev.z;
                g_accessory_settling = 1;
                if (ppc_len2(origin.x, origin.y, origin.z) > 0.01f) {
                    accessory_place_nodes(acc);
                    for (k = 0; k < ACCESSORY_SETTLE_STEPS; k++) {
                        s_accessory_update_funcs[acc->kind](acc);
                    }
                }
                g_accessory_settling = 0;
            }
            /* The normal update, then the bone matrix kept for the bone-jump test of the next call. */
            s_accessory_update_funcs[acc->kind](acc);
            mathutil_mtx_copy(bone->mtx, acc->bone_mtx);
            break;
        }
    }
}

/* Puts each node of `acc` at its rest position as the accessory's bone carries it now: pos = the bone's matrix applied
 * to rest (rest is in the bone's space); prev and vel are not changed. Caller: accessory_update, when the bone jumped
 * while the motion stood still, before the settling updates. */
/* @orig main_rel 0x00107E90 */
static void accessory_place_nodes(Accessory* acc) {
    AccessoryNode* node = acc->nodes;
    MotBone* bone = &acc->car->anim.motion->bones[s_accessory_bones[acc->kind]];
    u32 i;

    for (i = 0; i < acc->node_num; i++, node++) {
        mathutil_mtxA_from_mtx(bone->mtx);
        mathutil_mtxA_tf_point(&node->rest, &node->pos);
    }
}

/* Draws the accessories of `car` with no visibility test (accessory_draw_mode, cull 0). Caller: rob_draw_ex, when
 * its `clip` argument is 0. */
/* @orig main_rel 0x00107F2C */
void accessory_draw(SelCar* car) { accessory_draw_mode(car, 0); }

/* Draws the accessories of `car` whose model passes the view-frustum sphere test (accessory_draw_mode, cull 1).
 * Caller: rob_draw_ex, when its `clip` argument is not 0. */
/* @orig main_rel 0x00107F50 */
void accessory_draw_visible(SelCar* car) { accessory_draw_mode(car, 1); }

/* Draws the accessories of `car`: each slot of s_accessory_pool whose car is `car`, with the placement of the car's
 * model and the accessory's bone. With `cull` not 0 a slot whose model's bounding sphere fails the view-frustum test
 * is left out. Callers: accessory_draw (cull 0), accessory_draw_visible (cull 1). */
/* @orig main_rel 0x00107F74 */
static void accessory_draw_mode(SelCar* car, s32 cull) {
    Accessory* acc;
    MotBone* bone;
    s32 visible;
    u32 i;

    if (car == NULL) {
        return;
    }
    acc = s_accessory_pool;
    for (i = 0; i < ACCESSORY_MAX; i++, acc++) {
        if (acc == NULL || acc->car != car) {
            continue;
        }
        bone = &car->anim.motion->bones[s_accessory_bones[acc->kind]];
        /* Matrix A: matrix B as the caller left it, moved to car->pos, rotated by rot_z, rot_y and rot_x, scaled by
         * car->scale, then times the bone's matrix; the sphere (model->center, model->radius) is tested with it. */
        mathutil_mtxA_from_mtxB();
        mathutil_mtxA_translate(&car->pos);
        mathutil_mtxA_rotate_z(car->rot_z);
        mathutil_mtxA_rotate_y(car->rot_y);
        mathutil_mtxA_rotate_x(car->rot_x);
        mathutil_mtxA_scale_s(car->scale);
        mathutil_mtxA_mult_right(bone->mtx);
        if (view_frustum_test_sphere(&acc->model->center, acc->model->radius) != 0) {
            visible = 1;
        } else {
            visible = 0;
        }
        if (cull != 0 && visible == 0) {
            continue;
        }
        if (acc->model == NULL) {
            continue;
        }
        /* Outside MD_TEST a cape (a name with "_MANT") gets its own light, s_accessory_light_spade for SPADE_MANT and
         * s_accessory_light_mant for the others; g_light_menu_desc is loaded after it is drawn. */
        if (g_game_mode != MD_TEST) {
            if (strstr(s_accessory_names[acc->kind], "SPADE_MANT") != NULL) {
                light_load_single(&s_accessory_light_spade);
            } else if (strstr(s_accessory_names[acc->kind], "_MANT") != NULL) {
                light_load_single(&s_accessory_light_mant);
            }
        }
        gxutil_load_mtxa();
        objput_draw_model(acc->model);
        if (g_game_mode != MD_TEST && strstr(s_accessory_names[acc->kind], "_MANT") != NULL) {
            light_load_single(&g_light_menu_desc);
        }
    }
}

/* The normal at a node: the cross product of the normalised directions to the neighbours `na` and `nb`
 * (written out in each of the four cases of accessory_calc_normals in the original). */
static inline void accessory_node_normal(const AccessoryNode* node, const AccessoryNode* na, const AccessoryNode* nb,
                                         Vec* n) {
    Vec e1;
    Vec e2;

    e1.x = na->pos.x - node->pos.x;
    e1.y = na->pos.y - node->pos.y;
    e1.z = na->pos.z - node->pos.z;
    e2.x = nb->pos.x - node->pos.x;
    e2.y = nb->pos.y - node->pos.y;
    e2.z = nb->pos.z - node->pos.z;
    mathutil_vec_normalize_len(&e1);
    mathutil_vec_normalize_len(&e2);
    n->x = ppc_fnmsubs(e1.z, e2.y, e1.y * e2.z);
    n->y = ppc_fnmsubs(e1.x, e2.z, e1.z * e2.x);
    n->z = ppc_fnmsubs(e1.y, e2.x, e1.x * e2.y);
}

/* port: the right-hand neighbour of the last node of the last row in accessory_calc_normals. The original takes
 * node[1] (main_rel 0x10826C psq_l f3, 0x54(r28); 0x108270 lfs f1, 0x5c(r28)), for the last node nodes[node_num].
 * accessory_build_nodes sizes the block by the model's vertices (main_rel 0x108650: vtx_count * 0x44), so that entry
 * is a cleared spare node (the origin) when the model has more vertices than nodes, but lies past the block when
 * every vertex is its own node: ARROW_MANT of the "_1000" set (66 = 66: the podium of the winner ceremony) and
 * SPADE_MANT of every set (144 = 144, 72 = 72). For ARROW_MANT its x and y are then the cell's uncleared tail and its
 * z the first word of the next heap cell's header (dol/osalloc.h): on the console the `prev` link, a console address
 * (as a float of the order of 1e-38, at most about 5e-38, which the subtraction from the node's position absorbs); in
 * the port the low half of a 64-bit host pointer, which changes from run to run (address space layout randomization):
 * the corner's normal was zero or turned away (ambient light only) in about one run of three (P-920). (For SPADE_MANT
 * the read lands on the next cell header's size and padding, not on a pointer.) Here the origin, as from a spare
 * node; the console's other 8 bytes (x, y: whatever its heap held there before) are not reproducible. */
static inline const AccessoryNode* accessory_next_node(const AccessoryNode* node, u32 i, u32 block_nodes) {
    static const AccessoryNode s_past_the_block = {0}; /* the origin (pos 0, 0, 0) */

    if (i + 1 >= block_nodes) {
        return &s_past_the_block;
    }
    return &node[1];
}

/* Recomputes the normals of a grid of nodes (`cols` nodes per row) from the neighbouring nodes; each
 * frame only every other node (even nodes on even frames, odd nodes on odd frames). */
/* @orig main_rel 0x00108128 */
static void accessory_calc_normals(Accessory* acc, u32 cols) {
    GmaSkinVtx* vtx;
    GmaSkinHeader* hdr;
    AccessoryNode* node;
    Vec n;
    u32 even_frame;
    u32 i;
    u32 j;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    vtx = avdisp_get_skin_vtxs(acc->model);
    hdr = avdisp_get_skin_header(acc->model); /* port: the size of the node block (accessory_next_node) */
    node = acc->nodes;
    even_frame = (g_frame_counter & 1) ^ 1;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (even_frame != 0 && (i & 1) != 0) {
            continue;
        }
        if (even_frame == 0 && (i & 1) == 0) {
            continue;
        }
        if (i > acc->node_num - 1 - cols) {
            /* last row */
            if (i + 1 == cols) {
                accessory_node_normal(node, &node[-1], &node[-(s32)cols], &n);
            } else {
                accessory_node_normal(node, &node[-(s32)cols], accessory_next_node(node, i, hdr->vtx_count), &n);
            }
        } else if (i + 1 == cols) {
            accessory_node_normal(node, &node[cols], &node[-1], &n);
        } else {
            accessory_node_normal(node, &node[1], &node[cols], &n);
        }
        for (j = 0; j < node->vtx_num; j++) {
            vtx[node->vtx[j]].nrm = n;
        }
    }
}

/* Builds the nodes of an accessory from its model: one node per distinct vertex position (closer than
 * 1e-7 squared), and copies the normals of the "N_" model onto the vertices at the same positions.
 * Also keeps the original vertex positions (rest_vtx). */
/* @orig main_rel 0x0010846C */
static void accessory_build_nodes(Accessory* acc) {
    GmaModel* model = acc->model;
    GmaSkinHeader* hdr;
    GmaSkinHeader* hdr_n;
    GmaSkinVtx* vtx;
    GmaSkinVtx* vtx_n;
    GmaSkinVtx* v;
    AccessoryNode* nodes;
    AccessoryNode* node;
    f32 dx;
    f32 dy;
    f32 dz;
    s32 found;
    u32 i;
    u32 j;

    if (model == NULL) {
        return;
    }
    /* Normals first (with a model_n): a vertex of the model whose squared distance to a vertex of the "N_" model with
     * (flags & 1) set is below 1e-7 takes that vertex's normal (the last such "N_" vertex when there are several). */
    if (acc->model_n != NULL) {
        vtx = avdisp_get_skin_vtxs(acc->model);
        hdr = avdisp_get_skin_header(acc->model);
        vtx_n = avdisp_get_skin_vtxs(acc->model_n);
        hdr_n = avdisp_get_skin_header(acc->model_n);
        for (i = 0; i < hdr_n->vtx_count; i++, vtx_n++) {
            if (!(vtx_n->flags & 1)) {
                continue;
            }
            v = vtx;
            for (j = 0; j < hdr->vtx_count; j++, v++) {
                dx = vtx_n->pos.x - v->pos.x;
                dy = vtx_n->pos.y - v->pos.y;
                dz = vtx_n->pos.z - v->pos.z;
                if (ppc_len2(dx, dy, dz) < 1e-7) {
                    v->nrm = vtx_n->nrm;
                }
            }
        }
    }

    /* The blocks of an earlier build (nodes, links, rest_vtx; not extra) are freed. */
    acc->node_num = 0;
    acc->link_num = 0;
    if (acc->nodes != NULL) {
        alloc_free(g_main_heap, acc->nodes, "accessory.c", 988);
        acc->nodes = NULL;
    }
    if (acc->links != NULL) {
        alloc_free(g_main_heap, acc->links, "accessory.c", 989);
        acc->links = NULL;
    }
    if (acc->rest_vtx != NULL) {
        alloc_free(g_main_heap, acc->rest_vtx, "accessory.c", 991);
        acc->rest_vtx = NULL;
    }

    /* New cleared blocks for one node per vertex and one rest position per vertex; rest_vtx keeps the vertex
     * positions as the model has them now. */
    hdr = avdisp_get_skin_header(model);
    vtx = avdisp_get_skin_vtxs(model);
    acc->nodes = alloc_calloc(g_main_heap, hdr->vtx_count * sizeof(AccessoryNode), "accessory.c", 998);
    acc->rest_vtx = alloc_calloc(g_main_heap, hdr->vtx_count * sizeof(Vec), "accessory.c", 999);
    for (i = 0; i < hdr->vtx_count; i++, vtx++) {
        acc->rest_vtx[i] = vtx->pos;
    }

    /* A vertex whose squared distance to an existing node's position is below 1e-7 joins the first such node;
     * otherwise a new node starts there at rest (pos = prev = rest, vel 0) with the vertex's flags and group 0. */
    vtx = avdisp_get_skin_vtxs(model);
    acc->node_num = 0;
    for (i = 0; i < hdr->vtx_count; i++, vtx++) {
        nodes = acc->nodes;
        found = -1;
        node = nodes;
        for (j = 0; j < acc->node_num; j++, node++) {
            dx = node->pos.x - vtx->pos.x;
            dy = node->pos.y - vtx->pos.y;
            dz = node->pos.z - vtx->pos.z;
            if (ppc_len2(dx, dy, dz) < 1e-7) {
                found = j;
                break;
            }
        }
        if (found != -1) {
            node = &nodes[found];
            node->vtx[node->vtx_num] = i;
            acc->nodes[found].vtx_num++;
        } else {
            node = &nodes[acc->node_num];
            node->rest = vtx->pos;
            node->prev = node->rest;
            node->pos = node->prev;
            node->vel.x = 0.0f;
            node->vel.y = 0.0f;
            node->vel.z = 0.0f;
            node->flags = vtx->flags;
            mem_set_fast(node->vtx, 0xFF, 4 * sizeof(u16));
            node->vtx_num = 1;
            node->vtx[0] = i;
            node->group = 0;
            acc->node_num++;
        }
    }
}

/* Returns the first free slot of s_accessory_pool (car NULL), or NULL when all ACCESSORY_MAX slots are taken. The
 * slot is not cleared here. Caller: accessory_create. */
/* @orig main_rel 0x00108870 */
static Accessory* accessory_alloc(void) {
    Accessory* acc = s_accessory_pool;
    u32 i;

    for (i = 0; i < ACCESSORY_MAX; i++, acc++) {
        if (acc->car == NULL) {
            return &s_accessory_pool[i];
        }
    }
    return NULL;
}

/* Frees every slot of s_accessory_pool whose car is `car` (accessory_free). Caller: accessory_free_car_checked. */
/* @orig main_rel 0x001088B8 */
static void accessory_free_car(SelCar* car) {
    Accessory* acc = s_accessory_pool;
    u32 i;

    for (i = 0; i < ACCESSORY_MAX; i++, acc++) {
        if (acc->car == car) {
            accessory_free(acc);
        }
    }
}

/* Puts the model's vertex positions back and frees the slot. */
/* @orig main_rel 0x00108920 */
static void accessory_free(Accessory* acc) {
    GmaModel* model;
    GmaSkinHeader* hdr;
    GmaSkinVtx* vtx;
    u32 i;

    if (acc != NULL && (model = acc->model) != NULL) {
        hdr = avdisp_get_skin_header(model);
        vtx = avdisp_get_skin_vtxs(model);
        for (i = 0; i < hdr->vtx_count; i++, vtx++) {
            vtx->pos = acc->rest_vtx[i];
        }
    }
    if (acc->rest_vtx != NULL) {
        alloc_free(g_main_heap, acc->rest_vtx, "accessory.c", 1154);
        acc->rest_vtx = NULL;
    }
    if (acc->nodes != NULL) {
        alloc_free(g_main_heap, acc->nodes, "accessory.c", 1157);
        acc->nodes = NULL;
    }
    if (acc->links != NULL) {
        alloc_free(g_main_heap, acc->links, "accessory.c", 1158);
        acc->links = NULL;
    }
    if (acc->extra != NULL) {
        alloc_free(g_main_heap, acc->extra, "accessory.c", 1159);
        acc->extra = NULL;
    }
    mem_set_fast(acc, 0, sizeof(Accessory));
}

/* Pushes the free nodes out of a sphere (centre (x, y, z) in the space of bone `bone`); the body of
 * accessory_push_out_sphere, which the original also has inline in accessory_jody_hair_push_out. */
static inline void accessory_push_out_sphere_body(Accessory* acc, s32 bone, f32 radius, f32 x, f32 y, f32 z) {
    AccessoryNode* node;
    Vec center;
    Vec d;
    f32 radius2;
    f32 d2;
    f32 s;
    u32 i;

    center.x = x;
    center.y = y;
    center.z = z;
    radius2 = radius * radius;
    mathutil_mtxA_from_mtx(acc->car->anim.motion->bones[bone].mtx);
    mathutil_mtxA_tf_point(&center, &center);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & ACCESSORY_NODE_PINNED) {
            continue;
        }
        d.x = node->pos.x - center.x;
        d.y = node->pos.y - center.y;
        d.z = node->pos.z - center.z;
        d2 = ppc_len2(d.x, d.y, d.z);
        if (d2 >= radius2) {
            continue;
        }
        s = radius * mathutil_rsqrt(d2);
        node->pos.x = ppc_fmadds(d.x, s, center.x);
        node->pos.y = ppc_fmadds(d.y, s, center.y);
        node->pos.z = ppc_fmadds(d.z, s, center.z);
    }
}

/* Moves each free node of `acc` that lies inside a sphere (centre (x, y, z) in the space of bone `bone`, radius
 * `radius`) along the line from the centre out to the distance `radius`; a node at the centre, or within about
 * 1e-19 of it, gets no finite position (mathutil_rsqrt gives +inf). Callers: accessory_guster_jacket_update,
 * accessory_scarf_update. */
/* @orig main_rel 0x00108A90 */
static void accessory_push_out_sphere(Accessory* acc, s32 bone, f32 radius, f32 x, f32 y, f32 z) {
    accessory_push_out_sphere_body(acc, bone, radius, x, y, z);
}

/* Pushes all free nodes together away from a sphere (centre (x, y, z) in the space of bone `bone`)
 * when their centroid comes closer than radius + a quarter of half the model's bounding radius. */
/* @orig main_rel 0x00108BD0 */
void accessory_push_out_sphere_group(Accessory* acc, s32 bone, f32 radius, f32 x, f32 y, f32 z) {
    Gma* gma;
    GmaModelEntry* entry;
    AccessoryNode* node;
    Vec center;
    Vec sum;
    f32 model_radius = 0.0f; /* port: unset in the original if the model is not found (it always is) */
    f32 dx;
    f32 dy;
    f32 dz;
    f32 dist;
    f32 lim;
    f32 push;
    u32 count;
    u32 i;

    gma = acc->car->gmas[acc->car->gma_index];
    if (gma == NULL) {
        return;
    }
    entry = gma->models;
    for (i = 0; i < gma->model_count; i++, entry++) {
        if (entry != NULL && strstr(entry->name, s_accessory_names[acc->kind]) != NULL) {
            model_radius = 0.5f * entry->model->radius;
            break;
        }
    }
    model_radius = model_radius * 0.25f;

    center.x = x;
    center.y = y;
    center.z = z;
    mathutil_mtxA_from_mtx(acc->car->anim.motion->bones[bone].mtx);
    mathutil_mtxA_tf_point(&center, &center);

    sum.x = 0.0f;
    sum.y = 0.0f;
    sum.z = 0.0f;
    count = 0;
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            count++;
            sum.x = sum.x + node->pos.x;
            sum.y = sum.y + node->pos.y;
            sum.z = sum.z + node->pos.z;
        }
    }
    sum.x = sum.x / (f32)count;
    sum.y = sum.y / (f32)count;
    sum.z = sum.z / (f32)count;
    dx = sum.x - center.x;
    dy = sum.y - center.y;
    dz = sum.z - center.z;
    dist = mathutil_sqrt(ppc_len2(dx, dy, dz));
    lim = model_radius + radius;
    if (lim > dist) {
        push = lim - dist;
        sum.x = sum.x - center.x;
        sum.y = sum.y - center.y;
        sum.z = sum.z - center.z;
        mathutil_vec_normalize_len(&sum);
        sum.x = sum.x * push;
        sum.y = sum.y * push;
        sum.z = sum.z * push;
        node = acc->nodes;
        for (i = 0; i < acc->node_num; i++, node++) {
            if (!(node->flags & ACCESSORY_NODE_PINNED)) {
                node->pos.x = node->pos.x + sum.x;
                node->pos.y = node->pos.y + sum.y;
                node->pos.z = node->pos.z + sum.z;
            }
        }
    }
}

/* For each free node inside a sphere (centre (x, y, z) in the space of bone `bone`): rotates all
 * nodes about bone `pivot_bone` so that this node moves onto the sphere's surface. */
/* @orig main_rel 0x00108EEC */
void accessory_push_out_sphere_rotate(Accessory* acc, s32 bone, s32 pivot_bone, f32 radius, f32 x, f32 y, f32 z) {
    MotBone* pivot;
    AccessoryNode* node;
    AccessoryNode* other;
    Quaternion q;
    Vec from;
    Vec to;
    Vec center;
    Mtx rot;
    f32 radius2;
    f32 d2;
    f32 s;
    u32 i;
    u32 j;

    radius2 = radius * radius;
    center.x = x;
    center.y = y;
    center.z = z;
    mathutil_mtxA_from_mtx(acc->car->anim.motion->bones[bone].mtx);
    mathutil_mtxA_tf_point(&center, &center);
    node = acc->nodes;
    pivot = &acc->car->anim.motion->bones[pivot_bone];
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & ACCESSORY_NODE_PINNED) {
            continue;
        }
        from = node->pos;
        to.x = node->pos.x - center.x;
        to.y = node->pos.y - center.y;
        to.z = node->pos.z - center.z;
        d2 = ppc_len2(to.x, to.y, to.z);
        if (d2 >= radius2) {
            continue;
        }
        s = radius / mathutil_sqrt(d2);
        to.x = center.x + to.x * s;
        to.y = center.y + to.y * s;
        to.z = center.z + to.z * s;
        mathutil_mtxA_from_mtx(pivot->mtx);
        mathutil_mtxA_rigid_inv_tf_point(&to, &to);
        mathutil_mtxA_rigid_inv_tf_point(&from, &from);
        mathutil_vec_normalize_len(&to);
        mathutil_vec_normalize_len(&from);
        mathutil_quat_from_dirs(&q, &from, &to);
        mathutil_mtxA_from_quat(&q);
        mathutil_mtxA_to_mtx(rot);
        other = acc->nodes;
        for (j = 0; j < acc->node_num; j++, other++) {
            to = other->pos;
            mathutil_mtxA_from_mtx(pivot->mtx);
            mathutil_mtxA_rigid_inv_tf_point(&to, &to);
            mathutil_mtxA_from_mtx(pivot->mtx);
            mathutil_mtxA_mult_right(rot);
            mathutil_mtxA_tf_point(&to, &other->pos);
        }
    }
}

/* Writes the node positions into the model's vertices (in the space of the accessory's bone). */
/* @orig main_rel 0x00109114 */
static void accessory_write_vertices(Accessory* acc) {
    GmaSkinVtx* vtx = avdisp_get_skin_vtxs(acc->model);
    AccessoryNode* node;
    u32 i;
    s32 j;

    mathutil_mtxA_from_mtx(acc->car->anim.motion->bones[s_accessory_bones[acc->kind]].mtx);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        for (j = 0; j < node->vtx_num; j++) {
            mathutil_mtxA_rigid_inv_tf_point(&node->pos, &vtx[node->vtx[j]].pos);
        }
    }
}

/* ------------------------------------------------------------------------------------------------
 * Init and update functions of the kinds
 * --------------------------------------------------------------------------------------------- */

/* GORDON_ERI_O: a collar of a free row and a pinned row. Links: neighbours of each row, the last free
 * node to the first and the last node, and each free node to the pinned row; then the weights are
 * spread along the links from the pinned nodes (a breadth-first walk: -2, -4, ...). */
/* @orig main_rel 0x001091D4 */
void accessory_gordon_collar_o_init(Accessory* acc) {
    AccessoryNode* node;
    AccessoryNode* row;
    u32 half;
    u32 k;
    u32 i;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    accessory_init_weights(acc);
    accessory_sort_pinned_last(acc);
    accessory_sort_z(acc);
    accessory_sort_y(acc);

    half = (acc->node_num - 2) / 2;
    acc->link_num = half + ((half - 1) * 2 + 4);
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", 1638);
    k = accessory_link_neighbours(acc);

    row = NULL; /* port: unset in the original when there is no pinned node */
    node = acc->nodes;
    /* port: the original also compares the last node with the byte after the array */
    for (i = 0; i < acc->node_num - 1; i++, node++) {
        if (node[0].flags != node[1].flags) {
            acc->links[k].a = acc->nodes;
            acc->links[k].b = node + 1;
            acc->links[k].len2 = accessory_node_dist2(acc->nodes, node + 1);
            acc->links[k + 1].a = &acc->nodes[acc->node_num - 1];
            acc->links[k + 1].b = node;
            acc->links[k + 1].len2 = accessory_node_dist2(&acc->nodes[acc->node_num - 1], node);
            row = node + 2;
            k += 2;
            break;
        }
    }
    if (row != NULL) {
        node = acc->nodes;
        for (i = 0; i < acc->node_num; i++, node++, row++) {
            acc->links[k].a = node;
            acc->links[k].b = row;
            acc->links[k].len2 = accessory_node_dist2(node, row);
            k++;
            if (node[0].flags != node[1].flags) {
                break;
            }
        }
    }

    accessory_spread_weights(acc);
}

/* Moves the two nodes of a link (d = a - b, squared length d2) to its rest length, in the ratio of
 * their weights. */
static void accessory_link_apply(AccessoryNode* a, AccessoryNode* b, f32 len2, Vec* d, f32 d2) {
    f32 dist;
    f32 inv;
    f32 rest;
    f32 s;
    f32 k;
    f32 wa;
    f32 wb;

    inv = mathutil_rsqrt_and_sqrt(d2, &dist);
    rest = mathutil_sqrt(len2);
    s = inv * (dist - rest);
    d->x = d->x * s;
    d->y = d->y * s;
    d->z = d->z * s;
    k = 1.0f / (a->weight + b->weight);
    wa = a->weight * k;
    wb = b->weight * k;
    a->pos.x = a->pos.x - d->x * wa;
    a->pos.y = a->pos.y - d->y * wa;
    a->pos.z = a->pos.z - d->z * wa;
    b->pos.x = b->pos.x + d->x * wb;
    b->pos.y = b->pos.y + d->y * wb;
    b->pos.z = b->pos.z + d->z * wb;
}

/* Sets a link to its rest length. */
static void accessory_link_correct(AccessoryLink* link) {
    AccessoryNode* a = link->a;
    AccessoryNode* b = link->b;
    Vec d;

    d.x = a->pos.x - b->pos.x;
    d.y = a->pos.y - b->pos.y;
    d.z = a->pos.z - b->pos.z;
    accessory_link_apply(a, b, link->len2, &d, ppc_len2(d.x, d.y, d.z));
}

/* Moves the two nodes of a link back to its rest length when it is longer (by more than 1e-4
 * squared); returns 1 if it did. */
static s32 accessory_solve_link(AccessoryLink* link) {
    AccessoryNode* a = link->a;
    AccessoryNode* b = link->b;
    Vec d;
    f32 d2;

    if (a == NULL || b == NULL) {
        return 0;
    }
    d.x = a->pos.x - b->pos.x;
    d.y = a->pos.y - b->pos.y;
    d.z = a->pos.z - b->pos.z;
    d2 = ppc_len2(d.x, d.y, d.z);
    if (d2 - 1e-4f <= link->len2) {
        return 0;
    }
    accessory_link_apply(a, b, link->len2, &d, d2);
    return 1;
}

/* GORDON_ERI_O: gravity, links, at most 0.02 from the rest position, two spheres of the head (bone
 * 5) pushing the collar out; the positions are shared with GORDON_ERI_U. */
/* @orig main_rel 0x0010976C */
void accessory_gordon_collar_o_update(Accessory* acc) {
    AccessoryNode* node;
    AccessoryLink* link;
    Vec center;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);

    /* Free nodes move by their velocity and fall along -y (ACC_G); then the pinned nodes follow the bone. */
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            node->prev = node->pos;
            node->pos.x = node->pos.x + (node->vel.x + 0.0f);
            node->pos.y = node->pos.y + (node->vel.y + -ACC_G_HALF);
            node->pos.z = node->pos.z + (node->vel.z + 0.0f);
            node->vel.x = node->vel.x + 0.0f;
            node->vel.y = node->vel.y + -ACC_G;
            node->vel.z = node->vel.z + 0.0f;
        }
    }
    accessory_place_pinned(acc);

    /* Links that got too long are pulled back (accessory_solve_link); both ends of such a link then take
     * pos - prev as their velocity. */
    link = acc->links;
    for (i = 0; i < acc->link_num; i++, link++) {
        if (accessory_solve_link(link)) {
            link->a->vel.x = link->a->pos.x - link->a->prev.x;
            link->a->vel.y = link->a->pos.y - link->a->prev.y;
            link->a->vel.z = link->a->pos.z - link->a->prev.z;
            link->b->vel.x = link->b->pos.x - link->b->prev.x;
            link->b->vel.y = link->b->pos.y - link->b->prev.y;
            link->b->vel.z = link->b->pos.z - link->b->prev.z;
        }
    }
    accessory_limit_to_rest(acc, 0.02f);

    /* The two head spheres: radius 0.065 at (0, 0, 0.025) and radius 0.031 at (-0.019, 0, 0.057) in bone 5. */
    center.x = 0.0f;
    center.y = 0.0f;
    center.z = 0.0f;
    mathutil_mtxA_from_mtx(acc->car->anim.motion->bones[5].mtx);
    accessory_mtxA_translate_z(0.025f);
    mathutil_mtxA_tf_point(&center, &center);
    accessory_push_out_head(acc, &center, 0.065f);

    center.x = 0.0f;
    center.y = 0.0f;
    center.z = 0.0f;
    mathutil_mtxA_from_mtx(acc->car->anim.motion->bones[5].mtx);
    accessory_mtxA_translate_x(-0.019f);
    accessory_mtxA_translate_z(0.057f);
    mathutil_mtxA_tf_point(&center, &center);
    accessory_push_out_head(acc, &center, 0.031f);

    /* Velocities, the free positions for GORDON_ERI_U (s_accessory_shared_pos), then the model's vertices. */
    accessory_update_velocities(acc);
    accessory_store_shared(acc);
    accessory_write_vertices(acc);
}

/* GORDON_ERI_U: follows GORDON_ERI_O (no links). */
/* @orig main_rel 0x0010A43C */
void accessory_gordon_collar_u_init(Accessory* acc) {
    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    accessory_init_weights(acc);
    accessory_sort_pinned_last(acc);
    accessory_sort_z(acc);
    accessory_sort_y(acc);
}

/* GORDON_ERI_U: the free nodes take the positions GORDON_ERI_O stored. */
/* @orig main_rel 0x0010A6A0 */
void accessory_gordon_collar_u_update(Accessory* acc) {
    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    accessory_load_shared(acc);
    accessory_update_velocities(acc);
    accessory_write_vertices(acc);
}

/* The collars: a free row (first half) and a pinned row; links between neighbours of each row and
 * from each free node to the pinned node at the same place in the pinned row. */
static void accessory_collar_build(Accessory* acc, s32 line) {
    AccessoryNode* node;
    AccessoryNode* pinned;
    u32 half;
    u32 k;
    u32 i;

    accessory_build_nodes(acc);
    accessory_init_weights(acc);
    accessory_sort_pinned_last(acc);
    accessory_sort_z(acc);
    accessory_sort_y(acc);

    half = acc->node_num >> 1;
    acc->link_num = (half - 1) * 2 + half;
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", line);
    k = accessory_link_neighbours(acc);

    pinned = NULL; /* port: unset in the original when there is no pinned node */
    node = acc->nodes;
    /* port: the original also compares the last node with the byte after the array */
    for (i = 0; i < acc->node_num - 1; i++, node++) {
        if (node[0].flags != node[1].flags) {
            pinned = node + 1;
            break;
        }
    }
    if (pinned != NULL) {
        node = acc->nodes;
        for (i = 0; i < acc->node_num; i++, node++, pinned++) {
            acc->links[k].a = node;
            acc->links[k].b = pinned;
            acc->links[k].len2 = accessory_node_dist2(node, pinned);
            k++;
            if (node[0].flags != node[1].flags) {
                break;
            }
        }
    }
}

/* The collars ERI_O of FALCON, GUSTER, BLOOD, NEELSEN and GOROH; the weights of the second half
 * follow a sine (-0.25 .. -1.0). */
/* @orig main_rel 0x0010A8D0 */
void accessory_collar_o_init(Accessory* acc) {
    AccessoryNode* node;
    u32 half;
    u32 i;

    if (acc == NULL) {
        return;
    }
    accessory_collar_build(acc, 2273);
    half = acc->node_num >> 1;
    node = &acc->nodes[half];
    for (i = half; i < acc->node_num; i++, node++) {
        u32 h = acc->node_num >> 1;
        node->weight = (f32)(-1.0 * fabsf(mathutil_sin((s16)((((i - h) << 15) / h) + 0x4000))));
        node->weight = node->weight * 0.75f;
        node->weight = node->weight - 0.25f;
    }
}

/* The collars (FALCON, GUSTER, BLOOD, NEELSEN, GOROH ERI_O): gravity on Y only, links, a pull of the
 * free nodes towards their rest positions, at most 0.02 from them; the positions are shared with the
 * ERI_U of the same pilot. */
/* @orig main_rel 0x0010AD18 */
void accessory_collar_o_update(Accessory* acc) {
    AccessoryNode* node;
    AccessoryLink* link;
    MotBone* bone;
    Vec rest;
    Vec v;
    f32 k;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            node->prev = node->pos;
            node->pos.y = (f32)(node->pos.y + (node->vel.y - ACC_G_HALF_D));
            node->vel.y = node->vel.y - ACC_G;
        }
    }
    accessory_place_pinned(acc);

    link = acc->links;
    for (i = 0; i < acc->link_num; i++, link++) {
        accessory_solve_link(link);
    }

    node = acc->nodes;
    bone = accessory_bone(acc);
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &rest);
            k = -0.25f / node->weight;
            v.x = k * (rest.x - node->pos.x);
            v.y = k * (rest.y - node->pos.y);
            v.z = k * (rest.z - node->pos.z);
            v.x = 0.5f * v.x;
            v.z = 0.5f * v.z;
            node->pos.x = node->pos.x + v.x;
            node->pos.y = node->pos.y + v.y;
            node->pos.z = node->pos.z + v.z;
        }
    }
    accessory_limit_to_rest(acc, 0.02f);
    accessory_update_velocities(acc);
    accessory_write_vertices(acc);
    accessory_store_shared(acc);
}

/* The under collars (FALCON, GUSTER, BLOOD, NEELSEN, GOROH ERI_U): like GORDON_ERI_U. */
/* @orig main_rel 0x0010B344 */
void accessory_collar_u_init(Accessory* acc) {
    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    accessory_init_weights(acc);
    accessory_sort_pinned_last(acc);
    accessory_sort_z(acc);
    accessory_sort_y(acc);
}

/* The under collars: the free nodes take the positions the outer collar stored. */
/* @orig main_rel 0x0010B5A8 */
void accessory_collar_u_update(Accessory* acc) {
    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    accessory_load_shared(acc);
    accessory_update_velocities(acc);
    accessory_write_vertices(acc);
}

/* FALCON_ACCESSORY, JAMES_ACCESSORY (on bone 16): no physics. */
/* @orig main_rel 0x0010B7D8 */
void accessory_pendant_init(Accessory* acc) {
    if (acc != NULL) {
        accessory_build_nodes(acc);
    }
}

/* FALCON_ACCESSORY, JAMES_ACCESSORY: turns the model about the Y axis of bone 16 until a point of it
 * is 0.065 .. 0.06501 away from the X axis of bone 18 (a search of at most 101 steps of halving
 * size), then writes the turned rest positions into the vertices. */
/* @orig main_rel 0x0010B800 */
void accessory_pendant_update(Accessory* acc) {
    GmaSkinVtx* vtx;
    MotBone* bones;
    AccessoryNode* node;
    Vec axis_a = {-1.0f, 0.0f, 0.0f};
    Vec axis_b = {1.0f, 0.0f, 0.0f};
    Vec p;
    f32 dist;
    s32 angle;
    s16 step = 0x100;
    u32 iter;
    u32 i;
    u32 j;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    vtx = avdisp_get_skin_vtxs(acc->model);
    bones = acc->car->anim.motion->bones;
    mathutil_mtxA_from_mtx(bones[18].mtx);
    mathutil_mtxA_tf_point(&axis_a, &axis_a);
    mathutil_mtxA_from_mtx(bones[18].mtx);
    mathutil_mtxA_tf_point(&axis_b, &axis_b);

    angle = -0x800;
    iter = 100;
    bones = acc->car->anim.motion->bones;
    do {
        p.x = 0.138f;
        p.y = 0.004f;
        p.z = 0.116f;
        mathutil_mtxA_from_mtx(bones[16].mtx);
        mathutil_mtxA_rotate_y(angle);
        mathutil_mtxA_tf_point(&p, &p);
        dist = accessory_dist_to_line(&axis_a, &axis_b, &p);
        if (dist < 0.065f) {
            if (step > 0) {
                step = -(step / 2);
            }
        } else if (dist > 0.06501f) {
            if (step < 0) {
                step = -(step / 2);
            }
        }
        angle += step;
    } while ((dist < 0.065f || dist > 0.06501f) && iter-- != 0);

    mathutil_mtxA_from_identity();
    mathutil_mtxA_rotate_y(angle);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        for (j = 0; j < node->vtx_num; j++) {
            mathutil_mtxA_tf_point(&node->rest, &vtx[node->vtx[j]].pos);
        }
    }
}

/* FALCON_FRONT_O: a cloth of rows of 4 nodes (sorted by Y, the first node of each row the one with
 * the smallest Z); the free nodes of the first 4 rows get weights -2^(8 - row - column) / 256; links
 * between neighbours in a row and in a column. */
/* @orig main_rel 0x0010BA00 */
void accessory_falcon_front_o_init(Accessory* acc) {
    AccessoryNode* node;
    u32 quads;
    u32 row;
    u32 col;
    u32 k;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    accessory_init_weights(acc);
    accessory_sort_y_all(acc);
    accessory_sort_rows4(acc);

    for (row = 0; row < 4; row++) {
        for (col = 0; col < 4; col++) {
            node = &acc->nodes[row * 4 + col];
            if (1.1920929e-07f + node->weight < 0.0f) {
                node->weight = -accessory_powi((s32)(8.0 - (f64)(row + col)), 2.0f);
                node->weight = node->weight * 0.00390625f;
            }
        }
    }

    quads = acc->node_num >> 2;
    acc->link_num = (quads - 1) * 4 + quads * 3;
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", 2895);
    k = 0;
    node = acc->nodes;
    for (row = 0; row < acc->node_num; row += 4, node += 4) {
        for (col = 0; col < 3; col++) {
            acc->links[k + col].a = &node[col];
            acc->links[k + col].b = &node[col + 1];
            acc->links[k + col].len2 = accessory_node_dist2(&node[col], &node[col + 1]);
        }
        k += 3;
    }
    node = acc->nodes;
    for (row = 0; row < acc->node_num - 4; row += 4, node += 4) {
        for (col = 0; col < 4; col++) {
            acc->links[k + col].a = &node[col];
            acc->links[k + col].b = &node[col + 4];
            acc->links[k + col].len2 = accessory_node_dist2(&node[col], &node[col + 4]);
        }
        k += 4;
    }
}

/* FALCON_FRONT_O: steps scaled by the node weights, links, a pull of all nodes towards their rest
 * positions (downwards only weakly), at most 0.02 from them; all positions are shared with
 * FALCON_FRONT_U. */
/* @orig main_rel 0x0010BE3C */
void accessory_falcon_front_o_update(Accessory* acc) {
    AccessoryNode* node;
    AccessoryLink* link;
    MotBone* bone;
    Vec rest;
    Vec v;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            node->prev = node->pos;
            node->pos.x = node->pos.x + node->vel.x;
            node->pos.y = node->pos.y + node->vel.y * -node->weight;
            node->pos.z = node->pos.z + node->vel.z;
            node->pos.y = (f32)(node->pos.y - ACC_G_HALF_D * (0.05 / -node->weight));
            node->vel.y = (f32)(node->vel.y - (f64)ACC_G * (0.05 / -node->weight));
        }
    }
    accessory_place_pinned(acc);

    link = acc->links;
    for (i = 0; i < acc->link_num; i++, link++) {
        accessory_solve_link(link);
    }

    node = acc->nodes;
    bone = accessory_bone(acc);
    for (i = 0; i < acc->node_num; i++, node++) {
        mathutil_mtxA_from_mtx(bone->mtx);
        mathutil_mtxA_tf_point(&node->rest, &rest);
        v.y = 0.5f * (rest.y - node->pos.y);
        v.x = 0.25f * (rest.x - node->pos.x);
        if (v.y < 0.0f) {
            v.y = (f32)(v.y * 0.02);
        }
        node->pos.x = node->pos.x + v.x;
        v.z = 0.25f * (rest.z - node->pos.z);
        node->pos.y = node->pos.y + v.y;
        node->pos.z = node->pos.z + v.z;
    }
    accessory_limit_to_rest(acc, 0.02f);
    accessory_update_velocities(acc);
    accessory_store_shared_all(acc);
    accessory_write_vertices(acc);
}

/* FALCON_FRONT_U: like FALCON_FRONT_O, without weights from the rows. */
/* @orig main_rel 0x0010C4E4 */
void accessory_falcon_front_u_init(Accessory* acc) {
    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    accessory_init_weights(acc);
    accessory_spread_weights(acc); /* (no links yet: changes nothing) */
    accessory_sort_y_all(acc);
    accessory_sort_rows4(acc);
}

/* FALCON_FRONT_U: takes the positions FALCON_FRONT_O stored, 0.0001 lower. */
/* @orig main_rel 0x0010C7B4 */
void accessory_falcon_front_u_update(Accessory* acc) {
    AccessoryNode* node;
    Vec* src;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    node = acc->nodes;
    src = s_accessory_shared_pos;
    for (i = 0; i < acc->node_num; i++, node++, src++) {
        node->pos = *src;
        node->pos.y = (f32)(node->pos.y - 0.0001);
    }
    accessory_update_velocities(acc);
    accessory_write_vertices(acc);
}

/* JAMES_HAIR_A/B/C: strands of 3 nodes behind the pinned ones (pinned nodes first, each group sorted
 * by falling Z); the free nodes of strand i get weight -i / strands, the node after the last strand
 * -1. */
/* @orig main_rel 0x0010C9B0 */
void accessory_james_hair_init(Accessory* acc) {
    AccessoryNode* a;
    AccessoryNode* b;
    f32 w;
    u32 strands;
    u32 idx;
    u32 i;
    u32 j;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    accessory_init_weights(acc);

    /* pinned nodes first */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (!(a->flags & ACCESSORY_NODE_PINNED) && (b->flags & ACCESSORY_NODE_PINNED)) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    /* each group by falling Z */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags == b->flags && a->pos.z < b->pos.z) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }

    strands = (acc->node_num - 1) / 3;
    idx = 0;
    for (i = 0; i < strands; i++, idx += 3) {
        w = -(f32)i;
        if (1.1920929e-07f + acc->nodes[idx].weight < 0.0f) {
            acc->nodes[idx].weight = w / (f32)strands;
        }
        if (1.1920929e-07f + acc->nodes[idx + 1].weight < 0.0f) {
            acc->nodes[idx + 1].weight = w / (f32)strands;
        }
        if (1.1920929e-07f + acc->nodes[idx + 2].weight < 0.0f) {
            acc->nodes[idx + 2].weight = w / (f32)strands;
        }
    }
    acc->nodes[strands * 3].weight = -1.0f;
}

/* JAMES_HAIR_A/B/C: gravity, at most 0.01 from the rest positions, a sphere around the head (bone
 * 5); the second and third node of each strand keep their rest offsets from the first; the velocity
 * is scaled by -0.125 / weight. */
/* @orig main_rel 0x0010CC38 */
void accessory_james_hair_update(Accessory* acc) {
    AccessoryNode* node;
    MotBone* bone;
    Vec center;
    Vec d;
    f32 d2;
    f32 s;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);

    /* Free nodes move by their velocity and fall along -y; the pinned ones follow the bone; then a node further
     * than 0.01 from its rest position is pulled back to 0.01 from it (accessory_limit_to_rest). */
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            node->prev = node->pos;
            node->pos.x = node->pos.x + node->vel.x;
            node->pos.y = node->pos.y + node->vel.y;
            node->pos.z = node->pos.z + node->vel.z;
            node->pos.y = (f32)(node->pos.y - ACC_G_HALF_D);
            node->vel.y = node->vel.y - ACC_G;
        }
    }
    accessory_place_pinned(acc);
    accessory_limit_to_rest(acc, 0.01f);

    /* Free nodes inside the head sphere (radius 0.05 at (0, 0, 0.049) in bone 5) go out to its surface. */
    center.x = 0.0f;
    center.y = 0.0f;
    center.z = 0.0f;
    mathutil_mtxA_from_mtx(acc->car->anim.motion->bones[5].mtx);
    accessory_mtxA_translate_z(0.049f);
    mathutil_mtxA_tf_point(&center, &center);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & ACCESSORY_NODE_PINNED) {
            continue;
        }
        d.x = node->pos.x - center.x;
        d.y = node->pos.y - center.y;
        d.z = node->pos.z - center.z;
        d2 = ppc_len2(d.x, d.y, d.z);
        if (d2 < 0.05f * 0.05f) {
            s = 0.05f / mathutil_sqrt(d2);
            node->pos.x = center.x + d.x * s;
            node->pos.y = center.y + d.y * s;
            node->pos.z = center.z + d.z * s;
        }
    }

    /* The (node_num - 1) / 3 strands of three nodes (see the header); prev = pos for them and the node after. */
    node = acc->nodes;
    bone = accessory_bone(acc);
    for (i = 0; i < (acc->node_num - 1) / 3; i++, node += 3) {
        mathutil_mtxA_from_mtx(bone->mtx);
        mathutil_mtxA_tf_point(&node[0].rest, &d);
        node[0].prev = d;
        d.x = node[0].pos.x - d.x;
        d.y = node[0].pos.y - d.y;
        d.z = node[0].pos.z - d.z;
        mathutil_mtxA_from_mtx(bone->mtx);
        mathutil_mtxA_tf_point(&node[1].rest, &node[1].pos);
        node[1].pos.x = node[1].pos.x + d.x;
        node[1].pos.y = node[1].pos.y + d.y;
        node[1].pos.z = node[1].pos.z + d.z;
        mathutil_mtxA_from_mtx(bone->mtx);
        mathutil_mtxA_tf_point(&node[2].rest, &node[2].pos);
        node[2].pos.x = node[2].pos.x + d.x;
        node[2].pos.y = node[2].pos.y + d.y;
        node[2].pos.z = node[2].pos.z + d.z;
        node[0].prev = node[0].pos;
        node[1].prev = node[1].pos;
        node[2].prev = node[2].pos;
    }
    node->prev = node->pos;

    /* Velocity = -0.125 / weight times pos - prev (pos - prev is 0 where prev was just set), then the vertices. */
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        node->vel.x = (-0.125f / node->weight) * (node->pos.x - node->prev.x);
        node->vel.y = (-0.125f / node->weight) * (node->pos.y - node->prev.y);
        node->vel.z = (-0.125f / node->weight) * (node->pos.z - node->prev.z);
    }
    accessory_write_vertices(acc);
}

/* JAMES_JACKET: the nodes are put in 4 groups (AccessoryNode.group) by flag and X: free X > 0.015 ->
 * 1 (weight -0.5), free otherwise -> 2 (weight -1), pinned X > 0.045 -> 0, pinned otherwise -> 3;
 * sorted by group, then by falling Z, then by Y. The first node of group 1 and the last node of group
 * 1 take over the state of the first node of group 3 and of the last node. Links: neighbours of a
 * group and each node to the node a quarter of the nodes further. */
/* @orig main_rel 0x0010D2F0 */
void accessory_james_jacket_init(Accessory* acc) {
    AccessoryNode* node;
    AccessoryNode* a;
    AccessoryNode* b;
    AccessoryNode* last;
    u32 quarter;
    u32 k;
    u32 i;
    u32 j;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);

    /* Groups as above: a free node ((flags & 1) set at the build) gets flags 0, the others ACCESSORY_NODE_PINNED and
     * weight 0. */
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & 1) {
            node->flags = 0;
            if (node->pos.x > 0.015) {
                node->weight = -0.5f;
                node->group = 1;
            } else {
                node->weight = -1.0f;
                node->group = 2;
            }
        } else {
            node->weight = 0.0f;
            node->flags = ACCESSORY_NODE_PINNED;
            if (node->pos.x > 0.045) {
                node->group = 0;
            } else {
                node->group = 3;
            }
        }
    }

    /* Three exchange sorts over pos: by rising group; inside a group by falling Z; then inside a group the
     * nodes with Z > 0 by rising Y and the nodes with Z < 0 by falling Y (nodes at Z = 0 are not moved). */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->group > b->group) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->group == b->group && a->pos.z < b->pos.z) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->group == b->group) {
                if (a->pos.z > 0.0f && b->pos.z > 0.0f) {
                    if (a->pos.y > b->pos.y) {
                        accessory_swap(a, b, sizeof(AccessoryNode));
                    }
                } else if (a->pos.z < 0.0f && b->pos.z < 0.0f && a->pos.y < b->pos.y) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        }
    }

    /* (the searches end one past the last node if a group is missing; the models have all four) */
    a = acc->nodes;
    for (i = acc->node_num; i != 0; i--, a++) {
        if (a->group == 1) {
            break;
        }
    }
    b = acc->nodes;
    for (i = acc->node_num; i != 0; i--, b++) {
        if (b->group == 3) {
            break;
        }
    }
    a->weight = b->weight;
    a->flags = b->flags;
    a->rest = b->rest;
    a->pos = b->pos;
    a->prev = b->prev;

    a = acc->nodes;
    for (i = acc->node_num; i != 0; i--, a++) {
        if (a->group == 2) {
            break;
        }
    }
    last = &acc->nodes[acc->node_num - 1];
    a[-1].weight = last->weight;
    a[-1].flags = last->flags;
    a[-1].rest = last->rest;
    a[-1].pos = last->pos;
    a[-1].prev = last->prev;

    /* Links: neighbours of the same group, then node i to node i + quarter for i < node_num - quarter (quarter =
     * node_num / 4, rounded down). link_num = 7 * quarter - 4 is their count when node_num is a multiple of 4 and all
     * four groups are there. */
    quarter = acc->node_num >> 2;
    acc->link_num = quarter * 3 + (quarter - 1) * 4;
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", 3568);
    k = 0;
    node = acc->nodes;
    for (i = 0; i < acc->node_num - 1; i++, node++) {
        if (node[0].group == node[1].group) {
            acc->links[k].a = node;
            acc->links[k].b = node + 1;
            acc->links[k].len2 = accessory_node_dist2(node, node + 1);
            k++;
        }
    }
    node = acc->nodes;
    for (i = 0; i < acc->node_num - quarter; i++, node++, k++) {
        acc->links[k].a = node;
        acc->links[k].b = &node[quarter];
        acc->links[k].len2 = accessory_node_dist2(node, &node[quarter]);
    }
}

/* JAMES_JACKET: steps scaled by the weights, gravity, links, at most 0.015 from the rest positions;
 * the velocity is damped and blown by the wind. */
/* @orig main_rel 0x0010D7D4 */
void accessory_james_jacket_update(Accessory* acc) {
    AccessoryNode* node;
    AccessoryLink* link;
    Vec wind;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            node->prev = node->pos;
            node->pos.x = node->pos.x + node->vel.x;
            node->pos.y = node->pos.y + node->vel.y * -node->weight;
            node->pos.z = node->pos.z + node->vel.z;
            node->pos.y = (f32)(node->pos.y - ACC_G_HALF_D);
            node->vel.y = node->vel.y - ACC_G;
        }
    }
    accessory_place_pinned(acc);

    link = acc->links;
    for (i = 0; i < acc->link_num; i++, link++) {
        accessory_solve_link(link);
    }
    accessory_limit_to_rest(acc, 0.015f);

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        accessory_get_wind(&wind);
        node->vel.x = (f32)(node->vel.x * 0.2);
        node->vel.y = (f32)(node->vel.y * 0.2);
        node->vel.z = (f32)(node->vel.z * 0.2);
        node->vel.x = (f32)(node->vel.x + 0.8 * (node->pos.x - node->prev.x));
        node->vel.y = (f32)(node->vel.y + 0.8 * (node->pos.y - node->prev.y));
        node->vel.z = (f32)(node->vel.z + 0.8 * (node->pos.z - node->prev.z));
        node->vel.x = (f32)(node->vel.x + 0.5 * wind.x);
        node->vel.y = (f32)(node->vel.y + 0.5 * wind.y);
        node->vel.z = (f32)(node->vel.z + 0.5 * wind.z);
    }
    accessory_write_vertices(acc);
}

/* ARROW_MANT: a cape of rows of 13 nodes (7 for the third model set) hanging from 3 pinned nodes
 * (pinned first, sorted by falling X; the first row and each row sorted by Z). The free nodes of row
 * r (of R rows) get weight -(r + 1) / (R + 1). Links: the two diagonals of each cell of the first row,
 * neighbours in a row and neighbours in a column. */
/* @orig main_rel 0x0010DDE4 */
void accessory_arrow_mant_init(Accessory* acc) {
    AccessoryNode* node;
    AccessoryNode* row;
    AccessoryNode* a;
    AccessoryNode* b;
    f32 w;
    u32 cols;
    u32 rows;
    u32 r;
    u32 c;
    u32 k;
    u32 i;
    u32 j;

    if (acc == NULL) {
        return;
    }
    cols = 13;
    if (acc->car->gma_index == 2) {
        cols = 7;
    }
    accessory_build_nodes(acc);

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & 1) {
            node->flags = 0;
            node->weight = -1.0f;
        } else {
            node->flags = ACCESSORY_NODE_PINNED;
            node->weight = 0.0f;
        }
    }
    /* pinned nodes first */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags == 0 && b->flags != 0) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    /* each group by falling X */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags == b->flags && a->pos.x < b->pos.x) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    /* the first row (after the 3 pinned nodes) by Z */
    a = &acc->nodes[3];
    for (i = 0; i < cols; i++, a++) {
        b = a + 1;
        for (j = i + 1; j < cols; j++, b++) {
            if (a->pos.z > b->pos.z) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }

    /* the first free node */
    row = acc->nodes;
    for (i = acc->node_num; i != 0; i--, row++) {
        if (row[0].flags != 0 && row[1].flags == 0) {
            break;
        }
    }
    row++;
    rows = (acc->node_num - (u32)(row - acc->nodes)) / cols;
    for (r = 0; r < rows; r++, row += cols) {
        w = -(f32)(r + 1);
        for (c = 0; c < cols; c++) {
            row[c].weight = w / (f32)(rows + 1);
        }
        a = row;
        for (i = 0; i < cols; i++, a++) {
            b = a + 1;
            for (j = i + 1; j < cols; j++, b++) {
                if (a->pos.z > b->pos.z) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        }
    }

    rows = (acc->node_num - 3) / cols;
    acc->link_num = rows * (cols - 1) + ((rows - 1) * cols + (cols - 1) * 2);
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", 3889);
    k = 0;
    node = &acc->nodes[3];
    for (i = 0; i < cols - 1; i++, node++, k++) {
        acc->links[k].a = node;
        acc->links[k].b = &node[cols + 1];
        acc->links[k].len2 = accessory_node_dist2(acc->links[k].a, acc->links[k].b);
    }
    node = &acc->nodes[3];
    for (i = 0; i < cols - 1; i++, node++, k++) {
        acc->links[k].a = &node[1];
        acc->links[k].b = &node[cols];
        acc->links[k].len2 = accessory_node_dist2(acc->links[k].a, acc->links[k].b);
    }
    node = &acc->nodes[3];
    for (i = 3; i < acc->node_num - 1; i++, node++) {
        if ((i - 2) % cols != 0) {
            acc->links[k].a = node;
            acc->links[k].b = &node[1];
            acc->links[k].len2 = accessory_node_dist2(node, &node[1]);
            k++;
        }
    }
    node = &acc->nodes[3];
    for (i = 3; i < acc->node_num - cols; i++, node++, k++) {
        acc->links[k].a = node;
        acc->links[k].b = &node[cols];
        acc->links[k].len2 = accessory_node_dist2(node, &node[cols]);
    }
}

/* The capes: pushes the free nodes out of a ball of radius `radius` around the point (x, 0, 0) of bone
 * `bone`; the loop counts from `first` to node_num but walks the nodes from the first one (so it
 * leaves out the last `first` nodes). */
static void accessory_push_out_ball(Accessory* acc, u32 first, s32 bone, f32 x, f32 radius) {
    f32 radius2 = radius * radius;
    AccessoryNode* node;
    Vec center;
    Vec d;
    f32 d2;
    f32 s;
    u32 i;

    center.x = x;
    center.y = 0.0f;
    center.z = 0.0f;
    mathutil_mtxA_from_mtx(acc->car->anim.motion->bones[bone].mtx);
    mathutil_mtxA_tf_point(&center, &center);
    node = acc->nodes;
    for (i = first; i < acc->node_num; i++, node++) {
        if (node->flags & ACCESSORY_NODE_PINNED) {
            continue;
        }
        d.x = node->pos.x - center.x;
        d.y = node->pos.y - center.y;
        d.z = node->pos.z - center.z;
        d2 = ppc_len2(d.x, d.y, d.z);
        if (d2 < radius2) {
            s = radius * mathutil_rsqrt(d2);
            node->pos.x = ppc_fmadds(d.x, s, center.x);
            node->pos.y = ppc_fmadds(d.y, s, center.y);
            node->pos.z = ppc_fmadds(d.z, s, center.z);
        }
    }
}

/* The capes: one correction step of a link. `t` holds the squared length of d = a - b; it is
 * replaced by the correction factor, by which d is scaled. */
static void accessory_mant_correct(AccessoryNode* a, AccessoryNode* b, f32 len2, Vec* d, f32* t) {
    f32 inv;
    f32 rest;
    f32 k;
    f32 w;

    inv = mathutil_rsqrt_and_sqrt(*t, t);
    rest = mathutil_sqrt(len2);
    *t = inv * (*t - rest);
    d->x = d->x * *t;
    d->y = d->y * *t;
    d->z = d->z * *t;
    k = 1.0f / (a->weight + b->weight);
    w = -a->weight * k;
    a->pos.x = ppc_fmadds(d->x, w, a->pos.x);
    a->pos.y = ppc_fmadds(d->y, w, a->pos.y);
    a->pos.z = ppc_fmadds(d->z, w, a->pos.z);
    w = b->weight * k;
    b->pos.x = ppc_fmadds(d->x, w, b->pos.x);
    b->pos.y = ppc_fmadds(d->y, w, b->pos.y);
    b->pos.z = ppc_fmadds(d->z, w, b->pos.z);
}

/* The capes: the links, 4 times (2 for the third model set). A link longer than its rest length is
 * shortened; the diagonal links (the first `diag`) are also lengthened when shorter; nodes below the
 * floor (Y 0.01) are lifted onto it and their link is set to its rest length. */
static void accessory_mant_solve_links(Accessory* acc, u32 diag) {
    AccessoryLink* link;
    AccessoryNode* a;
    AccessoryNode* b;
    Vec d;
    f32 t;
    u32 k;

    link = acc->links;
    for (k = 0; k < acc->link_num; k++, link++) {
        a = link->a;
        b = link->b;
        if (a == NULL || b == NULL) {
            continue;
        }
        d.x = a->pos.x - b->pos.x;
        d.y = a->pos.y - b->pos.y;
        d.z = a->pos.z - b->pos.z;
        t = ppc_len2(d.x, d.y, d.z);
        if (t - 1e-4f > link->len2) {
            accessory_mant_correct(a, b, link->len2, &d, &t);
        }
        if (0.001f + t < link->len2 && (s32)k < (s32)diag) {
            accessory_mant_correct(a, b, link->len2, &d, &t);
        }
        if (a->pos.y < 0.01f || b->pos.y < 0.01f) {
            if (a->pos.y < 0.01f) {
                a->pos.y = 0.01f;
            }
            if (b->pos.y < 0.01f) {
                b->pos.y = 0.01f;
            }
            d.x = a->pos.x - b->pos.x;
            d.y = a->pos.y - b->pos.y;
            d.z = a->pos.z - b->pos.z;
            t = ppc_len2(d.x, d.y, d.z);
            accessory_mant_correct(a, b, link->len2, &d, &t);
        }
    }
}

/* The capes: the next value of the game's random numbers (0 .. 0x7FFF, inlined in the original). */
static inline u32 accessory_rand(void) {
    g_rand_seed = g_rand_seed * 0x676A4B6Bu + 0x33CBu;
    return (g_rand_seed >> 16) & 0x7FFF;
}

/* The capes: with the motions "CAR_SEL" and "SEL_WAIT" the cape flutters (random pushes and two
 * waves, stronger towards the sides of a row); otherwise it is pulled back towards its rest shape (a
 * velocity change of 0.001 along the unit direction) during 20 of every 60 frames (except where it
 * lies on the floor) and blown by the wind. */
static void accessory_mant_flutter(Accessory* acc, u32 cols) {
    AccessoryNode* node;
    MotBone* bone;
    Vec wind;
    Vec rest;
    Vec d;
    f32 k_edge = 0.0f; /* port: unset in the original for the first 3 (pinned) nodes */
    f32 k_mid;
    s32 col;
    u32 i;

    if (strcmp(rob_anim_get_name(&acc->car->anim), "CAR_SEL") == 0 || strcmp(rob_anim_get_name(&acc->car->anim), "SEL_WAIT") == 0) {
        /* "CAR_SEL" / "SEL_WAIT": velocity = 0.8 * velocity + 0.2 * (pos - prev), plus random pushes and two sine
         * waves scaled by k_mid and k_edge (k_mid is 0 for the first 3 nodes). */
        node = acc->nodes;
        for (i = 0; i < acc->node_num; i++, node++) {
            if ((s32)i >= 3) {
                col = (s32)(i - 3) % (s32)cols;
                k_edge = 0.2f + 0.8f * (f32)col / 9.0f;
                k_mid = 0.2f + 0.8f * (f32)(s32)(cols - col) / 9.0f;
            } else {
                k_mid = 0.0f;
            }
            node->vel.x = (f32)(node->vel.x * 0.8);
            node->vel.y = (f32)(node->vel.y * 0.8);
            node->vel.z = (f32)(node->vel.z * 0.8);
            node->vel.x = (f32)(node->vel.x + 0.2 * (node->pos.x - node->prev.x));
            node->vel.y = (f32)(node->vel.y + 0.2 * (node->pos.y - node->prev.y));
            node->vel.z = (f32)(node->vel.z + 0.2 * (node->pos.z - node->prev.z));
            node->vel.x = node->vel.x - k_mid * (0.0012f * ((f32)(s32)accessory_rand() / 32767.0f));
            node->vel.y = node->vel.y + k_mid * (0.0048f * ((f32)(s32)accessory_rand() / 32767.0f) - 0.001f);
            node->vel.z =
                node->vel.z +
                k_mid * (0.0006f * mathutil_sin((s16)(s32)(-32768.0f +
                                                           65536.0f * (f32)((i + (u32)g_frame_counter) % 39) / 39.0f)));
            node->vel.z = node->vel.z + k_edge * (0.0012f * ((f32)(s32)accessory_rand() / 32767.0f));
            node->vel.y = node->vel.y + k_edge * (0.002f * ((f32)(s32)accessory_rand() / 32767.0f));
            node->vel.x =
                node->vel.x +
                k_edge *
                    (0.0006f *
                     mathutil_sin((s16)(s32)(-32768.0f + 65536.0f * (f32)((i + (u32)g_frame_counter) % 29) / 29.0f)));
        }
    } else {
        /* The other motions: the pull towards the rest shape (see the header), then the wind. */
        if ((u32)g_frame_counter % 60 < 20) {
            bone = accessory_bone(acc);
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_push();
            node = acc->nodes;
            for (i = 0; i < acc->node_num; i++, node++) {
                if (node->flags & ACCESSORY_NODE_GROUND) {
                    continue;
                }
                mathutil_mtxA_peek();
                mathutil_mtxA_tf_point(&node->rest, &rest);
                d.x = node->pos.x - rest.x;
                d.y = node->pos.y - rest.y;
                d.z = node->pos.z - rest.z;
                mathutil_vec_normalize_len(&d);
                node->vel.x = ppc_fmadds(d.x, -0.001f, node->vel.x);
                node->vel.y = ppc_fmadds(d.y, -0.001f, node->vel.y);
                node->vel.z = ppc_fmadds(d.z, -0.001f, node->vel.z);
            }
            mathutil_mtx_stack_drop();
        }
        /* Every node: velocity = 0.55 * velocity + 0.4 * (pos - prev), plus the wind of accessory_get_wind times
         * 0.1 for a node on the floor (ACCESSORY_NODE_GROUND), 0.5 for the others. */
        node = acc->nodes;
        for (i = 0; i < acc->node_num; i++, node++) {
            accessory_get_wind(&wind);
            node->vel.x = node->vel.x * 0.55f;
            node->vel.y = node->vel.y * 0.55f;
            node->vel.z = node->vel.z * 0.55f;
            d.x = node->pos.x - node->prev.x;
            d.y = node->pos.y - node->prev.y;
            d.z = node->pos.z - node->prev.z;
            node->vel.x = ppc_fmadds(d.x, 0.4f, node->vel.x);
            node->vel.y = ppc_fmadds(d.y, 0.4f, node->vel.y);
            node->vel.z = ppc_fmadds(d.z, 0.4f, node->vel.z);
            if (node->flags & ACCESSORY_NODE_GROUND) {
                node->vel.x = ppc_fmadds(wind.x, 0.1f, node->vel.x);
                node->vel.y = ppc_fmadds(wind.y, 0.1f, node->vel.y);
                node->vel.z = ppc_fmadds(wind.z, 0.1f, node->vel.z);
            } else {
                node->vel.x = ppc_fmadds(wind.x, 0.5f, node->vel.x);
                node->vel.y = ppc_fmadds(wind.y, 0.5f, node->vel.y);
                node->vel.z = ppc_fmadds(wind.z, 0.5f, node->vel.z);
            }
        }
    }
}

/* The capes: integration with gravity; nodes below the floor (Y 0.01) are marked
 * ACCESSORY_NODE_GROUND and only slide (3% of their velocity). */
static void accessory_mant_step(Accessory* acc) {
    AccessoryNode* node = acc->nodes;
    u32 i;

    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & ACCESSORY_NODE_PINNED) {
            continue;
        }
        node->prev = node->pos;
        node->pos.y = (f32)(node->pos.y - 0.5 * (f64)ACC_G);
        node->vel.y = node->vel.y - ACC_G;
        if (node->pos.y < 0.01f) {
            node->flags |= ACCESSORY_NODE_GROUND;
            node->pos.x = ppc_fmadds(node->vel.x, 0.03f, node->pos.x);
            node->pos.y = ppc_fmadds(node->vel.y, 0.03f, node->pos.y);
            node->pos.z = ppc_fmadds(node->vel.z, 0.03f, node->pos.z);
        } else {
            node->flags &= ~ACCESSORY_NODE_GROUND;
            node->pos.x = node->pos.x + node->vel.x;
            node->pos.y = node->pos.y + node->vel.y;
            node->pos.z = node->pos.z + node->vel.z;
        }
    }
}

/* ARROW_MANT: gravity with a floor, the links, balls around the chest (bone 1), the head (16), the
 * upper arms (18, 23) and the forearms (19, 24) - fewer and larger ones for the third model set,
 * which also leaves the last quarter of the nodes out of them - then fluttering or wind, the normals
 * and the vertices. */
/* @orig main_rel 0x0010E3B4 */
void accessory_arrow_mant_update(Accessory* acc) {
    u32 cols;
    u32 first;
    s32 iters;
    s32 iter;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    cols = 13;
    if (acc->car->gma_index == 2) {
        cols = 7;
    }
    accessory_reset_if_requested(acc);
    accessory_mant_step(acc);
    accessory_place_pinned(acc);

    iters = 4;
    if (acc->car->gma_index == 2) {
        iters = 2;
    }
    for (iter = 0; iter < iters; iter++) {
        accessory_mant_solve_links(acc, (cols - 1) * 2);
        accessory_push_out_ball(acc, 0, 1, 0.115f, 0.142f);
        accessory_push_out_ball(acc, 0, 16, 0.0f, 0.131f);
        if (acc->car->gma_index == 2) {
            first = acc->node_num >> 2;
            accessory_push_out_ball(acc, first, 18, 0.08f, 0.15f);
            first = acc->node_num >> 2;
            accessory_push_out_ball(acc, first, 23, 0.08f, 0.15f);
            first = acc->node_num >> 2;
            accessory_push_out_ball(acc, first, 19, 0.08f, 0.15f);
            first = acc->node_num >> 2;
            accessory_push_out_ball(acc, first, 19, 0.2f, 0.2f);
            first = acc->node_num >> 2;
            accessory_push_out_ball(acc, first, 24, 0.08f, 0.15f);
            first = acc->node_num >> 2;
            accessory_push_out_ball(acc, first, 24, 0.2f, 0.2f);
        } else {
            accessory_push_out_ball(acc, 0, 18, 0.027f, 0.128f);
            accessory_push_out_ball(acc, 0, 18, 0.141f, 0.13f);
            accessory_push_out_ball(acc, 0, 23, 0.027f, 0.128f);
            accessory_push_out_ball(acc, 0, 23, 0.141f, 0.13f);
            accessory_push_out_ball(acc, 0, 19, 0.051f, 0.119f);
            accessory_push_out_ball(acc, 0, 19, 0.183f, 0.115f);
            accessory_push_out_ball(acc, 0, 19, 0.298f, 0.15f);
            accessory_push_out_ball(acc, 0, 24, 0.051f, 0.119f);
            accessory_push_out_ball(acc, 0, 24, 0.183f, 0.115f);
            accessory_push_out_ball(acc, 0, 24, 0.298f, 0.15f);
        }
    }

    accessory_mant_flutter(acc, cols);
    accessory_calc_normals(acc, cols);
    accessory_write_vertices(acc);
}

/* SHADOW_MANT / BOSS_MANT: a cape of rows of 9 nodes hanging from its pinned nodes (pinned first,
 * sorted by falling X; the first 9 nodes sorted by Z, then each row of free nodes); the free nodes of
 * row r (of R rows) get weight -(r + 1) / (R + 1). Links: neighbours in a row and in a column. */
static void accessory_mant9_init(Accessory* acc, s32 line) {
    AccessoryNode* node;
    AccessoryNode* row;
    AccessoryNode* a;
    AccessoryNode* b;
    f32 w;
    u32 rows;
    u32 r;
    u32 c;
    u32 k;
    u32 i;
    u32 j;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & 1) {
            node->flags = 0;
            node->weight = -1.0f;
        } else {
            node->flags = ACCESSORY_NODE_PINNED;
            node->weight = 0.0f;
        }
    }
    /* pinned nodes first */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags == 0 && b->flags != 0) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    /* each group by falling X */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags == b->flags && a->pos.x < b->pos.x) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    /* the first 9 nodes by Z */
    a = acc->nodes;
    for (i = 0; i < 9; i++, a++) {
        b = a + 1;
        for (j = i + 1; j < 9; j++, b++) {
            if (a->pos.z > b->pos.z) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }

    /* the first free node */
    row = acc->nodes;
    for (i = acc->node_num; i != 0; i--, row++) {
        if (row[0].flags != 0 && row[1].flags == 0) {
            break;
        }
    }
    row++;
    rows = (acc->node_num - (u32)(row - acc->nodes)) / 9;
    for (r = 0; r < rows; r++, row += 9) {
        w = -(f32)(r + 1);
        for (c = 0; c < 9; c++) {
            row[c].weight = w / (f32)(rows + 1);
        }
        a = row;
        for (i = 0; i < 9; i++, a++) {
            b = a + 1;
            for (j = i + 1; j < 9; j++, b++) {
                if (a->pos.z > b->pos.z) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        }
    }

    rows = acc->node_num / 9;
    acc->link_num = rows * 8 + (rows - 1) * 9;
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", line);
    k = 0;
    node = acc->nodes;
    for (i = 0; i < acc->node_num - 1; i++, node++) {
        if ((i + 1) % 9 != 0) {
            acc->links[k].a = node;
            acc->links[k].b = &node[1];
            acc->links[k].len2 = accessory_node_dist2(node, &node[1]);
            k++;
        }
    }
    node = acc->nodes;
    for (i = 0; i < acc->node_num - 9; i++, node++, k++) {
        acc->links[k].a = node;
        acc->links[k].b = &node[9];
        acc->links[k].len2 = accessory_node_dist2(node, &node[9]);
    }
}

/* Update: the free nodes take their step and fall (half a frame of gravity on the position). */
static void accessory_step_free(Accessory* acc) {
    AccessoryNode* node = acc->nodes;
    u32 i;

    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            node->prev = node->pos;
            node->pos.x = node->pos.x + node->vel.x;
            node->pos.y = node->pos.y + node->vel.y;
            node->pos.z = node->pos.z + node->vel.z;
            node->pos.y = (f32)(node->pos.y - ACC_G_HALF_D);
            node->vel.y = node->vel.y - ACC_G;
        }
    }
}

/* SHADOW_MANT / BOSS_MANT: the links (longer ones shortened); nodes below the floor (Y 0) are lifted
 * to 1e-5 and their link is set to its rest length. */
static void accessory_mant9_solve_links(Accessory* acc) {
    AccessoryLink* link = acc->links;
    AccessoryNode* a;
    AccessoryNode* b;
    u32 k;

    for (k = 0; k < acc->link_num; k++, link++) {
        a = link->a;
        b = link->b;
        if (a == NULL || b == NULL) {
            continue;
        }
        accessory_solve_link(link);
        if (a->pos.y < 0.0f || b->pos.y < 0.0f) {
            if (a->pos.y < 0.0f) {
                a->pos.y = 1e-5f;
            }
            if (b->pos.y < 0.0f) {
                b->pos.y = 1e-5f;
            }
            accessory_link_correct(link);
        }
    }
}

/* Update: the velocity becomes 80% of the old one plus 20% of this frame's movement plus half the
 * wind. */
static void accessory_damp_wind(Accessory* acc) {
    AccessoryNode* node = acc->nodes;
    Vec wind;
    u32 i;

    for (i = 0; i < acc->node_num; i++, node++) {
        accessory_get_wind(&wind);
        node->vel.x = (f32)(node->vel.x * 0.8);
        node->vel.y = (f32)(node->vel.y * 0.8);
        node->vel.z = (f32)(node->vel.z * 0.8);
        node->vel.x = (f32)(node->vel.x + 0.2 * (node->pos.x - node->prev.x));
        node->vel.y = (f32)(node->vel.y + 0.2 * (node->pos.y - node->prev.y));
        node->vel.z = (f32)(node->vel.z + 0.2 * (node->pos.z - node->prev.z));
        node->vel.x = (f32)(node->vel.x + 0.5 * wind.x);
        node->vel.y = (f32)(node->vel.y + 0.5 * wind.y);
        node->vel.z = (f32)(node->vel.z + 0.5 * wind.z);
    }
}

/* SHADOW_MANT / BOSS_MANT: fluttering (random pushes and two waves, stronger towards the middle or
 * the sides of a row of 9) when `flutter` is set; otherwise pulled back towards the rest shape during
 * 20 of every 60 frames and blown by the wind. */
static void accessory_mant9_flutter(Accessory* acc, s32 flutter) {
    AccessoryNode* node;
    MotBone* bone;
    Vec rest;
    Vec d;
    f32 k_mid;
    f32 k_edge;
    u32 col;
    u32 i;

    if (flutter) {
        node = acc->nodes;
        for (i = 0; i < acc->node_num; i++, node++) {
            node->vel.x = (f32)(node->vel.x * 0.8);
            col = i % 9;
            node->vel.y = (f32)(node->vel.y * 0.8);
            k_mid = 0.2f + 0.8f * (f32)(9 - col) / 9.0f;
            node->vel.z = (f32)(node->vel.z * 0.8);
            k_edge = 0.2f + 0.8f * (f32)col / 9.0f;
            node->vel.x = (f32)(node->vel.x + 0.2 * (node->pos.x - node->prev.x));
            node->vel.y = (f32)(node->vel.y + 0.2 * (node->pos.y - node->prev.y));
            node->vel.z = (f32)(node->vel.z + 0.2 * (node->pos.z - node->prev.z));
            node->vel.x = node->vel.x - k_mid * (0.0012f * ((f32)(s32)accessory_rand() / 32767.0f));
            node->vel.y = node->vel.y + k_mid * (0.0028f * ((f32)(s32)accessory_rand() / 32767.0f));
            node->vel.z =
                node->vel.z +
                k_mid * (0.0006f * mathutil_sin((s16)(s32)(-32768.0f +
                                                           65536.0f * (f32)((i + (u32)g_frame_counter) % 39) / 39.0f)));
            node->vel.z = node->vel.z + k_edge * (0.0012f * ((f32)(s32)accessory_rand() / 32767.0f));
            node->vel.y = node->vel.y + k_edge * (0.0023f * ((f32)(s32)accessory_rand() / 32767.0f));
            node->vel.x =
                node->vel.x +
                k_edge *
                    (0.0006f *
                     mathutil_sin((s16)(s32)(-32768.0f + 65536.0f * (f32)((i + (u32)g_frame_counter) % 29) / 29.0f)));
        }
    } else {
        if ((u32)g_frame_counter % 60 < 20) {
            bone = accessory_bone(acc);
            node = acc->nodes;
            for (i = 0; i < acc->node_num; i++, node++) {
                mathutil_mtxA_from_mtx(bone->mtx);
                mathutil_mtxA_tf_point(&node->rest, &rest);
                d.x = node->pos.x - rest.x;
                d.y = node->pos.y - rest.y;
                d.z = node->pos.z - rest.z;
                mathutil_vec_normalize_len(&d);
                node->vel.x = node->vel.x - 0.001f * d.x;
                node->vel.y = node->vel.y - 0.001f * d.y;
                node->vel.z = node->vel.z - 0.001f * d.z;
            }
        }
        accessory_damp_wind(acc);
    }
}

/* SHADOW_MANT */
/* @orig main_rel 0x00110008 */
void accessory_shadow_mant_init(Accessory* acc) { accessory_mant9_init(acc, 4277); }

/* SHADOW_MANT: gravity with a floor, the links and balls around the chest (bone 1), the head (16) and
 * the upper arms (18, 23) 4 times; it calms down with the motions "SEL_DEC" and "WIN_1ST" and
 * flutters otherwise. */
/* @orig main_rel 0x00110478 */
void accessory_shadow_mant_update(Accessory* acc) {
    u32 iter;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    accessory_step_free(acc);
    accessory_place_pinned(acc);

    for (iter = 0; iter < 4; iter++) {
        accessory_mant9_solve_links(acc);
        accessory_push_out_ball(acc, 0, 1, 0.115f, 0.142f);
        accessory_push_out_ball(acc, 0, 16, 0.0f, 0.131f);
        accessory_push_out_ball(acc, 0, 18, 0.027f, 0.128f);
        accessory_push_out_ball(acc, 0, 18, 0.141f, 0.13f);
        accessory_push_out_ball(acc, 0, 23, 0.027f, 0.128f);
        accessory_push_out_ball(acc, 0, 23, 0.141f, 0.13f);
    }

    if (strcmp(rob_anim_get_name(&acc->car->anim), "SEL_DEC") == 0 || strcmp(rob_anim_get_name(&acc->car->anim), "WIN_1ST") == 0) {
        accessory_mant9_flutter(acc, 0);
    } else {
        accessory_mant9_flutter(acc, 1);
    }
    accessory_calc_normals(acc, 9);
    accessory_write_vertices(acc);
}

/* BOSS_MANT */
/* @orig main_rel 0x00111510 */
void accessory_boss_mant_init(Accessory* acc) { accessory_mant9_init(acc, 4596); }

/* BOSS_MANT: like SHADOW_MANT with larger balls around the upper arms and balls around the forearms
 * (19, 24); it flutters with the motions "CAR_SEL", "SEL_WAIT_01" and "SEL_WAIT" and calms down
 * otherwise. */
/* @orig main_rel 0x00111980 */
void accessory_boss_mant_update(Accessory* acc) {
    u32 iter;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    accessory_step_free(acc);
    accessory_place_pinned(acc);

    for (iter = 0; iter < 4; iter++) {
        accessory_mant9_solve_links(acc);
        accessory_push_out_ball(acc, 0, 1, 0.115f, 0.142f);
        accessory_push_out_ball(acc, 0, 16, 0.0f, 0.131f);
        accessory_push_out_ball(acc, 0, 18, 0.027f, 0.148f);
        accessory_push_out_ball(acc, 0, 18, 0.141f, 0.17f);
        accessory_push_out_ball(acc, 0, 23, 0.027f, 0.148f);
        accessory_push_out_ball(acc, 0, 23, 0.141f, 0.17f);
        accessory_push_out_ball(acc, 0, 19, 0.051f, 0.119f);
        accessory_push_out_ball(acc, 0, 19, 0.183f, 0.115f);
        accessory_push_out_ball(acc, 0, 19, 0.298f, 0.1f);
        accessory_push_out_ball(acc, 0, 24, 0.051f, 0.119f);
        accessory_push_out_ball(acc, 0, 24, 0.183f, 0.115f);
        accessory_push_out_ball(acc, 0, 24, 0.298f, 0.1f);
    }

    if (strcmp(rob_anim_get_name(&acc->car->anim), "CAR_SEL") == 0 ||
        strcmp(rob_anim_get_name(&acc->car->anim), "SEL_WAIT_01") == 0 ||
        strcmp(rob_anim_get_name(&acc->car->anim), "SEL_WAIT") == 0) {
        accessory_mant9_flutter(acc, 1);
    } else {
        accessory_mant9_flutter(acc, 0);
    }
    accessory_calc_normals(acc, 9);
    accessory_write_vertices(acc);
}

/* BOSS_ERI: like the other collars, without the sine weights. */
/* @orig main_rel 0x00112F40 */
void accessory_boss_collar_init(Accessory* acc) {
    if (acc == NULL) {
        return;
    }
    accessory_collar_build(acc, 4912);
}

/* BOSS_ERI: gravity on Y, links, at most 0.02 from the rest positions. */
/* @orig main_rel 0x001132E4 */
void accessory_boss_collar_update(Accessory* acc) {
    AccessoryNode* node;
    AccessoryLink* link;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            node->prev = node->pos;
            node->pos.y = (f32)(node->pos.y + (node->vel.y - ACC_G_HALF_D));
            node->vel.y = node->vel.y - ACC_G;
        }
    }
    accessory_place_pinned(acc);

    link = acc->links;
    for (i = 0; i < acc->link_num; i++, link++) {
        accessory_solve_link(link);
    }
    accessory_limit_to_rest(acc, 0.02f);
    accessory_update_velocities(acc);
    accessory_write_vertices(acc);
}

/* GUSTER_JACKET_O: a cloth of rows of 13 nodes (9 for the third model set): sorted by falling X,
 * each row by Z, then by Y (falling in front, rising behind); the free node in column c of row r (of
 * R rows) gets weight -(r + 1) / R * (1 - 0.8 sin(c * 32768 / 12)). Links: neighbours in a row and in
 * a column. */
/* @orig main_rel 0x001137E4 */
void accessory_guster_jacket_init(Accessory* acc) {
    AccessoryNode* node;
    AccessoryNode* row;
    AccessoryNode* a;
    AccessoryNode* b;
    u32 cols;
    u32 rows;
    u32 r;
    u32 c;
    u32 k;
    u32 i;
    u32 j;

    if (acc == NULL) {
        return;
    }
    cols = 13;
    if (acc->car->gma_index == 2) {
        cols = 9;
    }
    accessory_build_nodes(acc);

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & 1) {
            node->flags = 0;
            node->weight = -1.0f;
        } else {
            node->flags = ACCESSORY_NODE_PINNED;
            node->weight = 0.0f;
        }
    }
    /* all nodes by falling X */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->pos.x < b->pos.x) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    /* each row by Z */
    rows = acc->node_num / cols;
    row = acc->nodes;
    for (r = 0; r < rows; r++, row += cols) {
        a = row;
        for (i = 0; i < cols; i++, a++) {
            b = a + 1;
            for (j = i + 1; j < cols; j++, b++) {
                if (a->pos.z > b->pos.z) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        }
    }
    /* each row by Y: falling where both are in front (Z > 0), rising where both are not */
    row = acc->nodes;
    for (r = 0; r < rows; r++, row += cols) {
        a = row;
        for (i = 0; i < cols; i++, a++) {
            b = a + 1;
            for (j = i + 1; j < cols; j++, b++) {
                if (a->pos.z > 0.0f && b->pos.z > 0.0f && a->pos.y < b->pos.y) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                } else if (a->pos.z <= 0.0f && b->pos.z <= 0.0f && a->pos.y > b->pos.y) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        }
    }

    rows = acc->node_num / cols;
    row = acc->nodes;
    for (r = 0; r < rows; r++, row += cols) {
        node = row;
        for (c = 0; c < cols; c++, node++) {
            if (node->flags & ACCESSORY_NODE_PINNED) {
                node->weight = 0.0f;
            } else {
                s32 angle = (s32)(32768.0f * (f32)c / 12.0f);
                node->weight = (f32)(r + 1) / (f32)rows;
                node->weight = (f32)(node->weight * -(1.0 - 0.8 * mathutil_sin(angle)));
            }
        }
    }

    rows = acc->node_num / cols;
    acc->link_num = rows * (cols - 1) + (rows - 1) * cols;
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", 5182);
    k = 0;
    node = acc->nodes;
    for (i = 0; i < acc->node_num - 1; i++, node++) {
        if ((i + 1) % cols != 0) {
            acc->links[k].a = node;
            acc->links[k].b = &node[1];
            acc->links[k].len2 = accessory_node_dist2(node, &node[1]);
            k++;
        }
    }
    node = acc->nodes;
    for (i = 0; i < acc->node_num - cols; i++, node++, k++) {
        acc->links[k].a = node;
        acc->links[k].b = &node[cols];
        acc->links[k].len2 = accessory_node_dist2(node, &node[cols]);
    }
}

/* GUSTER_JACKET_O: gravity, the links in the order of falling weight sums, spheres around the chest
 * (bone 1), the head (16), the upper arms (18, 23) and the forearms (19, 24) (4 times; twice and with
 * other spheres for the model sets 2 and 3), then damping and wind. */
/* @orig main_rel 0x00113C58 */
void accessory_guster_jacket_update(Accessory* acc) {
    AccessoryLink** order;
    AccessoryLink* link;
    AccessoryNode* a;
    AccessoryNode* b;
    f32* keys;
    Vec d;
    f32 t;
    f32 key;
    u32 iters;
    u32 iter;
    u32 i;
    u32 j;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    /* Free nodes take their step (accessory_step_free); the pinned ones follow the bone. */
    accessory_step_free(acc);
    accessory_place_pinned(acc);

    /* port: the console allocates 4 bytes per pointer */
    order = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink*), "accessory.c", 5244);
    keys = alloc_calloc(g_main_heap, acc->link_num * sizeof(f32), "accessory.c", 5245);
    /* The links sorted by the sum of their two weights, largest first (order / keys, freed below). */
    link = acc->links;
    for (i = 0; i < acc->link_num; i++, link++) {
        keys[i] = link->a->weight + link->b->weight;
        order[i] = link;
    }
    for (i = 0; i < acc->link_num; i++) {
        for (j = i; j < acc->link_num; j++) {
            if (keys[i] < keys[j]) {
                key = keys[i];
                keys[i] = keys[j];
                keys[j] = key;
                link = order[i];
                order[i] = order[j];
                order[j] = link;
            }
        }
    }

    /* 2 rounds for gma_index 2 and 3, 4 otherwise: each pulls the too-long links back in the sorted order
     * (accessory_mant_correct), then pushes the free nodes out of the spheres on the bones. */
    if (acc->car->gma_index == 2 || acc->car->gma_index == 3) {
        iters = 2;
    } else {
        iters = 4;
    }
    for (iter = 0; iter < iters; iter++) {
        for (i = 0; i < acc->link_num; i++) {
            link = order[i];
            a = link->a;
            b = link->b;
            if (a == NULL || b == NULL) {
                continue;
            }
            d.x = a->pos.x - b->pos.x;
            d.y = a->pos.y - b->pos.y;
            d.z = a->pos.z - b->pos.z;
            t = ppc_len2(d.x, d.y, d.z);
            if (t - 1e-4f > link->len2) {
                accessory_mant_correct(a, b, link->len2, &d, &t);
            }
        }
        if (acc->car->gma_index == 2 || acc->car->gma_index == 3) {
            accessory_push_out_sphere(acc, 1, 0.12f, 0.115f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 16, 0.12f, 0.0f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 18, 0.07f, -0.037f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 18, 0.09f, 0.077f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 18, 0.112f, 0.18f, -0.013f, 0.0f);
            accessory_push_out_sphere(acc, 23, 0.07f, -0.037f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 23, 0.09f, 0.077f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 23, 0.112f, 0.18f, -0.013f, 0.0f);
            accessory_push_out_sphere(acc, 19, 0.069f, 0.051f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 19, 0.065f, 0.183f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 24, 0.069f, 0.051f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 24, 0.065f, 0.183f, 0.0f, 0.0f);
        } else {
            accessory_push_out_sphere(acc, 1, 0.1f, 0.115f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 16, 0.1f, 0.0f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 16, 0.1f, 0.049f, -0.002f, 0.021f);
            accessory_push_out_sphere(acc, 16, 0.1f, 0.049f, -0.002f, -0.021f);
            accessory_push_out_sphere(acc, 18, 0.06f, -0.037f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 18, 0.07f, 0.027f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 18, 0.075f, 0.077f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 18, 0.085f, 0.119f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 18, 0.092f, 0.18f, -0.013f, 0.0f);
            accessory_push_out_sphere(acc, 23, 0.06f, -0.037f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 23, 0.07f, 0.027f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 23, 0.075f, 0.077f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 23, 0.085f, 0.119f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 23, 0.092f, 0.18f, -0.013f, 0.0f);
            accessory_push_out_sphere(acc, 19, 0.059f, 0.051f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 19, 0.059f, 0.115f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 19, 0.055f, 0.183f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 24, 0.059f, 0.051f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 24, 0.059f, 0.115f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 24, 0.055f, 0.183f, 0.0f, 0.0f);
        }
    }

    /* The sort arrays are freed; then damping and wind (accessory_damp_wind) and the vertices. */
    if (order != NULL) {
        alloc_free(g_main_heap, order, "accessory.c", 5368);
    }
    if (keys != NULL) {
        alloc_free(g_main_heap, keys, "accessory.c", 5369);
    }
    accessory_damp_wind(acc);
    accessory_write_vertices(acc);
}

/* The scarves and belts: a cloth of rows of 5 nodes (sorted by X - rising for GOROH and DAIGOROH,
 * falling otherwise - and each row by Z); row r (of R) gets weight -r / (R - 1). Links: neighbours in
 * a row and in a column. */
/* @orig main_rel 0x001145C8 */
void accessory_scarf_init(Accessory* acc) {
    AccessoryNode* node;
    AccessoryNode* row;
    AccessoryNode* a;
    AccessoryNode* b;
    f32 w;
    u32 rows;
    u32 r;
    u32 k;
    u32 i;
    u32 j;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    accessory_init_weights(acc);

    /* An exchange sort over pos.x: rising X for car->model 4 and 35 (GOROH, DAIGOROH), falling X for the
     * other pilots. */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        if (acc->car->model == 4 || acc->car->model == 35) {
            for (j = i + 1; j < acc->node_num; j++, b++) {
                if (a->pos.x > b->pos.x) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        } else {
            for (j = i + 1; j < acc->node_num; j++, b++) {
                if (a->pos.x < b->pos.x) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        }
    }

    /* Rows of 5 consecutive nodes: each node of row r, pinned or free, gets weight -r / (rows - 1) (with rows > 1:
     * 0 for the first row, -1 for the last), and each row is sorted by rising Z. */
    rows = acc->node_num / 5;
    row = acc->nodes;
    for (r = 0; r < rows; r++, row += 5) {
        w = -(f32)r / (f32)(rows - 1);
        row[0].weight = w;
        row[1].weight = w;
        row[2].weight = w;
        row[3].weight = w;
        row[4].weight = w;
        a = row;
        for (i = 0; i < 5; i++, a++) {
            b = a + 1;
            for (j = i + 1; j < 5; j++, b++) {
                if (a->pos.z > b->pos.z) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        }
    }

    /* Links: neighbours inside a row, then node i to node i + 5 (the next row) for i < node_num - 5; link_num =
     * rows * 4 + (rows - 1) * 5 is their count when node_num is a multiple of 5. */
    rows = acc->node_num / 5;
    acc->link_num = rows * 4 + (rows - 1) * 5;
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", 5475);
    k = 0;
    node = acc->nodes;
    for (i = 0; i < acc->node_num - 1; i++, node++) {
        if ((i + 1) % 5 != 0) {
            acc->links[k].a = node;
            acc->links[k].b = &node[1];
            acc->links[k].len2 = accessory_node_dist2(node, &node[1]);
            k++;
        }
    }
    node = acc->nodes;
    for (i = 0; i < acc->node_num - 5; i++, node++, k++) {
        acc->links[k].a = node;
        acc->links[k].b = &node[5];
        acc->links[k].len2 = accessory_node_dist2(node, &node[5]);
    }
}

/* The belts of GOROH and DAIGOROH: the first 10 free nodes are pulled 76% of the way back to their
 * rest positions. */
static void accessory_belt_pull(Accessory* acc) {
    AccessoryNode* node = acc->nodes;
    MotBone* bone = accessory_bone(acc);
    Vec rest;
    u32 i;

    for (i = 0; i < 10; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &rest);
            node->pos.x = node->pos.x + (f32)(0.76 * (rest.x - node->pos.x));
            node->pos.y = node->pos.y + (f32)(0.76 * (rest.y - node->pos.y));
            node->pos.z = node->pos.z + (f32)(0.76 * (rest.z - node->pos.z));
        }
    }
}

/* The scarves and belts: gravity, links and the spheres of the pilot (by SelCar.model) 4 times, then
 * damping and wind (random flutter for some pilots). */
/* @orig main_rel 0x0011492C */
void accessory_scarf_update(Accessory* acc) {
    AccessoryNode* node;
    AccessoryLink* link;
    Vec wind;
    s32 model;
    u32 iter;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    accessory_step_free(acc);
    accessory_place_pinned(acc);

    for (iter = 0; iter < 4; iter++) {
        link = acc->links;
        for (i = 0; i < acc->link_num; i++, link++) {
            accessory_solve_link(link);
        }
        model = acc->car->model;
        if (model == 2) {
            /* STEWART */
            accessory_push_out_sphere(acc, 1, 0.09f, 0.115f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 1, 0.074f, 0.117f, 0.0f, -0.048f);
            accessory_push_out_sphere(acc, 1, 0.074f, 0.117f, 0.0f, 0.048f);
            accessory_push_out_sphere(acc, 13, 0.032f, 0.066f, -0.02f, 0.0f);
            accessory_push_out_sphere(acc, 13, 0.032f, 0.099f, -0.02f, 0.0f);
            accessory_push_out_sphere(acc, 13, 0.032f, 0.133f, -0.02f, 0.0f);
            accessory_push_out_sphere(acc, 8, 0.032f, 0.066f, -0.05f, 0.0f);
            accessory_push_out_sphere(acc, 8, 0.032f, 0.099f, -0.05f, 0.0f);
            accessory_push_out_sphere(acc, 8, 0.032f, 0.133f, -0.05f, 0.0f);
        } else if (model == 36) {
            /* PRISIA */
            accessory_push_out_sphere(acc, 1, 0.071f, 0.095f, -0.009f, 0.006f);
            accessory_push_out_sphere(acc, 12, 0.045f, 0.0f, 0.0f, 0.0f);
        } else if (model == 33 || model == 42 || model == 43) {
            /* DAI, SAN, GEN */
            accessory_push_out_sphere(acc, 1, 0.1f, 0.044f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 1, 0.072f, 0.097f, -0.015f, 0.114f);
        } else if (model == 41) {
            /* GOMA */
            accessory_push_out_sphere(acc, 1, 0.311f, 0.039f, -0.221f, 0.0f);
        } else if (model == 21) {
            /* SHIO */
            accessory_push_out_sphere(acc, 1, 0.538f, 0.081f, -0.47f, 0.0f);
        } else if (model == 24) {
            /* BLOOD */
            accessory_push_out_sphere(acc, 1, 0.084f, 0.105f, -0.02f, 0.031f);
            accessory_push_out_sphere(acc, 1, 0.084f, 0.106f, -0.02f, -0.031f);
            accessory_push_out_sphere(acc, 12, 0.1f, 0.0f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 7, 0.1f, 0.0f, 0.0f, 0.0f);
        } else if (model == 4) {
            /* GOROH */
            accessory_belt_pull(acc);
            accessory_push_out_sphere(acc, 16, 0.141f, 0.047f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 18, 0.108f, 0.0f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 18, 0.106f, 0.051f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 18, 0.105f, 0.086f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 23, 0.108f, 0.0f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 23, 0.106f, 0.051f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 23, 0.105f, 0.086f, 0.0f, 0.0f);
        } else if (model == 35) {
            /* DAIGOROH */
            accessory_belt_pull(acc);
            accessory_push_out_sphere(acc, 16, 0.068f, 0.049f, 0.003f, 0.0f);
            accessory_push_out_sphere(acc, 18, 0.066f, 0.0f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 18, 0.06f, 0.07f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 23, 0.066f, 0.0f, 0.0f, 0.0f);
            accessory_push_out_sphere(acc, 23, 0.06f, 0.07f, 0.0f, 0.0f);
        }
    }

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        accessory_get_wind(&wind);
        node->vel.x = (f32)(node->vel.x * 0.8);
        node->vel.y = (f32)(node->vel.y * 0.8);
        node->vel.z = (f32)(node->vel.z * 0.8);
        node->vel.x = (f32)(node->vel.x + 0.2 * (node->pos.x - node->prev.x));
        node->vel.y = (f32)(node->vel.y + 0.2 * (node->pos.y - node->prev.y));
        node->vel.z = (f32)(node->vel.z + 0.2 * (node->pos.z - node->prev.z));
        model = acc->car->model;
        if (model == 4 || model == 35) {
            node->vel.x = (f32)(node->vel.x + fabs(wind.x) * ((f32)(s32)accessory_rand() / 32767.0f));
            node->vel.y = node->vel.y + 0.0035f * ((f32)(s32)accessory_rand() / 32767.0f);
            node->vel.z = (f32)(node->vel.z + fabs(wind.z) * ((f32)(s32)accessory_rand() / 32767.0f));
        } else if (model == 21 || model == 33 || (u32)(model - 41) <= 2 || model == 36) {
            node->vel.x = node->vel.x + 0.001f * ((f32)(s32)accessory_rand() / 32767.0f);
            node->vel.y = node->vel.y + 0.0041f * ((f32)(s32)accessory_rand() / 32767.0f);
            (void)accessory_rand();
            node->vel.z = node->vel.z + 0.0f;
        } else {
            node->vel.x = (f32)(node->vel.x + 0.5 * wind.x);
            node->vel.y = (f32)(node->vel.y + 0.5 * wind.y);
            node->vel.z = (f32)(node->vel.z + 0.5 * wind.z);
        }
    }
    accessory_write_vertices(acc);
}

/* KATE_EARRING_R/L: no links; the pinned nodes keep zero X / Z velocity. */
/* @orig main_rel 0x001154D0 */
void accessory_earring_init(Accessory* acc) {
    AccessoryNode* node;
    u32 i;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & 1) {
            node->flags = 0;
            node->weight = -1.0f;
        } else {
            node->flags = ACCESSORY_NODE_PINNED;
            node->weight = 0.0f;
            node->vel.x = 0.0f;
            node->vel.z = 0.0f;
        }
    }
}

/* KATE_EARRING_R/L: the earring swings as a rigid body about its (last) pinned node: the free nodes
 * move freely under a weak gravity, then the whole earring is turned from its rest shape so that it
 * points at the centroid they reached. */
/* @orig main_rel 0x00115560 */
void accessory_earring_update(Accessory* acc) {
    GmaSkinVtx* vtx;
    AccessoryNode* node;
    AccessoryNode* pivot;
    MotBone* bone;
    Quaternion q;
    Vec sum;
    Vec sum_rest;
    Vec rest;
    Mtx rot;
    u32 count;
    u32 i;
    u32 j;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    vtx = avdisp_get_skin_vtxs(acc->model);

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            node->prev = node->pos;
            node->pos.x = node->pos.x + node->vel.x;
            node->pos.y = node->pos.y + node->vel.y;
            node->pos.z = node->pos.z + node->vel.z;
            /* half of and a whole frame of 2.94 / 3600 */
            node->pos.y = (f32)(node->pos.y - 0x1.ac2b258bf258cp-12);
            node->vel.y = (f32)(node->vel.y - 0x1.ac2b258bf258cp-11);
        }
    }

    pivot = acc->nodes; /* port: unset in the original when there is no pinned node */
    bone = accessory_bone(acc);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & ACCESSORY_NODE_PINNED) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &node->pos);
            pivot = node;
        }
    }

    sum_rest.x = 0.0f;
    sum_rest.y = 0.0f;
    sum_rest.z = 0.0f;
    sum = sum_rest;
    count = 0;
    mathutil_mtxA_from_mtx(accessory_bone(acc)->mtx);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            count++;
            sum.x = sum.x + node->pos.x;
            sum.y = sum.y + node->pos.y;
            sum.z = sum.z + node->pos.z;
            mathutil_mtxA_tf_point(&node->rest, &rest);
            sum_rest.x = sum_rest.x + rest.x;
            sum_rest.y = sum_rest.y + rest.y;
            sum_rest.z = sum_rest.z + rest.z;
        }
    }
    sum.x = sum.x / (f32)count;
    sum.y = sum.y / (f32)count;
    sum.z = sum.z / (f32)count;
    sum_rest.x = sum_rest.x / (f32)count;
    sum_rest.y = sum_rest.y / (f32)count;
    sum_rest.z = sum_rest.z / (f32)count;
    sum.x = sum.x - pivot->pos.x;
    sum.y = sum.y - pivot->pos.y;
    sum.z = sum.z - pivot->pos.z;
    sum_rest.x = sum_rest.x - pivot->pos.x;
    sum_rest.y = sum_rest.y - pivot->pos.y;
    sum_rest.z = sum_rest.z - pivot->pos.z;
    mathutil_vec_normalize_len(&sum);
    mathutil_vec_normalize_len(&sum_rest);
    mathutil_quat_from_dirs(&q, &sum_rest, &sum);
    mathutil_mtxA_from_quat(&q);
    mathutil_mtxA_to_mtx(rot);

    mathutil_mtxA_from_mtx(accessory_bone(acc)->mtx);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            mathutil_mtxA_tf_point(&node->rest, &node->pos);
        }
    }
    mathutil_mtxA_from_identity();
    mathutil_mtxA_translate(&pivot->pos);
    mathutil_mtxA_mult_right(rot);
    mathutil_mtxA_translate_xyz(-pivot->pos.x, -pivot->pos.y, -pivot->pos.z);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            mathutil_mtxA_tf_point(&node->pos, &node->pos);
        }
    }

    accessory_damp_wind(acc);

    mathutil_mtxA_from_mtx(accessory_bone(acc)->mtx);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        for (j = 0; j < node->vtx_num; j++) {
            mathutil_mtxA_rigid_inv_tf_point(&node->pos, &vtx[node->vtx[j]].pos);
        }
    }
}

/* ------------------------------------------------------------------------------------------------
 * Helpers of the later kinds (inlined in the original)
 * --------------------------------------------------------------------------------------------- */

/* Init: moves the pinned nodes in front of the free ones. */
static void accessory_sort_pinned_first(Accessory* acc) {
    AccessoryNode* a = acc->nodes;
    AccessoryNode* b;
    u32 i;
    u32 j;

    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (!(a->flags & ACCESSORY_NODE_PINNED) && (b->flags & ACCESSORY_NODE_PINNED)) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
}

/* Update: the free nodes of a node list take their step and fall (like accessory_step_free). */
static void accessory_step_list(AccessoryNode* node, u32 num) {
    u32 i;

    for (i = 0; i < num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            node->prev = node->pos;
            node->pos.x = node->pos.x + node->vel.x;
            node->pos.y = node->pos.y + node->vel.y;
            node->pos.z = node->pos.z + node->vel.z;
            node->pos.y = (f32)(node->pos.y - ACC_G_HALF_D);
            node->vel.y = node->vel.y - ACC_G;
        }
    }
}

/* Update: the pinned nodes of a node list follow `bone` (without the matrix stack). */
static void accessory_place_pinned_list(AccessoryNode* node, u32 num, MotBone* bone) {
    u32 i;

    for (i = 0; i < num; i++, node++) {
        if (node->flags & ACCESSORY_NODE_PINNED) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &node->pos);
        }
    }
}

/* Update (the kinds with extra nodes): the reset requested by ACCESSORY_FLAG_RESET puts the nodes and
 * the extra nodes at their rest positions. */
static void accessory_reset_with_extra(Accessory* acc) {
    AccessoryNode* node;
    MotBone* bone;
    u32 i;

    if (acc->flags & ACCESSORY_FLAG_RESET) {
        acc->flags &= ~ACCESSORY_FLAG_RESET;
        bone = accessory_bone(acc);
        node = acc->nodes;
        for (i = 0; i < acc->node_num; i++, node++) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &node->pos);
        }
        node = acc->extra;
        for (i = 0; i < acc->extra_num; i++, node++) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &node->pos);
        }
    }
}

/* Update (the kinds with extra nodes): velocity of the extra nodes = this frame's movement, 90%
 * sideways, 80% upwards. */
static void accessory_extra_velocities(Accessory* acc) {
    AccessoryNode* extra = acc->extra;
    u32 i;

    for (i = 0; i < acc->extra_num; i++, extra++) {
        extra->vel.x = extra->pos.x - extra->prev.x;
        extra->vel.y = extra->pos.y - extra->prev.y;
        extra->vel.z = extra->pos.z - extra->prev.z;
        extra->vel.x = extra->vel.x * 0.9f;
        extra->vel.z = extra->vel.z * 0.9f;
        if (extra->vel.y > 0.0f) {
            extra->vel.y = extra->vel.y * 0.8f;
        }
    }
}

/* Update: the velocity becomes 80% of the old one plus 20% of this frame's movement (no wind). */
static void accessory_damp(Accessory* acc) {
    AccessoryNode* node = acc->nodes;
    u32 i;

    for (i = 0; i < acc->node_num; i++, node++) {
        node->vel.x = (f32)(node->vel.x * 0.8);
        node->vel.y = (f32)(node->vel.y * 0.8);
        node->vel.z = (f32)(node->vel.z * 0.8);
        node->vel.x = (f32)(node->vel.x + 0.2 * (node->pos.x - node->prev.x));
        node->vel.y = (f32)(node->vel.y + 0.2 * (node->pos.y - node->prev.y));
        node->vel.z = (f32)(node->vel.z + 0.2 * (node->pos.z - node->prev.z));
    }
}

/* Moves the two nodes of a link (d = a - b, *t its squared length) to its rest length in the ratio of
 * their weights, like accessory_link_apply; *t is replaced by the correction factor. */
static void accessory_link_apply_t(AccessoryNode* a, AccessoryNode* b, f32 len2, Vec* d, f32* t) {
    f32 inv;
    f32 rest;
    f32 k;
    f32 wa;
    f32 wb;

    inv = mathutil_rsqrt_and_sqrt(*t, t);
    rest = mathutil_sqrt(len2);
    *t = inv * (*t - rest);
    d->x = d->x * *t;
    d->y = d->y * *t;
    d->z = d->z * *t;
    k = 1.0f / (a->weight + b->weight);
    wa = a->weight * k;
    wb = b->weight * k;
    a->pos.x = a->pos.x - d->x * wa;
    a->pos.y = a->pos.y - d->y * wa;
    a->pos.z = a->pos.z - d->z * wa;
    b->pos.x = b->pos.x + d->x * wb;
    b->pos.y = b->pos.y + d->y * wb;
    b->pos.z = b->pos.z + d->z * wb;
}

/* JODY_HAIR: turns the free nodes rigidly about `pivot`: their rest shape (placed with `base`) is
 * rotated so that its centroid points where the centroid of the moved nodes is. */
static void accessory_swing_rigid(Accessory* acc, AccessoryNode* pivot, const Mtx base) {
    AccessoryNode* node;
    Quaternion q;
    Vec sum;
    Vec sum_rest;
    Vec rest;
    Mtx rot;
    u32 count;
    u32 i;

    /* The centroid of the free nodes and the centroid of their rest points (placed with `base`), each as a unit
     * direction from the pivot. */
    sum_rest.x = 0.0f;
    sum_rest.y = 0.0f;
    sum_rest.z = 0.0f;
    sum = sum_rest;
    count = 0;
    mathutil_mtxA_from_mtx(base);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            count++;
            sum.x = sum.x + node->pos.x;
            sum.y = sum.y + node->pos.y;
            sum.z = sum.z + node->pos.z;
            mathutil_mtxA_tf_point(&node->rest, &rest);
            sum_rest.x = sum_rest.x + rest.x;
            sum_rest.y = sum_rest.y + rest.y;
            sum_rest.z = sum_rest.z + rest.z;
        }
    }
    sum.x = sum.x / (f32)count;
    sum.y = sum.y / (f32)count;
    sum.z = sum.z / (f32)count;
    sum_rest.x = sum_rest.x / (f32)count;
    sum_rest.y = sum_rest.y / (f32)count;
    sum_rest.z = sum_rest.z / (f32)count;
    sum.x = sum.x - pivot->pos.x;
    sum.y = sum.y - pivot->pos.y;
    sum.z = sum.z - pivot->pos.z;
    sum_rest.x = sum_rest.x - pivot->pos.x;
    sum_rest.y = sum_rest.y - pivot->pos.y;
    sum_rest.z = sum_rest.z - pivot->pos.z;
    mathutil_vec_normalize_len(&sum);
    mathutil_vec_normalize_len(&sum_rest);
    /* rot: the rotation that turns the rest direction onto the moved one (mathutil_quat_from_dirs). */
    mathutil_quat_from_dirs(&q, &sum_rest, &sum);
    mathutil_mtxA_from_quat(&q);
    mathutil_mtxA_to_mtx(rot);

    /* The free nodes are put on their rest points, then turned by rot about the pivot. */
    mathutil_mtxA_from_mtx(base);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            mathutil_mtxA_tf_point(&node->rest, &node->pos);
        }
    }
    mathutil_mtxA_from_identity();
    mathutil_mtxA_translate(&pivot->pos);
    mathutil_mtxA_mult_right(rot);
    mathutil_mtxA_translate_xyz(-pivot->pos.x, -pivot->pos.y, -pivot->pos.z);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            mathutil_mtxA_tf_point(&node->pos, &node->pos);
        }
    }
}

/* JODY_HAIR: three spheres of the chest (bone 1) and the upper arms (bones 7, 12) push the hair out. */
static void accessory_jody_hair_push_out(Accessory* acc) {
    accessory_push_out_sphere_body(acc, 1, 0.088f, 0.124f, 0.0f, 0.0f);
    accessory_push_out_sphere_body(acc, 1, 0.083f, 0.064f, 0.0f, 0.0f);
    accessory_push_out_sphere_body(acc, 1, 0.078f, 0.016f, 0.0f, 0.0f);
    accessory_push_out_sphere_group(acc, 7, 0.045f, 0.0f, 0.0f, 0.0f);
    accessory_push_out_sphere_group(acc, 7, 0.037f, 0.03f, 0.0f, 0.0f);
    accessory_push_out_sphere_group(acc, 7, 0.037f, 0.06f, 0.0f, 0.0f);
    accessory_push_out_sphere_group(acc, 7, 0.037f, 0.09f, 0.0f, 0.0f);
    accessory_push_out_sphere_group(acc, 12, 0.045f, 0.0f, 0.0f, 0.0f);
    accessory_push_out_sphere_group(acc, 12, 0.037f, 0.03f, 0.0f, 0.0f);
    accessory_push_out_sphere_group(acc, 12, 0.037f, 0.06f, 0.0f, 0.0f);
    accessory_push_out_sphere_group(acc, 12, 0.037f, 0.09f, 0.0f, 0.0f);
}

/* ------------------------------------------------------------------------------------------------
 * Init and update functions of the kinds (part 2)
 * --------------------------------------------------------------------------------------------- */

/* JODY_HAIR_A_U .. JODY_HAIR_I: here the nodes of the vertices with flag bit 0 follow the bone (weight
 * -1), the others are free (weight 0, no X / Z velocity). */
/* @orig main_rel 0x00115B58 */
void accessory_jody_hair_u_init(Accessory* acc) {
    AccessoryNode* node;
    u32 i;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & 1) {
            node->flags = ACCESSORY_NODE_PINNED;
            node->weight = -1.0f;
        } else {
            node->flags = 0;
            node->weight = 0.0f;
            node->vel.x = 0.0f;
            node->vel.z = 0.0f;
        }
    }
}

/* JODY_HAIR_A_U .. JODY_HAIR_I (not on the winning screen): the free nodes fall freely, then the strand
 * swings rigidly about its (last) pinned node towards where they went; at most 0.06 from the rest
 * positions, pushed out of the chest and the upper arms, damped. The centroid of all nodes is kept
 * for the JODY_HAIR_*_B. */
/* @orig main_rel 0x00115BE8 */
void accessory_jody_hair_u_update(Accessory* acc) {
    AccessoryNode* node;
    AccessoryNode* pivot;
    MotBone* bone;
    Vec sum;
    u32 count;
    u32 i;

    if (g_game_submode == SMD_WIN_WINNING) {
        return;
    }
    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_step_free(acc);

    pivot = acc->nodes; /* port: unset in the original when there is no pinned node */
    bone = accessory_bone(acc);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & ACCESSORY_NODE_PINNED) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &node->pos);
            pivot = node;
        }
    }
    accessory_swing_rigid(acc, pivot, accessory_bone(acc)->mtx);

    sum.x = 0.0f;
    sum.y = 0.0f;
    sum.z = 0.0f;
    count = 0;
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        count++;
        sum.x = sum.x + node->pos.x;
        sum.y = sum.y + node->pos.y;
        sum.z = sum.z + node->pos.z;
    }
    s_accessory_hair_center.x = sum.x / (f32)count;
    s_accessory_hair_center.y = sum.y / (f32)count;
    s_accessory_hair_center.z = sum.z / (f32)count;

    accessory_limit_to_rest(acc, 0.06f);
    accessory_jody_hair_push_out(acc);
    accessory_damp(acc);
    accessory_write_vertices(acc);
}

/* JODY_HAIR_A_B .. JODY_HAIR_F_B: like JODY_HAIR_*_U. */
/* @orig main_rel 0x001166EC */
void accessory_jody_hair_b_init(Accessory* acc) {
    AccessoryNode* node;
    u32 i;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & 1) {
            node->flags = ACCESSORY_NODE_PINNED;
            node->weight = -1.0f;
        } else {
            node->flags = 0;
            node->weight = 0.0f;
            node->vel.x = 0.0f;
            node->vel.z = 0.0f;
        }
    }
}

/* JODY_HAIR_A_B .. JODY_HAIR_F_B (not on the winning screen): like JODY_HAIR_*_U, but the strand hangs
 * from the centroid of the last JODY_HAIR_*_U: its first pinned node is put there (and its rest shape
 * moved with it), and it may move 0.1 from the rest positions. */
/* @orig main_rel 0x0011677C */
void accessory_jody_hair_b_update(Accessory* acc) {
    AccessoryNode* node;
    AccessoryNode* pivot;
    MotBone* bone;
    Mtx base = {{0.0f}}; /* port: unset in the original when there is no pinned node */
    u32 i;

    if (g_game_submode == SMD_WIN_WINNING) {
        return;
    }
    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_step_free(acc);

    pivot = acc->nodes; /* port: unset in the original when there is no pinned node */
    bone = accessory_bone(acc);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & ACCESSORY_NODE_PINNED) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &node->pos);
            /* the bone's placement, moved so that this node lies on the centroid of JODY_HAIR_*_U */
            mathutil_mtxA_from_identity();
            mathutil_mtxA_translate(&s_accessory_hair_center);
            mathutil_mtxA_translate_xyz(-node->pos.x, -node->pos.y, -node->pos.z);
            mathutil_mtxA_mult_right(bone->mtx);
            mathutil_mtxA_to_mtx(base);
            pivot = node;
            node->pos = s_accessory_hair_center;
            break;
        }
    }
    accessory_swing_rigid(acc, pivot, base);

    accessory_limit_to_rest(acc, 0.1f);
    accessory_jody_hair_push_out(acc);
    accessory_damp(acc);
    accessory_write_vertices(acc);
}

/* JACK_HAIR_A_L .. JACK__HAIR_MID: strands of 3 nodes (4 for JACK__HAIR_MID) behind the pinned ones
 * (pinned first, each group sorted by Z); the free nodes of strand i get weight -i / strands, the node
 * after the last strand -1. */
/* @orig main_rel 0x001171B8 */
void accessory_jack_hair_init(Accessory* acc) {
    f32 w;
    u32 cols;
    u32 strands;
    u32 idx;
    u32 i;
    u32 j;

    if (acc == NULL) {
        return;
    }
    cols = (strstr(s_accessory_names[acc->kind], "JACK__HAIR_MID_vtx") != NULL) + 3;
    accessory_build_nodes(acc);
    accessory_init_weights(acc);
    accessory_sort_pinned_first(acc);
    accessory_sort_z(acc);

    strands = (acc->node_num - 1) / cols;
    idx = 0;
    for (i = 0; i < strands; i++, idx += cols) {
        w = -(f32)i;
        for (j = 0; j < cols; j++) {
            if (1.1920929e-07f + acc->nodes[idx + j].weight < 0.0f) {
                acc->nodes[idx + j].weight = w / (f32)strands;
            }
        }
    }
    acc->nodes[cols * strands].weight = -1.0f;
}

/* JACK_HAIR_A_L .. JACK__HAIR_MID: gravity, the free nodes are pulled towards their rest positions
 * (by -0.12 / weight sideways, 76% vertically); velocity 80% of the movement. */
/* @orig main_rel 0x00117424 */
void accessory_jack_hair_update(Accessory* acc) {
    AccessoryNode* node;
    MotBone* bone;
    Vec rest;
    f32 k;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    (void)strstr(s_accessory_names[acc->kind], "JACK__HAIR_MID_vtx"); /* (the result is not used) */
    accessory_reset_if_requested(acc);
    accessory_step_free(acc);
    accessory_place_pinned(acc);

    node = acc->nodes;
    bone = accessory_bone(acc);
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &rest);
            k = -0.12f / node->weight;
            node->pos.x = node->pos.x + k * (rest.x - node->pos.x);
            node->pos.y = node->pos.y + (f32)(0.76 * (rest.y - node->pos.y));
            node->pos.z = node->pos.z + k * (rest.z - node->pos.z);
        }
    }

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        node->vel.x = 0.8f * (node->pos.x - node->prev.x);
        node->vel.y = 0.8f * (node->pos.y - node->prev.y);
        node->vel.z = 0.8f * (node->pos.z - node->prev.z);
    }
    accessory_write_vertices(acc);
}

/* PLISIA_HAIR_R/L: the hair consists of the 15 sub-models "PLISIA_HAIR_<R|L>_<n>_vtx" (n = 1..15),
 * 6 nodes each: the nodes are ordered by the sub-model that has a simulated vertex at their position.
 * The first 12 nodes are pinned. One extra node per row of 6 (their centroid) forms a chain of 15
 * linked nodes (the first one pinned, the others weight -0.7 n / 15) that is simulated; the rows
 * follow it. */
/* @orig main_rel 0x001177C4 */
void accessory_plisia_hair_init(Accessory* acc) {
    Gma* gma;
    GmaModelEntry* entry;
    GmaSkinHeader* hdr;
    GmaSkinVtx* vtx;
    AccessoryNode* node;
    AccessoryNode* insert;
    AccessoryNode* p;
    AccessoryNode* extra;
    AccessoryNode tmp;
    Vec sum;
    char name[28];
    f32 dx;
    f32 dy;
    f32 dz;
    f32 w;
    s32 left;
    u32 n;
    u32 m;
    u32 v;
    u32 i;
    u32 j;

    if (acc == NULL) {
        return;
    }
    /* left: the kind is PLISIA_HAIR_L (its name does not contain "PLISIA_HAIR_R_vtx"). */
    left = strstr(s_accessory_names[acc->kind], "PLISIA_HAIR_R_vtx") == NULL;
    accessory_build_nodes(acc);

    /* Nodes to the front in the order of the sub-models n = 1..15 of the set: a node whose squared distance to a vertex
     * with (flags & 1) set of sub-model n is below 1e-7 is swapped to `insert`, unless the front part
     * already has a node at that position. A sub-model not in the set is skipped. */
    insert = acc->nodes;
    gma = acc->car->gmas[acc->car->gma_index];
    if (gma != NULL) {
        for (n = 1; n <= 15; n++) {
            if (left) {
                sprintf(name, "PLISIA_HAIR_L_%d_vtx", (s32)n);
            } else {
                sprintf(name, "PLISIA_HAIR_R_%d_vtx", (s32)n);
            }
            entry = gma->models;
            for (m = 0; m < gma->model_count; m++, entry++) {
                if (strcmp(entry->name, name) == 0) {
                    break;
                }
            }
            if (m == gma->model_count) {
                continue; /* port: the original goes on with the entry after the table */
            }
            hdr = avdisp_get_skin_header(entry->model);
            vtx = avdisp_get_skin_vtxs(entry->model);
            for (v = 0; v < hdr->vtx_count; v++, vtx++) {
                if (!(vtx->flags & 1)) {
                    continue;
                }
                node = acc->nodes;
                for (i = 0; i < acc->node_num; i++, node++) {
                    dx = node->pos.x - vtx->pos.x;
                    dy = node->pos.y - vtx->pos.y;
                    dz = node->pos.z - vtx->pos.z;
                    if (ppc_len2(dx, dy, dz) < 1e-7) {
                        /* move the node to the front unless it is there already */
                        for (p = acc->nodes; p != insert; p++) {
                            dx = p->pos.x - node->pos.x;
                            dy = p->pos.y - node->pos.y;
                            dz = p->pos.z - node->pos.z;
                            if (ppc_len2(dx, dy, dz) < 1e-7) {
                                break;
                            }
                        }
                        if (p == insert) {
                            tmp = *insert;
                            *insert = *node;
                            *node = tmp;
                            insert++;
                        }
                    }
                }
            }
        }
    }

    /* Nodes 0..11 are pinned with weight -0.5; each later node i is free with weight -w * w, w = (i / 6) / 17
     * (i / 6 rounded down). */
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (i < 12) {
            node->weight = -0.5f;
            node->flags = ACCESSORY_NODE_PINNED;
        } else {
            w = (f32)(i / 6) / 17.0f;
            node->weight = -w * w;
            node->flags = 0;
        }
    }

    /* 15 extra nodes, extra i at the centroid of nodes 6 * i .. 6 * i + 5 (pos and rest): extra 0 pinned with weight
     * 0, the others free with weight -0.7 * i / 15. */
    acc->extra_num = 15;
    acc->extra = alloc_calloc(g_main_heap, acc->extra_num * sizeof(AccessoryNode), "accessory.c", 6668);
    extra = acc->extra;
    node = acc->nodes;
    for (i = 0; i < 15; i++, node += 6, extra++) {
        sum.x = 0.0f;
        sum.y = 0.0f;
        sum.z = 0.0f;
        for (j = 0; j < 6; j++) {
            sum.x = sum.x + node[j].pos.x;
            sum.y = sum.y + node[j].pos.y;
            sum.z = sum.z + node[j].pos.z;
        }
        sum.x = sum.x / 6.0f;
        sum.y = sum.y / 6.0f;
        sum.z = sum.z / 6.0f;
        extra->pos = sum;
        extra->rest = extra->pos;
        if (i == 0) {
            extra->weight = 0.0f;
            extra->flags = ACCESSORY_NODE_PINNED;
        } else {
            extra->weight = -0.7f * (f32)i / (f32)acc->extra_num;
            extra->flags = 0;
        }
    }
    if (extra - acc->extra != 15) {
        GAME_PANIC_AT("accessory.c", 6705, "stop..");
    }

    /* 14 links chain the extra nodes in order. */
    acc->link_num = 14;
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", 6711);
    for (i = 0; i < 14; i++) {
        acc->links[i].a = &acc->extra[i];
        acc->links[i].b = &acc->extra[i + 1];
        acc->links[i].len2 = accessory_node_dist2(acc->links[i].a, acc->links[i].b);
    }
}

/* PLISIA_HAIR_R/L: the chain of extra nodes falls, its links are solved 4 times (lifted above the
 * floor), the free extra nodes are pulled towards their rest positions (less towards the tip); each
 * row of 6 nodes after the pinned ones keeps its rest offset from its extra node. */
/* @orig main_rel 0x00117D5C */
void accessory_plisia_hair_update(Accessory* acc) {
    AccessoryNode* node;
    AccessoryNode* extra;
    AccessoryNode* a;
    AccessoryNode* b;
    AccessoryLink* link;
    MotBone* bone;
    Vec rest;
    Vec d;
    f32 t;
    f32 k;
    u32 iter;
    u32 i;
    u32 j;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    (void)strstr(s_accessory_names[acc->kind], "JACK__HAIR_MID_vtx"); /* (the result is not used) */

    accessory_reset_with_extra(acc);

    accessory_step_list(acc->extra, acc->extra_num);
    bone = accessory_bone(acc);
    accessory_place_pinned_list(acc->nodes, acc->node_num, bone);
    accessory_place_pinned_list(acc->extra, acc->extra_num, bone);

    for (iter = 0; iter < 4; iter++) {
        link = acc->links;
        for (i = 0; i < acc->link_num; i++, link++) {
            a = link->a;
            b = link->b;
            if (a == NULL || b == NULL) {
                continue;
            }
            d.x = a->pos.x - b->pos.x;
            d.y = a->pos.y - b->pos.y;
            d.z = a->pos.z - b->pos.z;
            t = ppc_len2(d.x, d.y, d.z);
            if (t - 1e-4f > link->len2) {
                accessory_link_apply_t(a, b, link->len2, &d, &t);
            }
            if (t - 0.001f < link->len2) {
                if (a->pos.y < 0.0f) {
                    a->pos.y = 1e-5f;
                }
                if (b->pos.y < 0.0f) {
                    b->pos.y = 1e-5f;
                }
                d.x = a->pos.x - b->pos.x;
                d.y = a->pos.y - b->pos.y;
                d.z = a->pos.z - b->pos.z;
                t = ppc_len2(d.x, d.y, d.z);
                accessory_link_apply_t(a, b, link->len2, &d, &t);
            }
        }
    }

    bone = accessory_bone(acc);
    extra = acc->extra;
    for (i = 0; i < acc->extra_num; i++, extra++) {
        if (!(extra->flags & ACCESSORY_NODE_PINNED)) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&extra->rest, &rest);
            k = 0.2f * (1.0f - (f32)i / (f32)acc->extra_num) * (1.0f + extra->weight);
            d.x = (rest.x - extra->pos.x) * k;
            d.y = (rest.y - extra->pos.y) * k;
            d.z = (rest.z - extra->pos.z) * k;
            extra->pos.x = extra->pos.x + d.x;
            extra->pos.y = extra->pos.y + d.y;
            extra->pos.z = extra->pos.z + d.z;
        }
    }

    /* the rows of 6 nodes after the pinned ones follow the extra nodes 1..14 */
    bone = accessory_bone(acc);
    node = acc->nodes;
    for (i = acc->node_num; i != 0; i--, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            break;
        }
    }
    extra = &acc->extra[1];
    for (i = 0; i < 14; i++, extra++, node += 6) {
        mathutil_mtxA_from_mtx(bone->mtx);
        mathutil_mtxA_tf_point(&extra->rest, &rest);
        d.x = extra->pos.x - rest.x;
        d.y = extra->pos.y - rest.y;
        d.z = extra->pos.z - rest.z;
        for (j = 0; j < 6; j++) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node[j].rest, &rest);
            node[j].pos.x = rest.x + d.x;
            node[j].pos.y = rest.y + d.y;
            node[j].pos.z = rest.z + d.z;
        }
    }

    accessory_extra_velocities(acc);
    accessory_write_vertices(acc);
}

/* EAD_HIGE_R/L: strands of 4 nodes behind the pinned ones (pinned first, each group sorted by Y:
 * falling for the right side, rising for the left); the free nodes of strand s (of S) get weight
 * -0.75 * 2^s / 2^S - 0.25, the node after the last strand -1. */
/* @orig main_rel 0x001185B4 */
void accessory_ead_beard_init(Accessory* acc) {
    AccessoryNode* a;
    AccessoryNode* b;
    s32 right;
    u32 strands;
    u32 s;
    u32 idx;
    u32 i;
    u32 j;

    if (acc == NULL) {
        return;
    }
    right = strstr(s_accessory_names[acc->kind], "EAD_HIGE_R_vtx") != NULL;
    accessory_build_nodes(acc);
    accessory_init_weights(acc);
    accessory_sort_pinned_first(acc);

    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        if (right) {
            for (j = i + 1; j < acc->node_num; j++, b++) {
                if (a->flags == b->flags && a->pos.y < b->pos.y) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        } else {
            for (j = i + 1; j < acc->node_num; j++, b++) {
                if (a->flags == b->flags && a->pos.y > b->pos.y) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        }
    }

    strands = (acc->node_num - 1) / 4;
    idx = 0;
    for (s = 0; s < strands; s++, idx += 4) {
        for (j = 0; j < 4; j++) {
            if (1.1920929e-07f + acc->nodes[idx + j].weight < 0.0f) {
                acc->nodes[idx + j].weight = -accessory_powi(s, 2.0f);
                acc->nodes[idx + j].weight = acc->nodes[idx + j].weight / accessory_powi(strands, 2.0f);
                acc->nodes[idx + j].weight = acc->nodes[idx + j].weight * 0.75f;
                acc->nodes[idx + j].weight = acc->nodes[idx + j].weight - 0.25f;
            }
        }
    }
    acc->nodes[strands * 4].weight = -1.0f;
}

/* EAD_HIGE_R/L: gravity, a pull of the free nodes towards their rest positions (by -0.25 / weight);
 * the other nodes of each strand of 4 keep their rest offsets from its first node; velocity 120% of
 * the movement. */
/* @orig main_rel 0x001188CC */
void accessory_ead_beard_update(Accessory* acc) {
    AccessoryNode* node;
    MotBone* bone;
    Vec rest;
    Vec v;
    Vec d;
    f32 k;
    u32 i;
    u32 j;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    /* Free nodes take their step (accessory_step_free); the pinned ones follow the bone. */
    accessory_step_free(acc);
    accessory_place_pinned(acc);

    node = acc->nodes;
    bone = accessory_bone(acc);
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &rest);
            k = -0.25f / node->weight;
            v.x = k * (rest.x - node->pos.x);
            v.y = k * (rest.y - node->pos.y);
            v.z = k * (rest.z - node->pos.z);
            node->pos.x = node->pos.x + v.x;
            node->pos.y = node->pos.y + v.y;
            node->pos.z = node->pos.z + v.z;
        }
    }

    /* The (node_num - 1) / 4 strands of 4 nodes (see the header); prev = pos for them and the node after. */
    node = acc->nodes;
    for (i = 0; i < (acc->node_num - 1) / 4; i++, node += 4) {
        mathutil_mtxA_from_mtx(bone->mtx);
        mathutil_mtxA_tf_point(&node[0].rest, &d);
        node[0].prev = d;
        d.x = node[0].pos.x - d.x;
        d.y = node[0].pos.y - d.y;
        d.z = node[0].pos.z - d.z;
        node[0].prev = node[0].pos;
        for (j = 1; j < 4; j++) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node[j].rest, &node[j].pos);
            node[j].pos.x = node[j].pos.x + d.x;
            node[j].pos.y = node[j].pos.y + d.y;
            node[j].pos.z = node[j].pos.z + d.z;
            node[j].prev = node[j].pos;
        }
    }
    node->prev = node->pos;

    /* Velocity = 1.2 times pos - prev (zero where prev was just set), then the vertices. */
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        node->vel.x = 1.2f * (node->pos.x - node->prev.x);
        node->vel.y = 1.2f * (node->pos.y - node->prev.y);
        node->vel.z = 1.2f * (node->pos.z - node->prev.z);
    }
    accessory_write_vertices(acc);
}

/* GOMA_KOSHI_R/L, SHIO_KOSI_R/L (waist cloths): free nodes first (each group sorted by falling X, then
 * the free nodes by falling Y and the pinned nodes on each side of X 0.025 (GOMA) / 0.08 (SHIO) by
 * falling Y). Links: each of the first 4 nodes to 3 nodes of the next rows, and a chain through nodes
 * 4..12. */
/* @orig main_rel 0x00118D90 */
void accessory_waist_init(Accessory* acc) {
    AccessoryNode* node;
    AccessoryNode* a;
    AccessoryNode* b;
    u32 i;
    u32 j;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    accessory_init_weights(acc);

    /* pinned nodes last */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags != 0 && b->flags == 0) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    /* each group by falling X */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags == b->flags && a->pos.x < b->pos.x) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    if (acc->car->model == 41) {
        /* GOMA */
        a = acc->nodes;
        for (i = 0; i < acc->node_num; i++, a++) {
            b = &acc->nodes[i + 1];
            for (j = i + 1; j < acc->node_num; j++, b++) {
                if (a->flags == 0 && b->flags == 0 && a->pos.y < b->pos.y) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                } else if (a->flags != 0 && b->flags != 0 && a->pos.x < 0.025f && b->pos.x < 0.025f &&
                           a->pos.y < b->pos.y) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                } else if (a->flags != 0 && b->flags != 0 && a->pos.x > 0.025f && b->pos.x > 0.025f &&
                           a->pos.y < b->pos.y) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        }
    } else {
        /* SHIO */
        a = acc->nodes;
        for (i = 0; i < acc->node_num; i++, a++) {
            b = &acc->nodes[i + 1];
            for (j = i + 1; j < acc->node_num; j++, b++) {
                if (a->flags == 0 && b->flags == 0 && a->pos.y < b->pos.y) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                } else if (a->flags != 0 && b->flags != 0 && a->pos.x < 0.08f && b->pos.x < 0.08f &&
                           a->pos.y < b->pos.y) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                } else if (a->flags != 0 && b->flags != 0 && a->pos.x > 0.08f && b->pos.x > 0.08f &&
                           a->pos.y < b->pos.y) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        }
    }

    acc->link_num = 20;
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", 7249);
    node = acc->nodes;
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 3; j++) {
            acc->links[i * 3 + j].a = &node[i];
            acc->links[i * 3 + j].b = &node[i * 2 + 4 + j];
            acc->links[i * 3 + j].len2 = accessory_node_dist2(&node[i], &node[i * 2 + 4 + j]);
        }
    }
    for (i = 4; i < 12; i++) {
        acc->links[i + 8].a = &node[i];
        acc->links[i + 8].b = &node[i + 1];
        acc->links[i + 8].len2 = accessory_node_dist2(&node[i], &node[i + 1]);
    }
}

/* GOMA_KOSHI_R/L, SHIO_KOSI_R/L: gravity, the links 4 times, a pull of the free nodes towards their
 * rest positions (by -0.25 / weight), spheres of the upper arms (bones 18, 23), damping and wind. */
/* @orig main_rel 0x001192D0 */
void accessory_waist_update(Accessory* acc) {
    AccessoryNode* node;
    AccessoryLink* link;
    MotBone* bone;
    Vec rest;
    f32 k;
    s32 model;
    u32 iter;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    accessory_step_free(acc);
    accessory_place_pinned(acc);

    for (iter = 0; iter < 4; iter++) {
        link = acc->links;
        for (i = 0; i < acc->link_num; i++, link++) {
            accessory_solve_link(link);
        }
    }

    node = acc->nodes;
    bone = accessory_bone(acc);
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &rest);
            k = -0.25f / node->weight;
            node->pos.x = node->pos.x + k * (rest.x - node->pos.x);
            node->pos.y = node->pos.y + k * (rest.y - node->pos.y);
            node->pos.z = node->pos.z + k * (rest.z - node->pos.z);
        }
    }

    model = acc->car->model;
    if (model == 41) {
        /* GOMA */
        accessory_push_out_sphere_body(acc, 18, 0.066f, 0.045f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 18, 0.061f, 0.057f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 23, 0.066f, 0.045f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 23, 0.061f, 0.057f, 0.0f, 0.0f);
    } else if (model == 21) {
        /* SHIO */
        accessory_push_out_sphere_body(acc, 18, 0.071f, 0.037f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 18, 0.1f, 0.07f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 18, 0.1f, 0.1f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 23, 0.071f, 0.037f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 23, 0.1f, 0.07f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 23, 0.1f, 0.1f, 0.0f, 0.0f);
    }
    accessory_damp_wind(acc);
    accessory_write_vertices(acc);
}

/* The jackets: sorts a row of `n` nodes by Y: rising where both nodes are in front (Z > 0), falling
 * where both are not. */
static void accessory_sort_row_y(AccessoryNode* row, u32 n) {
    AccessoryNode* a = row;
    AccessoryNode* b;
    u32 i;
    u32 j;

    for (i = 0; i < n; i++, a++) {
        b = a + 1;
        for (j = i + 1; j < n; j++, b++) {
            if (a->pos.z > 0.0f && b->pos.z > 0.0f && a->pos.y > b->pos.y) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            } else if (a->pos.z <= 0.0f && b->pos.z <= 0.0f && a->pos.y < b->pos.y) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
}

/* The jackets (BABA, DAIGOROH, LILY): a cloth of rows of `cols` nodes hanging from its pinned nodes
 * (pinned first, sorted by falling X; each row by falling Z, then by Y); the free nodes of row r (of R
 * rows) get weight -(r + 1) / (R + 1). Links: neighbours in a row and in a column. */
static void accessory_jacket_build(Accessory* acc, u32 cols, s32 line) {
    AccessoryNode* node;
    AccessoryNode* row;
    AccessoryNode* a;
    AccessoryNode* b;
    f32 w;
    u32 rows;
    u32 r;
    u32 c;
    u32 k;
    u32 i;
    u32 j;

    accessory_build_nodes(acc);
    accessory_init_weights(acc);

    /* pinned nodes first */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags == 0 && b->flags != 0) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    /* each group by falling X */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags == b->flags && a->pos.x < b->pos.x) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    /* each row by falling Z */
    row = acc->nodes;
    for (r = 0; r < acc->node_num / cols; r++, row += cols) {
        a = row;
        for (i = 0; i < cols; i++, a++) {
            b = a + 1;
            for (j = i + 1; j < cols; j++, b++) {
                if (a->pos.z < b->pos.z) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        }
    }
    accessory_sort_row_y(acc->nodes, cols);

    /* the first free node */
    row = acc->nodes;
    for (i = acc->node_num; i != 0; i--, row++) {
        if (row[0].flags != 0 && row[1].flags == 0) {
            break;
        }
    }
    row++;
    rows = (acc->node_num - (u32)(row - acc->nodes)) / cols;
    for (r = 0; r < rows; r++, row += cols) {
        w = -(f32)(r + 1);
        for (c = 0; c < cols; c++) {
            row[c].weight = w / (f32)(rows + 1);
        }
        accessory_sort_row_y(row, cols);
    }

    rows = acc->node_num / cols;
    acc->link_num = rows * (cols - 1) + (rows - 1) * cols;
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", line);
    k = 0;
    node = acc->nodes;
    for (i = 0; i < acc->node_num - 1; i++, node++) {
        if ((i + 1) % cols != 0) {
            acc->links[k].a = node;
            acc->links[k].b = &node[1];
            acc->links[k].len2 = accessory_node_dist2(node, &node[1]);
            k++;
        }
    }
    node = acc->nodes;
    for (i = 0; i < acc->node_num - cols; i++, node++, k++) {
        acc->links[k].a = node;
        acc->links[k].b = &node[cols];
        acc->links[k].len2 = accessory_node_dist2(node, &node[cols]);
    }
}

/* BABA_JACKET: rows of 13 nodes. */
/* @orig main_rel 0x0011A158 */
void accessory_baba_jacket_init(Accessory* acc) {
    if (acc == NULL) {
        return;
    }
    accessory_jacket_build(acc, 13, 7526);
}

/* BABA_JACKET: gravity, then 8 times: the links (longer ones shortened, much shorter ones lengthened)
 * and spheres of the body (bone 1) and the head (bone 16); then damping and wind. */
/* @orig main_rel 0x0011A774 */
void accessory_baba_jacket_update(Accessory* acc) {
    AccessoryLink* link;
    AccessoryNode* a;
    AccessoryNode* b;
    Vec d;
    f32 t;
    u32 iter;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    accessory_step_free(acc);
    accessory_place_pinned(acc);

    for (iter = 0; iter < 8; iter++) {
        link = acc->links;
        for (i = 0; i < acc->link_num; i++, link++) {
            a = link->a;
            b = link->b;
            if (a == NULL || b == NULL) {
                continue;
            }
            d.x = a->pos.x - b->pos.x;
            d.y = a->pos.y - b->pos.y;
            d.z = a->pos.z - b->pos.z;
            t = ppc_len2(d.x, d.y, d.z);
            if (t - 1e-4f > link->len2) {
                accessory_link_apply_t(a, b, link->len2, &d, &t);
            }
            if (0.001f + t < link->len2) {
                accessory_link_apply_t(a, b, link->len2, &d, &t);
            }
        }
        accessory_push_out_sphere_body(acc, 1, 0.504f, 0.591f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 1, 0.06f, 0.092f, -0.014f, -0.018f);
        accessory_push_out_sphere_body(acc, 1, 0.06f, 0.092f, -0.014f, 0.0f);
        accessory_push_out_sphere_body(acc, 1, 0.06f, 0.092f, -0.014f, 0.018f);
        accessory_push_out_sphere_body(acc, 1, 0.057f, 0.062f, -0.014f, -0.018f);
        accessory_push_out_sphere_body(acc, 1, 0.057f, 0.062f, -0.014f, 0.0f);
        accessory_push_out_sphere_body(acc, 1, 0.057f, 0.062f, -0.014f, 0.018f);
        accessory_push_out_sphere_body(acc, 16, 0.061f, -0.024f, 0.016f, 0.0f);
    }
    accessory_damp_wind(acc);
    accessory_write_vertices(acc);
}

/* The thigh / shin cloths (..._MOMO_R/L, PJ_SUNE_R/L): sorted by rising X into rings of 8 nodes; each
 * ring sorted by falling Y and then put around the ring (the first node, the nodes in front in this
 * order, the others backwards). Ring r (of R) gets weight -r / (R - 1), the last ring 0. Links: around
 * each ring (but the last) and between neighbouring rings. DIGIBOY_MOMO (`digiboy`) first moves its
 * first pinned node with X > 0.05 to the end, and its last ring keeps weight -1. */
static void accessory_momo_build(Accessory* acc, u32 link_num, s32 line, s32 digiboy) {
    AccessoryNode ring[8];
    AccessoryNode* found;
    AccessoryNode* row;
    AccessoryNode* a;
    AccessoryNode* b;
    AccessoryNode* front;
    AccessoryNode* back;
    f32 w;
    u32 r;
    u32 k;
    u32 i;
    u32 j;

    accessory_build_nodes(acc);
    accessory_init_weights(acc);

    /* all nodes by rising X */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->pos.x > b->pos.x) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    if (digiboy) {
        found = &acc->nodes[acc->node_num]; /* port: the original keeps the last pointer of the sort */
        a = acc->nodes;
        for (i = acc->node_num; i != 0; i--, a++) {
            if (a->pos.x > 0.05f && (a->flags & ACCESSORY_NODE_PINNED)) {
                found = a;
                break;
            }
        }
        for (i = (u32)(found - acc->nodes); i < acc->node_num - 1; i++, found++) {
            accessory_swap(found, found + 1, sizeof(AccessoryNode));
        }
    }

    row = acc->nodes;
    for (r = 0; r < acc->node_num / 8; r++, row += 8) {
        /* by falling Y */
        a = row;
        for (i = 0; i < 8; i++, a++) {
            b = a + 1;
            for (j = i + 1; j < 8; j++, b++) {
                if (a->pos.y < b->pos.y) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        }
        /* around the ring */
        ring[0] = row[0];
        front = &ring[1];
        back = &ring[7];
        for (i = 1; i < 8; i++) {
            if (row[i].pos.z > 0.0f) {
                *front = row[i];
                front++;
            } else {
                *back = row[i];
                back--;
            }
        }
        w = -(f32)r;
        for (i = 0; i < 8; i++) {
            row[i] = ring[i];
            if (!digiboy && r == acc->node_num / 8 - 1) {
                row[i].weight = 0.0f;
            } else {
                row[i].weight = w / (f32)(acc->node_num / 8 - 1);
            }
        }
    }

    acc->link_num = link_num;
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", line);
    k = 0;
    row = acc->nodes;
    for (r = 0; r < acc->node_num / 8 - 1; r++, row += 8) {
        for (j = 0; j < 7; j++, k++) {
            acc->links[k].a = &row[j];
            acc->links[k].b = &row[j + 1];
            acc->links[k].len2 = accessory_node_dist2(&row[j], &row[j + 1]);
        }
        acc->links[k].a = &row[7];
        acc->links[k].b = &row[0];
        acc->links[k].len2 = accessory_node_dist2(&row[7], &row[0]);
        k++;
    }
    row = acc->nodes;
    for (r = 0; r < acc->node_num / 8 - 1; r++, row += 8) {
        for (j = 0; j < 8; j++, k++) {
            acc->links[k].a = &row[j];
            acc->links[k].b = &row[j + 8];
            acc->links[k].len2 = accessory_node_dist2(&row[j], &row[j + 8]);
        }
    }
}

/* The thigh / shin cloths: the free nodes are blown by the wind and fall, the links twice, a pull
 * towards the rest positions (35%, less for heavier nodes), at most 0.02 from them. */
static void accessory_momo_step(Accessory* acc) {
    AccessoryNode* node;
    AccessoryLink* link;
    MotBone* bone;
    Vec wind;
    Vec rest;
    u32 iter;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            accessory_get_wind(&wind);
            node->prev = node->pos;
            node->pos.x = (f32)(node->pos.x + (node->vel.x + 0.5 * wind.x));
            node->pos.y = (f32)(node->pos.y + (node->vel.y + 0.5 * wind.y));
            node->pos.z = (f32)(node->pos.z + (node->vel.z + 0.5 * wind.z));
            node->pos.y = (f32)(node->pos.y - ACC_G_HALF_D);
            node->vel.x = node->vel.x + wind.x;
            node->vel.y = node->vel.y + wind.y;
            node->vel.z = node->vel.z + wind.z;
            node->vel.y = node->vel.y - ACC_G;
        }
    }
    accessory_place_pinned(acc);

    for (iter = 0; iter < 2; iter++) {
        link = acc->links;
        for (i = 0; i < acc->link_num; i++, link++) {
            accessory_solve_link(link);
        }
    }

    node = acc->nodes;
    bone = accessory_bone(acc);
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &rest);
            node->pos.x = node->pos.x + (f32)(0.35f * (rest.x - node->pos.x) * (1.0 - fabsf(node->weight)));
            node->pos.y = node->pos.y + (f32)(0.35f * (rest.y - node->pos.y) * (1.0 - fabsf(node->weight)));
            node->pos.z = node->pos.z + (f32)(0.35f * (rest.z - node->pos.z) * (1.0 - fabsf(node->weight)));
        }
    }
    accessory_limit_to_rest(acc, 0.02f);
    accessory_update_velocities(acc);
    accessory_write_vertices(acc);
}

/* NEELSEN_MOMO_R/L */
/* @orig main_rel 0x0011B4E4 */
void accessory_neelsen_momo_init(Accessory* acc) {
    if (acc == NULL) {
        return;
    }
    accessory_momo_build(acc, 96, 7767, 0);
}

/* NEELSEN_MOMO_R/L */
/* @orig main_rel 0x0011B958 */
void accessory_neelsen_momo_update(Accessory* acc) { accessory_momo_step(acc); }

/* GORDON_MOMO_R/L, PLISIA_MOMO_R/L, PJ_SUNE_R/L */
/* @orig main_rel 0x0011BFCC */
void accessory_momo_init(Accessory* acc) {
    if (acc == NULL) {
        return;
    }
    accessory_momo_build(acc, 80, 8067, 0);
}

/* GORDON_MOMO_R/L, PLISIA_MOMO_R/L, PJ_SUNE_R/L */
/* @orig main_rel 0x0011C440 */
void accessory_momo_update(Accessory* acc) { accessory_momo_step(acc); }

/* MRS_HAIR_R/MID/L: no links; the free nodes get weight -(distance from the centroid of the pinned
 * nodes) / (largest such distance). */
/* @orig main_rel 0x0011CAB4 */
void accessory_mrs_hair_init(Accessory* acc) {
    AccessoryNode* node;
    Vec center;
    Vec d;
    f32 max;
    u32 count;
    u32 i;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    accessory_init_weights(acc);

    center.x = 0.0f;
    center.y = 0.0f;
    center.z = 0.0f;
    count = 0;
    node = acc->nodes;
    for (i = acc->node_num; i != 0; i--, node++) {
        if (node->flags & ACCESSORY_NODE_PINNED) {
            count++;
            center.x = center.x + node->pos.x;
            center.y = center.y + node->pos.y;
            center.z = center.z + node->pos.z;
        }
    }
    center.x = center.x / (f32)count;
    center.y = center.y / (f32)count;
    center.z = center.z / (f32)count;

    max = 0.0f;
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            d.x = node->pos.x - center.x;
            d.y = node->pos.y - center.y;
            d.z = node->pos.z - center.z;
            if (mathutil_sqrt(ppc_len2(d.x, d.y, d.z)) > max) {
                max = mathutil_sqrt(ppc_len2(d.x, d.y, d.z));
            }
        }
    }
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            d.x = node->pos.x - center.x;
            d.y = node->pos.y - center.y;
            d.z = node->pos.z - center.z;
            node->weight = -mathutil_sqrt(ppc_len2(d.x, d.y, d.z)) / max;
        }
    }
}

/* MRS_HAIR_R/MID/L: gravity, a pull towards the rest positions (sideways 105% - 70% of |weight|,
 * vertically 76%), at most 0.02 from them; velocity 80% of the movement. */
/* @orig main_rel 0x0011CD3C */
void accessory_mrs_hair_update(Accessory* acc) {
    AccessoryNode* node;
    MotBone* bone;
    Vec rest;
    Vec v;
    f64 k;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    accessory_step_free(acc);
    accessory_place_pinned(acc);

    node = acc->nodes;
    bone = accessory_bone(acc);
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &rest);
            k = 1.05f - 0.7 * fabsf(node->weight);
            v.x = (f32)((rest.x - node->pos.x) * k);
            v.y = (f32)(0.76 * (rest.y - node->pos.y));
            v.z = (f32)((rest.z - node->pos.z) * k);
            node->pos.x = node->pos.x + v.x;
            node->pos.y = node->pos.y + v.y;
            node->pos.z = node->pos.z + v.z;
        }
    }
    accessory_limit_to_rest(acc, 0.02f);

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        node->vel.x = 0.8f * (node->pos.x - node->prev.x);
        node->vel.y = 0.8f * (node->pos.y - node->prev.y);
        node->vel.z = 0.8f * (node->pos.z - node->prev.z);
    }
    accessory_write_vertices(acc);
}

/* Init: sets a link between two nodes at their current distance. */
static void accessory_link_set(AccessoryLink* link, AccessoryNode* a, AccessoryNode* b) {
    link->a = a;
    link->b = b;
    link->len2 = accessory_node_dist2(a, b);
}

/* Init: the centroid of the nodes of group `group` becomes the position and rest position of `extra`. */
static void accessory_extra_from_group(Accessory* acc, AccessoryNode* extra, u8 group) {
    AccessoryNode* node;
    Vec sum;
    u32 count;
    u32 i;

    sum.x = 0.0f;
    sum.y = 0.0f;
    sum.z = 0.0f;
    count = 0;
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->group == group) {
            count++;
            sum.x = sum.x + node->pos.x;
            sum.y = sum.y + node->pos.y;
            sum.z = sum.z + node->pos.z;
        }
    }
    sum.x = sum.x / (f32)count;
    sum.y = sum.y / (f32)count;
    sum.z = sum.z / (f32)count;
    extra->pos = sum;
    extra->rest = extra->pos;
}

/* NEELSEN_CAMERA (the camera strap): the nodes are put in groups (AccessoryNode.group): free -> 1,
 * pinned X > 0.12 -> 0, pinned X < 0.06 -> 4 (Z > 0.01) / 5 (Z < 0.01), other pinned -> 2 (Z > 0) / 3;
 * sorted by group, then by falling X (group 0 by falling Z, each 8 nodes of group 1 by falling Z).
 * 14 extra nodes: the centroids of the blocks of 4 nodes of groups 0 and 1 (the first two pinned,
 * the others weight -1), then those of the groups 2..5 (pinned). Links: a ladder through the extra
 * nodes 0..13. */
/* @orig main_rel 0x0011D1FC */
void accessory_neelsen_camera_init(Accessory* acc) {
    AccessoryNode* node;
    AccessoryNode* row;
    AccessoryNode* a;
    AccessoryNode* b;
    AccessoryNode* extra;
    Vec sum;
    u32 k;
    u32 r;
    u32 i;
    u32 j;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & 1) {
            node->weight = -1.0f;
            node->flags = 0;
            node->group = 1;
        } else if (node->pos.x > 0.12f) {
            node->weight = 0.0f;
            node->flags = ACCESSORY_NODE_PINNED;
            node->group = 0;
        } else if (node->pos.x < 0.06f && node->pos.z > 0.01f) {
            node->weight = 0.0f;
            node->flags = ACCESSORY_NODE_PINNED;
            node->group = 4;
        } else if (node->pos.x < 0.06f && node->pos.z < 0.01f) {
            node->weight = 0.0f;
            node->flags = ACCESSORY_NODE_PINNED;
            node->group = 5;
        } else if (node->pos.z > 0.0f) {
            node->weight = 0.0f;
            node->flags = ACCESSORY_NODE_PINNED;
            node->group = 2;
        } else {
            node->weight = 0.0f;
            node->flags = ACCESSORY_NODE_PINNED;
            node->group = 3;
        }
    }

    /* by group */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->group > b->group) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    /* each group by falling X */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = a + 1;
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->group == b->group && a->pos.x < b->pos.x) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    /* group 0 by falling Z */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->group == 0 && b->group == 0 && a->pos.z < b->pos.z) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    /* each 8 nodes of group 1 by falling Z */
    row = acc->nodes;
    for (r = 0; r < acc->node_num; r += 8, row += 8) {
        a = row;
        for (i = 0; i < 8; i++, a++) {
            b = a + 1;
            for (j = i + 1; j < 8; j++, b++) {
                if (a->group == 1 && b->group == 1 && a->pos.z < b->pos.z) {
                    accessory_swap(a, b, sizeof(AccessoryNode));
                }
            }
        }
    }

    acc->extra_num = 14;
    acc->extra = alloc_calloc(g_main_heap, acc->extra_num * sizeof(AccessoryNode), "accessory.c", 8538);
    acc->extra[0].flags = ACCESSORY_NODE_PINNED;
    acc->extra[1].flags = ACCESSORY_NODE_PINNED;
    k = 0;
    extra = acc->extra;
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i += 4, node += 4) {
        if (node->group == 0 || node->group == 1) {
            k++;
            sum.x = 0.0f;
            sum.y = 0.0f;
            sum.z = 0.0f;
            for (j = 0; j < 4; j++) {
                sum.x = sum.x + node[j].pos.x;
                sum.y = sum.y + node[j].pos.y;
                sum.z = sum.z + node[j].pos.z;
            }
            sum.x = sum.x * 0.25f;
            sum.y = sum.y * 0.25f;
            sum.z = sum.z * 0.25f;
            extra->pos = sum;
            extra->rest = extra->pos;
            extra++;
        }
    }
    accessory_extra_from_group(acc, &acc->extra[k], 2);
    accessory_extra_from_group(acc, &acc->extra[k + 1], 3);
    accessory_extra_from_group(acc, &acc->extra[k + 2], 4);
    accessory_extra_from_group(acc, &acc->extra[k + 3], 5);
    acc->extra[1].weight = 0.0f;
    acc->extra[0].weight = 0.0f;
    for (i = 2; i < 14; i++) {
        acc->extra[i].weight = -1.0f;
    }
    if (k + 4 != 14) {
        GAME_PANIC_AT("accessory.c", 8637, "stop..");
    }

    acc->link_num = 16;
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", 8641);
    extra = acc->extra;
    for (i = 0; i < 10; i++) {
        accessory_link_set(&acc->links[i], &extra[i], &extra[i + 2]);
    }
    accessory_link_set(&acc->links[10], &extra[10], &extra[11]);
    accessory_link_set(&acc->links[11], &extra[10], &extra[12]);
    accessory_link_set(&acc->links[12], &extra[11], &extra[13]);
    accessory_link_set(&acc->links[13], &extra[12], &extra[13]);
    accessory_link_set(&acc->links[14], &extra[10], &extra[13]);
    accessory_link_set(&acc->links[15], &extra[11], &extra[12]);
}

/* NEELSEN_CAMERA: pushes the free extra nodes out of a sphere around (x, y, z) in the space of the
 * chest (bone 1). */
static void accessory_push_out_extra(Accessory* acc, f32 x, f32 y, f32 z, f32 radius) {
    AccessoryNode* extra;
    Vec center;
    Vec d;
    f32 d2;
    f32 s;
    u32 i;

    center.x = x;
    center.y = y;
    center.z = z;
    mathutil_mtxA_from_mtx(acc->car->anim.motion->bones[1].mtx);
    mathutil_mtxA_tf_point(&center, &center);
    extra = acc->extra;
    for (i = 0; i < acc->extra_num; i++, extra++) {
        if (extra->flags & ACCESSORY_NODE_PINNED) {
            continue;
        }
        d.x = extra->pos.x - center.x;
        d.y = extra->pos.y - center.y;
        d.z = extra->pos.z - center.z;
        d2 = ppc_len2(d.x, d.y, d.z);
        if (d2 < radius * radius) {
            s = radius / mathutil_sqrt(d2);
            extra->pos.x = center.x + d.x * s;
            extra->pos.y = center.y + d.y * s;
            extra->pos.z = center.z + d.z * s;
        }
    }
}

/* NEELSEN_CAMERA: the nodes of group `group` keep the offset of extra node `extra` from its rest
 * position. */
static void accessory_group_follow_extra(Accessory* acc, AccessoryNode* extra, u8 group) {
    AccessoryNode* node;
    Vec d;
    u32 i;

    d.x = extra->pos.x - extra->rest.x;
    d.y = extra->pos.y - extra->rest.y;
    d.z = extra->pos.z - extra->rest.z;
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->group == group) {
            node->pos.x = node->rest.x + d.x;
            node->pos.y = node->rest.y + d.y;
            node->pos.z = node->rest.z + d.z;
        }
    }
}

/* NEELSEN_CAMERA: the extra nodes fall, their links are solved 4 times (the last six also lifted above
 * the floor), they are pushed out of the body; the blocks of 4 nodes of groups 0 and 1 keep their rest
 * offsets from extra nodes 0..9, the groups 2..5 move with extra nodes 10..13. */
/* @orig main_rel 0x0011DE2C */
void accessory_neelsen_camera_update(Accessory* acc) {
    AccessoryNode* node;
    AccessoryNode* extra;
    AccessoryNode* a;
    AccessoryNode* b;
    AccessoryLink* link;
    MotBone* bone;
    Vec rest;
    Vec d;
    f32 t;
    u32 iter;
    u32 i;
    u32 j;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_with_extra(acc);
    /* The free extra nodes take their step (accessory_step_list); the pinned ones follow the bone. */
    accessory_step_list(acc->extra, acc->extra_num);
    accessory_place_pinned_list(acc->extra, acc->extra_num, accessory_bone(acc));

    /* 4 rounds over the links: a link whose squared length t is more than 1e-4 above len2 is set to its rest
     * length (accessory_link_apply_t, which replaces t by its correction factor). For i >= 10, when
     * t - 0.001 < len2, the ends below y 0 are lifted to y 1e-5 and the link is set to its rest length. */
    for (iter = 0; iter < 4; iter++) {
        link = acc->links;
        for (i = 0; i < acc->link_num; i++, link++) {
            a = link->a;
            b = link->b;
            if (a == NULL || b == NULL) {
                continue;
            }
            d.x = a->pos.x - b->pos.x;
            d.y = a->pos.y - b->pos.y;
            d.z = a->pos.z - b->pos.z;
            t = ppc_len2(d.x, d.y, d.z);
            if (t - 1e-4f > link->len2) {
                accessory_link_apply_t(a, b, link->len2, &d, &t);
            }
            if (t - 0.001f < link->len2 && i >= 10) {
                if (a->pos.y < 0.0f) {
                    a->pos.y = 1e-5f;
                }
                if (b->pos.y < 0.0f) {
                    b->pos.y = 1e-5f;
                }
                d.x = a->pos.x - b->pos.x;
                d.y = a->pos.y - b->pos.y;
                d.z = a->pos.z - b->pos.z;
                t = ppc_len2(d.x, d.y, d.z);
                accessory_link_apply_t(a, b, link->len2, &d, &t);
            }
        }
    }

    /* Six spheres push the free extra nodes out (accessory_push_out_extra). */
    accessory_push_out_extra(acc, 0.13f, 0.004f, 0.0f, 0.078f);
    accessory_push_out_extra(acc, 0.13f, -0.004f, 0.021f, 0.066f);
    accessory_push_out_extra(acc, 0.13f, -0.004f, -0.021f, 0.066f);
    accessory_push_out_extra(acc, 0.061f, 0.001f, 0.0f, 0.07f);
    accessory_push_out_extra(acc, 0.114f, 0.0f, 0.253f, 0.218f);
    accessory_push_out_extra(acc, 0.114f, 0.0f, -0.253f, 0.218f);

    /* Extra nodes 0..9: a block of 4 nodes whose first node is in group 0 or 1 is put at its rest points moved by
     * its extra node's offset from the extra node's rest point; groups 2..5 follow extra nodes 10..13. */
    bone = accessory_bone(acc);
    node = acc->nodes;
    extra = acc->extra;
    for (i = 0; i < 10; i++, extra++, node += 4) {
        if (node->group == 0 || node->group == 1) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&extra->rest, &rest);
            d.x = extra->pos.x - rest.x;
            d.y = extra->pos.y - rest.y;
            d.z = extra->pos.z - rest.z;
            for (j = 0; j < 4; j++) {
                mathutil_mtxA_from_mtx(bone->mtx);
                mathutil_mtxA_tf_point(&node[j].rest, &rest);
                node[j].pos.x = rest.x + d.x;
                node[j].pos.y = rest.y + d.y;
                node[j].pos.z = rest.z + d.z;
            }
        }
    }
    accessory_group_follow_extra(acc, &acc->extra[10], 2);
    accessory_group_follow_extra(acc, &acc->extra[11], 3);
    accessory_group_follow_extra(acc, &acc->extra[12], 4);
    accessory_group_follow_extra(acc, &acc->extra[13], 5);

    /* Velocities (accessory_extra_velocities), then the vertices. */
    accessory_extra_velocities(acc);
    accessory_write_vertices(acc);
}

/* Init: sorts `n` nodes by rising Z. */
static void accessory_sort_row_z(AccessoryNode* row, u32 n) {
    AccessoryNode* a = row;
    AccessoryNode* b;
    u32 i;
    u32 j;

    for (i = 0; i < n; i++, a++) {
        b = a + 1;
        for (j = i + 1; j < n; j++, b++) {
            if (a->pos.z > b->pos.z) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
}

/* DON_MANT: a cape of rows of 11 nodes hanging from its pinned nodes (pinned first, sorted by falling
 * X; the first 11 nodes and each row of free nodes by rising Z); the free nodes of row r (of R rows)
 * get weight -(r + 1) / (R + 1). Links: the two diagonals of each cell of the first row, neighbours
 * in a row and neighbours in a column. */
/* @orig main_rel 0x0011ED0C */
void accessory_don_mant_init(Accessory* acc) {
    AccessoryNode* node;
    AccessoryNode* row;
    AccessoryNode* a;
    AccessoryNode* b;
    f32 w;
    u32 rows;
    u32 r;
    u32 c;
    u32 k;
    u32 i;
    u32 j;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    accessory_init_weights(acc);

    /* pinned nodes first */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags == 0 && b->flags != 0) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    /* each group by falling X */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags == b->flags && a->pos.x < b->pos.x) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    accessory_sort_row_z(acc->nodes, 11);

    /* the first free node */
    row = acc->nodes;
    for (i = acc->node_num; i != 0; i--, row++) {
        if (row[0].flags != 0 && row[1].flags == 0) {
            break;
        }
    }
    row++;
    rows = (acc->node_num - (u32)(row - acc->nodes)) / 11;
    for (r = 0; r < rows; r++, row += 11) {
        w = -(f32)(r + 1);
        for (c = 0; c < 11; c++) {
            row[c].weight = w / (f32)(rows + 1);
        }
        accessory_sort_row_z(row, 11);
    }

    rows = acc->node_num / 11;
    acc->link_num = rows * 10 + ((rows - 1) * 11 + 20);
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", 9033);
    k = 0;
    node = acc->nodes;
    for (i = 0; i < 10; i++, node++, k++) {
        acc->links[k].a = node;
        acc->links[k].b = &node[12];
        acc->links[k].len2 = accessory_node_dist2(node, &node[12]);
    }
    node = acc->nodes;
    for (i = 0; i < 10; i++, node++, k++) {
        acc->links[k].a = &node[1];
        acc->links[k].b = &node[11];
        acc->links[k].len2 = accessory_node_dist2(&node[1], &node[11]);
    }
    node = acc->nodes;
    for (i = 0; i < acc->node_num - 1; i++, node++) {
        if ((i + 1) % 11 != 0) {
            acc->links[k].a = node;
            acc->links[k].b = &node[1];
            acc->links[k].len2 = accessory_node_dist2(node, &node[1]);
            k++;
        }
    }
    node = acc->nodes;
    for (i = 0; i < acc->node_num - 11; i++, node++, k++) {
        acc->links[k].a = node;
        acc->links[k].b = &node[11];
        acc->links[k].len2 = accessory_node_dist2(node, &node[11]);
    }
}

/* DON_MANT: gravity, then 4 times: the links (the 20 diagonals also lengthened when much shorter;
 * nodes below the floor lifted) and spheres of the body (bone 1) and the upper arms (bones 7, 12);
 * during 20 of every 90 frames a pull back towards the rest shape; damping and wind. */
/* @orig main_rel 0x0011F250 */
void accessory_don_mant_update(Accessory* acc) {
    AccessoryNode* node;
    AccessoryNode* a;
    AccessoryNode* b;
    AccessoryLink* link;
    MotBone* bone;
    Vec rest;
    Vec d;
    f32 t;
    u32 iter;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    /* Free nodes take their step (accessory_step_free); the pinned ones follow the bone. */
    accessory_step_free(acc);
    accessory_place_pinned(acc);

    /* 4 rounds: the links, then the eight spheres on bones 1, 7 and 12 (accessory_push_out_sphere_body). */
    for (iter = 0; iter < 4; iter++) {
        link = acc->links;
        for (i = 0; i < acc->link_num; i++, link++) {
            a = link->a;
            b = link->b;
            if (a == NULL || b == NULL) {
                continue;
            }
            d.x = a->pos.x - b->pos.x;
            d.y = a->pos.y - b->pos.y;
            d.z = a->pos.z - b->pos.z;
            t = ppc_len2(d.x, d.y, d.z);
            if (t - 1e-4f > link->len2) {
                accessory_link_apply_t(a, b, link->len2, &d, &t);
            }
            if (0.001f + t < link->len2 && i < 20) {
                accessory_link_apply_t(a, b, link->len2, &d, &t);
            }
            /* An end below y 0 is lifted to y 1e-5, and the link is set to its rest length. */
            if (a->pos.y < 0.0f || b->pos.y < 0.0f) {
                if (a->pos.y < 0.0f) {
                    a->pos.y = 1e-5f;
                }
                if (b->pos.y < 0.0f) {
                    b->pos.y = 1e-5f;
                }
                d.x = a->pos.x - b->pos.x;
                d.y = a->pos.y - b->pos.y;
                d.z = a->pos.z - b->pos.z;
                t = ppc_len2(d.x, d.y, d.z);
                accessory_link_apply_t(a, b, link->len2, &d, &t);
            }
        }
        accessory_push_out_sphere_body(acc, 1, 0.35f, 0.066f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 7, 0.101f, 0.0f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 7, 0.1f, 0.1f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 7, 0.1f, 0.2f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 12, 0.101f, 0.0f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 12, 0.1f, 0.1f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 12, 0.1f, 0.2f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 1, 0.711f, 0.549f, -0.642f, 0.0f);
    }

    /* While g_frame_counter % 90 < 20, every node's velocity gets -0.001 times the unit vector from its rest
     * point to its position (a pull towards the rest point). */
    if ((u32)g_frame_counter % 90 < 20) {
        bone = accessory_bone(acc);
        node = acc->nodes;
        for (i = 0; i < acc->node_num; i++, node++) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &rest);
            d.x = node->pos.x - rest.x;
            d.y = node->pos.y - rest.y;
            d.z = node->pos.z - rest.z;
            mathutil_vec_normalize_len(&d);
            node->vel.x = node->vel.x - 0.001f * d.x;
            node->vel.y = node->vel.y - 0.001f * d.y;
            node->vel.z = node->vel.z - 0.001f * d.z;
        }
    }
    /* Damping and wind (accessory_damp_wind), then the vertices. */
    accessory_damp_wind(acc);
    accessory_write_vertices(acc);
}

/* SHERLOK_MANT_U/O, SPADE_MANT: a cape of rows of `cols` nodes hanging from its pinned nodes (pinned
 * first, sorted by falling X - rising for SPADE_MANT; the first two rows and each row of free nodes by
 * rising Z); the free nodes of row r (of R rows) get weight -(r + 1) / (R + 1). */
static void accessory_mant_rows_build(Accessory* acc, u32 cols, s32 rising_x) {
    AccessoryNode* row;
    AccessoryNode* a;
    AccessoryNode* b;
    f32 w;
    u32 rows;
    u32 r;
    u32 c;
    u32 i;
    u32 j;

    accessory_build_nodes(acc);
    accessory_init_weights(acc);

    /* pinned nodes first */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags == 0 && b->flags != 0) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    /* each group by falling X (rising for SPADE_MANT) */
    a = acc->nodes;
    for (i = 0; i < acc->node_num; i++, a++) {
        b = &acc->nodes[i + 1];
        for (j = i + 1; j < acc->node_num; j++, b++) {
            if (a->flags == b->flags && (rising_x ? a->pos.x > b->pos.x : a->pos.x < b->pos.x)) {
                accessory_swap(a, b, sizeof(AccessoryNode));
            }
        }
    }
    accessory_sort_row_z(acc->nodes, cols);
    accessory_sort_row_z(&acc->nodes[cols], cols);

    /* the first free node */
    row = acc->nodes;
    for (i = acc->node_num; i != 0; i--, row++) {
        if (row[0].flags != 0 && row[1].flags == 0) {
            break;
        }
    }
    row++;
    rows = (acc->node_num - (u32)(row - acc->nodes)) / cols;
    for (r = 0; r < rows; r++, row += cols) {
        w = -(f32)(r + 1);
        for (c = 0; c < cols; c++) {
            row[c].weight = w / (f32)(rows + 1);
        }
        accessory_sort_row_z(row, cols);
    }
}

/* SHERLOK_MANT_U: the cape (rows of 13 nodes, 9 for the third model set). Links: the two diagonals of
 * each cell of the first row, neighbours in a row and neighbours in a column. */
/* @orig main_rel 0x001201E4 */
void accessory_sherlok_mant_u_init(Accessory* acc) {
    AccessoryNode* node;
    u32 cols;
    u32 rows;
    u32 k;
    u32 i;

    if (acc == NULL) {
        return;
    }
    cols = 13;
    if (acc->car->gma_index == 2) {
        cols = 9;
    }
    accessory_mant_rows_build(acc, cols, 0);

    rows = acc->node_num / cols;
    acc->link_num = rows * (cols - 1) + ((rows - 1) * cols + (cols - 1) * 2);
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", 9359);
    k = 0;
    node = acc->nodes;
    for (i = 0; i < cols - 1; i++, node++, k++) {
        acc->links[k].a = node;
        acc->links[k].b = &node[cols + 1];
        acc->links[k].len2 = accessory_node_dist2(acc->links[k].a, acc->links[k].b);
    }
    node = acc->nodes;
    for (i = 0; i < cols - 1; i++, node++, k++) {
        acc->links[k].a = &node[1];
        acc->links[k].b = &node[cols];
        acc->links[k].len2 = accessory_node_dist2(acc->links[k].a, acc->links[k].b);
    }
    node = acc->nodes;
    for (i = 0; i < acc->node_num - 1; i++, node++) {
        if ((i + 1) % cols != 0) {
            acc->links[k].a = node;
            acc->links[k].b = &node[1];
            acc->links[k].len2 = accessory_node_dist2(node, &node[1]);
            k++;
        }
    }
    node = acc->nodes;
    for (i = 0; i < acc->node_num - cols; i++, node++, k++) {
        acc->links[k].a = node;
        acc->links[k].b = &node[cols];
        acc->links[k].len2 = accessory_node_dist2(node, &node[cols]);
    }
}

/* SHERLOK_MANT_U: the fluttering of the cape (random pushes and two waves, stronger towards the middle
 * or the sides of a row, and upwards more towards the middle of the node list). `turn` selects the
 * second pattern (the "SEL_WAIT_01" motion between frames 30 and 350), whose pushes go the other way
 * round. */
static void accessory_sherlok_flutter(Accessory* acc, u32 cols, s32 turn) {
    AccessoryNode* node = acc->nodes;
    f32 k_mid;
    f32 k_edge;
    s32 col;
    s32 i;

    for (i = 0; (u32)i < acc->node_num; i++, node++) {
        /* Velocity = 0.8 * velocity + 0.2 * (pos - prev); the column col = i % cols gives k_mid and k_edge. */
        node->vel.x = node->vel.x * 0.8f;
        node->vel.y = node->vel.y * 0.8f;
        node->vel.z = node->vel.z * 0.8f;
        col = i % (s32)cols;
        node->vel.x = ppc_fmadds(node->pos.x - node->prev.x, 0.2f, node->vel.x);
        node->vel.y = ppc_fmadds(node->pos.y - node->prev.y, 0.2f, node->vel.y);
        node->vel.z = ppc_fmadds(node->pos.z - node->prev.z, 0.2f, node->vel.z);
        k_mid = 0.2f + 0.8f * (f32)(s32)(cols - col) / 9.0f;
        k_edge = 0.2f + 0.8f * (f32)col / 9.0f;
        /* k_mid: a random push along +z with `turn`, along -x without, and a random y push. */
        if (turn) {
            node->vel.z = node->vel.z + k_mid * (0.0012f * ((f32)(s32)accessory_rand() / 32767.0f));
        } else {
            node->vel.x = node->vel.x - k_mid * (0.0012f * ((f32)(s32)accessory_rand() / 32767.0f));
        }
        if ((u32)i < acc->node_num >> 1) {
            node->vel.y = node->vel.y + k_mid * ((0.0038f + 0.001f * (f32)i / (f32)(acc->node_num >> 1)) *
                                                     ((f32)(s32)accessory_rand() / 32767.0f) -
                                                 0.001f);
        } else {
            node->vel.y =
                node->vel.y + k_mid * ((0.0038f + 0.001f * (f32)(acc->node_num - i) / (f32)(acc->node_num >> 1)) *
                                           ((f32)(s32)accessory_rand() / 32767.0f) -
                                       0.001f);
        }
        /* A sine wave of period 39 in g_frame_counter scaled by k_mid (x with `turn`, z without), then a random
         * k_edge push along +x with `turn`, along +z without. */
        if (turn) {
            node->vel.x =
                node->vel.x +
                k_mid *
                    (0.0006f * mathutil_sin((s16)(s32)(-32768.0f +
                                                       65536.0f * (f32)((u32)(i / 4 + g_frame_counter) % 39) / 39.0f)));
            node->vel.x = node->vel.x + k_edge * (0.0012f * ((f32)(s32)accessory_rand() / 32767.0f));
        } else {
            node->vel.z =
                node->vel.z +
                k_mid *
                    (0.0006f * mathutil_sin((s16)(s32)(-32768.0f +
                                                       65536.0f * (f32)((u32)(i / 4 + g_frame_counter) % 39) / 39.0f)));
            node->vel.z = node->vel.z + k_edge * (0.0012f * ((f32)(s32)accessory_rand() / 32767.0f));
        }
        /* k_edge: a random y push, then a sine wave of period 29 in g_frame_counter (z with `turn`, x without). */
        if ((u32)i < acc->node_num >> 1) {
            node->vel.y = node->vel.y + k_edge * ((0.0015f + 0.0005f * (f32)i / (f32)(acc->node_num >> 1)) *
                                                  ((f32)(s32)accessory_rand() / 32767.0f));
        } else {
            node->vel.y =
                node->vel.y + k_edge * ((0.0015f + 0.0005f * (f32)(acc->node_num - i) / (f32)(acc->node_num >> 1)) *
                                        ((f32)(s32)accessory_rand() / 32767.0f));
        }
        if (turn) {
            node->vel.z =
                node->vel.z -
                k_edge *
                    (0.0006f * mathutil_sin((s16)(s32)(-32768.0f +
                                                       65536.0f * (f32)((u32)(i / 4 + g_frame_counter) % 29) / 29.0f)));
        } else {
            node->vel.x =
                node->vel.x +
                k_edge *
                    (0.0006f * mathutil_sin((s16)(s32)(-32768.0f +
                                                       65536.0f * (f32)((u32)(i / 4 + g_frame_counter) % 29) / 29.0f)));
        }
    }
}

/* SHERLOK_MANT_U: gravity, the links in reverse order 6 times with the motion "SEL_DEC" (else twice;
 * the diagonals also lengthened when much shorter), with the motions other than "CAR_SEL", "SEL_WAIT",
 * "SEL_WAIT_02" and "SEL_WAIT_01" also spheres of the body; then those motions flutter the cape, the
 * others let it calm down (pulled back towards the rest shape, except for 1..10 random frames after every
 * 30) and blow it with the wind. The free positions are shared with SHERLOK_MANT_O; nothing is drawn
 * below the floor. */
/* @orig main_rel 0x00120804 */
void accessory_sherlok_mant_u_update(Accessory* acc) {
    GmaSkinVtx* vtx;
    AccessoryNode* node;
    AccessoryNode* a;
    AccessoryNode* b;
    AccessoryLink* link;
    MotBone* bone;
    Vec* dst;
    Vec wind;
    Vec rest;
    Vec d;
    f32 t;
    f32 k;
    f32 y;
    s32 mode;
    s32 n;
    u32 cols;
    u32 iters;
    u32 iter;
    u32 i;
    s32 j;

    print_locate(20, 20);
    if (acc == NULL || acc->model == NULL) {
        return;
    }
    vtx = avdisp_get_skin_vtxs(acc->model);
    /* cols, the nodes per row for the flutter, the link test and accessory_calc_normals: 13, or 9 for gma_index 2. */
    cols = 13;
    if (acc->car->gma_index == 2) {
        cols = 9;
    }
    accessory_reset_if_requested(acc);
    accessory_step_free(acc);
    accessory_place_pinned(acc);

    /* 0: calm down, 1: flutter, 2: flutter the other way round */
    if (strcmp(rob_anim_get_name(&acc->car->anim), "CAR_SEL") == 0 || strcmp(rob_anim_get_name(&acc->car->anim), "SEL_WAIT") == 0 ||
        strcmp(rob_anim_get_name(&acc->car->anim), "SEL_WAIT_02") == 0) {
        mode = 1;
    } else if (strcmp(rob_anim_get_name(&acc->car->anim), "SEL_WAIT_01") != 0) {
        mode = 0;
    } else if (acc->car->anim.motion->frame > 350.0f) {
        mode = 1;
    } else if (acc->car->anim.motion->frame > 30.0f) {
        mode = 2;
    } else {
        mode = 1;
    }
    iters = 2;
    if (strcmp(rob_anim_get_name(&acc->car->anim), "SEL_DEC") == 0) {
        iters = 6;
    }

    /* Each round: the links from the last to the first (accessory_mant_correct), then the body spheres in mode 0. */
    for (iter = 0; iter < iters; iter++) {
        n = (s32)acc->link_num - 1;
        link = &acc->links[n];
        for (; n >= 0; n--, link--) {
            a = link->a;
            b = link->b;
            if (a == NULL || b == NULL) {
                continue;
            }
            d.x = a->pos.x - b->pos.x;
            d.y = a->pos.y - b->pos.y;
            d.z = a->pos.z - b->pos.z;
            t = ppc_len2(d.x, d.y, d.z);
            if (t - 1e-4f > link->len2) {
                accessory_mant_correct(a, b, link->len2, &d, &t);
            }
            if (0.001f + t < link->len2 && n < (s32)((cols - 1) * 2)) {
                accessory_mant_correct(a, b, link->len2, &d, &t);
            }
        }
        if (mode == 0) {
            accessory_push_out_sphere_body(acc, 1, 0.142f, 0.115f, 0.0f, 0.0f);
            accessory_push_out_sphere_body(acc, 16, 0.131f, 0.0f, 0.0f, 0.0f);
            accessory_push_out_sphere_body(acc, 18, 0.13f, 0.141f, 0.0f, 0.0f);
            accessory_push_out_sphere_body(acc, 23, 0.13f, 0.141f, 0.0f, 0.0f);
            if (strcmp(rob_anim_get_name(&acc->car->anim), "SEL_DEC") == 0) {
                accessory_push_out_sphere_body(acc, 18, 0.128f, 0.027f, 0.0f, 0.0f);
                accessory_push_out_sphere_body(acc, 23, 0.128f, 0.027f, 0.0f, 0.0f);
            }
            accessory_push_out_sphere_body(acc, 19, 0.119f, 0.051f, 0.0f, 0.0f);
            accessory_push_out_sphere_body(acc, 24, 0.119f, 0.051f, 0.0f, 0.0f);
            accessory_push_out_sphere_body(acc, 19, 0.115f, 0.183f, 0.0f, 0.0f);
            accessory_push_out_sphere_body(acc, 24, 0.115f, 0.183f, 0.0f, 0.0f);
        }
    }

    /* Modes 1 and 2 flutter (mode 2 with `turn`); mode 0 pulls the nodes back towards the rest shape while
     * timer < 30, then adds damping and the wind. */
    if (mode != 0) {
        /* (the original has the flutter inline twice, for each direction) */
        if (mode == 2) {
            accessory_sherlok_flutter(acc, cols, 1);
        } else {
            accessory_sherlok_flutter(acc, cols, 0);
        }
    } else {
        if (acc->timer < 30) {
            bone = accessory_bone(acc);
            node = acc->nodes;
            for (i = 0; i < acc->node_num; i++, node++) {
                mathutil_mtxA_from_mtx(bone->mtx);
                mathutil_mtxA_tf_point(&node->rest, &rest);
                d.x = node->pos.x - rest.x;
                d.y = node->pos.y - rest.y;
                d.z = node->pos.z - rest.z;
                mathutil_vec_normalize_len(&d);
                k = -0.001f;
                node->vel.x = ppc_fmadds(d.x, k, node->vel.x);
                node->vel.y = ppc_fmadds(d.y, k, node->vel.y);
                node->vel.z = ppc_fmadds(d.z, k, node->vel.z);
            }
        }
        /* In mode 0 timer counts down by 1 per call; below 0 it restarts at 30..39. */
        acc->timer--;
        if (acc->timer < 0) {
            acc->timer = (s32)accessory_rand() % 10 + 30;
        }
        node = acc->nodes;
        for (i = 0; i < acc->node_num; i++, node++) {
            accessory_get_wind(&wind);
            node->vel.x = node->vel.x * 0.8f;
            node->vel.y = node->vel.y * 0.8f;
            node->vel.z = node->vel.z * 0.8f;
            d.x = node->pos.x - node->prev.x;
            d.y = node->pos.y - node->prev.y;
            d.z = node->pos.z - node->prev.z;
            node->vel.x = ppc_fmadds(d.x, 0.2f, node->vel.x);
            node->vel.y = ppc_fmadds(d.y, 0.2f, node->vel.y);
            node->vel.z = ppc_fmadds(d.z, 0.2f, node->vel.z);
            node->vel.x = ppc_fmadds(wind.x, 0.5f, node->vel.x);
            node->vel.y = ppc_fmadds(wind.y, 0.5f, node->vel.y);
            node->vel.z = ppc_fmadds(wind.z, 0.5f, node->vel.z);
        }
    }

    /* The normals; the free positions go to s_accessory_shared_pos with y below 0 raised to 1e-4. */
    accessory_calc_normals(acc, cols);
    node = acc->nodes;
    dst = s_accessory_shared_pos;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (!(node->flags & ACCESSORY_NODE_PINNED)) {
            *dst = node->pos;
            if (dst->y < 0.0f) {
                dst->y = 1e-4f;
            }
            dst++;
        }
    }

    /* The vertices are written from the node positions with a y below 0 raised to 1e-4; node->pos keeps its y. */
    mathutil_mtxA_from_mtx(accessory_bone(acc)->mtx);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        y = node->pos.y;
        if (node->pos.y < 0.0f) {
            node->pos.y = 1e-4f;
        }
        for (j = 0; j < node->vtx_num; j++) {
            mathutil_mtxA_rigid_inv_tf_point(&node->pos, &vtx[node->vtx[j]].pos);
        }
        node->pos.y = y;
    }
}

/* SHERLOK_MANT_O: the same cape as SHERLOK_MANT_U, without links (it takes the positions of
 * SHERLOK_MANT_U). */
/* @orig main_rel 0x00122348 */
void accessory_sherlok_mant_o_init(Accessory* acc) {
    u32 cols;

    if (acc == NULL) {
        return;
    }
    cols = 13;
    if (acc->car->gma_index == 2) {
        cols = 9;
    }
    accessory_mant_rows_build(acc, cols, 0);
}

/* SHERLOK_MANT_O: the free nodes take the positions SHERLOK_MANT_U stored. */
/* @orig main_rel 0x0012277C */
void accessory_sherlok_mant_o_update(Accessory* acc) {
    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    accessory_load_shared(acc);
    accessory_write_vertices(acc);
}

/* SPADE_MANT: the cape (rows of 12 nodes, 8 for the third model set). Links: the two diagonals of each
 * cell of the first two rows, neighbours in a row and neighbours in a column. */
/* @orig main_rel 0x0012295C */
void accessory_spade_mant_init(Accessory* acc) {
    AccessoryNode* node;
    u32 cols;
    u32 rows;
    u32 k;
    u32 i;

    if (acc == NULL) {
        return;
    }
    /* cols: 12 nodes per row, 8 with the third model set (gma_index 2); accessory_mant_rows_build (rising_x 1) makes,
     * sorts and weights the nodes. */
    cols = 12;
    if (acc->car->gma_index == 2) {
        cols = 8;
    }
    accessory_mant_rows_build(acc, cols, 1);

    /* link_num = row neighbours + column neighbours + 4 * (cols - 1) diagonals: the count the loops that follow make
     * when node_num is a multiple of cols. */
    rows = acc->node_num / cols;
    acc->link_num = rows * (cols - 1) + ((rows - 1) * cols + (cols - 1) * 4);
    acc->links = alloc_calloc(g_main_heap, acc->link_num * sizeof(AccessoryLink), "accessory.c", 10138);
    /* The two diagonals of each cell between rows 0 and 1, then of each cell between rows 1 and 2. */
    k = 0;
    node = acc->nodes;
    for (i = 0; i < cols - 1; i++, node++, k++) {
        acc->links[k].a = node;
        acc->links[k].b = &node[cols + 1];
        acc->links[k].len2 = accessory_node_dist2(acc->links[k].a, acc->links[k].b);
    }
    node = acc->nodes;
    for (i = 0; i < cols - 1; i++, node++, k++) {
        acc->links[k].a = &node[1];
        acc->links[k].b = &node[cols];
        acc->links[k].len2 = accessory_node_dist2(acc->links[k].a, acc->links[k].b);
    }
    node = acc->nodes;
    for (i = 0; i < cols - 1; i++, node++, k++) {
        acc->links[k].a = &node[cols];
        acc->links[k].b = &node[cols * 2 + 1];
        acc->links[k].len2 = accessory_node_dist2(acc->links[k].a, acc->links[k].b);
    }
    node = acc->nodes;
    for (i = 0; i < cols - 1; i++, node++, k++) {
        acc->links[k].a = &node[cols + 1];
        acc->links[k].b = &node[cols * 2];
        acc->links[k].len2 = accessory_node_dist2(acc->links[k].a, acc->links[k].b);
    }
    /* Neighbours in a row (none across the end of a row), then node i to node i + cols (the next row) for
     * i < node_num - cols. */
    node = acc->nodes;
    for (i = 0; i < acc->node_num - 1; i++, node++) {
        if ((i + 1) % cols != 0) {
            acc->links[k].a = node;
            acc->links[k].b = &node[1];
            acc->links[k].len2 = accessory_node_dist2(node, &node[1]);
            k++;
        }
    }
    node = acc->nodes;
    for (i = 0; i < acc->node_num - cols; i++, node++, k++) {
        acc->links[k].a = node;
        acc->links[k].b = &node[cols];
        acc->links[k].len2 = accessory_node_dist2(node, &node[cols]);
    }
}

/* SPADE_MANT: gravity, then 4 times (twice for the third model set): the links (the diagonals also
 * lengthened when much shorter; free nodes below the floor lifted) and spheres of the head (bone 16),
 * the upper arms (18, 23) and the forearms (19, 24); a pull back towards the rest shape except for
 * 6..25 random frames after every 35; damping and wind. */
/* @orig main_rel 0x00123050 */
void accessory_spade_mant_update(Accessory* acc) {
    AccessoryNode* node;
    AccessoryNode* a;
    AccessoryNode* b;
    AccessoryLink* link;
    MotBone* bone;
    Vec wind;
    Vec rest;
    Vec d;
    f32 t;
    u32 cols;
    u32 iters;
    u32 iter;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    /* cols, the nodes per row for the link test below and accessory_calc_normals: 12, or 8 for gma_index 2. */
    cols = 12;
    if (acc->car->gma_index == 2) {
        cols = 8;
    }
    /* Free nodes take their step (accessory_step_free); the pinned ones follow the bone. */
    accessory_step_free(acc);
    accessory_place_pinned(acc);

    /* 4 rounds, 2 for gma_index 2: the links, then the 13 spheres on bones 16, 18, 19, 23 and 24. */
    iters = 4;
    if (acc->car->gma_index == 2) {
        iters = 2;
    }
    for (iter = 0; iter < iters; iter++) {
        link = acc->links;
        for (i = 0; i < acc->link_num; i++, link++) {
            a = link->a;
            b = link->b;
            if (a == NULL || b == NULL) {
                continue;
            }
            d.x = a->pos.x - b->pos.x;
            d.y = a->pos.y - b->pos.y;
            d.z = a->pos.z - b->pos.z;
            t = ppc_len2(d.x, d.y, d.z);
            if (t - 1e-4f > link->len2) {
                accessory_mant_correct(a, b, link->len2, &d, &t);
            }
            if (0.001f + t < link->len2 && i < (cols - 1) * 4) {
                accessory_mant_correct(a, b, link->len2, &d, &t);
            }
            /* Links of two free nodes with an end below y 0: the ends below are lifted to y 1e-5 and the link is
             * corrected (accessory_mant_correct). */
            if ((a->pos.y < 0.0f || b->pos.y < 0.0f) && !(a->flags & ACCESSORY_NODE_PINNED) &&
                !(b->flags & ACCESSORY_NODE_PINNED)) {
                if (a->pos.y < 0.0f) {
                    a->pos.y = 1e-5f;
                }
                if (b->pos.y < 0.0f) {
                    b->pos.y = 1e-5f;
                }
                d.x = a->pos.x - b->pos.x;
                d.y = a->pos.y - b->pos.y;
                d.z = a->pos.z - b->pos.z;
                t = ppc_len2(d.x, d.y, d.z);
                accessory_mant_correct(a, b, link->len2, &d, &t);
            }
        }
        accessory_push_out_sphere_body(acc, 16, 0.102f, 0.047f, 0.082f, 0.0f);
        accessory_push_out_sphere_body(acc, 18, 0.06f, -0.004f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 18, 0.075f, 0.12f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 19, 0.075f, 0.0f, -0.019f, 0.0f);
        accessory_push_out_sphere_body(acc, 19, 0.11f, 0.265f, -0.028f, 0.0f);
        accessory_push_out_sphere_body(acc, 23, 0.06f, -0.004f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 23, 0.075f, 0.12f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 24, 0.075f, 0.0f, -0.019f, 0.0f);
        accessory_push_out_sphere_body(acc, 24, 0.11f, 0.265f, -0.028f, 0.0f);
        accessory_push_out_sphere_body(acc, 18, 0.08f, 0.08f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 19, 0.105f, 0.138f, -0.025f, 0.0f);
        accessory_push_out_sphere_body(acc, 23, 0.08f, 0.08f, 0.0f, 0.0f);
        accessory_push_out_sphere_body(acc, 24, 0.105f, 0.138f, -0.025f, 0.0f);
    }

    /* While timer < 35, every node's velocity gets -0.001 times the unit vector from its rest point to its
     * position (a pull towards the rest point). */
    if (acc->timer < 35) {
        bone = accessory_bone(acc);
        node = acc->nodes;
        for (i = 0; i < acc->node_num; i++, node++) {
            mathutil_mtxA_from_mtx(bone->mtx);
            mathutil_mtxA_tf_point(&node->rest, &rest);
            d.x = node->pos.x - rest.x;
            d.y = node->pos.y - rest.y;
            d.z = node->pos.z - rest.z;
            mathutil_vec_normalize_len(&d);
            node->vel.x = node->vel.x - 0.001f * d.x;
            node->vel.y = node->vel.y - 0.001f * d.y;
            node->vel.z = node->vel.z - 0.001f * d.z;
        }
    }
    /* timer counts down by 1 per call; below 0 it restarts at 40..59. */
    acc->timer--;
    if (acc->timer < 0) {
        acc->timer = (s32)accessory_rand() % 20 + 40;
    }

    /* Velocity = 0.59 * velocity + 0.4 * (pos - prev) + 0.5 * the wind; then the normals and the vertices. */
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        accessory_get_wind(&wind);
        node->vel.x = (f32)(node->vel.x * 0.59);
        node->vel.y = (f32)(node->vel.y * 0.59);
        node->vel.z = (f32)(node->vel.z * 0.59);
        node->vel.x = (f32)(node->vel.x + 0.4 * (node->pos.x - node->prev.x));
        node->vel.y = (f32)(node->vel.y + 0.4 * (node->pos.y - node->prev.y));
        node->vel.z = (f32)(node->vel.z + 0.4 * (node->pos.z - node->prev.z));
        node->vel.x = (f32)(node->vel.x + 0.5 * wind.x);
        node->vel.y = (f32)(node->vel.y + 0.5 * wind.y);
        node->vel.z = (f32)(node->vel.z + 0.5 * wind.z);
    }
    accessory_calc_normals(acc, cols);
    accessory_write_vertices(acc);
}

/* DAIGOROH_JACKET: rows of 9 nodes. */
/* @orig main_rel 0x001244F0 */
void accessory_daigoroh_jacket_init(Accessory* acc) {
    if (acc == NULL) {
        return;
    }
    accessory_jacket_build(acc, 9, 10500);
}

/* DAIGOROH_JACKET / LILY_JACKET: gravity, then 4 times the links and a sphere of the chest (bone 1)
 * around (x, y, 0); damping and wind. */
static void accessory_jacket_step(Accessory* acc, f32 radius, f32 x, f32 y) {
    AccessoryLink* link;
    u32 iter;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    accessory_step_free(acc);
    accessory_place_pinned(acc);

    for (iter = 0; iter < 4; iter++) {
        link = acc->links;
        for (i = 0; i < acc->link_num; i++, link++) {
            accessory_solve_link(link);
        }
        accessory_push_out_sphere_body(acc, 1, radius, x, y, 0.0f);
    }
    accessory_damp_wind(acc);
    accessory_write_vertices(acc);
}

/* DAIGOROH_JACKET */
/* @orig main_rel 0x00124AD4 */
void accessory_daigoroh_jacket_update(Accessory* acc) { accessory_jacket_step(acc, 0.081f, 0.049f, -0.016f); }

/* LILY_JACKET: rows of 13 nodes. */
/* @orig main_rel 0x001250D0 */
void accessory_lily_jacket_init(Accessory* acc) {
    if (acc == NULL) {
        return;
    }
    accessory_jacket_build(acc, 13, 10743);
}

/* LILY_JACKET */
/* @orig main_rel 0x001256EC */
void accessory_lily_jacket_update(Accessory* acc) { accessory_jacket_step(acc, 0.069f, 0.038f, -0.008f); }

/* LILY_ERI: no links; the weights grow linearly with X from -1 (smallest X) to 0 (largest X). */
/* @orig main_rel 0x00125CE8 */
void accessory_lily_collar_init(Accessory* acc) {
    AccessoryNode* node;
    f32 min;
    f32 max;
    f32 range;
    u32 i;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    accessory_init_weights(acc);

    min = 100000.0f;
    max = -100000.0f;
    node = acc->nodes;
    for (i = acc->node_num; i != 0; i--, node++) {
        if (node->pos.x < min) {
            min = node->pos.x;
        }
        if (node->pos.x > max) {
            max = node->pos.x;
        }
    }
    range = max - min;
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        node->weight = -1.0f + (node->pos.x - min) / range;
    }
}

/* LILY_ERI: all nodes move with half the wind (no gravity) and are pulled towards their rest positions
 * (weight^2, 0.2 .. 0.98, sideways; 98% vertically), at most 0.02 from them. */
/* @orig main_rel 0x00125DF0 */
void accessory_lily_collar_update(Accessory* acc) {
    AccessoryNode* node;
    MotBone* bone;
    Vec wind;
    Vec rest;
    f32 k;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        accessory_get_wind(&wind);
        node->prev = node->pos;
        node->pos.x = (f32)(node->pos.x + (node->vel.x + 0.5 * wind.x));
        node->pos.y = (f32)(node->pos.y + (node->vel.y + 0.5 * wind.y));
        node->pos.z = (f32)(node->pos.z + (node->vel.z + 0.5 * wind.z));
        node->vel.x = node->vel.x + wind.x;
        node->vel.y = node->vel.y + wind.y;
        node->vel.z = node->vel.z + wind.z;
    }

    node = acc->nodes;
    bone = accessory_bone(acc);
    for (i = 0; i < acc->node_num; i++, node++) {
        k = fabsf(node->weight);
        k = k * k;
        if (k < 0.2f) {
            k = 0.2f;
        }
        if (k > 0.98f) {
            k = 0.98f;
        }
        mathutil_mtxA_from_mtx(bone->mtx);
        mathutil_mtxA_tf_point(&node->rest, &rest);
        node->pos.x = node->pos.x + k * (rest.x - node->pos.x);
        node->pos.y = node->pos.y + (f32)(0.98 * (rest.y - node->pos.y));
        node->pos.z = node->pos.z + k * (rest.z - node->pos.z);
    }
    accessory_limit_to_rest(acc, 0.02f);

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        node->vel.x = 0.95f * (node->pos.x - node->prev.x);
        node->vel.y = 0.98f * (node->pos.y - node->prev.y);
        node->vel.z = 0.95f * (node->pos.z - node->prev.z);
    }
    accessory_write_vertices(acc);
}

/* DIGIBOY_MOMO_R/L */
/* @orig main_rel 0x001262A4 */
void accessory_digiboy_momo_init(Accessory* acc) {
    if (acc == NULL) {
        return;
    }
    accessory_momo_build(acc, 64, 11761, 1);
}

/* DIGIBOY_MOMO_R/L */
/* @orig main_rel 0x00126774 */
void accessory_digiboy_momo_update(Accessory* acc) { accessory_momo_step(acc); }

/* NEELSEN_JACKET, GOROH_JACKET, ROGER_JACKET: rows of 11, 15 and 13 nodes. */
/* @orig main_rel 0x00126DE8 */
void accessory_jacket_init(Accessory* acc) {
    u32 cols = 13; /* port: unset in the original for other pilots (no other kind uses this function) */
    s32 model;

    if (acc == NULL) {
        return;
    }
    model = acc->car->model;
    if (model == 27) {
        cols = 13; /* ROGER */
    } else if (model == 4) {
        cols = 15; /* GOROH */
    } else if (model == 22) {
        cols = 11; /* NEELSEN */
    }
    accessory_jacket_build(acc, cols, 12100);
}

/* NEELSEN_JACKET, GOROH_JACKET, ROGER_JACKET: gravity, then 4 times the links and the spheres of the
 * pilot's chest (bone 1; NEELSEN also a large one in front); damping and wind. */
/* @orig main_rel 0x0012744C */
void accessory_jacket_update(Accessory* acc) {
    AccessoryLink* link;
    s32 model;
    u32 iter;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);
    accessory_step_free(acc);
    accessory_place_pinned(acc);

    for (iter = 0; iter < 4; iter++) {
        link = acc->links;
        for (i = 0; i < acc->link_num; i++, link++) {
            accessory_solve_link(link);
        }
        model = acc->car->model;
        if (model == 27) {
            /* ROGER */
            accessory_push_out_sphere_body(acc, 1, 0.1f, 0.057f, -0.021f, 0.0f);
            accessory_push_out_sphere_body(acc, 1, 0.1f, 0.127f, -0.021f, 0.0f);
        } else if (model == 4) {
            /* GOROH */
            accessory_push_out_sphere_body(acc, 1, 0.148f, 0.057f, -0.02f, 0.0f);
            accessory_push_out_sphere_body(acc, 1, 0.145f, 0.127f, -0.02f, 0.0f);
        } else if (model == 22) {
            /* NEELSEN */
            accessory_push_out_sphere_body(acc, 1, 0.085f, 0.057f, -0.008f, 0.0f);
            accessory_push_out_sphere_body(acc, 1, 0.076f, 0.127f, -0.008f, 0.0f);
            accessory_push_out_sphere_body(acc, 1, 2.144f, 2.225f, 0.0f, 0.0f);
        }
    }
    accessory_damp_wind(acc);
    accessory_write_vertices(acc);
}

/* FALCON_KATAATE, BLOOD_KATAATE_2, JODY_KATAATE_R/L (the shoulder pads): init. Built like the other
 * kinds, but every node keeps weight 0 (the pads are rigid: the update never simulates them). */
/* @orig main_rel 0x00127FB8 */
void accessory_shoulder_pad_init(Accessory* acc) {
    AccessoryNode* node;
    u32 i;

    if (acc == NULL) {
        return;
    }
    accessory_build_nodes(acc);
    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        if (node->flags & 1) {
            node->flags = 0;
            node->weight = 0.0f;
        } else {
            node->flags = ACCESSORY_NODE_PINNED;
            node->weight = 0.0f;
        }
    }
}

/* The shoulder pads: update. The nodes are put at their rest position on the bone, turned about the
 * bone's Z axis in some motions (BLOOD FALCON "WIN_4TH" by 90 degrees; CAPTAIN FALCON "WIN_1ST" by 90
 * degrees outside the winning mode, "WIN_3RD" by 45 degrees). Then spheres around the chest (bone 1)
 * and the upper arm / forearm (bones 12 and 13; JODY_KATAATE_L: 7 and 13) turn the whole pad about
 * the shoulder (bone 12, JODY_KATAATE_L 7) until no node is inside them (skipped in some motions). */
/* @orig main_rel 0x00128038 */
void accessory_shoulder_pad_update(Accessory* acc) {
    AccessoryNode* node;
    MotBone* bone;
    Mtx rot;
    s32 model;
    u32 i;

    if (acc == NULL || acc->model == NULL) {
        return;
    }
    (void)avdisp_get_skin_vtxs(acc->model);
    accessory_reset_if_requested(acc);

    bone = accessory_bone(acc);
    model = acc->car->model;
    if (model == 24) {
        /* BLOOD FALCON */
        if (strcmp(rob_anim_get_name(&acc->car->anim), "WIN_4TH") == 0) {
            mathutil_mtxA_from_identity();
            mathutil_mtxA_rotate_z(0x4000);
            mathutil_mtxA_to_mtx(rot);
        } else {
            mathutil_mtxA_from_identity();
            mathutil_mtxA_to_mtx(rot);
        }
    } else if (model == 6) {
        /* CAPTAIN FALCON */
        if (strcmp(rob_anim_get_name(&acc->car->anim), "WIN_1ST") == 0 && g_game_mode != MD_WINNING) {
            mathutil_mtxA_from_identity();
            mathutil_mtxA_rotate_z(0x4000);
            mathutil_mtxA_to_mtx(rot);
        } else if (strcmp(rob_anim_get_name(&acc->car->anim), "WIN_3RD") == 0) {
            mathutil_mtxA_from_identity();
            mathutil_mtxA_rotate_z(0x2000);
            mathutil_mtxA_to_mtx(rot);
        } else {
            mathutil_mtxA_from_identity();
            mathutil_mtxA_to_mtx(rot);
        }
    } else {
        /* JODY SUMMER (model 1).
         * port: the console only sets `rot` for model 1 and leaves it unset for other pilots; no other
         * pilot has a kind that uses this function. */
        mathutil_mtxA_from_identity();
        mathutil_mtxA_to_mtx(rot);
    }

    node = acc->nodes;
    for (i = 0; i < acc->node_num; i++, node++) {
        mathutil_mtxA_from_mtx(bone->mtx);
        mathutil_mtxA_mult_right(rot);
        mathutil_mtxA_tf_point(&node->rest, &node->pos);
    }

    model = acc->car->model;
    if (model == 24) {
        accessory_push_out_sphere_rotate(acc, 1, 12, 0.082f, 0.097f, -0.023f, 0.034f);
        if (strcmp(rob_anim_get_name(&acc->car->anim), "WIN_4TH") != 0 &&
            strcmp(rob_anim_get_name(&acc->car->anim), "SEL_DEC") != 0) {
            accessory_push_out_sphere_rotate(acc, 12, 12, 0.06f, 0.025f, 0.002f, -0.004f);
            accessory_push_out_sphere_rotate(acc, 12, 12, 0.055f, 0.067f, 0.001f, -0.007f);
            accessory_push_out_sphere_rotate(acc, 12, 12, 0.05f, 0.103f, 0.005f, -0.013f);
            accessory_push_out_sphere_rotate(acc, 13, 12, 0.041f, 0.0f, 0.001f, -0.014f);
            accessory_push_out_sphere_rotate(acc, 13, 12, 0.041f, 0.048f, 0.003f, -0.012f);
            accessory_push_out_sphere_rotate(acc, 13, 12, 0.034f, 0.096f, 0.003f, -0.012f);
        }
    } else if (model == 6) {
        accessory_push_out_sphere_rotate(acc, 1, 12, 0.082f, 0.097f, -0.023f, 0.034f);
        if (strcmp(rob_anim_get_name(&acc->car->anim), "WIN_1ST") != 0) {
            accessory_push_out_sphere_rotate(acc, 12, 12, 0.06f, 0.025f, 0.002f, -0.004f);
            accessory_push_out_sphere_rotate(acc, 12, 12, 0.055f, 0.067f, 0.001f, -0.007f);
            accessory_push_out_sphere_rotate(acc, 12, 12, 0.05f, 0.103f, 0.005f, -0.013f);
            accessory_push_out_sphere_rotate(acc, 13, 12, 0.041f, 0.0f, 0.001f, -0.014f);
            accessory_push_out_sphere_rotate(acc, 13, 12, 0.041f, 0.048f, 0.003f, -0.012f);
            accessory_push_out_sphere_rotate(acc, 13, 12, 0.034f, 0.096f, 0.003f, -0.012f);
        }
    } else if (model == 1) {
        if (s_accessory_bones[acc->kind] == 11) {
            /* JODY_KATAATE_R */
            accessory_push_out_sphere_rotate(acc, 1, 12, 0.062f, 0.097f, -0.023f, 0.034f);
            accessory_push_out_sphere_rotate(acc, 12, 12, 0.04f, 0.025f, 0.002f, -0.004f);
            accessory_push_out_sphere_rotate(acc, 12, 12, 0.035f, 0.067f, 0.001f, -0.007f);
            accessory_push_out_sphere_rotate(acc, 12, 12, 0.03f, 0.103f, 0.005f, -0.013f);
            accessory_push_out_sphere_rotate(acc, 13, 12, 0.021f, 0.0f, 0.001f, -0.014f);
            accessory_push_out_sphere_rotate(acc, 13, 12, 0.021f, 0.048f, 0.003f, -0.012f);
            accessory_push_out_sphere_rotate(acc, 13, 12, 0.014f, 0.096f, 0.003f, -0.012f);
        } else {
            /* JODY_KATAATE_L */
            accessory_push_out_sphere_rotate(acc, 1, 7, 0.062f, 0.097f, -0.023f, 0.034f);
            accessory_push_out_sphere_rotate(acc, 7, 7, 0.04f, 0.025f, 0.002f, -0.004f);
            accessory_push_out_sphere_rotate(acc, 7, 7, 0.035f, 0.067f, 0.001f, -0.007f);
            accessory_push_out_sphere_rotate(acc, 7, 7, 0.03f, 0.103f, 0.005f, -0.013f);
            accessory_push_out_sphere_rotate(acc, 13, 7, 0.021f, 0.0f, 0.001f, -0.014f);
            accessory_push_out_sphere_rotate(acc, 13, 7, 0.021f, 0.048f, 0.003f, -0.012f);
            accessory_push_out_sphere_rotate(acc, 13, 7, 0.014f, 0.096f, 0.003f, -0.012f);
        }
    }
    accessory_write_vertices(acc);
}

/* The wind: every 16 frames a new random vector (x and z -0.0002..0.0002, y -0.0001..0.0001) whose
 * length is limited to 0.004; cleared by accessory_create. */
/* @orig main_rel 0x001286F4 */
void accessory_get_wind(Vec* out) {
    f32 len2;
    f32 s;

    if ((g_frame_counter & 0xF) == 0) {
        s_accessory_wind.x = -0.0002f + 0.0004f * ((f32)(s32)accessory_rand() / 32767.0f);
        s_accessory_wind.y = -0.0001f + 0.0002f * ((f32)(s32)accessory_rand() / 32767.0f);
        s_accessory_wind.z = -0.0002f + 0.0004f * ((f32)(s32)accessory_rand() / 32767.0f);
        len2 = ppc_len2(s_accessory_wind.x, s_accessory_wind.y, s_accessory_wind.z);
        if (len2 > 1.6000002e-05f) {
            s = 0.004f / mathutil_sqrt(len2);
            s_accessory_wind.x = s_accessory_wind.x * s;
            s_accessory_wind.y = s_accessory_wind.y * s;
            s_accessory_wind.z = s_accessory_wind.z * s;
        }
    }
    *out = s_accessory_wind;
}

/* Swaps two blocks of `size` bytes: the nodes (0x44 bytes) and 12-byte records through a stack
 * buffer, anything else through a temporary block of the main heap. Every caller swaps nodes. */
/* @orig main_rel 0x00128884 */
void accessory_swap(void* a, void* b, s32 size) {
    u8 tmp_node[sizeof(AccessoryNode)];
    u8 tmp_12[12];
    void* tmp;

    switch (size) {
        case sizeof(AccessoryNode):
            mem_copy_fast(tmp_node, a, size);
            mem_copy_fast(a, b, size);
            mem_copy_fast(b, tmp_node, size);
            break;
        case 12:
            mem_copy_fast(tmp_12, a, size);
            mem_copy_fast(a, b, size);
            mem_copy_fast(b, tmp_12, size);
            break;
        default:
            tmp = alloc_malloc(g_main_heap, size, "accessory.c", 12429);
            mem_copy_fast(tmp, a, size);
            mem_copy_fast(a, b, size);
            mem_copy_fast(b, tmp, size);
            alloc_free(g_main_heap, tmp, "accessory.c", 12433);
            break;
    }
}

/* Squared distance between the positions of two nodes. */
/* @orig main_rel 0x001289BC */
f32 accessory_node_dist2(const AccessoryNode* a, const AccessoryNode* b) {
    f32 dx = a->pos.x - b->pos.x;
    f32 dy = a->pos.y - b->pos.y;
    f32 dz = a->pos.z - b->pos.z;

    return ppc_len2(dx, dy, dz);
}

/* Distance of `p` from the line through `a` and `b` (|ap| * sin of the angle between ap and ab). */
/* @orig main_rel 0x001289F0 */
f32 accessory_dist_to_line(const Vec* a, const Vec* b, const Vec* p) {
    Vec ap;
    Vec ab;
    f32 cos_a;
    f32 len;

    ap.x = p->x - a->x;
    ap.y = p->y - a->y;
    ap.z = p->z - a->z;
    ab.x = b->x - a->x;
    ab.y = b->y - a->y;
    ab.z = b->z - a->z;
    cos_a = mathutil_vec_dot_normalized(&ap, &ab);
    len = mathutil_sqrt(ppc_len2(ap.x, ap.y, ap.z));
    return len * mathutil_sqrt(1.0f - cos_a * cos_a);
}

/* x to the integer power n (also negative n). */
/* @orig main_rel 0x00128AAC */
f32 accessory_powi(s32 n, f32 x) {
    s32 m = n < 0 ? -n : n;
    f32 result = 1.0f;

    while (m != 0) {
        if (m & 1) {
            result = result * x;
        }
        x = x * x;
        m >>= 1;
    }
    if (n >= 0) {
        return result;
    }
    return 1.0f / result;
}
