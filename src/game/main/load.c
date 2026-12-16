/* load.c - file access through an ARAM file cache (main.rel): a queue of requests that copy files
 * and archives from the disc into ARAM (worked through by load_update once per frame), the cache
 * entries, and file reads that are served from ARAM when the file is cached there. */
/* Subsystem document: docs/game/files.md */
/* clang-format off */
#include "game.h"
#include "dolphin/arq.h"
#include "main/load.h"
#include "main/_prolog.h"
#include "dol/arc.h"
#include "dol/avfile.h"
#include "dol/main.h"
#include "dol/main_data.h"
#include "main/reset.h"
#include "dol/gxutil.h"
/* clang-format on */

/* LoadRequest.state values besides the LOAD_REQ_* kinds of load.h. A file request goes
 * kind -> READING -> TRANSFERRING ... -> FINISH -> (removed); DONE marks a request to remove. */
#define LOAD_REQ_NONE 0           /* free slot */
#define LOAD_REQ_READING 7        /* the first chunk is being read from the disc */
#define LOAD_REQ_TRANSFER 8       /* (never stored) send the chunk read to ARAM, read the next one */
#define LOAD_REQ_TRANSFERRING 9   /* a chunk goes to ARAM while the next one is read */
#define LOAD_REQ_FINISH 10        /* the last chunk goes to ARAM, then the entry is completed */
#define LOAD_REQ_SET_ARAM_NEXT 11 /* load_request_aram_next */
#define LOAD_REQ_SET_BUFFER 12    /* load_request_buffer */
#define LOAD_REQ_CALL 13          /* load_request_call */
#define LOAD_REQ_DONE 14          /* finished or cancelled: removed by load_update */

/* s_mode: what the running transfer loads (the request kind - LOAD_REQ_FILE). */
#define LOAD_MODE_FILE 0
#define LOAD_MODE_FILE_PERMANENT 1
#define LOAD_MODE_ARCHIVE 2
#define LOAD_MODE_ARCHIVE_PERMANENT 3
#define LOAD_MODE_ARCHIVE_FILES 4
#define LOAD_MODE_ARCHIVE_FILES_PERMANENT 5

/* LoadTransfer.flags */
#define LOAD_XFER_OPEN 1 /* the disc file is open */

/* ARAM size the debug map is scaled to (16 MB). */
#define LOAD_MAP_ARAM_SIZE 16777216.0f

/* One queued request. */
typedef struct LoadRequest {
    /* 0x00 */ s32 state; /* LOAD_REQ_* */
    /* 0x04 */ union {
        s32 entrynum;         /* file kinds: DVD entry number of the file */
        u32 aram_addr;        /* LOAD_REQ_SET_ARAM_NEXT */
        void* buf;            /* LOAD_REQ_SET_BUFFER */
        LoadRequestFunc func; /* LOAD_REQ_CALL */
    };
    /* 0x08 */ union {
        u32 buf_size; /* LOAD_REQ_SET_BUFFER */
        void* arg;    /* LOAD_REQ_CALL */
    };
} LoadRequest; /* size = 0xC (console) */

/* The file being copied into ARAM. */
typedef struct LoadTransfer {
    /* 0x00 */ u32 flags;            /* LOAD_XFER_OPEN */
    /* 0x04 */ AvFile file;          /* console size 0x40 */
    /* 0x44 */ u8 unused_44[8];      /* not used by the game */
    /* 0x4C */ LoadAramEntry* entry; /* its cache entry */
    /* 0x50 */ u32 chunk;            /* number of the chunk being read (its half of the buffer is
                                        chunk & 1) */
    /* 0x54 */ u32 chunk_len;        /* length of that chunk */
    /* 0x58 */ u32 remaining;        /* bytes (rounded up to 32) not yet sent to ARAM */
    /* 0x5C */ u32 length;           /* length of the file */
} LoadTransfer;                      /* size = 0x60 (console) */

/* s_queue_write: next free slot of the request queue. */
static s32 s_queue_write;
/* s_queue_read: slot of the request load_update works on. */
static s32 s_queue_read;
/* s_dvd_state: disc read of the transfer: 1 running, 0 done, < 0 failed (DVD result code). */
static s32 s_dvd_state;
/* s_arq_busy: TRUE while the ARQ DMA of a transfer chunk runs. */
static BOOL s_arq_busy;
/* s_sync_busy: TRUE while a synchronous read from ARAM runs. */
static BOOL s_sync_busy;
/* lbl_1_bss_384D4, lbl_1_bss_384D5 (in the dtk object s_sync_busy): ring positions of the
 * load_read_async slots (next one to use, next one to complete). */
static u8 s_async_write;
static u8 s_async_read;
/* s_entries: the cache entries. */
static LoadAramEntry s_entries[LOAD_ENTRY_NUM];
/* lbl_1_bss_3C4D8 (in the dtk object s_entries): the request queue (a ring). */
static LoadRequest s_queue[LOAD_QUEUE_NUM];
/* s_aram_next: where the next allocation is tried (allocations go round the region). */
static u32 s_aram_next;
/* s_aram_start: start of the cache region. */
static u32 s_aram_start;
/* lbl_1_bss_3DCE0 (in the dtk object s_aram_start): the entry the next allocation uses. */
static s32 s_entry_cursor;
/* s_async_busy: TRUE while the load_read_async read in that slot runs. */
static BOOL s_async_busy[LOAD_ASYNC_NUM];
/* lbl_1_bss_3DD24 (in the dtk object s_async_busy): LOAD_MODE_* of the transfer. */
static s32 s_mode;
/* s_permanent_mode: load_set_permanent_mode (requests become permanent). */
static BOOL s_permanent_mode;
/* lbl_1_bss_3DD2C, lbl_1_bss_3DD30: buffer the disc is read into (two halves, one per chunk), and
 * also where archive headers are read to. */
