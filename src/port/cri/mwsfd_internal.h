// Internals of the native Sofdec player (mwsfd.cpp) shared with its tests (tests/port/test_mwsfd.cpp).
#pragma once

#include "cri/cri_mwsfd.h"

struct SofdecPlayer;  // the object behind a MWPLY handle

void mwsfd_start(SofdecPlayer* p, const char* fname);
void mwsfd_stop(SofdecPlayer* p);
void mwsfd_destroy(SofdecPlayer* p);
void mwsfd_pause(SofdecPlayer* p, bool on);
// mwPlyGetCurFrm: the frame whose time has come in frm (bufadr NULL: none this time).
void mwsfd_get_frame(SofdecPlayer* p, MwsfdFrmObj* frm);
s32 mwsfd_total_frames(const SofdecPlayer* p);
// The picture size of the movie being played; false before its sequence header.
bool mwsfd_frame_size(const SofdecPlayer* p, int* width, int* height);
// The sample rate of the movie's ADX audio, 0 if it has none.
u32 mwsfd_audio_rate(const SofdecPlayer* p);
// The movie time (seconds) of the audio at the speaker now (audio::heard_out_frame; the movie clock without looking
// ahead), -1 before the first mwPlyGetCurFrm.
double mwsfd_heard_time(const SofdecPlayer* p);

// mwPlyFxCnvFrmY84C44 on planes: luma (`ystride` bytes per row) into GX_TF_I8 8x4 tiles of width x height (rounded
// up to whole tiles), the half-size chroma planes (`cstride` bytes per row) into GX_TF_IA8 4x4 tiles with alpha = Cb
// and intensity = Cr. The planes must cover the rounded-up size.
void mwsfd_convert_y84c44(const u8* y, int ystride, const u8* cb, const u8* cr, int cstride, int width, int height,
                          u8* ybuf, u8* cbcrbuf);
