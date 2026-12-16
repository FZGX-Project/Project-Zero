/* som.c - decoder of the game's ".lz" files (main.rel): LZSS (Okumura style: 4 KB ring buffer that
 * starts at 0xFEE, a flag byte per 8 items, literals or 12-bit offset / 4-bit length matches of
 * 3..18 bytes) behind an 8-byte header with the compressed and the decompressed size (little-endian
 * words). Three variants: from memory, from a file read in synchronous chunks through a work
 * buffer, and from a file streamed through two heap buffers with asynchronous reads (the next chunk
 * is read while the current one is decoded). */
/* Subsystem document: docs/game/files.md */
/* clang-format off */
#include "game.h"
#include "main/som.h"
#include "main/_prolog.h"
#include "main/load.h"
#include "dol/main.h"
#include "dol/main_data.h"
#include "dol/util.h"
#include "main/reset.h"
/* clang-format on */

/* The LZSS ring buffer: its size, the position decoding starts writing at (size - longest match),
 * and the smallest match length minus one (a match copies (length nibble + SOM_MATCH_BIAS + 1)
 * bytes). */
#define SOM_RING_SIZE 0x1000
#define SOM_RING_MASK (SOM_RING_SIZE - 1)
#define SOM_RING_START 0xFEE
#define SOM_MATCH_BIAS 2

/* Called with the decompressed size when a decode finished (never set by the game). */
typedef void (*SomDoneCallback)(u32 size);

/* A decode from memory (som_decode). */
typedef struct SomMemRequest {
    /* 0x00 */ const u8* src;            /* the .lz data (header included) */
    /* 0x04 */ u8* dst;                  /* output */
    /* 0x08 */ SomDoneCallback callback; /* NULL: none */
} SomMemRequest;                         /* size = 0xC (console) */

/* A decode from a file streamed with asynchronous reads (som_load, som_load_open). */
typedef struct SomFileRequest {
    /* 0x00 */ char path[0x80];          /* file to open; unused when an open file is given */
    /* 0x80 */ u8* dst;                  /* output */
    /* 0x84 */ SomDoneCallback callback; /* NULL: none */
} SomFileRequest;                        /* size = 0x88 */

/* s_som_work_size: chunk size of the synchronous reads into som_read_file's work buffer. */
static u32 s_som_work_size = 0x10000;
/* s_som_buffer_size: size of each of the two buffers of the streamed decode. */
static u32 s_som_buffer_size = 0x8000;

/* s_som_mem_request: the request of som_decode (start of som.c's .bss block, which the code addresses
 * as base + offset). */
static SomMemRequest s_som_mem_request;
/* s_som_thread: a thread that som_is_busy tests; nothing in the game creates it (the 0x2318-byte
 * object is the OSThread followed by an 8 KB stack that nothing uses; the stack is not kept). */
static OSThread s_som_thread;
/* s_som_read_pos: read position in the current chunk / buffer (0: the next chunk must be read). */
static u32 s_som_read_pos;
/* s_som_file_offset: file offset of the next chunk to read. */
static u32 s_som_file_offset;
/* s_som_file_request: the request of som_load / som_load_open. */
static SomFileRequest s_som_file_request;
/* s_som_buffer_index: which of the two buffers of the streamed decode is read next. */
static u8 s_som_buffer_index;
/* s_som_read_done: set by som_read_callback when the asynchronous read finished. */
static volatile s32 s_som_read_done;

static u32 som_decode_request(SomMemRequest* req);
static u32 som_load_request(SomFileRequest* req, const LoadFile* file);
static u8 som_read_byte_sync(LoadFile* file, u8* work);
static u8 som_read_byte(LoadFile* file, u8** bufs);
static void som_read_callback(void);

/* A little-endian word of the .lz header (the original loads it with lwbrx). */
static inline u32 som_read_le_u32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

/* Decodes the .lz data at `src` into `dst` and returns the decompressed size (0: empty or broken
 * header). */
/* @orig main_rel 0x00012860 */
u32 som_decode(const void* src, void* dst) {
    s_som_mem_request.src = src;
    s_som_mem_request.dst = dst;
    s_som_mem_request.callback = NULL;
    /* port: the original reads the size through the pointer som_decode_request returns (a NULL
     * pointer for a broken header). */
    return som_decode_request(&s_som_mem_request);
}

