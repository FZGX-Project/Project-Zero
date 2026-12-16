/* driver.c - the pilots in the machines (main.rel 0xA7294-0xA8D4B), followed by the retrace
 * callbacks, print.c (debug text output) and the module modes; see driver.h. */
/* Subsystem document: docs/game/race.md */
/* clang-format off */
#include "game.h"
#include "main/driver.h"
#include "dol/avfile.h"
#include "dol/avload.h"
#include "dol/mathutil.h"
#include "dol/mathutil_ext.h"
#include "dol/osalloc.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/_prolog.h"
#include "main/archive.h"
#include "main/car.h"
#include "main/font.h"
#include "main/mdlload.h"
#include "main/motasglist.h"
#include "main/prog.h"
#include "main/relocation.h"
#include "dol/gxutil.h"
#include "dol/avdisp.h"
/* clang-format on */

/* ================================================================================================
 * driver.c
 * ============================================================================================= */

/* Degrees -> 16-bit angle units (0x10000 per turn). */
#define DRIVER_DEG_TO_S16 182.04445f

/* Rest pose of a pilot model without a skeleton (s_driver_poses): rotations of the bone matrices
 * (16-bit angles) and their positions. The left arm (bones 5/6) and bone 8 mirror bones 3/4 and 9;
 * the left hand mirrors `hand`. */
typedef struct DriverPose {
    /* 0x00 */ s16 root_rot_x;       /* bone 0 */
    /* 0x02 */ s16 chest_rot_y;      /* bone 1 */
    /* 0x04 */ s16 head_rot_y;       /* bone 2 */
    /* 0x06 */ S16Vec arm_upper_rot; /* bone 3 (5 mirrored) */
    /* 0x0C */ S16Vec arm_lower_rot; /* bone 4 (6 mirrored) */
    /* 0x12 */ s16 lower_rot_y;      /* bone 7 */
    /* 0x14 */ S16Vec side_rot;      /* bone 9 (8 mirrored) */
    /* 0x1A */ u8 pad_1A[2];         /* alignment */
    /* 0x1C */ f32 head_pos_y; /* bone 2 (x is 0) */
    /* 0x20 */ f32 head_pos_z;
    /* 0x24 */ Vec arm_upper_pos; /* bone 3 (5 mirrored) */
    /* 0x30 */ Vec arm_lower_pos; /* bone 4 (6 mirrored) */
    /* 0x3C */ Vec side_pos;      /* bone 9 (8 mirrored) */
    /* 0x48 */ Vec hand;          /* Driver.hand_r (hand_l mirrored) */
    /* 0x54 */ f32 upper_arm_len;
    /* 0x58 */ f32 forearm_len;
} DriverPose; /* size = 0x5C */

/* s_driver_bone_ids: the model bone of each Driver.bone_mtx (CarPilotPart.matrix_bones
 * name model bones; driver_draw looks them up here). */
static const s8 s_driver_bone_ids[DRIVER_BONE_NUM] = {0, 1, 5, 7, 8, 12, 13, 16, 18, 23};

/* s_driver_seats: seat of each pilot model in its machine. */
static const Vec s_driver_seats[DRIVER_MODEL_NUM] = {
    {0.0f, 0.62f, 1.085f},              /* 0 */
    {0.0f, 0.35999998f, -0.4715f},      /* 1 */
    {0.0f, 0.55f, 0.115f},              /* 2 */
    {0.0f, 0.50500005f, 0.4f},          /* 3 */
    {0.0f, 0.52500004f, -1.0100001f},   /* 4 */
    {0.0f, 0.63000005f, -1.29f},        /* 5 */
    {0.0f, 0.43000004f, -0.665f},       /* 6 */
    {0.0f, 0.435f, -0.61f},             /* 7 */
    {0.0f, 0.825f, -0.31f},             /* 8 */
    {0.0f, 0.64000005f, 0.2f},          /* 9 */
    {0.0f, 0.62f, -1.02f},              /* 10 */
    {0.0f, 0.39000002f, -0.96000004f},  /* 11 */
    {0.0f, 0.73f, 0.4625f},             /* 12 */
    {0.0f, 0.48499998f, -0.3f},         /* 13 */
    {0.0f, 0.63000005f, 0.089999996f},  /* 14 */
    {0.0f, 0.45000002f, 0.4975f},       /* 15 */
    {0.0f, 0.585f, -0.20750001f},       /* 16 */
    {0.0f, 0.615f, -0.175f},            /* 17 */
    {0.0f, 1.0f, -0.66f},               /* 18 */
    {0.0f, 0.93f, 1.04f},               /* 19 */
    {0.0f, 0.92f, 1.0600001f},          /* 20 */
    {0.71500003f, 0.41500002f, 0.925f}, /* 21 */
    {0.0f, 0.52f, 0.29000002f},         /* 22 */
    {0.0f, 0.44000003f, -1.115f},       /* 23 */
    {0.0f, 0.375f, -0.27f},             /* 24 */
    {0.0f, 0.76f, -0.030000001f},       /* 25 */
    {0.0f, 0.39000002f, -0.020000001f}, /* 26 */
    {0.0f, 0.73f, 0.035f},              /* 27 */
    {0.0f, 0.85f, -0.07f},              /* 28 */
    {0.0f, 1.455f, 0.81000006f},        /* 29 */
    {0.0f, 0.8f, -0.065f},              /* 30 */
    {0.0f, 0.65000004f, -0.19f},        /* 31 */
    {0.0f, 1.475f, 0.59499997f},        /* 32 */
    {0.0f, 0.85f, -1.7200001f},         /* 33 */
    {0.0f, 2.0f, 0.0f},                 /* 34 */
    {0.0f, 0.565f, -0.1f},              /* 35 */
    {0.0f, 0.65000004f, -0.725f},       /* 36 */
    {0.0f, 0.7f, -0.92f},               /* 37 */
    {-0.29000002f, 0.7f, -0.29000002f}, /* 38 */
    {0.0f, 2.0f, 0.0f},                 /* 39 */
    {0.0f, 0.685f, -0.43000004f},       /* 40 */
    {-0.71500003f, 0.345f, 0.805f},     /* 41 */
    {0.42f, 0.85f, -1.17f},             /* 42 */
    {-0.42f, 0.85f, -1.17f},            /* 43 */
};