static void* s_buf;
static u32 s_buf_size;
/* lbl_1_bss_3DD34 */
static LoadTransfer s_xfer;
/* lbl_1_bss_3DD94: ARQ request of the transfer. */
static ARQRequest s_arq_req;
/* lbl_1_bss_3DDB4: ARQ requests of the load_read_async slots. */
static ARQRequest s_async_reqs[LOAD_ASYNC_NUM];
/* lbl_1_bss_3DFB4: callbacks of the load_read_async slots. */
static LoadAsyncCallback s_async_callbacks[LOAD_ASYNC_NUM];
/* s_aram_end: end of the cache region. */
static u32 s_aram_end;

static void load_arq_done(ARQRequest* request);
static void load_sync_arq_done(ARQRequest* request);
static void load_read_async_done(s32 result, DVDFileInfo* file_info);
static void load_read_async_arq_done(ARQRequest* request);
static BOOL load_read_is_busy(void);
static void load_dvd_read_done(s32 result, DVDFileInfo* file_info);
static LoadAramEntry* load_aram_alloc(u32 length);
static s32 load_entry_next_free(s32 index);
static u32 load_aram_free_range(u32 start, u32 size, u32* blocked_end, BOOL force);
static s32 load_queue_next(s32 slot);
static s32 load_find_in_archives(const char* name, LoadAramEntry** found);
static BOOL load_register_archive(LoadAramEntry* arc, BOOL permanent, BOOL by_path);
static void load_archive_get_path(ARCHandle* handle, s32 index, char* dst, u32 size);

/* Size of each half of the transfer buffer (rounded down to 32 bytes). */
static inline u32 load_half_buf_size(void) { return (s_buf_size >> 1) & ~31u; }

/* Empties the cache and the async read slots, sets the default ARAM region and buffer. The queue
 * positions are left as they are. */
/* @orig main_rel 0x0004502C */
void load_init(void) {
    s32 i;

    for (i = 0; i < LOAD_ENTRY_NUM; i++) {
        s_entries[i].flags = 0;
    }
    for (i = 0; i < LOAD_QUEUE_NUM; i++) {
        s_queue[i].state = LOAD_REQ_NONE;
    }
    load_set_aram_range(LOAD_ARAM_START, LOAD_ARAM_END);
    s_dvd_state = 0;
    s_sync_busy = FALSE;
    s_aram_next = s_aram_start;
    s_entry_cursor = 0;
    s_arq_busy = FALSE;
    for (i = 0; i < LOAD_ASYNC_NUM; i++) {
        s_async_busy[i] = FALSE;
    }
    s_mode = LOAD_MODE_FILE;
    s_permanent_mode = FALSE;
    s_buf = g_load_buffer;
    s_buf_size = LOAD_BUFFER_SIZE;
}

/* ARQ callback of a transfer chunk. */
/* @orig main_rel 0x000451D4 */
static void load_arq_done(ARQRequest* request) { s_arq_busy = FALSE; }

/* Works on the request at the head of the queue (called once per frame). A file goes through the
 * buffer in chunks of half its size: while one chunk is sent to ARAM, the next one is read from the
 * disc into the other half. */
