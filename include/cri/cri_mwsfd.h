/* CRI Sofdec (MWSFD) movie player, the subset the game uses (fze.movie.rel, source file "movie.c").
 *
 * On the console the library is the module fze.movie_module.rel. main.rel cannot link against a module that is
 * loaded later, so the module's prolog stores its entry points in a table in main.rel's .bss (main/_prolog.h,
 * g_mwply_*) and fze.movie.rel calls the library through that table. A player object (MWPLY) is used through its
 * interface table (MwsfdPlyIf, the first word of the object): Destroy, StartFname, Stop, GetStat, Pause,
 * SetOutVol, ...
 *
 * The movies are .sfd files (MPEG-1 video + ADX audio); the game converts each decoded frame into two GX
 * textures (luma I8 and chroma IA8, mwPlyFxCnvFrmY84C44) and converts them back to RGB with four TEV stages.
 *
 * Natively the library is the port's own player (src/port/cri/mwsfd.cpp): it reads the .sfd file through the DVD
 * API, demuxes the MPEG-1 system stream, decodes the video with pl_mpeg (third_party/pl_mpeg) and the ADX audio with
 * the port's ADX decoder, and mixes the audio into the AX output like an ADXT stream. The fze.movie_module.rel entry
 * of dol/modules.c has a prolog that stores the entry points below in the g_mwply_* table, as the console module's
 * prolog does. Differences from the console library: the work memory the game passes is not used (the player keeps
 * its own state; mwPlyCalcWorkCprmSfd asks for a small block), the movie clock is the audio that was mixed (or, for a
 * movie without audio, the retrace count), and frames the game was too slow to show are decoded but skipped.
 * Names follow the CRI Sofdec SDK (the library's error strings confirm mwPlyCalcWorkCprmSfd, StartFname, Stop,
 * GetStat and SetOutVol); the one marked "(name inferred)" is not an SDK name. */
#ifndef CRI_MWSFD_H
#define CRI_MWSFD_H

#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

typedef struct MwsfdPly MwsfdPly;
typedef MwsfdPly* MWPLY; /* handle (pointer-sized natively) */

/* MwsfdPlyIf.GetStat (the game only tests MWSFD_PLY_STAT_PLAYING). */
#define MWSFD_PLY_STAT_STOP 0
#define MWSFD_PLY_STAT_PREP 1
#define MWSFD_PLY_STAT_PLAYING 2
#define MWSFD_PLY_STAT_PLAYEND 3
#define MWSFD_PLY_STAT_ERROR 4

/* The interface table of a player (offsets of the console layout). Slots the game does not use are kept as
 * placeholders so the used ones stay where the library puts them. */
typedef struct MwsfdPlyIf {
    /* 0x00 */ void (*unused_00)(MWPLY ply); /* 0x00-0x10: not used by the game (COM-style QueryInterface, AddRef,
                                             Release, the server functions) */
    /* 0x04 */ void (*unused_04)(MWPLY ply);
    /* 0x08 */ void (*unused_08)(MWPLY ply);
    /* 0x0C */ void (*unused_0C)(MWPLY ply);
    /* 0x10 */ void (*unused_10)(MWPLY ply);
    /* 0x14 */ void (*Destroy)(MWPLY ply);
    /* 0x18 */ void (*StartFname)(MWPLY ply, const char* fname); /* disc path, e.g. "movie/story00.sfd" */
    /* 0x1C */ void (*Stop)(MWPLY ply);
    /* 0x20 */ s32 (*GetStat)(MWPLY ply); /* MWSFD_PLY_STAT_* */
    /* 0x24 */ void (*unused_24)(MWPLY ply); /* not used by the game (GetTime) */
    /* 0x28 */ void (*Pause)(MWPLY ply, s32 sw); /* 1: pause, 0: continue */
    /* 0x2C */ void (*SetOutVol)(MWPLY ply, s32 vol); /* 0.1 dB (0 = unity; the game uses -1000 to mute) */
} MwsfdPlyIf;

/* A player object: its interface table, then the library's private state. */
struct MwsfdPly {
    /* 0x00 */ const MwsfdPlyIf* vtbl;
};

/* Parameters of the library start (mwPlyInitSfdFx). */
typedef struct MwsfdInitPrm {
    /* 0x00 */ f32 vhz;          /* display refresh rate (59.94) */
    /* 0x04 */ s32 disp_cycle;   /* fields per frame shown (1) */
    /* 0x08 */ s32 disp_latency; /* frames of display latency (1) */
    /* 0x0C */ s32 dec_svr;      /* where the decoder runs (0) */
    /* 0x10 */ s32 rsv[4];
} MwsfdInitPrm; /* size = 0x20 */