/* s_driver_poses: rest pose of each pilot model. */
/* clang-format off */
static const DriverPose s_driver_poses[DRIVER_MODEL_NUM] = {
    {5461, -1075, 15645, {-13470, 11405, -16668}, {12909, 12235, 10276}, 5461, {30492, 15819, 31839}, {0},
     0.16962f, 0.016737f, {-0.167718f, 0.089449f, -0.002795f}, {-0.169178f, 0.035926f, -0.106301f},
     {-0.065767f, -0.111901f, -0.061715f}, {-0.13f, 0.095f, -0.275f}, 0.116534f, 0.182986f}, /* 0 */
    {8192, -3896, 16027, {-14526, 13427, -18654}, {14973, 12457, 11016}, 8192, {16456, 12371, 15714}, {0},
     0.194106f, 0.067651f, {-0.085861f, 0.141558f, 0.067288f}, {-0.09428f, 0.10348f, -0.066566f},
     {-0.0405f, -0.065951f, -0.062421f}, {-0.0725f, 0.142f, -0.1785f}, 0.139419f, 0.120364f}, /* 1 */
    {3671, -2221, 15241, {-15262, 10773, -16052}, {12996, 14576, 12411}, 3671, {19167, 15001, 19058}, {0},
     0.219085f, 0.040336f, {-0.102679f, 0.165886f, 0.027731f}, {-0.100232f, 0.08907f, -0.101084f},
     {-0.045f, -0.092384f, -0.031269f}, {-0.091225f, 0.111561f, -0.239479f}, 0.15f, 0.1405f}, /* 2 */
    {6371, -2750, 15827, {-13500, 14032, -18273}, {13188, 14258, 8547}, 6371, {20656, 13990, 22958}, {0},
     0.206467f, 0.050336f, {-0.116365f, 0.15843f, 0.043653f}, {-0.120909f, 0.133618f, -0.066289f},
     {-0.043292f, -0.064662f, -0.04222f}, {-0.1f, 0.156f, -0.2145f}, 0.112799f, 0.151342f}, /* 3 */
    {1820, 7354, 14002, {-13730, 1486, -18495}, {8161, 12639, 6008}, 1820, {23371, 13641, 27127}, {0},
     0.253386f, -0.177284f, {-0.155598f, 0.192365f, -0.176055f}, {-0.190124f, 0.02413f, -0.200694f},
     {-0.07f, -0.098482f, -0.017361f}, {-0.142242f, 0.055228f, -0.352834f}, 0.1735f, 0.1625f}, /* 4 */
    {2494, 5510, 12940, {-14323, 9414, -16232}, {8438, 14537, 7047}, 2498, {22657, 15458, 22477}, {0},
     0.180939f, -0.122168f, {-0.1375f, 0.137654f, -0.071642f}, {-0.136012f, 0.035428f, -0.20115f},
     {-0.065f, -0.103246f, -0.030357f}, {-0.114703f, 0.052506f, -0.353726f}, 0.165f, 0.155f}, /* 5 */
    {6371, -2207, 15973, {-12684, 10671, -18626}, {4896, 14253, -451}, 6371, {27066, 15782, 26882}, {0},
     0.220495f, 0.043515f, {-0.116148f, 0.155943f, 0.023976f}, {-0.129475f, 0.094888f, -0.078465f},
     {-0.055f, -0.060825f, -0.039534f}, {-0.101101f, 0.093661f, -0.215557f}, 0.119998f, 0.140002f}, /* 6 */
    {8344, -6111, 12799, {-22346, 15049, -27731}, {18257, 12244, 12690}, 8344, {21154, 12948, 25540}, {0},
     0.190501f, 0.115964f, {-0.136106f, 0.115055f, 0.085344f}, {-0.158304f, 0.103417f, -0.1094f},
     {-0.059f, -0.075243f, -0.076779f}, {-0.125f, 0.1935f, -0.3385f}, 0.19635f, 0.248417f}, /* 7 */
    {1820, 681, 16249, {-10185, 12250, -19847}, {12604, 9545, 4061}, 1820, {-25893, 12156, -23798}, {0},
     0.314158f, -0.004689f, {-0.213205f, 0.217005f, 0.000663f}, {-0.238583f, 0.1434f, -0.185394f},
     {-0.119409f, -0.092647f, -0.013794f}, {-0.125f, 0.19f, -0.345f}, 0.20169f, 0.201362f}, /* 8 */
    {7281, -3264, 15976, {-14563, 12912, -19587}, {9492, 15418, 4588}, 7281, {-19335, 15659, -19401}, {0},
     0.191384f, 0.05362f, {-0.096415f, 0.129309f, 0.053397f}, {-0.110437f, 0.085087f, -0.080799f},
     {-0.04013f, -0.057149f, -0.044683f}, {-0.1f, 0.09f, -0.205f}, 0.141988f, 0.124736f}, /* 9 */
    {6917, -2798, 16239, {-14075, 7124, -19455}, {8163, 13854, 3775}, 6917, {30330, 14708, 32200}, {0},
     0.217846f, 0.052659f, {-0.116f, 0.148953f, 0.052349f}, {-0.147872f, 0.043848f, -0.037022f},
     {-0.055f, -0.058673f, -0.042662f}, {-0.1f, 0.061971f, -0.243894f}, 0.141598f, 0.213111f}, /* 10 */
    {6371, -2366, 14843, {-14868, 9130, -17551}, {12678, 13568, 10468}, 6371, {21380, 15063, 21161}, {0},
     0.219607f, 0.041293f, {-0.08f, 0.150994f, 0.046134f}, {-0.089101f, 0.070013f, -0.051516f},
     {-0.038536f, -0.053727f, -0.034564f}, {-0.07f, 0.1f, -0.18f}, 0.127186f, 0.133313f}, /* 11 */
    {3276, -801, 12432, {-14697, 9026, -17911}, {5907, 15090, 3127}, 3276, {26380, 15636, 27307}, {0},
     0.2509f, 0.008824f, {-0.109517f, 0.188742f, 0.011132f}, {-0.121103f, 0.110188f, -0.082106f},
     {-0.0472f, -0.094973f, -0.023221f}, {-0.098707f, 0.11711f, -0.270126f}, 0.122467f, 0.189476f}, /* 12 */
    {8192, -3213, 16071, {-17695, 11475, -23584}, {17652, 11301, 11475}, 8192, {24369, 14500, 24668}, {0},
     0.19461f, 0.054723f, {-0.097502f, 0.117237f, 0.057946f}, {-0.133943f, 0.073107f, -0.054551f},
     {-0.039f, -0.053034f, -0.049498f}, {-0.105f, 0.13f, -0.175f}, 0.126218f, 0.136317f}, /* 13 */
    {2730, -3550, 16257, {-13395, 9802, -20820}, {11368, 12538, 4787}, 2730, {-32298, 14652, -30740}, {0},
     0.253115f, 0.08049f, {-0.123749f, 0.190137f, 0.026329f}, {-0.171565f, 0.084581f, -0.132261f},
     {-0.079435f, -0.095757f, -0.023063f}, {-0.11f, 0.115f, -0.31f}, 0.196415f, 0.190544f}, /* 14 */
    {3640, -2549, 16202, {-15180, 8834, -18691}, {13059, 13821, 9942}, 3640, {-22253, 15522, -22441}, {0},
     0.234108f, 0.069672f, {-0.102902f, 0.151598f, 0.049134f}, {-0.120505f, 0.073331f, -0.041619f},
     {-0.049927f, -0.068985f, -0.022442f}, {-0.1f, 0.102199f, -0.182804f}, 0.121126f, 0.145558f}, /* 15 */
    {0, 8905, 13973, {-11209, -370, -23397}, {4822, 10538, -1266}, 0, {-23633, 15354, -23909}, {0},
     0.193877f, -0.200199f, {-0.116f, 0.141805f, -0.14592f}, {-0.221021f, 0.009879f, -0.139942f},
     {-0.048827f, -0.083966f, 0.0025f}, {-0.14f, 0.0f, -0.27f}, 0.16873f, 0.153549f}, /* 16 */
    {2711, -1681, 16288, {-14356, 9656, -15749}, {-4958, 15018, -5987}, 2711, {-27486, 14419, -26200}, {0},
     0.212538f, 0.030258f, {-0.114896f, 0.150798f, 0.00487f}, {-0.110308f, 0.075547f, -0.095334f},
     {-0.04989f, -0.070708f, -0.016214f}, {-0.096025f, 0.066311f, -0.224428f}, 0.125398f, 0.130209f}, /* 17 */
    {5825, -2072, 14107, {-12677, 8584, -19506}, {8849, 12566, 3308}, 5825, {24896, 14523, 26545}, {0},
     0.220474f, 0.044883f, {-0.115278f, 0.154242f, 0.032053f}, {-0.142195f, 0.067011f, -0.06637f},
     {-0.052626f, -0.06281f, -0.036297f}, {-0.09f, 0.084141f, -0.209691f}, 0.134242f, 0.153488f}, /* 18 */
    {7281, -2018, 14368, {-13875, 14014, -14679}, {10351, 15358, 9632}, 7281, {19351, 13557, 21966}, {0},
     0.246317f, 0.048261f, {-0.115845f, 0.181674f, 0.050925f}, {-0.109529f, 0.143394f, -0.116858f},
     {-0.048364f, -0.086643f, -0.069427f}, {-0.1f, 0.156f, -0.277f}, 0.17221f, 0.16092f}, /* 19 */
    {8192, -2258, 16189, {-14852, 14569, -16690}, {15510, 13176, 13735}, 8192, {16355, 13624, 15568}, {0},
     0.216167f, 0.042505f, {-0.082128f, 0.148185f, 0.043848f}, {-0.082883f, 0.122496f, -0.102371f},
     {-0.043237f, -0.063811f, -0.060276f}, {-0.0725f, 0.1625f, -0.2325f}, 0.14846f, 0.136535f}, /* 20 */
    {1820, -1297, 14630, {-16446, 8173, -20218}, {16545, 13481, 12749}, 1820, {16819, 15372, 16792}, {0},
     0.262078f, 0.026176f, {-0.074203f, 0.183272f, 0.023886f}, {-0.107671f, 0.096363f, -0.068901f},
     {-0.048311f, -0.111563f, -0.017133f}, {-0.09f, 0.145f, -0.25f}, 0.131463f, 0.188347f}, /* 21 */
    {3640, -2660, 16167, {-12690, 9726, -16573}, {7575, 13463, 4581}, 3643, {-28723, 15635, -29007}, {0},
     0.232076f, 0.054499f, {-0.108472f, 0.165082f, 0.034812f}, {-0.109796f, 0.092136f, -0.063526f},
     {-0.04732f, -0.068979f, -0.022461f}, {-0.078488f, 0.106845f, -0.183811f}, 0.122448f, 0.12516f}, /* 22 */
    {3640, -2509, 16023, {-12669, 8533, -19676}, {5147, 13525, -744}, 3640, {18589, 13411, 18280}, {0},
     0.289835f, 0.064099f, {-0.131642f, 0.203911f, 0.07015f}, {-0.166019f, 0.098648f, -0.048069f},
     {-0.052111f, -0.096332f, -0.032392f}, {-0.115f, 0.095f, -0.23f}, 0.161982f, 0.188984f}, /* 23 */
    {8192, -4192, 16329, {-15021, 10883, -21131}, {13719, 13646, 7880}, 8192, {32031, 15622, 32623}, {0},
     0.209066f, 0.078361f, {-0.114896f, 0.154345f, 0.043898f}, {-0.141443f, 0.100094f, -0.059793f},
     {-0.055f, -0.053034f, -0.049498f}, {-0.115f, 0.125f, -0.195f}, 0.119998f, 0.140002f}, /* 24 */
    {7281, -3176, 15633, {-12813, 14955, -11790}, {14761, 13251, 15887}, 7281, {19029, 13688, 20924}, {0},
     0.217642f, 0.062366f, {-0.100912f, 0.140896f, 0.065175f}, {-0.092068f, 0.122129f, -0.085324f},
     {-0.041542f, -0.06699f, -0.055864f}, {-0.09f, 0.1655f, -0.2255f}, 0.151922f, 0.146746f}, /* 25 */
    {2730, -2331, 15946, {-10929, 8141, -19607}, {8012, 11002, 1496}, 2730, {25223, 15015, 24971}, {0},
     0.357803f, 0.076695f, {-0.206695f, 0.27374f, 0.073494f}, {-0.251083f, 0.134677f, -0.071067f},
     {-0.114738f, -0.070678f, -0.016345f}, {-0.145f, 0.15f, -0.26f}, 0.205443f, 0.217219f}, /* 26 */
    {5461, -2281, 15308, {-14169, 9376, -21319}, {12332, 12696, 5882}, 5461, {21995, 14773, 24270}, {0},
     0.251823f, 0.047861f, {-0.116f, 0.176342f, 0.050455f}, {-0.159128f, 0.092094f, -0.068543f},
     {-0.055f, -0.064038f, -0.034083f}, {-0.115f, 0.12f, -0.21f}, 0.152047f, 0.150785f}, /* 27 */
    {3640, -1579, 16365, {-11354, 7507, -21288}, {8074, 11071, 411}, 3640, {23600, 11676, 24484}, {0},
     0.322305f, 0.059795f, {-0.154389f, 0.249356f, 0.027568f}, {-0.211498f, 0.136985f, -0.082931f},
     {-0.063f, -0.089271f, -0.03249f}, {-0.135f, 0.14f, -0.22f}, 0.167627f, 0.156999f}, /* 28 */
    {8192, -4004, 14088, {-15870, 8559, -23414}, {15832, 9211, 8551}, 8192, {17851, 8573, 20859}, {0},
     0.287379f, 0.121101f, {-0.138654f, 0.204653f, 0.068987f}, {-0.210861f, 0.114264f, -0.055142f},
     {-0.0565f, -0.070707f, -0.070714f}, {-0.12617f, 0.205f, -0.20624f}, 0.169683f, 0.19554f}, /* 29 */
    {5461, -1179, 15858, {-13574, 11257, -16021}, {4600, 14930, 2512}, 5461, {-23319, 13977, -22477}, {0},
     0.239264f, 0.033043f, {-0.138514f, 0.151957f, 0.027827f}, {-0.135722f, 0.071773f, -0.122049f},
     {-0.0565f, -0.086601f, -0.050002f}, {-0.11434f, 0.077025f, -0.279013f}, 0.17f, 0.1585f}, /* 30 */
    {8192, -1951, 15812, {-9920, 10118, -19397}, {6795, 11945, -1292}, 8192, {24792, 13494, 25580}, {0},
     0.442488f, 0.064299f, {-0.215761f, 0.343732f, 0.081858f}, {-0.253844f, 0.215581f, -0.113245f},
     {-0.11339f, -0.089792f, -0.086256f}, {-0.160845f, 0.204004f, -0.319993f}, 0.236512f, 0.226997f}, /* 31 */
    {4551, -521, 16341, {-12784, 10878, -19319}, {311, 14596, -5761}, 4551, {22794, 13952, 23532}, {0},
     0.204527f, 0.020856f, {-0.084475f, 0.155235f, 0.002633f}, {-0.104237f, 0.086857f, -0.119432f},
     {-0.05016f, -0.066765f, -0.028374f}, {-0.085f, 0.075f, -0.25f}, 0.141301f, 0.132509f}, /* 32 */
    {5461, -3356, 15768, {-18001, 8012, -27239}, {19536, 12396, 9594}, 5461, {16223, 14480, 16238}, {0},
     0.152614f, 0.04579f, {-0.067721f, 0.098967f, 0.029578f}, {-0.10036f, 0.079838f, -0.006972f},
     {-0.04531f, -0.020299f, -0.011719f}, {-0.085f, 0.1f, -0.07f}, 0.052604f, 0.067933f}, /* 33 */
    {7281, -2020, 14368, {-17614, 12660, -17552}, {18965, 14623, 18915}, 7281, {-17886, 16378, -17887}, {0},
     0.201469f, 0.0501f, {-0.091381f, 0.118053f, 0.035368f}, {-0.096492f, 0.072621f, -0.087203f},
     {-0.03894f, -0.082534f, -0.069249f}, {-0.105f, 0.107f, -0.295f}, 0.13082f, 0.210793f}, /* 34 */
    {7281, -2344, 16024, {-14214, 11377, -20086}, {10361, 14552, 4802}, 7281, {21815, 12562, 24157}, {0},
     0.197176f, 0.042262f, {-0.079601f, 0.138425f, 0.024706f}, {-0.094116f, 0.099259f, -0.055512f},
     {-0.034105f, -0.048561f, -0.040745f}, {-0.0775f, 0.1075f, -0.16f}, 0.090441f, 0.106121f}, /* 35 */
    {8192, -2246, 16170, {-16943, 14614, -18720}, {16774, 13831, 14978}, 8192, {16402, 13636, 15645}, {0},
     0.174624f, 0.031569f, {-0.06859f, 0.111639f, 0.035681f}, {-0.073872f, 0.088452f, -0.103137f},
     {-0.0405f, -0.065954f, -0.062418f}, {-0.07f, 0.117f, -0.2185f}, 0.14084f, 0.118906f}, /* 36 */
    {1820, -2441, 16368, {-14794, 9124, -18269}, {9484, 14725, 6439}, 1820, {-27335, 15919, -27501}, {0},
     0.167319f, 0.029259f, {-0.076665f, 0.122719f, 0.038407f}, {-0.09039f, 0.047625f, -0.05296f},
     {-0.036315f, -0.061084f, -0.00823f}, {-0.073955f, 0.059291f, -0.178575f}, 0.119061f, 0.127221f}, /* 37 */
    {910, -6428, 15099, {-22007, 12958, -27669}, {21023, 12262, 14795}, 910, {30063, 14499, 30174}, {0},
     0.162572f, 0.075609f, {-0.064056f, 0.059576f, 0.049549f}, {-0.099063f, 0.040957f, -0.066792f},
     {-0.028085f, -0.059153f, -0.005174f}, {-0.09f, 0.1f, -0.21f}, 0.122911f, 0.155167f}, /* 38 */
    {910, 0, 15987, {-20222, 11248, -31024}, {24791, 13902, 13418}, 910, {-18385, 14812, -18647}, {0},
     0.308951f, -0.003616f, {-0.071675f, 0.182083f, 8.8e-05f}, {-0.121221f, 0.173718f, -0.093569f},
     {-0.111384f, -0.024827f, -0.002229f}, {-0.115f, 0.195f, -0.185f}, 0.106285f, 0.094081f}, /* 39 */
    {2912, -2254, 16372, {-14387, 11186, -16873}, {10250, 14666, 8067}, 2912, {16384, 15150, 16384}, {0},
     0.226503f, 0.036251f, {-0.116148f, 0.163525f, 0.026369f}, {-0.119312f, 0.096146f, -0.097585f},
     {-0.055f, -0.073867f, -0.018575f}, {-0.1f, 0.115f, -0.26f}, 0.141118f, 0.164643f}, /* 40 */
    {2730, -631, 12767, {26894, 13525, 22320}, {19803, 8138, 14440}, 2730, {-25985, 12741, -27213}, {0},
     0.192352f, 0.023132f, {-0.08503f, 0.116707f, 0.009747f}, {-0.097138f, 0.135636f, -0.070178f},
     {-0.060429f, -0.046915f, -0.009986f}, {-0.085f, 0.2f, -0.135f}, 0.083024f, 0.092151f}, /* 41 */
    {5461, -3356, 15768, {-18001, 8012, -27239}, {19536, 12396, 9594}, 5461, {16223, 14480, 16238}, {0},
     0.152614f, 0.04579f, {-0.067721f, 0.098967f, 0.029578f}, {-0.10036f, 0.079838f, -0.006972f},
     {-0.04531f, -0.020299f, -0.011719f}, {-0.085f, 0.1f, -0.07f}, 0.052604f, 0.067933f}, /* 42 */
    {5461, -3356, 15768, {-18001, 8012, -27239}, {19536, 12396, 9594}, 5461, {16223, 14480, 16238}, {0},
     0.152614f, 0.04579f, {-0.067721f, 0.098967f, 0.029578f}, {-0.10036f, 0.079838f, -0.006972f},
     {-0.04531f, -0.020299f, -0.011719f}, {-0.085f, 0.1f, -0.07f}, 0.052604f, 0.067933f}, /* 43 */
};
/* clang-format on */