/* @orig main_rel 0x000451E4 */
void load_update(void) {
    LoadRequest* req;
    u32 half;

    if (s_queue_read == s_queue_write) {
        return;
    }
    req = &s_queue[s_queue_read];
    switch (req->state) {
        case LOAD_REQ_DONE:
            req->state = LOAD_REQ_NONE;
            s_queue_read = load_queue_next(s_queue_read);
            break;

        case LOAD_REQ_SET_BUFFER:
            if (s_dvd_state > 0) {
                break;
            }
            s_buf = req->buf;
            s_buf_size = req->buf_size;
            s_queue_read = load_queue_next(s_queue_read);
            break;

        case LOAD_REQ_SET_ARAM_NEXT:
            if (s_dvd_state > 0) {
                break;
            }
            s_aram_next = req->aram_addr;
            s_queue_read = load_queue_next(s_queue_read);
            break;

        case LOAD_REQ_CALL:
            if (s_dvd_state > 0) {
                break;
            }
            req->func(req->arg);
            s_queue_read = load_queue_next(s_queue_read);
            break;

        case LOAD_REQ_FILE:
        case LOAD_REQ_FILE_PERMANENT:
        case LOAD_REQ_ARCHIVE:
        case LOAD_REQ_ARCHIVE_PERMANENT:
        case LOAD_REQ_ARCHIVE_FILES:
        case LOAD_REQ_ARCHIVE_FILES_PERMANENT:
            s_mode = req->state - LOAD_REQ_FILE;
            if (s_dvd_state > 0) {
                break;
            }
            memset(&s_xfer, 0, sizeof(s_xfer));
            if (!avfile_fast_open(req->entrynum, &s_xfer.file)) {
                GAME_PANIC_AT("load.c", 312, "cannot open file\n");
            }
            s_xfer.flags |= LOAD_XFER_OPEN;
            s_xfer.length = avfile_get_length(&s_xfer.file);
            s_xfer.chunk = 0;
            s_xfer.remaining = (s_xfer.length + 31) & ~31u;
            half = load_half_buf_size();
            s_xfer.chunk_len = (s_xfer.remaining < half) ? s_xfer.remaining : half;
            s_xfer.entry = load_aram_alloc(s_xfer.length);
            if (s_xfer.entry == NULL) {
                /* no room: the request is dropped */
                avfile_close(&s_xfer.file);
                s_xfer.flags &= ~LOAD_XFER_OPEN;
                s_queue_read = load_queue_next(s_queue_read);
                break;
            }
            s_xfer.entry->entrynum = req->entrynum;
            s_dvd_state = 1;
            /* the console also passed load_dvd_clear_state and 0, which avfile_read_async ignores */
            if (!avfile_read_async(&s_xfer.file, s_buf, (s32)s_xfer.chunk_len, (s32)(s_xfer.chunk * half),
                                   load_dvd_read_done)) {
                GAME_PANIC_AT("load.c", 336, "cannot read file\n");
            }
            req->state = LOAD_REQ_READING;
            break;

        case LOAD_REQ_READING:
            if (s_dvd_state < 0) {
                req->state = LOAD_REQ_DONE;
                s_dvd_state = 0;
                break;
            }
            if (s_dvd_state != 0) {
                break;
            }
            /* fallthrough */
        case LOAD_REQ_TRANSFER:
        transfer:
            half = load_half_buf_size();
            s_arq_busy = TRUE;
            ARQPostRequest(&s_arq_req, 0, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH,
                           (uintptr_t)((u8*)s_buf + half * (s_xfer.chunk & 1)),
                           s_xfer.entry->aram_addr + s_xfer.chunk * half, s_xfer.chunk_len, load_arq_done);
            s_xfer.chunk++;
            s_xfer.remaining -= s_xfer.chunk_len;
            if (s_xfer.remaining == 0) {
                req->state = LOAD_REQ_FINISH;
                break;
            }
            half = load_half_buf_size();
            s_xfer.chunk_len = (s_xfer.remaining < half) ? s_xfer.remaining : half;
            s_dvd_state = 1;
            if (!avfile_read_async(&s_xfer.file, (u8*)s_buf + half * (s_xfer.chunk & 1), (s32)s_xfer.chunk_len,
                                   (s32)(s_xfer.chunk * half), load_dvd_read_done)) {
                GAME_PANIC_AT("load.c", 405, "cannot read file\n");
            }
            req->state = LOAD_REQ_TRANSFERRING;
            /* fallthrough */
        case LOAD_REQ_TRANSFERRING:
            if (s_arq_busy) {
                break;
            }
            if (s_dvd_state < 0) {
                req->state = LOAD_REQ_DONE;
                s_dvd_state = 0;
                break;
            }
            if (s_dvd_state != 0) {
                break;
            }
            goto transfer;

        case LOAD_REQ_FINISH:
            if (s_arq_busy) {
                break;
            }
            switch (s_mode) {
                case LOAD_MODE_FILE:
                    s_xfer.entry->flags = LOAD_ENTRY_FILE;
                    break;
                case LOAD_MODE_FILE_PERMANENT:
                    s_xfer.entry->flags = LOAD_ENTRY_FILE | LOAD_ENTRY_PERMANENT;
                    break;
                case LOAD_MODE_ARCHIVE:
                case LOAD_MODE_ARCHIVE_FILES:
                    if (!load_register_archive(s_xfer.entry, FALSE, s_mode == LOAD_MODE_ARCHIVE_FILES)) {
                        GAME_PANIC_AT("load.c", 455, "ARAM archive extend error");
                    }
                    /* an archive whose files became entries of their own is not kept */
                    s_xfer.entry->flags = (s_mode == LOAD_MODE_ARCHIVE_FILES) ? 0 : LOAD_ENTRY_ARCHIVE;
                    break;
                case LOAD_MODE_ARCHIVE_PERMANENT:
                case LOAD_MODE_ARCHIVE_FILES_PERMANENT:
                    if (!load_register_archive(s_xfer.entry, TRUE, s_mode == LOAD_MODE_ARCHIVE_FILES_PERMANENT)) {
                        GAME_PANIC_AT("load.c", 465, "ARAM archive extend error");
                    }
                    s_xfer.entry->flags =
                        (s_mode == LOAD_MODE_ARCHIVE_FILES_PERMANENT) ? 0 : LOAD_ENTRY_ARCHIVE | LOAD_ENTRY_PERMANENT;
                    break;
            }
            avfile_close(&s_xfer.file);
            s_mode = LOAD_MODE_FILE;
            s_xfer.flags &= ~LOAD_XFER_OPEN;
            s_queue_read = load_queue_next(s_queue_read);
            break;

        case LOAD_REQ_NONE:
        default:
            break;
    }
}

/* Opens a file: from ARAM when it is cached (as a file of a cached archive, or as a file of its
 * own), else from the disc. */
/* @orig main_rel 0x00045730 */
BOOL load_open(const char* path, LoadFile* file) {
    /* port: NULL; the console left it unset when an archive has the name but no cache entry for the
     * file, and then copied whatever the stack held */
    LoadAramEntry* entry = NULL;
    s32 entrynum;
    s32 i;

    if (load_find_in_archives(path, &entry) >= 0 && entry != NULL) {
        file->in_aram = 1;
        file->aram = *entry;
        return TRUE;
    }
    entrynum = avfile_convert_path_to_entrynum(path);
    if (entrynum < 0) {
        return FALSE;
    }
    for (entry = s_entries, i = 0; i < LOAD_ENTRY_NUM; i++, entry++) {
        if ((entry->flags & LOAD_ENTRY_FILE) && !(entry->flags & LOAD_ENTRY_IN_ARCHIVE) &&
            entry->entrynum == entrynum) {
            file->in_aram = 1;
            file->aram = *entry;
            return TRUE;
        }
    }
    file->in_aram = 0;
    return avfile_fast_open(entrynum, &file->file);
}

/* Closes file: nothing to do (TRUE) for a file in ARAM, avfile_close for a file on the disc. */
/* @orig main_rel 0x00045850 */
BOOL load_close(LoadFile* file) {
    if (file->in_aram == 1) {
        return TRUE;
    }
    return avfile_close(&file->file);
}

/* ARQ callback of the synchronous ARAM reads. */
/* @orig main_rel 0x00045890 */
static void load_sync_arq_done(ARQRequest* request) { s_sync_busy = FALSE; }

/* Reads `length` bytes at `offset` of the file and waits for them; returns the bytes read. */
/* @orig main_rel 0x000458A0 */
s32 load_read(LoadFile* file, void* buf, s32 length, s32 offset) {
    ARQRequest req;

    if (file->in_aram == 1) {
        s_sync_busy = TRUE;
        DCInvalidateRange(buf, (u32)length);
        ARQPostRequest(&req, 0, ARQ_TYPE_ARAM_TO_MRAM, ARQ_PRIORITY_HIGH, file->aram.aram_addr + offset, (uintptr_t)buf,
                       (u32)length, load_sync_arq_done);
        while (load_read_is_busy()) {
            reset_check();
            /* port: safe point - the ARQ/DVD completion callbacks run as posted events */
            OSRestoreInterrupts(OSDisableInterrupts());
        }
        return length;
    }
    return avfile_read(&file->file, buf, length, offset);
}

/* Starts reading `length` bytes at `offset` of the file in one of the async slots; `callback` is
 * called when it is done. Returns FALSE if the read could not be started. */
