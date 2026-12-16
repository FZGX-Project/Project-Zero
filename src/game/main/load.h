/* load.h - load.c of main.rel: file access through an ARAM file cache. Files (and archives of
 * files) are copied from the disc into a region of ARAM by a queue of requests that load_update
 * works through once per frame (the disc is read in chunks into a double buffer in main memory,
 * each chunk then goes to ARAM by ARQ DMA). load_open / load_read then serve a file from ARAM when
 * it is there and from the disc otherwise. */
/* Subsystem document: docs/game/files.md */
#ifndef FZGX_MAIN_LOAD_H
#define FZGX_MAIN_LOAD_H

#define UNIT_main_rel_load

#include "game.h"
#include "dol/avfile.h"

/* Number of ARAM cache entries, of queued requests and of simultaneous load_read_async reads. */
#define LOAD_ENTRY_NUM 1024
#define LOAD_QUEUE_NUM 512
#define LOAD_ASYNC_NUM 16

/* ARAM region of the cache set by load_init (load_set_aram_range). */
#define LOAD_ARAM_START 0x704000u
#define LOAD_ARAM_END 0xF23FFFu
/* Size of the default transfer buffer (g_load_buffer, load_request_default_buffer). */
#define LOAD_BUFFER_SIZE 0x1E000u

/* LoadAramEntry.flags (an entry with flags 0 is free). */
#define LOAD_ENTRY_LOADING 0x80000000u /* allocated, the transfer is still running */
#define LOAD_ENTRY_FILE 0x40000000u    /* a file that load_open can serve from ARAM */
/* never set by load.c (counted as used, drawn by the debug map) */
#define LOAD_ENTRY_UNK_20000000 0x20000000u
#define LOAD_ENTRY_PERMANENT 0x10000000u /* never freed to make room (load_make_temporary clears it) */
/* a file inside an ARAM archive, entrynum is its index in the archive's FST */
#define LOAD_ENTRY_IN_ARCHIVE 0x08000000u
/* an archive (header and FST) whose files load_open searches by name */
#define LOAD_ENTRY_ARCHIVE 0x04000000u

/* What load_request_file queues (LoadRequest.state of a new request). */
#define LOAD_REQ_FILE 1              /* a file */
#define LOAD_REQ_FILE_PERMANENT 2    /* a file, LOAD_ENTRY_PERMANENT */
#define LOAD_REQ_ARCHIVE 3           /* an archive; its files are found by name in it */
#define LOAD_REQ_ARCHIVE_PERMANENT 4 /* the same, permanent */
/* an archive whose files become entries of their own, known by their disc entry number */
#define LOAD_REQ_ARCHIVE_FILES 5
#define LOAD_REQ_ARCHIVE_FILES_PERMANENT 6 /* the same, permanent */

/* One region of ARAM holding a file or an archive. */
typedef struct LoadAramEntry {
    /* 0x00 */ u32 flags;     /* LOAD_ENTRY_* */
    /* 0x04 */ s32 entrynum;  /* DVD entry number of the file (LOAD_ENTRY_IN_ARCHIVE: index in the
                                 archive's FST) */
    /* 0x08 */ u32 aram_addr; /* start in ARAM */
    /* 0x0C */ u32 length;    /* bytes (an archive: header and FST only, once registered) */
} LoadAramEntry;              /* size = 0x10 */

/* An open file (load_open): either served from ARAM (a copy of its cache entry) or a disc file. */
typedef struct LoadFile {
    /* 0x00 */ s32 in_aram;        /* 1: in ARAM (aram), 0: on the disc (file) */
    /* 0x04 */ AvFile file;        /* console size 0x40 */
    /* 0x44 */ u8 unused_44[8];    /* not used by the game */
    /* 0x4C */ LoadAramEntry aram; /* in_aram == 1 */
} LoadFile;                        /* size = 0x5C (console) */

/* Function queued by load_request_call. */
typedef void (*LoadRequestFunc)(void* arg);
/* Completion callback of load_read_async. */
typedef void (*LoadAsyncCallback)(void);

void load_init(void);
void load_update(void);
BOOL load_open(const char* path, LoadFile* file);
BOOL load_close(LoadFile* file);
s32 load_read(LoadFile* file, void* buf, s32 length, s32 offset);
BOOL load_read_async(LoadFile* file, void* buf, s32 length, s32 offset, LoadAsyncCallback callback);
void load_dvd_clear_state(s32 result, DVDFileInfo* file_info);
u32 load_get_length(LoadFile* file);
u32 load_get_offset(LoadFile* file);
s32 load_request_file(const char* path, s32 kind);
u32 load_aram_free(u32 aram_addr, BOOL force);
BOOL load_is_loading(void);
BOOL load_cancel_request(s32 slot);
void load_cancel_all(void);
s32 load_request_aram_reset(void);
s32 load_request_aram_next(u32 aram_addr);
s32 load_request_call(LoadRequestFunc func, void* arg);
s32 load_request_buffer(void* buf, u32 size);
s32 load_request_default_buffer(void);
u32 load_get_aram_next(void);
u32 load_get_aram_addr(const char* path);
s32 load_make_temporary(const char* path);
void load_set_permanent_mode(BOOL on);
void load_set_aram_range(u32 start, u32 end);
u32 load_get_aram_start(void);
u32 load_get_aram_end(void);
void load_free_temporary(void);
void load_free_all(void);
u32 load_get_aram_size(void);
u32 load_get_used_size(void);
u32 load_get_permanent_size(void);
void load_draw_aram_map(Vec* pos, f32 width, f32 height);

#endif