/* s_driver_custom_scale: scale of each pilot model in a custom machine. */
static const f32 s_driver_custom_scale[DRIVER_MODEL_NUM] = {
    1.0f,  1.0f,  1.0f, 1.0f, 0.9f, 1.0f, 1.0f, 0.9f, 0.8f,  1.0f,  1.0f, 1.0f,  1.0f, 1.0f,  0.85f,
    1.0f,  1.0f,  1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,  1.0f,  1.0f, 0.75f, 1.0f, 0.85f, 0.85f,
    0.85f, 0.65f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.75f, 0.75f, 1.0f, 1.0f,  1.0f, 1.0f,
};

/* s_driver_custom_offset: offset of each pilot model in a custom machine. */
static const Vec s_driver_custom_offset[DRIVER_MODEL_NUM] = {
    {0.0f, 0.04f, 0.01f},   /* 0 */
    {0.0f, 0.0f, -0.04f},   /* 1 */
    {0.0f, 0.0f, 0.02f},    /* 2 */
    {0.0f, 0.0f, -0.02f},   /* 3 */
    {0.0f, 0.01f, 0.12f},   /* 4 */
    {0.0f, 0.01f, 0.12f},   /* 5 */
    {0.0f, 0.03f, 0.01f},   /* 6 */
    {0.0f, 0.02f, 0.0f},    /* 7 */
    {0.0f, -0.03f, -0.01f}, /* 8 */
    {0.0f, 0.04f, -0.01f},  /* 9 */
    {0.0f, 0.04f, 0.0f},    /* 10 */
    {0.0f, -0.01f, -0.01f}, /* 11 */
    {0.0f, -0.01f, 0.04f},  /* 12 */
    {0.0f, -0.02f, -0.02f}, /* 13 */
    {0.0f, 0.0f, 0.02f},    /* 14 */
    {0.0f, 0.01f, -0.01f},  /* 15 */
    {0.0f, 0.06f, 0.09f},   /* 16 */
    {0.0f, 0.03f, 0.02f},   /* 17 */
    {0.0f, 0.01f, 0.0f},    /* 18 */
    {0.0f, -0.05f, 0.0f},   /* 19 */
    {0.0f, 0.0f, 0.02f},    /* 20 */
    {0.0f, 0.0f, -0.06f},   /* 21 */
    {0.0f, 0.03f, 0.0f},    /* 22 */
    {0.0f, -0.02f, 0.0f},   /* 23 */
    {0.0f, -0.03f, -0.03f}, /* 24 */
    {0.0f, 0.01f, 0.0f},    /* 25 */
    {0.0f, 0.01f, 0.0f},    /* 26 */
    {0.0f, 0.01f, 0.0f},    /* 27 */
    {0.0f, -0.03f, 0.0f},   /* 28 */
    {0.0f, -0.05f, -0.03f}, /* 29 */
    {0.0f, 0.0f, 0.0f},     /* 30 */
    {0.0f, -0.04f, 0.0f},   /* 31 */
    {0.0f, 0.05f, 0.04f},   /* 32 */
    {0.0f, 0.03f, -0.1f},   /* 33 */
    {0.0f, 0.02f, 0.06f},   /* 34 */
    {0.0f, 0.02f, 0.0f},    /* 35 */
    {0.0f, 0.01f, 0.0f},    /* 36 */
    {0.0f, 0.08f, 0.0f},    /* 37 */
    {0.0f, 0.03f, -0.03f},  /* 38 */
    {0.0f, -0.04f, -0.02f}, /* 39 */
    {0.0f, 0.01f, 0.01f},   /* 40 */
    {0.0f, 0.0f, -0.06f},   /* 41 */
    {0.0f, 0.03f, -0.1f},   /* 42 */
    {0.0f, 0.03f, -0.1f},   /* 43 */
};

/* s_driver_cockpit_seats: seat of the custom machine cockpit parts
 * DRIVER_COCKPIT_FIRST.. (added to the cockpit's own offset, sel_static_disp 0x14DD68). */
static const Vec s_driver_cockpit_seats[DRIVER_COCKPIT_NUM] = {
    {0.0f, 0.14f, 0.09f},  /* 0 */
    {0.0f, -0.02f, 0.19f}, /* 1 */
    {0.0f, 0.36f, -1.26f}, /* 2 */
    {0.0f, 0.3f, 0.1f},    /* 3 */
    {0.0f, 0.49f, 0.11f},  /* 4 */
    {0.0f, 0.05f, 0.02f},  /* 5 */
    {0.0f, 0.26f, 0.06f},  /* 6 */
    {0.0f, 0.36f, 0.2f},   /* 7 */
    {0.0f, 0.22f, 0.07f},  /* 8 */
    {0.0f, 0.28f, 0.12f},  /* 9 */
    {0.0f, 0.16f, 0.1f},   /* 10 */
    {0.0f, 0.04f, 0.14f},  /* 11 */
    {0.0f, 0.2f, 0.1f},    /* 12 */
    {0.0f, 0.14f, 0.0f},   /* 13 */
    {0.0f, 0.26f, 0.03f},  /* 14 */
    {0.0f, 0.14f, 0.1f},   /* 15 */
    {0.0f, 0.06f, 0.14f},  /* 16 */
    {0.0f, 0.3f, 0.22f},   /* 17 */
    {0.0f, 0.3f, -0.35f},  /* 18 */
    {0.0f, 0.4f, 0.12f},   /* 19 */
    {0.0f, 0.24f, 0.08f},  /* 20 */
    {0.0f, 0.24f, 0.08f},  /* 21 */
    {0.0f, 0.24f, 0.08f},  /* 22 */
    {0.0f, 0.12f, 0.11f},  /* 23 */
    {0.0f, 0.16f, -0.01f}, /* 24 */
};

/* s_driver_gallery: one pilot of every model (driver_gallery_alloc); nothing in the
 * game uses the gallery functions. */
static Driver** s_driver_gallery;

static void driver_create(s8 machine, s8 model, Driver* drv, s32 archive, const Vec* seat);
static void driver_draw(Driver* drv, s32 scaled);
static void driver_update(Driver* drv, Car* car);

/* Creates the pilots of `num` machine models: for every loaded machine (except 0x22 and 0x27 and those
 * with flag 0x00100000) the pilot and the extra models of sel_machine_get_variant, seated by the
 * cockpit part in custom machines. */