/* @orig main_rel 0x00045964 */
BOOL load_read_async(LoadFile* file, void* buf, s32 length, s32 offset, LoadAsyncCallback callback) {
    u8 slot = s_async_write;
    ARQRequest* req;

    s_async_write++;
    s_async_busy[slot] = TRUE;
    req = &s_async_reqs[slot];
    s_async_callbacks[slot] = callback;
    if (s_async_write > LOAD_ASYNC_NUM - 1) {
        s_async_write = 0;
    }
    if (file->in_aram == 1) {
        DCInvalidateRange(buf, (u32)length);
        ARQPostRequest(req, 0, ARQ_TYPE_ARAM_TO_MRAM, ARQ_PRIORITY_HIGH, file->aram.aram_addr + offset, (uintptr_t)buf,
                       (u32)length, load_read_async_arq_done);
        return TRUE;
    }
    /* the console also passed load_read_async_done and 0, which avfile_read_async ignores */
    return avfile_read_async(&file->file, buf, length, offset, load_read_async_done);
}

/* Completion of the oldest async read (DVD or ARQ callback). */
/* @orig main_rel 0x00045A58 */
static void load_read_async_done(s32 result, DVDFileInfo* file_info) {
    LoadAsyncCallback callback = s_async_callbacks[s_async_read];

    s_async_busy[s_async_read] = FALSE;
    if (callback != NULL) {
        callback();
    }
    s_async_read++;
    if (s_async_read > LOAD_ASYNC_NUM - 1) {
        s_async_read = 0;
    }
}

/* port: the console passed load_read_async_done to ARQPostRequest as well (it ignores its
 * arguments); ARQ callbacks take the request, so this adapts it. */
static void load_read_async_arq_done(ARQRequest* request) { load_read_async_done(0, NULL); }

/* TRUE while a synchronous or an async read from ARAM/disc runs. */
/* @orig main_rel 0x00045AD4 */
static BOOL load_read_is_busy(void) {
    s8 i;

    if (s_sync_busy) {
        return TRUE;
    }
    for (i = 0; i < LOAD_ASYNC_NUM; i++) {
        if (s_async_busy[i]) {
            return TRUE;
        }
    }
    return FALSE;
}

/* The length of the opened file: its ARAM cache entry's, or avfile_get_length for a file on the disc. */
/* @orig main_rel 0x00045B2C */
u32 load_get_length(LoadFile* file) {
    if (file->in_aram == 1) {
        return file->aram.length;
    }
    return avfile_get_length(&file->file);
}

/* Position of the file: its ARAM address, or its offset on the disc. */
/* @orig main_rel 0x00045B68 */
u32 load_get_offset(LoadFile* file) {
    if (file->in_aram == 1) {
        return file->aram.aram_addr;
    }
    return avfile_get_disc_offset(&file->file);
}

/* DVD callback of the transfer reads. */
/* @orig main_rel 0x00045BA4 */
static void load_dvd_read_done(s32 result, DVDFileInfo* file_info) {
    reset_check();
    s_dvd_state = (result < 0) ? result : 0;
}

/* Passed by the transfer as an extra argument that avfile_read_async ignores; never called. */
/* @orig main_rel 0x00045BE0 */
void load_dvd_clear_state(s32 result, DVDFileInfo* file_info) { s_dvd_state = 0; }

/* Allocates `length` bytes of the cache region at s_aram_next (going round to the start once when
 * the end is reached), freeing the temporary entries in the way, and takes an entry for them. NULL if
 * there is no room. */
/* @orig main_rel 0x00045BF0 */
static LoadAramEntry* load_aram_alloc(u32 length) {
    u32 size = (length + 31) & ~31u;
    BOOL wrapped = FALSE;
    u32 addr;
    LoadAramEntry* entry;

    do {
        if (s_aram_end - s_aram_next > size) {
            addr = s_aram_next;
            s_aram_next = addr + size;
        } else {
            if (s_aram_end - s_aram_start < size) {
                return NULL;
            }
            addr = s_aram_start;
            s_aram_next = addr + size;
            if (wrapped) {
                return NULL;
            }
            wrapped = TRUE;
        }
        /* a permanent entry in the way moves s_aram_next behind it, then the next place is tried */
    } while (load_aram_free_range(addr, size, &s_aram_next, FALSE) == 0);
    entry = &s_entries[s_entry_cursor];
    s_entry_cursor = load_entry_next_free(s_entry_cursor);
    entry->flags = LOAD_ENTRY_LOADING;
    entry->aram_addr = addr;
    entry->length = length;
    return entry;
}

/* Next free entry after `index` (going round). */
/* @orig main_rel 0x00045CD8 */
static s32 load_entry_next_free(s32 index) {
    s32 i;

    for (i = 0; i < LOAD_ENTRY_NUM; i++) {
        index++;
        /* port: the console tested s_entries[index] before going round, so at index LOAD_ENTRY_NUM
         * it read one entry past the table (the first queue slot) */
        if (index < LOAD_ENTRY_NUM && s_entries[index].flags == 0) {
            return index;
        }
        if (index >= LOAD_ENTRY_NUM) {
            index = 0;
        }
    }
    return index;
}

/* Frees the entries overlapping [start, start + size). Unless `force`, a permanent entry stops it:
 * then the end of that entry goes to *blocked_end (if not NULL) and 0 is returned. Returns the
 * bytes freed, (u32)-1 if nothing overlapped. */
/* @orig main_rel 0x00045D78 */
static u32 load_aram_free_range(u32 start, u32 size, u32* blocked_end, BOOL force) {
    u32 end = start + size;
    u32 freed = (u32)-1;
    LoadAramEntry* entry = s_entries;
    s32 i;

    for (i = 0; i < LOAD_ENTRY_NUM; i++, entry++) {
        if (entry->flags != 0 && entry->aram_addr < end && entry->aram_addr + entry->length > start) {
            if (!force && (entry->flags & LOAD_ENTRY_PERMANENT)) {
                if (blocked_end != NULL) {
                    *blocked_end = entry->aram_addr + entry->length;
                }
                return 0;
            }
            entry->flags = 0;
            if (freed == (u32)-1) {
                freed = 0;
            }
            freed += entry->length;
        }
    }
    return freed;
}