/* The decoder from memory. Returns the decompressed size, 0 when the header is empty.
 * port: returned the address of its local copy of the size (NULL on failure), which its caller
 * read right after the return; the port returns the size itself. */
/* @orig main_rel 0x0001289C */
static u32 som_decode_request(SomMemRequest* req) {
    const u8* src = req->src;
    SomDoneCallback callback = req->callback;
    u8* out = req->dst;
    u8 ring[SOM_RING_SIZE];
    const u8* in;
    u32 end;
    u32 size;
    u32 r;
    u32 flags;
    u32 offset;
    s32 length;
    s32 i;
    u8 c;

    end = som_read_le_u32(&src[0]) + SOM_HEADER_SIZE;
    size = som_read_le_u32(&src[4]);
    if (end == 0 || size == 0) {
        return 0;
    }
    in = src + SOM_HEADER_SIZE;
    for (i = 0; i < SOM_RING_START; i++) {
        ring[i] = 0;
    }
    r = SOM_RING_START;
    flags = 0;
    /* Each flag byte tells the kind of the next 8 items, low bit first: 1 = a literal byte, 0 = a match given by two
     * bytes (a 12-bit ring offset and a 4-bit length). Decoding stops at `end`, or before a match whose second
     * byte would be at or past `end`. */
    for (;;) {
        flags >>= 1;
        if (!(flags & 0x100)) {
            if ((u32)(in - src) >= end) {
                break;
            }
            flags = *in++ | 0xFF00;
        }
        if (flags & 1) {
            if ((u32)(in - src) >= end) {
                break;
            }
            c = *in++;
            *out++ = c;
            ring[r++] = c;
            r &= SOM_RING_MASK;
        } else {
            if ((u32)(in - src) >= end) {
                break;
            }
            if ((u32)(in + 1 - src) >= end) {
                break;
            }
            offset = in[0];
            length = in[1];
            in += 2;
            offset |= (length & 0xF0) << 4;
            length = (length & 0x0F) + SOM_MATCH_BIAS;
            for (i = 0; i <= length; i++) {
                c = ring[(offset + i) & SOM_RING_MASK];
                *out++ = c;
                ring[r++] = c;
                r &= SOM_RING_MASK;
            }
        }
    }
    if (callback != NULL) {
        callback(size);
    }
    return size;
}

/* Decodes the .lz file `path` into `dst`, reading it in chunks of s_som_work_size bytes into `work`
 * (which must hold that many bytes). Returns the decompressed size, 0 when the file cannot be
 * opened or its header is empty. */
/* @orig main_rel 0x00012B88 */
u32 som_read_file(const char* path, void* dst, void* work) {
    u8* out = dst;
    LoadFile file;
    u8 header[SOM_HEADER_SIZE];
    u8 ring[SOM_RING_SIZE];
    u32 end;
    u32 size;
    u32 pos;
    u32 r;
    u32 flags;
    u32 offset;
    s32 length;
    s32 i;
    u8 c;

    s_som_read_pos = 0;
    s_som_file_offset = 0;
    if (!load_open(path, &file)) {
        return 0;
    }
    for (i = 0; i < SOM_HEADER_SIZE; i++) {
        header[i] = som_read_byte_sync(&file, work);
    }
    end = som_read_le_u32(&header[0]) + SOM_HEADER_SIZE;
    size = som_read_le_u32(&header[4]);
    if (end == 0 || size == 0) {
        return 0; /* (the file stays open) */
    }
    pos = SOM_HEADER_SIZE;
    for (i = 0; i < SOM_RING_START; i++) {
        ring[i] = 0;
    }
    r = SOM_RING_START;
    flags = 0;
    for (;;) {
        flags >>= 1;
        if (!(flags & 0x100)) {
            if (pos >= end) {
                break;
            }
            flags = som_read_byte_sync(&file, work) | 0xFF00;
            pos++;
        }
        if (flags & 1) {
            if (pos >= end) {
                break;
            }
            c = som_read_byte_sync(&file, work);
            *out++ = c;
            pos++;
            ring[r++] = c;
            r &= SOM_RING_MASK;
        } else {
            if (pos >= end) {
                break;
            }
            offset = som_read_byte_sync(&file, work);
            if (pos + 1 >= end) {
                break;
            }
            length = som_read_byte_sync(&file, work);
            pos += 2;
            offset |= (length & 0xF0) << 4;
            length = (length & 0x0F) + SOM_MATCH_BIAS;
            for (i = 0; i <= length; i++) {
                c = ring[(offset + i) & SOM_RING_MASK];
                *out++ = c;
                ring[r++] = c;
                r &= SOM_RING_MASK;
            }
        }
    }
    load_close(&file);
    return size;
}