/* @orig main_rel 0x000A7294 */
void driver_create_all(SelMachineModel* models, u32 num) {
    SelMachineModel* m;
    u32 i;
    s32 k;
    s8 machine;
    s8 model;
    const Vec* seat;
    Vec cockpit_seat;
    s16 part;
    const Vec* offset;

    for (i = 0, m = models; i < num; i++, m++) {
        m->drivers[0] = NULL;
        m->drivers[1] = NULL;
        m->drivers[2] = NULL;
    }
    for (i = 0, m = models; i < num; i++, m++) {
        machine = m->machine;
        if (machine < 0 || machine == 0x22 || machine == 0x27 || (m->flags & 0x00100000)) {
            continue;
        }
        for (k = 0; k < DRIVER_PER_MACHINE; k++) {
            if (k == 0) {
                model = (s8)sel_machine_get_model(machine);
            } else {
                model = (s8)sel_machine_get_variant(machine, (s16)(k - 1));
            }
            if (model < 0) {
                continue;
            }
            if (machine < SEL_MACHINE_NUM || m->custom == NULL) {
                seat = NULL;
            } else {
                part = m->custom->records[1].part_id;
                if (part >= DRIVER_COCKPIT_FIRST && part <= DRIVER_COCKPIT_FIRST + DRIVER_COCKPIT_NUM - 1) {
                    seat = &s_driver_cockpit_seats[part - DRIVER_COCKPIT_FIRST];
                } else {
                    seat = NULL;
                }
            }
            if (seat != NULL) {
                offset = sel_machine_disp_get_cockpit_pos(m->custom);
                cockpit_seat.x = seat->x + offset->x;
                cockpit_seat.y = seat->y + offset->y;
                cockpit_seat.z = seat->z + offset->z;
                seat = &cockpit_seat;
            }
            m->drivers[k] = alloc_calloc(g_main_heap, sizeof(Driver), "driver.c", 158);
            if (m->drivers[k] != NULL) {
                driver_create(machine, model, m->drivers[k], m->archive, seat);
            }
        }
    }
}

/* Copies the texture data of colour variant `color` ("chara/<name>_100_cv<color>.tpl"; colour 0:
 * "<name>_100.tpl") of pilot model `model` over the textures of the pilot's TPL. The caller has
 * changed to the "chara/" directory. (The console has this code written out in both callers.) */
static void driver_copy_color_tpl(Driver* drv, s8 model, s32 color) {
    char path[128];
    Tpl* tpl;
    u32 size;
    void* src;

    if (color == 0) {
        sprintf(path, "%s_100.tpl", g_pilot_file_names[model]);
    } else {
        sprintf(path, "%s_100_cv%d.tpl", g_pilot_file_names[model], color);
    }
    tpl = mdlload_tpl(path);
    size = avdisp_get_tpl_size(tpl);
    src = avload_tpl_get_tex_data(tpl->file, 0);
    mem_copy_fast(avload_tpl_get_tex_data(drv->tpl->file, 0), src, size);
    avload_free_tpl(tpl);
}

/* Gives the pilots of `num` machine models the colour of their machine (SelMachineModel.color % 4;
 * colour 0 keeps the textures loaded with the model). */
/* @orig main_rel 0x000A744C */
void driver_load_colors(SelMachineModel* models, u32 num) {
    SelMachineModel* m;
    u32 i;
    s32 k;
    s16 color;
    s8 machine;
    s8 model;
    Driver* drv;

    avfile_change_dir("chara/");
    for (i = 0, m = models; i < num; i++, m++) {
        color = (s16)(m->color % 4);
        if (color == 0) {
            continue;
        }
        machine = m->machine;
        for (k = 0; k < DRIVER_PER_MACHINE; k++) {
            drv = m->drivers[k];
            if (drv == NULL) {
                continue;
            }
            if (k == 0) {
                model = (s8)sel_machine_get_model(machine);
            } else {
                model = (s8)sel_machine_get_variant(machine, (s16)(k - 1));
            }
            if (model < 0) {
                continue;
            }
            driver_copy_color_tpl(drv, model, color);
        }
    }
    avfile_change_dir("..");
}

/* Gives the pilots of one machine model colour variant `color` (0: the textures of the model's own
 * TPL file). */
/* @orig main_rel 0x000A75DC */
void driver_load_color(SelMachineModel* m, s32 color) {
    s32 k;
    s8 machine;
    s8 model;
    Driver* drv;

    avfile_change_dir("chara/");
    machine = m->machine;
    for (k = 0; k < DRIVER_PER_MACHINE; k++) {
        drv = m->drivers[k];
        if (drv == NULL) {
            continue;
        }
        if (k == 0) {
            model = (s8)sel_machine_get_model(machine);
        } else {
            model = (s8)sel_machine_get_variant(machine, (s16)(k - 1));
        }
        if (model < 0) {
            continue;
        }
        driver_copy_color_tpl(drv, model, color);
    }
    avfile_change_dir("..");
}

/* Frees the pilots of a machine model (their TPL and GMA too). */
/* @orig main_rel 0x000A7728 */
void driver_free_machine(SelMachineModel* m) {
    s32 k;

    for (k = 0; k < DRIVER_PER_MACHINE; k++) {
        if (m->drivers[k] != NULL) {
            if (m->drivers[k]->tpl != NULL) {
                avload_free_tpl(m->drivers[k]->tpl);
                m->drivers[k]->tpl = NULL;
            }
            if (m->drivers[k]->gma != NULL) {
                avload_free_gma(m->drivers[k]->gma);
                m->drivers[k]->gma = NULL;
            }
            alloc_free(g_main_heap, m->drivers[k], "driver.c", 277);
            m->drivers[k] = NULL;
        }
    }
}

/* Poses the pilots of a machine model from its racer (only while SelMachineModel.model_slot is 0 or 1). */
/* @orig main_rel 0x000A77DC */
void driver_update_machine(SelMachineModel* m) {
    s32 k;

    if (m->model_slot == 0 || m->model_slot == 1) {
        for (k = 0; k < DRIVER_PER_MACHINE; k++) {
            if (m->drivers[k] != NULL) {
                driver_update(m->drivers[k], m->car);
            }
        }
    }
}

/* Draws the pilots of a machine model (only while SelMachineModel.model_slot is 0 or 1); `scaled`: 5 times
 * larger. */
/* @orig main_rel 0x000A7854 */
void driver_draw_machine(SelMachineModel* m, s32 scaled) {
    s32 k;

    if (m->model_slot == 0 || m->model_slot == 1) {
        for (k = 0; k < DRIVER_PER_MACHINE; k++) {
            if (m->drivers[k] != NULL) {
                driver_draw(m->drivers[k], scaled);
            }
        }
    }
}

/* Allocates the pilot gallery: one Driver per pilot model. */
/* @orig main_rel 0x000A78CC */
void driver_gallery_alloc(void) {
    s32 i;

    s_driver_gallery = alloc_calloc(g_main_heap, sizeof(Driver*) * DRIVER_MODEL_NUM, "driver.c", 325);
    for (i = 0; i < DRIVER_MODEL_NUM; i++) {
        s_driver_gallery[i] = alloc_calloc(g_main_heap, sizeof(Driver), "driver.c", 327);
    }
}

/* Loads every pilot of the gallery as sitting in a custom machine (no archive). */
/* @orig main_rel 0x000A7968 */
void driver_gallery_create(void) {
    s32 i;

    for (i = 0; i < DRIVER_MODEL_NUM; i++) {
        driver_create(SEL_MACHINE_NUM, (s8)i, s_driver_gallery[i], -1, NULL);
    }
}

/* Poses and draws pilot `model` of the gallery at `seat` (in the current matrix A). */
/* @orig main_rel 0x000A79D8 */
void driver_gallery_draw(s32 model, const Vec* seat) {
    Driver* drv = s_driver_gallery[model];
    Vec saved = drv->seat;

    drv->seat = *seat;
    driver_update(drv, NULL);
    driver_draw(drv, 0);
    drv->seat = saved;
}

/* Frees the pilot gallery (not their models). */
/* @orig main_rel 0x000A7A70 */
void driver_gallery_free(void) {
    s32 i;

    for (i = 0; i < DRIVER_MODEL_NUM; i++) {
        if (s_driver_gallery[i] != NULL) {
            alloc_free(g_main_heap, s_driver_gallery[i], "driver.c", 360);
            s_driver_gallery[i] = NULL;
        }
    }
    if (s_driver_gallery != NULL) {
        alloc_free(g_main_heap, s_driver_gallery, "driver.c", 361);
        s_driver_gallery = NULL;
    }
}

/* The seat of custom cockpit part `part` (DRIVER_COCKPIT_FIRST..). */
/* @orig main_rel 0x000A7B30 */
void driver_get_cockpit_seat(s32 part, Vec* seat) { *seat = s_driver_cockpit_seats[part - DRIVER_COCKPIT_FIRST]; }

static void driver_rest_bone_mtx(const DriverPose* pose, s32 bone);

/* Sets up the rest pose of a pilot: the bone matrices from `skel` (a skeleton model; driver_create
 * passes NULL) or from the pose table, the hands and arm lengths, and the shoulders and the neck
 * relative to the chest. */