/* The queue slot after slot, 0 after the last one (LOAD_QUEUE_NUM - 1). Caller: load_update. */
/* @orig main_rel 0x00045E84 */
static s32 load_queue_next(s32 slot) {
    slot++;
    if (slot < LOAD_QUEUE_NUM) {
        return slot;
    }
    return 0;
}

/* Looks for `name` (relative to the current directory) in the cached archives, reading each
 * archive's header and FST from ARAM into the buffer. Returns the entry number of the name in the
 * first archive that has it (-1: none) and its file's cache entry in *found. */
/* @orig main_rel 0x00045E98 */
static s32 load_find_in_archives(const char* name, LoadAramEntry** found) {
    ARCHandle handle;
    ARQRequest req;
    char path[256];
    LoadAramEntry* arc = s_entries;
    s32 entrynum = -1;
    s32 i;

    for (i = 0; i < LOAD_ENTRY_NUM && entrynum == -1; i++, arc++) {
        ArcFileHeader* header;

        if (!(arc->flags & LOAD_ENTRY_ARCHIVE)) {
            continue;
        }
        while (load_read_is_busy()) {
            reset_check();
            /* port: safe point - the ARQ/DVD completion callbacks run as posted events */
            OSRestoreInterrupts(OSDisableInterrupts());
        }
        s_sync_busy = TRUE;
        DCInvalidateRange(s_buf, arc->length);
        ARQPostRequest(&req, 0, ARQ_TYPE_ARAM_TO_MRAM, ARQ_PRIORITY_HIGH, arc->aram_addr, (uintptr_t)s_buf, arc->length,
                       load_sync_arq_done);
        while (load_read_is_busy()) {
            reset_check();
            /* port: safe point - the ARQ/DVD completion callbacks run as posted events */
            OSRestoreInterrupts(OSDisableInterrupts());
        }
        header = s_buf;
        if (!ARCInitHandle(header, &handle)) {
            GAME_PANIC_AT("load.c", 880, "not archive file");
        }
        avfile_get_dir(path, 0xFF);
        strcat(path, "/");
        strcat(path, name);
        entrynum = ARCConvertPathToEntrynum(&handle, path);
        if (entrynum > 0) {
            const ArcFstEntry* fst = (const ArcFstEntry*)((u8*)s_buf + read_be_u32(header->fst_offset));
            u32 aram_addr = arc->aram_addr + read_be_u32(fst[entrynum].offset);
            LoadAramEntry* entry = s_entries;
            s32 j;

            for (j = 0; j < LOAD_ENTRY_NUM; j++, entry++) {
                if ((entry->flags & (LOAD_ENTRY_FILE | LOAD_ENTRY_IN_ARCHIVE)) ==
                        (LOAD_ENTRY_FILE | LOAD_ENTRY_IN_ARCHIVE) &&
                    entry->aram_addr == aram_addr) {
                    *found = entry;
                    break;
                }
            }
        }
    }
    return entrynum;
}

/* Makes every file of the archive just copied to `arc` a cache entry of its own: by its index in
 * the archive (LOAD_ENTRY_IN_ARCHIVE) or, with `by_path`, by its disc entry number. The archive's
 * own entry shrinks to its header and FST. */
