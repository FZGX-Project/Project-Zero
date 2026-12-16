/* CRI ADX middleware, the subset the game uses: ADXT stream players for .adx (music) and, with
 * AHX attached, .ahx (voices). Natively the files are read through the DVD API, decoded by the
 * platform layer (src/port/cri) and mixed into the AX output as stream voices; the work buffers the
 * game passes are not used for decoding (the native player keeps its own state).
 * Volumes are in 0.1 dB (0 = unity, -960 or lower = silence). */
#ifndef CRI_ADXT_H
#define CRI_ADXT_H

#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

typedef struct ADXT_OBJ* ADXT; /* handle (pointer-sized natively; the game keeps it in its structs) */

#define ADXT_STAT_STOP 0     /* stopped / idle */
#define ADXT_STAT_DECINFO 1  /* reading the header */
#define ADXT_STAT_PREP 2     /* buffering before playback */
#define ADXT_STAT_PLAYING 3
#define ADXT_STAT_DECEND 4   /* all data decoded, the tail is still playing */
#define ADXT_STAT_PLAYEND 5  /* finished (no loop) */
#define ADXT_STAT_ERROR 6

#define ADXT_MAX_NCH 2
#define ADXT_OUTVOL_MIN (-960)

typedef void (*ADXT_CbErr)(void* obj, char* msg);

void ADXT_Init(void);
void ADXT_Finish(void);

ADXT ADXT_Create(s32 maxnch, void* work, s32 worksize);
void ADXT_Destroy(ADXT adxt);
void ADXT_DestroyAll(void);

void ADXT_StartFname(ADXT adxt, const char* fname); /* disc path, e.g. "snd/adx_bgm/bblue.adx" */
void ADXT_Stop(ADXT adxt);
s32 ADXT_GetStat(ADXT adxt);
void ADXT_Pause(ADXT adxt, s32 sw);
s32 ADXT_GetStatPause(ADXT adxt);
void ADXT_SetOutVol(ADXT adxt, s32 vol);
s32 ADXT_GetOutVol(ADXT adxt);
s32 ADXT_IsReadyPlayStart(ADXT adxt);
void ADXT_SetLpFlg(ADXT adxt, s32 flg); /* loop if the file has loop points (default on) */
s32 ADXT_GetNumSmplObuf(ADXT adxt, s32 chno);
s32 ADXT_GetSfreq(ADXT adxt);
s32 ADXT_GetNumChan(ADXT adxt);
s32 ADXT_GetDecNumSmpl(ADXT adxt);

void ADXT_EntryErrFunc(ADXT_CbErr fn, void* obj);
void ADXT_SetOutputMono(s32 flag); /* global: mix stereo streams down to mono */

/* AHX (MPEG-based voice codec) support for a handle. */
void ADXT_AttachAHX(ADXT adxt, void* work, s32 worksize);
void ADXT_DetachAHX(ADXT adxt);

/* Middleware threads / server. Natively there are no middleware threads: ADXM_ExecMain (called by
 * the game once per frame) and the audio service do the work. */
typedef struct ADXM_TPRM {
    s32 prio_vsync;
    s32 prio_fs;
    s32 prio_main;
    s32 prio_mwidle;
} ADXM_TPRM;

void ADXM_SetupThrd(ADXM_TPRM* tprm);
void ADXM_ShutdownThrd(void);
s32 ADXM_ExecMain(void);

/* Console 0x8004EC34 (name inferred: prints the ADX GC SDK version and registers the DVD file
 * system device). A no-op natively apart from the version report. */
void ADXGC_SetupFileSystem(void* prm);

DOLPHIN_EXTERN_C_END

#endif