/* @orig main_rel 0x000A7B5C */
static void driver_init_pose(Driver* drv, const MotModel* skel, s8 machine, s8 model, const Vec* seat) {
    const DriverPose* pose;
    s32 i;

    /* The pose starts unturned; a machine id from SEL_MACHINE_NUM on is a custom machine. */
    drv->chest_rot_x = 0.0f;
    drv->chest_rot_y = 0.0f;
    drv->chest_rot_z = 0.0f;
    drv->head_rot_z = 0.0f;
    drv->seat_adjust.x = 0.0f;
    drv->seat_adjust.y = 0.0f;
    drv->seat_adjust.z = 0.0f;
    drv->model = (u8)model;
    drv->custom = machine >= SEL_MACHINE_NUM;
    /* On a custom machine five pilot models get a seat offset. */
    if (drv->custom) {
        if (model == 0x21) {
            drv->seat_adjust.x = 0.0f;
            drv->seat_adjust.y = 0.0f;
            drv->seat_adjust.z = -0.1f;
        } else if (model == 0x2A) {
            drv->seat_adjust.x = 0.1f;
            drv->seat_adjust.y = 0.0f;
            drv->seat_adjust.z = 0.1f;
        } else if (model == 0x2B) {
            drv->seat_adjust.x = -0.1f;
            drv->seat_adjust.y = 0.0f;
            drv->seat_adjust.z = 0.1f;
        } else if (model == 0x15) {
            drv->seat_adjust.x = 0.0f;
            drv->seat_adjust.y = 0.0f;
            drv->seat_adjust.z = 0.1f;
        } else if (model == 0x29) {
            drv->seat_adjust.x = 0.0f;
            drv->seat_adjust.y = 0.0f;
            drv->seat_adjust.z = -0.1f;
        }
    }
    /* The given seat, or the model's own (s_driver_seats). */
    if (seat != NULL) {
        drv->seat = *seat;
    } else {
        drv->seat = s_driver_seats[model];
    }
    if (skel != NULL) {
        /* From the skeleton: the bones and the two hands (bones 9 and 14). */
        for (i = 0; i < DRIVER_BONE_NUM; i++) {
            mathutil_mtx_copy(skel->bones[s_driver_bone_ids[i]].mtx, drv->bone_mtx[i]);
        }
        drv->hand_r.x = skel->bones[9].mtx[0][3];
        drv->hand_r.y = skel->bones[9].mtx[1][3];
        drv->hand_r.z = skel->bones[9].mtx[2][3];
        drv->hand_l.x = skel->bones[14].mtx[0][3];
        drv->hand_l.y = skel->bones[14].mtx[1][3];
        drv->hand_l.z = skel->bones[14].mtx[2][3];
        drv->upper_arm_len = skel->bones[8].length;
        drv->forearm_len = skel->bones[9].length;
    } else {
        /* From the pose table: the bones; the left hand is the right one mirrored in x. */
        pose = &s_driver_poses[model];
        for (i = 0; i < DRIVER_BONE_NUM; i++) {
            driver_rest_bone_mtx(pose, i);
            mathutil_mtxA_to_mtx(drv->bone_mtx[i]);
        }
        drv->hand_r.x = pose->hand.x;
        drv->hand_r.y = pose->hand.y;
        drv->hand_r.z = pose->hand.z;
        drv->hand_l.x = -pose->hand.x;
        drv->hand_l.y = pose->hand.y;
        drv->hand_l.z = pose->hand.z;
        drv->upper_arm_len = pose->upper_arm_len;
        drv->forearm_len = pose->forearm_len;
    }

    /* The chest's rest matrix is kept; its inverse stays in matrix A for the three matrices below. */
    mathutil_mtxA_from_mtx(drv->bone_mtx[DRIVER_BONE_CHEST]);
    mathutil_mtxA_to_mtx(drv->chest_rest);
    mathutil_mtxA_invert();

    /* Store the right shoulder relative to the chest. */
    mathutil_mtxA_push();
    mathutil_mtxA_mult_right(drv->bone_mtx[DRIVER_BONE_ARM_R_UPPER]);
    mathutil_mtxA_to_mtx(drv->shoulder_r);
    mathutil_mtxA_pop();

    /* Store the left shoulder relative to the chest. */
    mathutil_mtxA_push();
    mathutil_mtxA_mult_right(drv->bone_mtx[DRIVER_BONE_ARM_L_UPPER]);
    mathutil_mtxA_to_mtx(drv->shoulder_l);
    mathutil_mtxA_pop();

    /* Store the neck relative to the chest. */
    mathutil_mtxA_push();
    mathutil_mtxA_mult_right(drv->bone_mtx[DRIVER_BONE_HEAD]);
    mathutil_mtxA_to_mtx(drv->neck);
    mathutil_mtxA_pop();
}

/* Loads pilot model `model` ("chara/<name>_100.tpl/.gma", from archive slot `archive` unless it is -1)
 * into `drv` and sets up its rest pose; `machine` is the machine it sits in, `seat` its seat (NULL:
 * the model's own). */
/* @orig main_rel 0x000A7E60 */
static void driver_create(s8 machine, s8 model, Driver* drv, s32 archive, const Vec* seat) {
    char path[128];
    char* name;

    /* The pilot's models: rob.c's tables g_pilot_parts / g_pilot_part_num (see car.h). */
    drv->parts = g_pilot_parts[model];
    drv->part_num = g_pilot_part_num[model];
    if (archive != -1) {
        archive_set_enabled(1);
        archive_set_disc_fallback(1);
        ArchiveSetCurrent(archive);
    } else {
        archive_set_enabled(0);
    }
    archive_change_dir("chara");
    name = g_pilot_file_names[model];
    sprintf(path, "%s_100.tpl", name);
    drv->tpl = archive_load_tpl(path);
    sprintf(path, "%s_100.gma", name);
    drv->gma = archive_load_model(path, drv->tpl);
    archive_change_dir("..");
    archive_set_enabled(0);
    archive_set_disc_fallback(0);
    driver_init_pose(drv, NULL, machine, model, seat);
}

/* Builds the rest pose matrix of bone `bone` (0..DRIVER_BONE_NUM - 1) in matrix A. */
/* @orig main_rel 0x000A7F84 */
static void driver_rest_bone_mtx(const DriverPose* pose, s32 bone) {
    switch (bone) {
        case DRIVER_BONE_ROOT:
            mathutil_mtxA_from_rotate_z(0);
            mathutil_mtxA_rotate_y(0);
            mathutil_mtxA_rotate_x(pose->root_rot_x);
            break;
        case DRIVER_BONE_CHEST:
            mathutil_mtxA_from_rotate_z(0x4000);
            mathutil_mtxA_rotate_y(pose->chest_rot_y);
            mathutil_mtxA_rotate_x(0x4000);
            break;
        /* The head, the arms and the two side bones also get a position. */
        case DRIVER_BONE_HEAD:
            mathutil_mtxA_sq_from_rotate_z(0x4000);
            mathutil_mtxA_rotate_y(pose->head_rot_y);
            mathutil_mtxA_rotate_x(0);
            g_mtxa[0][3] = 0.0f;
            g_mtxa[1][3] = pose->head_pos_y;
            g_mtxa[2][3] = pose->head_pos_z;
            break;
        case DRIVER_BONE_ARM_R_UPPER:
            mathutil_mtxA_sq_from_rotate_z(pose->arm_upper_rot.z);
            mathutil_mtxA_rotate_y(pose->arm_upper_rot.y);
            mathutil_mtxA_rotate_x(pose->arm_upper_rot.x);
            g_mtxa[0][3] = pose->arm_upper_pos.x;
            g_mtxa[1][3] = pose->arm_upper_pos.y;
            g_mtxa[2][3] = pose->arm_upper_pos.z;
            break;
        case DRIVER_BONE_ARM_R_LOWER:
            mathutil_mtxA_sq_from_rotate_z(pose->arm_lower_rot.z);
            mathutil_mtxA_rotate_y(pose->arm_lower_rot.y);
            mathutil_mtxA_rotate_x(pose->arm_lower_rot.x);
            g_mtxa[0][3] = pose->arm_lower_pos.x;
            g_mtxa[1][3] = pose->arm_lower_pos.y;
            g_mtxa[2][3] = pose->arm_lower_pos.z;
            break;
        /* The left arm is the right arm mirrored: the z and x turns mirrored, the x position negated. */
        case DRIVER_BONE_ARM_L_UPPER:
            mathutil_mtxA_sq_from_rotate_z((s16)(-0x4000 - (pose->arm_upper_rot.z + 0x4000)));
            mathutil_mtxA_rotate_y(pose->arm_upper_rot.y);
            mathutil_mtxA_rotate_x((s16)(-0x4000 - (pose->arm_upper_rot.x + 0x4000)));
            g_mtxa[0][3] = -pose->arm_upper_pos.x;
            g_mtxa[1][3] = pose->arm_upper_pos.y;
            g_mtxa[2][3] = pose->arm_upper_pos.z;
            break;
        case DRIVER_BONE_ARM_L_LOWER:
            mathutil_mtxA_sq_from_rotate_z((s16)(0x4000 - (pose->arm_lower_rot.z - 0x4000)));
            mathutil_mtxA_rotate_y(pose->arm_lower_rot.y);
            mathutil_mtxA_rotate_x((s16)(0x4000 - (pose->arm_lower_rot.x - 0x4000)));
            g_mtxa[0][3] = -pose->arm_lower_pos.x;
            g_mtxa[1][3] = pose->arm_lower_pos.y;
            g_mtxa[2][3] = pose->arm_lower_pos.z;
            break;
        case DRIVER_BONE_LOWER:
            mathutil_mtxA_from_rotate_z(-0x4000);
            mathutil_mtxA_rotate_y(pose->lower_rot_y);
            mathutil_mtxA_rotate_x(-0x4000);
            break;
        /* The left side bone mirrors the right one the same way. */
        case DRIVER_BONE_SIDE_L:
            mathutil_mtxA_sq_from_rotate_z((s16)(0x4000 - (pose->side_rot.z - 0x4000)));
            mathutil_mtxA_rotate_y(pose->side_rot.y);
            mathutil_mtxA_rotate_x((s16)(0x4000 - (pose->side_rot.x - 0x4000)));
            g_mtxa[0][3] = -pose->side_pos.x;
            g_mtxa[1][3] = pose->side_pos.y;
            g_mtxa[2][3] = pose->side_pos.z;
            break;
        case DRIVER_BONE_SIDE_R:
            mathutil_mtxA_sq_from_rotate_z(pose->side_rot.z);
            mathutil_mtxA_rotate_y(pose->side_rot.y);
            mathutil_mtxA_rotate_x(pose->side_rot.x);
            g_mtxa[0][3] = pose->side_pos.x;
            g_mtxa[1][3] = pose->side_pos.y;
            g_mtxa[2][3] = pose->side_pos.z;
            break;
    }
}

/* Index of model bone `bone` in s_driver_bone_ids (0 if it is not there). */
static inline s8 driver_bone_index(s8 bone) {
    s32 i;

    for (i = 0; i < DRIVER_BONE_NUM; i++) {
        if (bone == s_driver_bone_ids[i]) {
            return (s8)i;
        }
    }
    return 0;
}

/* Draws the models of a pilot at its seat (matrix B is the view); skinned models use the pilot's bone
 * matrices. `scaled`: 5 times larger. */
/* @orig main_rel 0x000A8270 */
static void driver_draw(Driver* drv, s32 scaled) {
    Gma* gma = drv->gma;
    MtxPtr* mtxs = avdisp_get_mtx_ptrs();
    CarPilotPart* part;
    GmaModel* model;
    BOOL draw;
    s32 i;
    s32 m;

    mathutil_mtxA_push();
    for (i = 0; i < drv->part_num; i++) {
        part = &drv->parts[i];
        model = avload_find_model(gma, part->model_name);
        if (model == NULL) {
            continue;
        }
        mathutil_mtxA_from_mtxB_translate(&drv->pos);
        mathutil_mtxA_rotate_z(drv->rot_z);
        mathutil_mtxA_rotate_y(drv->rot_y);
        mathutil_mtxA_rotate_x(drv->rot_x);
        if (drv->custom) {
            mathutil_mtxA_translate(&s_driver_custom_offset[drv->model]);
        }
        if (drv->custom) {
            mathutil_mtxA_scale_s(s_driver_custom_scale[drv->model]);
        }
        draw = TRUE;
        if ((model->flags & 0xC) && part->matrix_bones != NULL) {
            for (m = 0; m < model->mtx_count; m++) {
                mtxs[m] = drv->bone_mtx[driver_bone_index(part->matrix_bones[m])];
            }
        } else if (model->flags & 0xC) {
            avdisp_use_model_mtxs(model, NULL);
        } else {
            draw = FALSE;
        }
        if (draw) {
            if (scaled) {
                mathutil_mtxA_scale_s(5.0f);
                objput_set_model_scale(5.0f);
            }
            gxutil_load_mtxa();
            objput_draw_model(model);
        }
    }
    mathutil_mtxA_pop();
}