/* @orig main_rel 0x00046144 */
static BOOL load_register_archive(LoadAramEntry* arc, BOOL permanent, BOOL by_path) {
    ARCHandle handle;
    ARQRequest req;
    char path[64];
    u32 base = arc->aram_addr;
    ArcFileHeader* header;
    const ArcFstEntry* fst;
    u32 fst_offset;
    u32 fst_size;
    s32 count;
    s32 i;

    while (load_read_is_busy()) {
        reset_check();
        /* port: safe point - the ARQ/DVD completion callbacks run as posted events */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    s_sync_busy = TRUE;
    DCInvalidateRange(s_buf, sizeof(ArcFileHeader));
    ARQPostRequest(&req, 0, ARQ_TYPE_ARAM_TO_MRAM, ARQ_PRIORITY_HIGH, base, (uintptr_t)s_buf, sizeof(ArcFileHeader),
                   load_sync_arq_done);
    while (load_read_is_busy()) {
        reset_check();
        /* port: safe point - the ARQ/DVD completion callbacks run as posted events */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    header = s_buf;
    fst_size = (read_be_u32(header->fst_size) + 31) & ~31u;
    fst_offset = read_be_u32(header->fst_offset);
    arc->length = fst_size + fst_offset;
    s_sync_busy = TRUE;
    DCInvalidateRange((u8*)s_buf + fst_offset, fst_size);
    ARQPostRequest(&req, 0, ARQ_TYPE_ARAM_TO_MRAM, ARQ_PRIORITY_HIGH, base + fst_offset,
                   (uintptr_t)((u8*)s_buf + fst_offset), fst_size, load_sync_arq_done);
    while (load_read_is_busy()) {
        reset_check();
        /* port: safe point - the ARQ/DVD completion callbacks run as posted events */
        OSRestoreInterrupts(OSDisableInterrupts());
    }
    if (!ARCInitHandle(header, &handle)) {
        OSReport("Not ARAM Archive File !\n");
        return FALSE;
    }
    fst = (const ArcFstEntry*)((u8*)s_buf + fst_offset);
    count = (s32)read_be_u32(fst[0].length);
    for (i = 0; i < count; i++, fst++) {
        LoadAramEntry* entry;

        if (fst->info[0] != 0) { /* a directory */
            continue;
        }
        entry = &s_entries[s_entry_cursor];
        entry->flags = (permanent ? LOAD_ENTRY_PERMANENT : 0) | LOAD_ENTRY_FILE;
        entry->aram_addr = base + read_be_u32(fst->offset);
        entry->length = (read_be_u32(fst->length) + 31) & ~31u;
        if (by_path) {
            load_archive_get_path(&handle, i, path, sizeof(path));
            entry->entrynum = avfile_convert_path_to_entrynum(path);
        } else {
            entry->flags |= LOAD_ENTRY_IN_ARCHIVE;
            entry->entrynum = i;
        }
        s_entry_cursor = load_entry_next_free(s_entry_cursor);
    }
    return TRUE;
}

/* Path ("dir/.../name") of entry `index` of an archive, built by walking back through the FST.
 * (A directory met on the way back is taken for a parent even when it is a sibling that ended
 * before the entry.) */
/* @orig main_rel 0x000464BC */
static void load_archive_get_path(ARCHandle* handle, s32 index, char* dst, u32 size) {
    const ArcFstEntry* fst = handle->FSTStart;
    const ArcFstEntry* entry = &fst[index];
    char* tmp = alloc_calloc(g_main_heap, size, "load.c", 1012);

    strcpy(dst, handle->FSTStringStart + (read_be_u32(entry->info) & ARC_FST_NAME_MASK));
    while (entry > fst) {
        u32 info = read_be_u32(entry->info);

        if ((info & ARC_FST_DIR_MASK) != 0) {
            strcpy(tmp, handle->FSTStringStart + (info & ARC_FST_NAME_MASK));
            strcat(tmp, "/");
            strcat(tmp, dst);
            strcpy(dst, tmp);
            entry = &fst[read_be_u32(entry->offset)]; /* the parent */
        } else {
            entry--;
        }
    }
    alloc_free(g_main_heap, tmp, "load.c", 1026);
}

/* Queues a file or archive (`kind`: LOAD_REQ_FILE .. LOAD_REQ_ARCHIVE_FILES_PERMANENT) to be copied
 * into ARAM. Returns its queue slot (for load_cancel_request), -1 if the file does not exist or the
 * queue is full. */
/* @orig main_rel 0x000465D0 */
s32 load_request_file(const char* path, s32 kind) {
    s32 entrynum;
    s32 slot;
    s32 next;

    if (s_permanent_mode) {
        switch (kind) {
            case LOAD_REQ_FILE:
            case LOAD_REQ_ARCHIVE:
            case LOAD_REQ_ARCHIVE_FILES:
                kind++; /* the permanent variant */
                break;
        }
    }
    entrynum = avfile_convert_path_to_entrynum(path);
    if (entrynum < 0) {
        return -1;
    }
    if (s_queue_write == s_queue_read) {
        perf_timer_start(2); /* time stamp: loading starts */
    }
    slot = s_queue_write;
    next = slot + 1;
    if (next >= LOAD_QUEUE_NUM) {
        next = 0;
    }
    if (s_queue_read == next) {
        return -1;
    }
    s_queue_write = next;
    s_queue[slot].state = kind;
    s_queue[slot].entrynum = entrynum;
    return slot;
}

/* Frees the entries containing ARAM address `aram_addr` (after dropping the queue if it is busy).
 * Unless `force`, a permanent entry stops it. Returns the bytes freed. */
/* @orig main_rel 0x000466B0 */
u32 load_aram_free(u32 aram_addr, BOOL force) {
    u32 freed;

    if (load_is_loading()) {
        load_cancel_all();
    }
    freed = load_aram_free_range(aram_addr, 1, NULL, force);
    if (freed == (u32)-1) {
        freed = 0;
    }
    return freed;
}

/* TRUE while requests are queued (also shows the disc error screen if a read waits). */
/* @orig main_rel 0x000467F4 */
BOOL load_is_loading(void) {
    dvderr_check();
    return s_queue_write != s_queue_read;
}

/* Cancels the request in queue slot `slot`. A transfer that has started is stopped (disc read
 * cancelled, its entries freed); returns FALSE for requests that cannot be cancelled. */
/* @orig main_rel 0x00046838 */
BOOL load_cancel_request(s32 slot) {
    LoadRequest* req = &s_queue[slot];
    LoadAramEntry* entry;
    s32 i;

    switch (req->state) {
        case LOAD_REQ_FILE:
        case LOAD_REQ_FILE_PERMANENT:
        case LOAD_REQ_SET_ARAM_NEXT:
        case LOAD_REQ_CALL:
            req->state = LOAD_REQ_DONE;
            req->entrynum = -1;
            break;
        case LOAD_REQ_READING:
        case LOAD_REQ_TRANSFER:
        case LOAD_REQ_TRANSFERRING:
        case LOAD_REQ_FINISH:
            if (s_xfer.file.type == AVFILE_TYPE_DVD) {
                DVDCancelAsync(&s_xfer.file.dvd.cb, NULL);
            }
            for (entry = s_entries, i = 0; i < LOAD_ENTRY_NUM; i++, entry++) {
                if (entry->flags != 0 && entry->entrynum == req->entrynum) {
                    entry->flags = 0;
                    s_aram_next = entry->aram_addr;
                }
            }
            break;
        default:
            return FALSE;
    }
    return TRUE;
}

/* Drops every queued request and frees the entries still being loaded (the running disc read is
 * not stopped). */
/* @orig main_rel 0x000469BC */
void load_cancel_all(void) {
    s32 i;

    for (i = 0; i < LOAD_ENTRY_NUM; i++) {
        if (s_entries[i].flags == LOAD_ENTRY_LOADING) {
            s_entries[i].flags = 0;
            s_aram_next = s_entries[i].aram_addr;
        }
    }
    s_queue_read = s_queue_write;
}

/* Queues: allocations restart at the start of the cache region. */
/* @orig main_rel 0x00046A60 */
s32 load_request_aram_reset(void) { return load_request_aram_next(s_aram_start); }

/* Queues: the next allocation is tried at `aram_addr` (the region start if outside the region).
 * Returns the queue slot, -1 if the queue is full. */
/* @orig main_rel 0x00046A8C */
s32 load_request_aram_next(u32 aram_addr) {
    s32 slot = s_queue_write;
    s32 next = slot + 1;

    if (next >= LOAD_QUEUE_NUM) {
        next = 0;
    }
    if (s_queue_read == next) {
        return -1;
    }
    if (aram_addr < load_get_aram_start() || aram_addr > load_get_aram_end()) {
        aram_addr = load_get_aram_start();
    }
    s_queue_write = next;
    s_queue[slot].state = LOAD_REQ_SET_ARAM_NEXT;
    s_queue[slot].aram_addr = aram_addr;
    return slot;
}

/* Queues a call of func(arg), made when the requests before it are done. */
/* @orig main_rel 0x00046B44 */
s32 load_request_call(LoadRequestFunc func, void* arg) {
    s32 slot = s_queue_write;
    s32 next = slot + 1;

    if (next >= LOAD_QUEUE_NUM) {
        next = 0;
    }
    if (s_queue_read == next) {
        return -1;
    }
    s_queue_write = next;
    s_queue[slot].state = LOAD_REQ_CALL;
    s_queue[slot].func = func;
    s_queue[slot].arg = arg;
    return slot;
}

/* Queues: later transfers use buffer `buf` of `size` bytes. */
/* @orig main_rel 0x00046BA0 */
s32 load_request_buffer(void* buf, u32 size) {
    s32 slot = s_queue_write;
    s32 next = slot + 1;

    if (next >= LOAD_QUEUE_NUM) {
        next = 0;
    }
    if (s_queue_read == next) {
        return -1;
    }
    s_queue_write = next;
    s_queue[slot].state = LOAD_REQ_SET_BUFFER;
    s_queue[slot].buf = buf;
    s_queue[slot].buf_size = size;
    return slot;
}

/* Queues: later transfers use the default buffer again. */
/* @orig main_rel 0x00046BFC */
s32 load_request_default_buffer(void) {
    void* buf = g_load_buffer;
    s32 slot = s_queue_write;
    s32 next = slot + 1;

    if (next >= LOAD_QUEUE_NUM) {
        next = 0;
    }
    if (s_queue_read == next) {
        return -1;
    }
    s_queue_write = next;
    s_queue[slot].state = LOAD_REQ_SET_BUFFER;
    s_queue[slot].buf = buf;
    s_queue[slot].buf_size = LOAD_BUFFER_SIZE;
    return slot;
}

/* Where the next allocation in the ARAM cache region is tried. Callers: game_load_call_mark_aram,
 * sel_aram_mark. */
/* @orig main_rel 0x00046C60 */
u32 load_get_aram_next(void) { return s_aram_next; }

/* ARAM address of a cached file, (u32)-1 if it is not cached. */
/* @orig main_rel 0x00046C70 */
u32 load_get_aram_addr(const char* path) {
    s32 entrynum = avfile_convert_path_to_entrynum(path);
    s32 i;

    if (entrynum == -1) {
        return (u32)-1;
    }
    for (i = 0; i < LOAD_ENTRY_NUM; i++) {
        if (s_entries[i].flags != 0 && s_entries[i].entrynum == entrynum) {
            return s_entries[i].aram_addr;
        }
    }
    return (u32)-1;
}

/* Makes the cache entries of a file temporary again; returns how many were permanent. */
/* @orig main_rel 0x00046DC4 */
s32 load_make_temporary(const char* path) {
    s32 count = 0;
    s32 entrynum = avfile_convert_path_to_entrynum(path);
    s32 i;

    for (i = 0; i < LOAD_ENTRY_NUM; i++) {
        if ((s_entries[i].flags & LOAD_ENTRY_PERMANENT) && s_entries[i].entrynum == entrynum) {
            s_entries[i].flags &= ~LOAD_ENTRY_PERMANENT;
            count++;
        }
    }
    return count;
}

/* While on, load_request_file queues the permanent variant of every kind. */
/* @orig main_rel 0x00046EA8 */
void load_set_permanent_mode(BOOL on) { s_permanent_mode = on; }

/* Sets the start and end of the ARAM cache region. Caller: load_init. */
/* @orig main_rel 0x00046EB4 */
void load_set_aram_range(u32 start, u32 end) {
    s_aram_start = start;
    s_aram_end = end;
}

/* Start of the ARAM cache region. Caller: load_request_aram_next. */
/* @orig main_rel 0x00046EC8 */
u32 load_get_aram_start(void) { return s_aram_start; }

/* End of the ARAM cache region. Callers: load_request_aram_next, sel_prolog. */
/* @orig main_rel 0x00046ED8 */
u32 load_get_aram_end(void) { return s_aram_end; }

/* Drops the queue (if busy) and frees every entry that is not permanent. */
/* @orig main_rel 0x00046EE8 */
void load_free_temporary(void) {
    s32 i;

    if (load_is_loading()) {
        load_cancel_all();
    }
    for (i = 0; i < LOAD_ENTRY_NUM; i++) {
        if (!(s_entries[i].flags & LOAD_ENTRY_PERMANENT)) {
            s_entries[i].flags = 0;
            if (i < s_entry_cursor) {
                s_entry_cursor = i;
            }
        }
    }
}

/* Drops the queue (if busy) and frees every entry. */
/* @orig main_rel 0x0004706C */
void load_free_all(void) {
    s32 i;

    if (load_is_loading()) {
        load_cancel_all();
    }
    for (i = 0; i < LOAD_ENTRY_NUM; i++) {
        s_entries[i].flags = 0;
    }
    s_entry_cursor = 0;
}

/* Size of the cache region (debug, unused). */
/* @orig main_rel 0x00047184 */
u32 load_get_aram_size(void) { return s_aram_end - s_aram_start; }

/* Bytes held by files and archives (debug, unused). */
/* @orig main_rel 0x000471A0 */
u32 load_get_used_size(void) {
    u32 size = 0;
    s32 i;

    for (i = 0; i < LOAD_ENTRY_NUM; i++) {
        if (s_entries[i].flags & (LOAD_ENTRY_FILE | LOAD_ENTRY_UNK_20000000 | LOAD_ENTRY_ARCHIVE)) {
            size += s_entries[i].length;
        }
    }
    return size;
}

/* Bytes held by permanent entries (debug, unused). */
/* @orig main_rel 0x00047268 */
u32 load_get_permanent_size(void) {
    u32 size = 0;
    s32 i;

    for (i = 0; i < LOAD_ENTRY_NUM; i++) {
        if (s_entries[i].flags & LOAD_ENTRY_PERMANENT) {
            size += s_entries[i].length;
        }
    }
    return size;
}

/* Debug map of ARAM (unused): a bar `width` x `height` at `pos` standing for the 16 MB, with the
 * cache region in blue and every entry coloured by its kind. Moves pos by (1, 1). */
/* @orig main_rel 0x00047330 */
void load_draw_aram_map(Vec* pos, f32 width, f32 height) {
    LoadAramEntry* entry;
    BOOL draw;
    s32 i;

    gxutil_set_z_mode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    gxutil_set_num_chans(1);
    gxutil_set_num_tex_gens(0);
    gxutil_set_num_tev_stages(1);
    gxutil_set_tev_direct(0);
    gxutil_set_chan_ctrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, 0, GX_DF_CLAMP, GX_AF_NONE);
    gxutil_set_tev_swap_mode(0, 0, 0);
    gxutil_set_tev_order(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    gxutil_set_tev_color_in(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0);
    gxutil_set_tev_color_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_tev_alpha_in(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0);
    gxutil_set_tev_alpha_op(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    gxutil_set_blend_mode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    gxutil_set_cull_mode(2);
    gxutil_set_vtx_desc_direct(0x200);

    /* black frame */
    GXSetTevColor(GX_TEVREG0, (GXColor){0x00, 0x00, 0x00, 0xFF});
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(pos->x, pos->y, pos->z);
    GXPosition3f32(pos->x + width, pos->y, pos->z);
    GXPosition3f32(pos->x + width, pos->y + height, pos->z);
    GXPosition3f32(pos->x, pos->y + height, pos->z);
    GXEnd();
    width -= 1.0f;
    height -= 1.0f;
    pos->x += 1.0f;
    pos->y += 1.0f;

    /* grey: all of ARAM */
    GXSetTevColor(GX_TEVREG0, (GXColor){0x7F, 0x7F, 0x7F, 0xFF});
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(pos->x, pos->y, pos->z - 0.001f);
    GXPosition3f32(pos->x + width, pos->y, pos->z - 0.001f);
    GXPosition3f32(pos->x + width, pos->y + height, pos->z - 0.001f);
    GXPosition3f32(pos->x, pos->y + height, pos->z - 0.001f);
    GXEnd();

    /* blue: the cache region */
    GXSetTevColor(GX_TEVREG0, (GXColor){0x00, 0x00, 0xFF, 0xFF});
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(pos->x + (f32)s_aram_start * width / LOAD_MAP_ARAM_SIZE, pos->y, pos->z - 0.002f);
    GXPosition3f32(pos->x + (f32)s_aram_end * width / LOAD_MAP_ARAM_SIZE, pos->y, pos->z - 0.002f);
    GXPosition3f32(pos->x + (f32)s_aram_end * width / LOAD_MAP_ARAM_SIZE, pos->y + height, pos->z - 0.002f);
    GXPosition3f32(pos->x + (f32)s_aram_start * width / LOAD_MAP_ARAM_SIZE, pos->y + height, pos->z - 0.002f);
    GXEnd();

    for (entry = s_entries, i = 0; i < LOAD_ENTRY_NUM; i++, entry++) {
        draw = FALSE;
        if (entry->flags == LOAD_ENTRY_FILE) {
            GXSetTevColor(GX_TEVREG0, (GXColor){0xFF, 0x00, 0x00, 0xFF});
            draw = TRUE;
        } else if (entry->flags == (LOAD_ENTRY_FILE | LOAD_ENTRY_PERMANENT)) {
            GXSetTevColor(GX_TEVREG0, (GXColor){0xFF, 0x7F, 0xFF, 0xFF});
            draw = TRUE;
        } else if (entry->flags == LOAD_ENTRY_UNK_20000000) {
            GXSetTevColor(GX_TEVREG0, (GXColor){0x7F, 0x00, 0x00, 0xFF});
            draw = TRUE;
        } else if (entry->flags == (LOAD_ENTRY_UNK_20000000 | LOAD_ENTRY_PERMANENT)) {
            GXSetTevColor(GX_TEVREG0, (GXColor){0x7F, 0x3F, 0x7F, 0xFF});
            draw = TRUE;
        } else if (entry->flags == LOAD_ENTRY_LOADING) {
            GXSetTevColor(GX_TEVREG0, (GXColor){0xFF, 0xFF, 0x00, 0xFF});
            draw = TRUE;
        } else if (entry->flags == LOAD_ENTRY_ARCHIVE) {
            GXSetTevColor(GX_TEVREG0, (GXColor){0x7F, 0x7F, 0x7F, 0xFF});
            draw = TRUE;
        } else if (entry->flags == (LOAD_ENTRY_ARCHIVE | LOAD_ENTRY_PERMANENT)) {
            GXSetTevColor(GX_TEVREG0, (GXColor){0xFF, 0xFF, 0xFF, 0xFF});
            draw = TRUE;
        } else if (entry->flags == (LOAD_ENTRY_FILE | LOAD_ENTRY_IN_ARCHIVE)) {
            GXSetTevColor(GX_TEVREG0, (GXColor){0x4F, 0xFF, 0x4F, 0xFF});
            draw = TRUE;
        } else if (entry->flags == (LOAD_ENTRY_FILE | LOAD_ENTRY_IN_ARCHIVE | LOAD_ENTRY_PERMANENT)) {
            GXSetTevColor(GX_TEVREG0, (GXColor){0xAF, 0xFF, 0x4F, 0xFF});
            draw = TRUE;
        }
        if (draw) {
            GXBegin(GX_QUADS, GX_VTXFMT7, 4);
            GXPosition3f32(pos->x + (f32)entry->aram_addr * width / LOAD_MAP_ARAM_SIZE, pos->y, pos->z - 0.002f);
            GXPosition3f32(pos->x + width * (f32)(entry->aram_addr + entry->length) / LOAD_MAP_ARAM_SIZE, pos->y,
                           pos->z - 0.002f);
            GXPosition3f32(pos->x + width * (f32)(entry->aram_addr + entry->length) / LOAD_MAP_ARAM_SIZE,
                           pos->y + height, pos->z - 0.002f);
            GXPosition3f32(pos->x + (f32)entry->aram_addr * width / LOAD_MAP_ARAM_SIZE, pos->y + height,
                           pos->z - 0.002f);
            GXEnd();
        }
    }
}