/* Decodes the .lz file `path` into `dst` (streamed, see som_load_request) and returns the
 * decompressed size (0: the file cannot be opened or its header is empty). */
/* @orig main_rel 0x00012F78 */
u32 som_load(const char* path, void* dst) {
    strcpy(s_som_file_request.path, path);
    s_som_file_request.dst = dst;
    s_som_file_request.callback = NULL;
    /* port: the original reads the size through the returned pointer (see som_load_request). */
    return som_load_request(&s_som_file_request, NULL);
}

/* The same for a file that is already open (the caller's LoadFile is copied, and closed at the
 * end). */
/* @orig main_rel 0x00012FD4 */
u32 som_load_open(const LoadFile* file, void* dst) {
    s_som_file_request.path[0] = '\0';
    s_som_file_request.dst = dst;
    s_som_file_request.callback = NULL;
    /* port: the original reads the size through the returned pointer (see som_load_request). */
    return som_load_request(&s_som_file_request, file);
}

/* Whether som.c's thread is still running (it is never started, so this is always FALSE); also
 * gives the disc error screen a chance to run. */
/* @orig main_rel 0x00013018 */
BOOL som_is_busy(void) {
    dvderr_check();
    return OSIsThreadTerminated(&s_som_thread) == FALSE;
}

/* The streamed decoder: opens req->path (or copies the open `file`), allocates two buffers of
 * s_som_buffer_size bytes from the main heap and decodes while som_read_byte reads the file into
 * them in turn. Returns the decompressed size, 0 when the file cannot be opened or the header is
 * empty.
 * port: returned the address of its local copy of the size (NULL on failure), which its callers
 * read right after the return; the port returns the size itself. */
/* @orig main_rel 0x0001304C */
static u32 som_load_request(SomFileRequest* req, const LoadFile* file) {
    u8* out = req->dst;
    SomDoneCallback callback = req->callback;
    LoadFile lfile;
    u8* bufs[2];
    u8 header[SOM_HEADER_SIZE];
    u8 ring[SOM_RING_SIZE];
    u32 end;
    u32 size;
    u32 pos;
    u32 r;
    u32 flags;
    u32 offset;
    s32 length;
    s32 i;
    u8 c;

    s_som_read_pos = 0;
    s_som_file_offset = 0;
    s_som_buffer_index = 0;
    if (file != NULL) {
        mem_copy_fast(&lfile, file, sizeof(LoadFile));
    } else if (!load_open(req->path, &lfile)) {
        return 0;
    }
    bufs[0] = alloc_malloc(g_main_heap, s_som_buffer_size, "som.c", 579);
    bufs[1] = alloc_malloc(g_main_heap, s_som_buffer_size, "som.c", 580);
    /* The 8-byte header: the compressed size (without the header), then the decompressed size. */
    for (i = 0; i < SOM_HEADER_SIZE; i++) {
        header[i] = som_read_byte(&lfile, bufs);
    }
    end = som_read_le_u32(&header[0]) + SOM_HEADER_SIZE;
    size = som_read_le_u32(&header[4]);
    if (end == 0 || size == 0) {
        return 0; /* (the file stays open and the buffers allocated) */
    }
    pos = SOM_HEADER_SIZE;
    for (i = 0; i < SOM_RING_START; i++) {
        ring[i] = 0;
    }
    r = SOM_RING_START;
    flags = 0;
    /* Each flag byte tells the kind of the next 8 items, low bit first: 1 = a literal byte, 0 = a match given by two
     * bytes (a 12-bit ring offset and a 4-bit length). `pos` counts the bytes read, header included; decoding
     * stops at `end`, or before a match whose second byte would be at or past `end`. */
    for (;;) {
        flags >>= 1;
        if (!(flags & 0x100)) {
            if (pos >= end) {
                break;
            }
            flags = som_read_byte(&lfile, bufs) | 0xFF00;
            pos++;
        }
        if (flags & 1) {
            if (pos >= end) {
                break;
            }
            c = som_read_byte(&lfile, bufs);
            *out++ = c;
            pos++;
            ring[r++] = c;
            r &= SOM_RING_MASK;
        } else {
            if (pos >= end) {
                break;
            }
            offset = som_read_byte(&lfile, bufs);
            if (pos + 1 >= end) {
                break;
            }
            length = som_read_byte(&lfile, bufs);
            pos += 2;
            offset |= (length & 0xF0) << 4;
            length = (length & 0x0F) + SOM_MATCH_BIAS;
            for (i = 0; i <= length; i++) {
                c = ring[(offset + i) & SOM_RING_MASK];
                *out++ = c;
                ring[r++] = c;
                r &= SOM_RING_MASK;
            }
        }
    }
    /* Done: close the file and free both buffers. */
    load_close(&lfile);
    alloc_free(g_main_heap, bufs[1], "som.c", 631);
    alloc_free(g_main_heap, bufs[0], "som.c", 632);
    if (callback != NULL) {
        callback(size);
    }
    return size;
}