static void driver_pose_chest(Driver* drv, Car* car);
static void driver_pose_head(Driver* drv, Car* car);
static void driver_pose_arm(Driver* drv, Car* car, BOOL right);

/* Places a pilot in its machine (`car` NULL: in matrix A) and poses it. */
/* @orig main_rel 0x000A8528 */
static void driver_update(Driver* drv, Car* car) {
    MtxPtr base;
    S16Vec rot;

    if (car != NULL) {
        base = car->body_mtx;
    } else {
        base = g_mtxa;
    }
    mathutil_mtxA_push();
    mathutil_mtxA_from_mtx(base);
    mathutil_mtxA_translate(&drv->seat);
    mathutil_mtxA_translate(&drv->seat_adjust);
    mathutil_mtxA_to_euler_zyx_v(&rot);
    drv->pos.x = g_mtxa[0][3];
    drv->pos.y = g_mtxa[1][3];
    drv->pos.z = g_mtxa[2][3];
    drv->rot_x = rot.x;
    drv->rot_y = rot.y;
    drv->rot_z = rot.z;
    driver_pose_chest(drv, car);
    driver_pose_head(drv, car);
    driver_pose_arm(drv, car, TRUE);
    driver_pose_arm(drv, car, FALSE);
    mathutil_mtxA_pop();
}

/* Leans the chest with the machine's motion (eased) and stores bone matrix 1; leaves the chest matrix
 * in matrix A. */
/* @orig main_rel 0x000A861C */
static void driver_pose_chest(Driver* drv, Car* car) {
    f32 turn;
    f32 lean;
    f32 drop_rate;
    f32 target_y;
    f32 target_x;
    f32 drop;
    f32 limit;
    BOOL upright;

    mathutil_mtxA_from_mtx(drv->chest_rest);
    if (car == NULL) {
        drv->chest_rot_z = 0.0f;
        drv->chest_rot_y = 0.0f;
        drv->chest_rot_x = 0.0f;
    } else {
        turn = 0.5f * (car->local_momentum_x / car->mass);
        lean = 57.295776f * (-car->angular_momentum_y / car->inertia_y);
        drop_rate = car->local_momentum_z / car->mass;
        target_y = 50.0f * turn + 10.0f * lean;
        target_x = -10.0f * (turn + lean);
        if (drop_rate < -1.8518518f) {
            drop = -(1.8518518f + drop_rate);
        } else {
            drop = 0.0f;
        }
        drv->chest_rot_z = drv->chest_rot_z + 0.2f * (-30.0f * (drop / 4.1666665f) - drv->chest_rot_z);

        upright = FALSE;
        if (drv->custom && (drv->model == 0x21 || drv->model == 0x2A || drv->model == 0x2B)) {
            upright = TRUE;
        }
        limit = upright ? 0.0f : 25.0f;
        if (target_y > limit) {
            target_y = limit;
        } else if (target_y < -limit) {
            target_y = -limit;
        }
        drv->chest_rot_y = drv->chest_rot_y + 0.2f * (target_y - drv->chest_rot_y);

        if (target_x > 30.0f) {
            target_x = 30.0f;
        } else if (target_x < -30.0f) {
            target_x = -30.0f;
        }
        drv->chest_rot_x = drv->chest_rot_x + 0.2f * (target_x - drv->chest_rot_x);
    }
    mathutil_mtxA_rotate_z((s16)(s32)(DRIVER_DEG_TO_S16 * drv->chest_rot_z));
    mathutil_mtxA_rotate_y((s16)(s32)(DRIVER_DEG_TO_S16 * drv->chest_rot_y));
    mathutil_mtxA_rotate_x((s16)(s32)(DRIVER_DEG_TO_S16 * drv->chest_rot_x));
    mathutil_mtxA_to_mtx(drv->bone_mtx[DRIVER_BONE_CHEST]);
}

/* Turns the head with the machine's motion and the steering (eased) and stores bone matrix 2; matrix A
 * (the chest) is kept. */
/* @orig main_rel 0x000A8834 */
static void driver_pose_head(Driver* drv, Car* car) {
    f32 drop;
    f32 lean;
    f32 target;

    mathutil_mtxA_push();
    if (car == NULL) {
        drv->head_rot_z = 0.0f;
    } else {
        drop = -car->local_momentum_z / car->mass - 0.46296296f;
        lean = -car->angular_momentum_y / car->inertia_y;
        if (drop < 0.0f) {
            drop = 0.0f;
        }
        drop = drop / 4.1666665f;
        if (drop > 1.0f) {
            drop = 1.0f;
        }
        target = 15.0f * (57.295776f * lean) + drop * (-30.0f * car->input_steer);
        if (target > 45.0f) {
            target = 45.0f;
        } else if (target < -45.0f) {
            target = -45.0f;
        }
        drv->head_rot_z = drv->head_rot_z + 0.1f * (target - drv->head_rot_z);
    }
    mathutil_mtxA_mult_right(drv->neck);
    mathutil_mtxA_rotate_x((s16)(s32)(DRIVER_DEG_TO_S16 * (0.75f * drv->chest_rot_y)));
    mathutil_mtxA_rotate_y((s16)(s32)(DRIVER_DEG_TO_S16 * drv->chest_rot_z));
    mathutil_mtxA_rotate_z((s16)(s32)(DRIVER_DEG_TO_S16 * drv->head_rot_z));
    mathutil_mtxA_to_mtx(drv->bone_mtx[DRIVER_BONE_HEAD]);
    mathutil_mtxA_pop();
}

/* Poses one arm (`right` or the left one) so that its hand holds the steering wheel, which turns with
 * the machine's steering: the shoulder turns with the steering, then the elbow is placed by two-bone
 * inverse kinematics; stores the upper arm and forearm bone matrices. Matrix A (the chest) is kept. */
/* @orig main_rel 0x000A89B0 */
static void driver_pose_arm(Driver* drv, Car* car, BOOL right) {
    MathutilScratch* lc;
    f32 steer;
    f32 grip_offset;
    f32 shoulder_rot_in;
    f32 shoulder_rot_out;
    MtxPtr shoulder;
    const Vec* hand;
    s32 upper;
    s32 lower;
    MtxPtr upper_mtx;
    MtxPtr lower_mtx;
    s16 wheel_rot;
    Vec grip;
    Vec dir;
    Vec elbow_dir;
    Vec elbow;
    f32 dist;
    f32 along;
    f32 height;

    if (car != NULL) {
        steer = car->input_steer;
    } else {
        steer = 0.0f;
    }
    if (right) {
        shoulder = drv->shoulder_r;
        grip_offset = 0.05f;
        hand = &drv->hand_r;
        upper = DRIVER_BONE_ARM_R_UPPER;
        lower = DRIVER_BONE_ARM_R_LOWER;
        if (steer > 0.0f) {
            shoulder_rot_out = steer;
            shoulder_rot_in = 0.0f;
        } else {
            shoulder_rot_out = 0.0f;
            shoulder_rot_in = steer;
        }
    } else {
        shoulder = drv->shoulder_l;
        grip_offset = -0.05f;
        hand = &drv->hand_l;
        upper = DRIVER_BONE_ARM_L_UPPER;
        lower = DRIVER_BONE_ARM_L_LOWER;
        if (steer > 0.0f) {
            shoulder_rot_out = 0.0f;
            shoulder_rot_in = steer;
        } else {
            shoulder_rot_out = steer;
            shoulder_rot_in = 0.0f;
        }
    }

    mathutil_mtxA_push();
    mathutil_mtxA_rotate_x((s16)(s32)(DRIVER_DEG_TO_S16 * (25.0f * shoulder_rot_in)));
    mathutil_mtxA_mult_right(shoulder);
    mathutil_mtxA_rotate_x((s16)(s32)(DRIVER_DEG_TO_S16 * (25.0f * shoulder_rot_out)));
    upper_mtx = drv->bone_mtx[upper];
    mathutil_mtxA_to_mtx(upper_mtx);

    /* where the hand grips the wheel: the wheel centre at `hand`, turned by the steering */
    mathutil_mtxA_from_identity();
    lc = mathutil_scratch();
    lc->mtxa[0][3] = hand->x;
    lc->mtxa[1][3] = hand->y;
    lc->mtxa[2][3] = hand->z;
    wheel_rot = (s16)(s32)(DRIVER_DEG_TO_S16 * (-60.0f * steer));
    lc->mtxa[0][3] = ppc_fmadds(lc->mtxa[0][0], grip_offset, lc->mtxa[0][3]);
    lc->mtxa[1][3] = ppc_fmadds(lc->mtxa[1][0], grip_offset, lc->mtxa[1][3]);
    lc->mtxa[2][3] = ppc_fmadds(lc->mtxa[2][0], grip_offset, lc->mtxa[2][3]);
    mathutil_mtxA_rotate_z(wheel_rot);
    mathutil_mtxA_translate_xyz(-grip_offset, 0.0f, 0.02f);
    grip.x = lc->mtxa[0][3];
    grip.y = lc->mtxa[1][3];
    grip.z = lc->mtxa[2][3];

    /* upper arm towards the grip */
    lower_mtx = drv->bone_mtx[lower];
    mathutil_mtxA_from_mtx(upper_mtx);
    dir.x = grip.x - g_mtxa[0][3];
    dir.y = grip.y - g_mtxa[1][3];
    dir.z = grip.z - g_mtxa[2][3];
    dist = mathutil_sqrt(ppc_len2(dir.x, dir.y, dir.z));
    mathutil_vec_normalize_len(&dir);
    mot_mtxA_aim_x(&dir);

    /* elbow: `along` the shoulder-grip line and `height` off it */
    along =
        (drv->upper_arm_len * drv->upper_arm_len - drv->forearm_len * drv->forearm_len + dist * dist) / (2.0f * dist);
    if (drv->upper_arm_len > along) {
        height = mathutil_sqrt(drv->upper_arm_len * drv->upper_arm_len - along * along);
    } else {
        height = 0.0f;
        along = drv->upper_arm_len;
    }
    mathutil_mtxA_tf_vec_xyz(&elbow_dir, along, -height, 0.0f);
    elbow.x = upper_mtx[0][3] + elbow_dir.x;
    elbow.y = upper_mtx[1][3] + elbow_dir.y;
    elbow.z = upper_mtx[2][3] + elbow_dir.z;
    mathutil_vec_normalize_len(&elbow_dir);
    mot_mtxA_aim_x(&elbow_dir);
    mathutil_mtxA_to_mtx(upper_mtx);

    /* forearm from the elbow towards the grip */
    elbow_dir.x = grip.x - elbow.x;
    elbow_dir.y = grip.y - elbow.y;
    elbow_dir.z = grip.z - elbow.z;
    mathutil_vec_normalize_len(&elbow_dir);
    mot_mtxA_aim_x(&elbow_dir);
    lc->mtxa[0][3] = elbow.x;
    lc->mtxa[1][3] = elbow.y;
    lc->mtxa[2][3] = elbow.z;
    mathutil_mtxA_to_mtx(lower_mtx);
    mathutil_mtxA_pop();
}

