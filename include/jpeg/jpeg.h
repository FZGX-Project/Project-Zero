/* JPEG decoder library of main.dol (0x80039C40-0x8003D4BF, a THP-derived baseline JPEG decoder; the
 * function database lists it as "cri"/"sdk" library code). The game uses it for the video on the big screen
 * of the countdown (jpeg/compo.arc: 128x128 frames, bg_common.c via bg_aur.c jpeg_decode_image).
 *
 * The port implements it natively (src/port/jpeg): baseline sequential Huffman JPEG, 3 components,
 * restart intervals. Deviations from the console library:
 * - the inverse DCT and the rounding of the component samples are the port's own (the console uses a
 *   paired-single float IDCT); results can differ by a step or so per channel;
 * - the decoder state lives in the caller's work memory (JPEG_WORK_SIZE bytes, like the console), but in the
 *   port's own layout; the console's MMCR performance counters and GQR set-up are not modelled;
 * - only the RGBA8 output (console 0x8003CE74) is provided; the console's two other output layouts
 *   (0x8003CBB0 per-component block planes, 0x8003C6D0 packed YUV) are not used by the game. */
#ifndef JPEG_JPEG_H
#define JPEG_JPEG_H

#include "dolphin/types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Work memory the caller gives JPEGDecoderInit (the console library's requirement; the game allocates
 * this much). */
#define JPEG_WORK_SIZE 0x4000

/* JPEGInfo.kind: the chroma subsampling of a 3-component image. */
#define JPEG_KIND_UNKNOWN 0 /* sampling factors the decoder has no fast path for */
#define JPEG_KIND_444 1     /* all components 1x1 (or equal) */
#define JPEG_KIND_422 2     /* luminance twice as wide as the chroma, same height */
#define JPEG_KIND_420 4     /* luminance twice as wide and twice as high as the chroma */

/* Image size and kind read from the frame header (console 0x8003BE1C). */
typedef struct JPEGInfo {
    /* 0x0 */ u16 width;
    /* 0x2 */ u16 height;
    /* 0x4 */ s32 kind; /* JPEG_KIND_* */
} JPEGInfo;             /* size = 0x8 */

/* A decoder bound to one image (console: 0x14 bytes, image pointer at 0x0, work memory at 0x4). */
typedef struct JPEGDecoder {
    /* 0x0 */ const u8* jpeg;
    /* 0x4 */ void* work;
} JPEGDecoder;

/* JPEGDecoderInit error codes (written to *error). */
#define JPEG_ERROR_NONE 0
#define JPEG_ERROR_NO_MARKER 1  /* the data does not start with a marker */
#define JPEG_ERROR_NO_WORK 2    /* no work memory */
#define JPEG_ERROR_BAD_TABLE 3  /* bad quantization / Huffman table or frame / scan header */
#define JPEG_ERROR_MARKER 5     /* a marker the decoder does not support (progressive, ...) */
#define JPEG_ERROR_BAD_SIZE 0xD /* image larger than 1024x1024 or not a multiple of the MCU size */

/* Reads the frame header: requires an SOI marker and a baseline frame (SOF0) with 3 components.
 * Returns FALSE if the image cannot be decoded (console 0x8003BE1C). */
BOOL JPEGGetInfo(const void* jpeg, JPEGInfo* info);

/* Parses the tables and the scan header of `jpeg` into `work` (JPEG_WORK_SIZE bytes) and binds `decoder` to
 * them. Returns FALSE and sets *error on failure (console 0x8003C1A4). */
BOOL JPEGDecoderInit(JPEGDecoder* decoder, u8* error, void* work, const void* jpeg, const JPEGInfo* info);

/* Decodes the image into `texture`, a GX_TF_RGBA8 texture of the image size (4x4 tiles, AR then GB halves),
 * with the alpha `alpha` everywhere (console 0x8003CE74). */
void JPEGDecodeRGBA8(JPEGDecoder* decoder, void* texture, u8 alpha);

#ifdef __cplusplus
}
#endif

#endif /* JPEG_JPEG_H */