/* Parameters of a player (mwPlyCalcWorkCprmSfd, mwPlyCreateSofdec). */
typedef struct MwsfdCrePrm {
    /* 0x00 */ s32 ftype;        /* file type (1: .sfd) */
    /* 0x04 */ s32 max_bps;      /* the largest bit rate (bytes) of the movies */
    /* 0x08 */ s32 max_width;    /* the largest picture */
    /* 0x0C */ s32 max_height;
    /* 0x10 */ s32 nfrm_pool_wk; /* decoded frames buffered */
    /* 0x14 */ s32 max_stm;      /* streams */
    /* 0x18 */ void* work;       /* work memory of mwPlyCalcWorkCprmSfd bytes, given by the caller */
    /* 0x1C */ s32 wksize;
    /* 0x20 */ s32 compo_mode;   /* 0 */
    /* 0x24 */ s32 rsv[3];
} MwsfdCrePrm; /* size = 0x30 (console) */

/* The frame being shown (mwPlyGetCurFrm .. mwPlyRelCurFrm). The unused_ fields are not used by the game. */
typedef struct MwsfdFrmObj {
    /* 0x00 */ void* bufadr; /* the decoded picture; NULL: no frame this time */
    /* 0x04 */ s32 unused_04[6];
    /* 0x1C */ s32 fps;      /* frame rate x 1000 (the game turns times in 1/30 s into frames with 30000 / fps) */
    /* 0x20 */ s32 unused_20[4];
    /* 0x30 */ s32 frame;    /* number of the frame in the movie (0 = the first) */
    /* 0x34 */ s32 unused_34[6];
} MwsfdFrmObj; /* size = 0x4C (console) */

/* The entry points the game calls (types of the main.rel table, main/_prolog.h). */
typedef void (*MwsfdInitSfdFxFunc)(MwsfdInitPrm* iprm);     /* mwPlyInitSfdFx: starts the library */
typedef void (*MwsfdFinishSfdFxFunc)(void);                 /* mwPlyFinishSfdFx: ends the library */
typedef s32 (*MwsfdCalcWorkCprmSfdFunc)(MwsfdCrePrm* cprm); /* mwPlyCalcWorkCprmSfd: bytes of cprm->work */
typedef MWPLY (*MwsfdCreateSofdecFunc)(MwsfdCrePrm* cprm);  /* mwPlyCreateSofdec: a new player */
typedef void (*MwsfdGetCurFrmFunc)(MWPLY ply, MwsfdFrmObj* frm); /* mwPlyGetCurFrm: the frame to show
                                                                    (frm->bufadr NULL: none) */
typedef void (*MwsfdRelCurFrmFunc)(MWPLY ply);                   /* mwPlyRelCurFrm: gives the frame back */
typedef s32 (*MwsfdGetTotalFrmFunc)(MWPLY ply); /* (name inferred) number of frames of the movie, from the .sfd
                                                   header; -1: not known yet */
/* mwPlyFxCnvFrmY84C44: converts the frame into a GX_TF_I8 luma image (8x4 tiles) and a GX_TF_IA8 image of the
 * two chroma planes at half size (4x4 tiles). (The library's error strings of this function say
 * "mwPlyFxCnvFrmYUV422".) */
typedef void (*MwsfdCnvFrmY84C44Func)(MWPLY ply, MwsfdFrmObj* frm, u8* ybuf, u8* cbcrbuf);

/* The entry points of the native player (src/port/cri/mwsfd.cpp). mwPlyFxCnvFrmY84C44 writes the frame's luma
 * (frame width x height, rounded up to whole 8x4 tiles) into ybuf and its chroma (half size, whole 4x4 tiles) into
 * cbcrbuf as GX_TF_IA8 texels with alpha = Cb and intensity = Cr, which is what the movie module's TEV stages
 * expect. */
void mwPlyInitSfdFx(MwsfdInitPrm* iprm);
void mwPlyFinishSfdFx(void);
s32 mwPlyCalcWorkCprmSfd(MwsfdCrePrm* cprm);
MWPLY mwPlyCreateSofdec(MwsfdCrePrm* cprm);
void mwPlyGetCurFrm(MWPLY ply, MwsfdFrmObj* frm);
void mwPlyRelCurFrm(MWPLY ply);
s32 mwPlyGetTotalFrm(MWPLY ply);
void mwPlyFxCnvFrmY84C44(MWPLY ply, MwsfdFrmObj* frm, u8* ybuf, u8* cbcrbuf);

DOLPHIN_EXTERN_C_END

#endif