/* ================================================================================================
 * Retrace callbacks
 * ============================================================================================= */

/* s_retrace_count: retraces since retrace_init. */
static u32 s_retrace_count;

/* Pre-retrace callback: counts the retraces. */
/* @orig main_rel 0x000A8D4C */
static void retrace_pre_callback(u32 retrace_count) {
    (void)retrace_count;
    s_retrace_count++;
}

/* Post-retrace callback: polls the controllers. */
/* @orig main_rel 0x000A8D64 */
static void retrace_post_callback(u32 retrace_count) {
    (void)retrace_count;
    pad_poll_buttons();
}

/* Installs the retrace callbacks and clears the retrace counter. */
/* @orig main_rel 0x000A8D84 */
void retrace_init(void) {
    s_retrace_count = 0;
    VISetPreRetraceCallback(retrace_pre_callback);
    VISetPostRetraceCallback(retrace_post_callback);
}

/* Retraces since retrace_init. */
/* @orig main_rel 0x000A8DC4 */
u32 retrace_get_count(void) { return s_retrace_count; }

/* ================================================================================================
 * print.c
 * ============================================================================================= */

/* s_print_cur: settings of the next text (layer 0 is set by every print_* call). */
static PrintEntry s_print_cur;
/* s_print_text (s_print_cur + 0x10): the texts of the list, one after another. */
static char s_print_text[PRINT_TEXT_SIZE];
/* s_print_entries: the text list. */
static PrintEntry s_print_entries[PRINT_ENTRY_MAX];
/* s_print_count: entries in the list. */
static s32 s_print_count;
/* s_print_text_full_reported (s_print_count + 4): the "all_str" error was reported. */
static BOOL s_print_text_full_reported;
/* s_print_list_full_reported (s_print_count + 8): the "ps_comm" error was reported. */
static BOOL s_print_list_full_reported;

/* s_print_layer_font: font (g_font_table) of each layer. */
static const s32 s_print_layer_font[PRINT_LAYER_NUM] = {3, 3, 0};
/* s_print_enabled: texts are accepted (print_enable / print_disable). */
static BOOL s_print_enabled = TRUE;

/* printf to the text list (layer 0). */
/* @orig main_rel 0x000A8DD4 */
void print_printf(const char* format, ...) {
    char text[512];
    va_list args;

    print_cur_set_layer(0);
    va_start(args, format);
    vsprintf(text, format, args);
    va_end(args);
    print_cur_puts(text);
}

/* Adds a text to the list (layer 0). */
/* @orig main_rel 0x000A8E78 */
void print_puts(const char* text) {
    print_cur_set_layer(0);
    print_cur_puts(text);
}

/* Moves the cursor to character cell (x, y) (layer 0). */
/* @orig main_rel 0x000A8EB0 */
void print_locate(s32 x, s32 y) {
    print_cur_set_layer(0);
    print_cur_locate(x, y);
}

/* Moves the cursor to pixel (x, y) (layer 0). */
/* @orig main_rel 0x000A8EF8 */
void print_locate_pixel(s32 x, s32 y) {
    print_cur_set_layer(0);
    print_cur_locate_pixel(x, y);
}

/* Sets the colour of the next texts (layer 0). */
/* @orig main_rel 0x000A8F40 */
void print_set_color(u8 color) {
    print_cur_set_layer(0);
    print_cur_set_color(color);
}

/* Empties the text list (layer 0). */
/* @orig main_rel 0x000A8F78 */
void print_clear(void) {
    print_cur_set_layer(0);
    print_clear_all();
}

/* Start of a frame (main loop): keeps only the entries marked PRINT_FLAG_KEEP, then of several entries
 * at the same place (position, flags, layer) only the last one; the texts kept are packed at the start
 * of the text buffer. */
/* @orig main_rel 0x000A8FA0 */
void print_begin_frame(void) {
    s32 removed[PRINT_ENTRY_MAX];
    PrintEntry* src;
    PrintEntry* dst;
    s32 kept;
    s32 i;
    s32 j;
    u32 len;

    s_print_cur.text = s_print_text;
    kept = 0;
    for (i = 0, src = s_print_entries, dst = s_print_entries; i < s_print_count; i++, src++) {
        if (src->flags & PRINT_FLAG_KEEP) {
            len = strlen(src->text);
            if (i != 0) {
                *dst = *src;
                /* port: memmove instead of strcpy - the texts only move towards the start of the
                 * buffer, and a text that does not move would be copied onto itself */
                memmove(s_print_cur.text, src->text, len + 1);
            }
            dst->text = s_print_cur.text;
            s_print_cur.text += len + 1;
            kept++;
            dst++;
        }
    }
    s_print_count = kept;

    for (i = s_print_count - 1; i >= 0; i--) {
        removed[i] = FALSE;
    }
    for (i = s_print_count - 1; i >= 1; i--) {
        if (!removed[i]) {
            for (j = i - 1; j >= 0; j--) {
                if (s_print_entries[i].x == s_print_entries[j].x && s_print_entries[i].y == s_print_entries[j].y &&
                    s_print_entries[i].flags == s_print_entries[j].flags &&
                    s_print_entries[i].layer == s_print_entries[j].layer) {
                    removed[j] = TRUE;
                }
            }
        }
    }

    s_print_cur.text = s_print_text;
    kept = 0;
    for (i = 0, src = s_print_entries, dst = s_print_entries; i < s_print_count; i++, src++) {
        if (!removed[i]) {
            len = strlen(src->text);
            if (i != 0) {
                *dst = *src;
                /* port: memmove instead of strcpy - the texts only move towards the start of the
                 * buffer, and a text that does not move would be copied onto itself */
                memmove(s_print_cur.text, src->text, len + 1);
            }
            dst->text = s_print_cur.text;
            s_print_cur.text += len + 1;
            kept++;
            dst++;
        }
    }
    s_print_count = kept;
}

static void print_apply_color(u8 color);

/* Draws the texts of one layer with the layer's font. */
/* @orig main_rel 0x000A9250 */
void print_draw(u8 layer) {
    PrintEntry* entry;
    s32 i;

    font_print_reset();
    font_print_set_font((s16)s_print_layer_font[layer]);
    sprite_push_wide();
    sprite_clear_wide();
    for (i = 0, entry = s_print_entries; i < s_print_count; i++, entry++) {
        if (layer == entry->layer) {
            if (entry->flags & PRINT_FLAG_PIXEL) {
                font_print_set_pos_line((f32)(entry->x + entry->column), (f32)entry->y, (f32)entry->x);
            } else {
                font_print_set_cell_pos((f32)(entry->x + entry->column), (f32)entry->y);
            }
            print_apply_color(entry->color);
            font_print(entry->text);
        }
    }
    font_print_reset();
    sprite_pop_wide();
}

/* Sets the text colour from a 2-bit-per-channel PrintEntry colour. */
/* @orig main_rel 0x000A93C4 */
static void print_apply_color(u8 color) {
    GXColor rgba;

    rgba.r = (u8)((color & 0xC0) | 0x3F);
    rgba.g = (u8)(((color << 2) & 0xC0) | 0x3F);
    rgba.b = (u8)(((color << 4) & 0xC0) | 0x3F);
    rgba.a = (u8)(((color & 3) << 6) | 0x3F);
    font_print_set_color(rgba);
}

/* Sets the layer of the next texts. */
/* @orig main_rel 0x000A9420 */
void print_cur_set_layer(u8 layer) { s_print_cur.layer = layer; }

/* Sets the colour of the next texts. */
/* @orig main_rel 0x000A942C */
void print_cur_set_color(u8 color) { s_print_cur.color = color; }

/* Moves the cursor to character cell (x, y). */
/* @orig main_rel 0x000A943C */
void print_cur_locate(s32 x, s32 y) {
    s_print_cur.x = (s16)x;
    s_print_cur.y = (s16)y;
    s_print_cur.column = 0;
    s_print_cur.flags &= ~PRINT_FLAG_PIXEL;
}

/* Moves the cursor to pixel (x, y). */
/* @orig main_rel 0x000A9464 */
void print_cur_locate_pixel(s32 x, s32 y) {
    s_print_cur.x = (s16)x;
    s_print_cur.y = (s16)y;
    s_print_cur.column = 0;
    s_print_cur.flags |= PRINT_FLAG_PIXEL;
}

/* Adds a text with the current settings to the list and moves the cursor behind it (a line feed
 * starts a new line at the cursor's x). Returns 0 if printing is disabled or the list is full. */
/* @orig main_rel 0x000A948C */
s32 print_cur_puts(const char* text) {
    u32 end = (u32)(s_print_cur.text - s_print_text) + strlen(text) + 1;
    u8 char_w;
    u8 char_h;
    s32 lines;

    if (!s_print_enabled) {
        return 0;
    }
    if (end >= PRINT_TEXT_SIZE) {
        if (!s_print_text_full_reported) {
            OSReport("[ERROR] print.c : all_str\n");
            s_print_text_full_reported = TRUE;
        }
        return 0;
    }
    if (s_print_count + 1 >= PRINT_ENTRY_MAX) {
        if (!s_print_list_full_reported) {
            OSReport("[ERROR] print.c : ps_comm\n");
            s_print_list_full_reported = TRUE;
        }
        return 0;
    }
    s_print_entries[s_print_count] = s_print_cur;
    strcpy(s_print_cur.text, text);
    s_print_count++;
    s_print_cur.text = s_print_text + end;

    if (s_print_cur.flags & PRINT_FLAG_PIXEL) {
        char_w = g_font_table[s_print_layer_font[s_print_cur.layer]].char_w;
    } else {
        char_w = 1;
    }
    if (s_print_cur.flags & PRINT_FLAG_PIXEL) {
        char_h = g_font_table[s_print_layer_font[s_print_cur.layer]].char_h;
    } else {
        char_h = 1;
    }
    if (strrchr(text, '\n') != NULL) {
        s_print_cur.column = (s16)(char_w * (strlen(strrchr(text, '\n')) - 1));
    } else {
        s_print_cur.column = (s16)(s_print_cur.column + char_w * strlen(text));
    }
    for (lines = 0; strchr(text, '\n') != NULL; lines++) {
        text = strchr(text, '\n') + 1;
    }
    s_print_cur.y = (s16)(s_print_cur.y + lines * char_h);
    return 1;
}

/* Empties the text list. */
/* @orig main_rel 0x000A96BC */
void print_clear_all(void) {
    s_print_count = 0;
    s_print_cur.text = s_print_text;
}

/* Lets texts into the list again. */
/* @orig main_rel 0x000A96DC */
void print_enable(void) { s_print_enabled = TRUE; }

/* Refuses all texts (print_cur_puts returns 0). */
/* @orig main_rel 0x000A96EC */
void print_disable(void) { s_print_enabled = FALSE; }

/* ================================================================================================
 * Module modes
 * ============================================================================================= */