/* Bytes to read for the chunk at s_som_file_offset: `chunk`, or the rest of the file rounded up to
 * 32 bytes (negative or 0 once the end of the file was passed: nothing to read). */
static inline s32 som_chunk_length(LoadFile* file, u32 chunk) {
    s32 length = (s32)chunk;

    if (s_som_file_offset + chunk > load_get_length(file)) {
        length = (s32)((load_get_length(file) - s_som_file_offset + 31) & ~31u);
    }
    return length;
}

/* Next byte of the file for som_read_file: reads the next chunk of s_som_work_size bytes into
 * `work` when the current one is used up. */
/* @orig main_rel 0x0001350C */
static u8 som_read_byte_sync(LoadFile* file, u8* work) {
    u8 c;

    if (s_som_read_pos == 0) {
        s32 length = som_chunk_length(file, s_som_work_size);

        if (length > 0) {
            load_read(file, work, length, (s32)s_som_file_offset);
        }
        s_som_file_offset += s_som_work_size;
    }
    c = work[s_som_read_pos++];
    if (s_som_read_pos >= s_som_work_size) {
        s_som_read_pos = 0;
    }
    return c;
}

/* Starts the asynchronous read of the chunk at s_som_file_offset into the buffer
 * s_som_buffer_index of `bufs` and moves on to the other buffer (inlined twice in som_read_byte). */
static inline void som_start_read(LoadFile* file, u8** bufs, s32 length) {
    if (length > 0) {
        DCInvalidateRange(bufs[s_som_buffer_index], s_som_buffer_size);
        s_som_read_done = FALSE;
        load_read_async(file, bufs[s_som_buffer_index], length, (s32)s_som_file_offset, som_read_callback);
    }
    s_som_file_offset += s_som_buffer_size;
    s_som_buffer_index = 1 - s_som_buffer_index;
}

/* Next byte of the file for som_load_request. The two buffers `bufs` take turns: the first call
 * starts reading the first chunk; whenever a buffer is used up, it waits for the read in flight
 * (running the frame's controller, reset and disc error checks meanwhile), starts reading the next
 * chunk into the buffer just used up and continues in the other one. */
/* @orig main_rel 0x0001361C */
static u8 som_read_byte(LoadFile* file, u8** bufs) {
    u8 c;

    if (s_som_file_offset == 0) {
        s_som_buffer_index = 0;
        som_start_read(file, bufs, som_chunk_length(file, s_som_buffer_size));
    }
    if (s_som_read_pos == 0) {
        s32 length = som_chunk_length(file, s_som_buffer_size);

        while (s_som_read_done == 0) {
            dvderr_check();
            pad_update();
            reset_check();
            VIWaitForRetrace();
        }
        som_start_read(file, bufs, length);
    }
    c = bufs[s_som_buffer_index][s_som_read_pos++];
    if (s_som_read_pos >= s_som_buffer_size) {
        s_som_read_pos = 0;
    }
    return c;
}

/* Completion callback of som_read_byte's asynchronous reads. */
/* @orig main_rel 0x0001383C */
static void som_read_callback(void) { s_som_read_done = TRUE; }