/* s_module_names: name of the module of each mode (MD_*; "" for modes without one),
 * loaded as "fze.<name>.rel". */
static const char* const s_module_names[MD_NUM] = {
    "advertise", "sel",   "",         "option", "test",       "customize", "car_colchg", "acsetup",   "movie",
    "story",     "title", "testmode", "replay", "pilotpoint", "winning",   "profile",    "interview", "",
};

/* g_module_mode_heap: the scene heap made for the mode (alloc_reset_game_heap). */
s32 g_module_mode_heap;
/* s_module: the module of the current mode. */
static RelModule s_module;

/* The hooks of the loaded module (set by its prolog and its scenes; driver.h). */
/* g_driver_module_frame */
DriverFunc g_driver_module_frame;
/* g_driver_module_tasks */
DriverFunc g_driver_module_tasks;
/* g_driver_scene_start */
DriverFunc g_driver_scene_start;
/* g_driver_scene_update */
DriverFunc g_driver_scene_update;
/* g_driver_scene_exit */
DriverFunc g_driver_scene_exit;

/* Mode init of the module modes: resets the scene heap and loads the mode's module ("fze.<name>.rel");
 * its prolog installs the module hooks (g_driver_module_frame ...). */
/* @orig main_rel 0x000A96FC */
void module_mode_init(void) {
    char file_name[64];

    g_module_mode_heap = alloc_reset_game_heap();
    sprintf(file_name, "fze.%s.rel", s_module_names[g_game_mode]);
    rel_load(file_name, &s_module);
}

/* Mode update of the module modes: the module's frame hook. */
/* @orig main_rel 0x000A9764 */
void module_mode_update(void) { g_driver_module_frame(); }

/* Mode draw of the module modes (after the submode): the module's task lists. */
/* @orig main_rel 0x000A9790 */
void module_mode_run_tasks(void) { g_driver_module_tasks(); }

/* Mode exit of the module modes: unloads the mode's module. */
/* @orig main_rel 0x000A97BC */
void module_mode_exit(void) { RelDest(&s_module); }

/* Submode init of the module submodes: the module starts its scene (and sets the two hooks below). */
/* @orig main_rel 0x000A97E4 */
void module_submode_init(void) { g_driver_scene_start(); }

/* Submode update of the module submodes: the module updates its scene (g_driver_scene_update). */
/* @orig main_rel 0x000A9810 */
void module_submode_update(void) { g_driver_scene_update(); }

/* Submode exit of the module submodes: the module ends its scene (g_driver_scene_exit). */
/* @orig main_rel 0x000A983C */
void module_submode_exit(void) { g_driver_scene_exit(); }

/* ================================================================================================
 * 2D drawing
 * ============================================================================================= */

/* State of the 2D drawing (s_draw2d, 0x30 bytes). */
typedef struct Draw2dState {
    /* 0x00 */ s32 ready; /* set by draw2d_begin (and draw2d_end); nothing clears it */
    /* 0x04 */ f32 fovy;  /* the perspective projection draw2d_begin found (prog_get_perspective) */
    /* 0x08 */ f32 aspect;
    /* 0x0C */ f32 near_z;
    /* 0x10 */ f32 far_z;
    /* 0x14 */ u8 unused_14[0x1C]; /* not used by the game */
} Draw2dState;                   /* size = 0x30 */

/* s_draw2d */
static Draw2dState s_draw2d;

/* Sets up the 2D drawing: saves the perspective projection, GX state for vertices with a position
 * and a colour (no texture, no lighting, no fog), a view matrix at z = 100 looking down -z, an
 * orthographic 640 x 480 projection and no depth test (depth not written). */
/* @orig main_rel 0x000A9868 */
void draw2d_begin(void) {
    Mtx44 proj;
    Vec eye = {0.0f, 0.0f, 100.0f};
    Vec up = {0.0f, 1.0f, 0.0f};
    Vec at = {0.0f, 0.0f, -100.0f};

    prog_get_perspective(&s_draw2d.fovy, &s_draw2d.aspect, &s_draw2d.near_z, &s_draw2d.far_z);
    gxutil_set_vtx_desc_direct((1 << GX_VA_POS) | (1 << GX_VA_CLR0)); /* vertex descriptor */
    gxutil_enable_fog(FALSE);                                 /* fog off */
    gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_VTX, GX_SRC_VTX, 0, GX_DF_CLAMP, GX_AF_SPOT);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    gxutil_set_tev_op(GX_TEVSTAGE0, GX_PASSCLR);
    gxutil_set_tev_direct(GX_TEVSTAGE0);                                 /* no indirect texturing */
    gxutil_set_vtx_attr_fmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 8); /* vertex attribute format */
    gxutil_set_point_size(6, GX_TO_ZERO);                                /* point size 1 pixel (1/6 pixel units) */
    gxutil_set_line_width(6, GX_TO_ZERO);                                /* line width 1 pixel */
    gxutil_set_num_tev_stages(1);                                            /* tev stages */
    gxutil_set_num_tex_gens(0);                                            /* texture coordinate generators */
    gxutil_set_num_ind_stages(0);                                            /* indirect stages */
    gxutil_set_num_chans(1);                                            /* colour channels */
    mathutil_mtxA_push();
    mathutil_mtxA_from_lookat_up(&eye, &up, &at);
    GXSetCurrentMtx(GX_PNMTX0);
    GXLoadPosMtxImm(g_mtxa, GX_PNMTX0);
    mathutil_mtxA_pop();
    C_MTXOrtho(proj, 0.0f, 480.0f, 0.0f, 640.0f, 0.0f, 90000.0f);
    prog_port_display_projection(proj); /* port: ultrawide (prog.h) */
    gxutil_set_projection(proj, GX_ORTHOGRAPHIC);
    gxutil_set_z_mode(GX_TRUE, GX_ALWAYS, GX_FALSE); /* z mode */
    s_draw2d.ready = 1;
}

/* A line from (x0, y0) to (x1, y1). */
/* @orig main_rel 0x000A9A28 */
void draw2d_line(s16 x0, s16 y0, s16 x1, s16 y1, const GXColor* color) {
    if (s_draw2d.ready) {
        GXBegin(GX_LINES, GX_VTXFMT0, 2);
        GXPosition3f32(0.5f + (f32)x0, 0.5f + (f32)y0, 0.0f);
        GXColor4u8(color->r, color->g, color->b, color->a);
        GXPosition3f32(0.5f + (f32)x1, 0.5f + (f32)y1, 0.0f);
        GXColor4u8(color->r, color->g, color->b, color->a);
    }
}

/* The outline of the w x h rectangle at (x, y), drawn as four lines; a rectangle 2 pixels wide or
 * high (or less) is filled first. Empty rectangles draw nothing. */
/* @orig main_rel 0x000A9B70 */
void draw2d_rect_frame(s16 x, s16 y, s16 w, s16 h, const GXColor* color) {
    if (!s_draw2d.ready || w == 0 || h == 0) {
        return;
    }
    if (w <= 2 || h <= 2) {
        draw2d_rect_fill(x, y, w, h, color);
    }
    /* draw2d_line is inlined here */
    draw2d_line(x, y, (s16)(x + w - 1), y, color);                               /* top */
    draw2d_line((s16)(x + w - 1), y, (s16)(x + w - 1), (s16)(y + h - 1), color); /* right */
    draw2d_line(x, (s16)(y + 1), x, (s16)(y + h), color);                        /* left */
    draw2d_line((s16)(x + 1), (s16)(y + h - 1), (s16)(x + w), (s16)(y + h - 1), color); /* bottom */
}

/* The w x h rectangle at (x, y), filled with one colour. */
/* @orig main_rel 0x000A9FFC */
void draw2d_rect_fill(s16 x, s16 y, s16 w, s16 h, const GXColor* color) {
    f32 x0;
    f32 y0;
    f32 x1;
    f32 y1;

    if (s_draw2d.ready) {
        GXBegin(GX_QUADS, GX_VTXFMT0, 4);
        x0 = 0.5f + (f32)x;
        y0 = 0.5f + (f32)y;
        x1 = 0.5f + (f32)(x + w);
        y1 = 0.5f + (f32)(y + h);
        GXPosition3f32(x0, y0, 0.0f);
        GXColor4u8(color->r, color->g, color->b, color->a);
        GXPosition3f32(x1, y0, 0.0f);
        GXColor4u8(color->r, color->g, color->b, color->a);
        GXPosition3f32(x1, y1, 0.0f);
        GXColor4u8(color->r, color->g, color->b, color->a);
        GXPosition3f32(x0, y1, 0.0f);
        GXColor4u8(color->r, color->g, color->b, color->a);
    }
}

/* The w x h rectangle at (x, y) with a colour per corner (top left, top right, bottom right, bottom
 * left). */
/* @orig main_rel 0x000AA188 */
void draw2d_rect_gradient(s16 x, s16 y, s16 w, s16 h, const GXColor* color_tl, const GXColor* color_tr,
                          const GXColor* color_br, const GXColor* color_bl) {
    f32 x0;
    f32 y0;
    f32 x1;
    f32 y1;

    if (s_draw2d.ready) {
        GXBegin(GX_QUADS, GX_VTXFMT0, 4);
        x0 = 0.5f + (f32)x;
        y0 = 0.5f + (f32)y;
        x1 = 0.5f + (f32)(x + w);
        y1 = 0.5f + (f32)(y + h);
        GXPosition3f32(x0, y0, 0.0f);
        GXColor4u8(color_tl->r, color_tl->g, color_tl->b, color_tl->a);
        GXPosition3f32(x1, y0, 0.0f);
        GXColor4u8(color_tr->r, color_tr->g, color_tr->b, color_tr->a);
        GXPosition3f32(x1, y1, 0.0f);
        GXColor4u8(color_br->r, color_br->g, color_br->b, color_br->a);
        GXPosition3f32(x0, y1, 0.0f);
        GXColor4u8(color_bl->r, color_bl->g, color_bl->b, color_bl->a);
    }
}

/* A triangle strip of `num` vertices (xs[i], ys[i]) with colours colors[i] (no half-pixel offset). */
/* @orig main_rel 0x000AA350 */
void draw2d_triangle_strip(const s16* xs, const s16* ys, const GXColor* colors, u16 num) {
    u32 i;

    if (s_draw2d.ready) {
        GXBegin(GX_TRIANGLESTRIP, GX_VTXFMT0, num);
        for (i = 0; i < num; i++) {
            GXPosition3f32((f32)xs[i], (f32)ys[i], 0.0f);
            GXColor4u8(colors[i].r, colors[i].g, colors[i].b, colors[i].a);
        }
    }
}

/* Ends the 2D drawing: the saved perspective projection and the normal depth test again. */
/* @orig main_rel 0x000AA538 */
void draw2d_end(void) {
    prog_set_perspective(s_draw2d.fovy, s_draw2d.aspect, s_draw2d.near_z, s_draw2d.far_z);
    gxutil_set_z_mode(GX_TRUE, GX_LEQUAL, GX_TRUE); /* z mode */
    s_draw2d.ready = 1;
}
