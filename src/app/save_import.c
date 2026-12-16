/* Importing saves of a GameCube or Dolphin (save_import.h, docs/INPUT_AND_SAVES.md "Importing GameCube / Dolphin
 * saves").
 *
 * The file: the GCI directory entry (64 bytes, big-endian in both formats, copied as it is), the game's
 * MemcardFileHeader (0x2060 bytes: its checksum in the file's byte order, the rest bytes) and the payload, padded to
 * 8 KB blocks. The checksum is crc16_calc (ranking.c) over the file's data from byte 2 to the end of its last block;
 * the value does not depend on the byte order (it is computed over bytes), only the u16 that stores it does.
 *
 * The payloads (the console's layouts are the port's: the structures are the same size with the same offsets on both
 * machines, checked below and by the layout check tools/test/check_save_import_layout.py):
 * - game data (MemcardSaveData, 0x59E0 bytes): the multi-byte fields of the table below; the game progress at 0x1C0
 *   is encrypted (spline.c progress_encrypt): decrypted with its key, its fields swapped, encrypted again with the
 *   same key, now stored in the host's order; the four parts of the card's serial number are the destination card's
 *   (memcard.c refuses game data of another card); the stick calibration and dead zones stay this PC's (the ones of
 *   the game data it replaces, else the game's values of a new game data).
 * - garage (4 CustomMachine, 0x20700 bytes): the fields replay.c converts for the custom machines of a replay.
 * - ghost (MemcardGhostData, 0x3EA8 bytes): the record and 1000 GhostFrames (ghost.c reads the disc's ghosts so).
 * - emblem, replay: bytes on both machines (GX texels; a bit stream): only the checksum is stored anew. */
#include "save_import.h"

#include <stddef.h>
#include <string.h>

#include "main/_prolog.h"
#include "main/archive.h"
#include "main/ghost.h"
#include "main/memcard.h"
#include "main/ranking.h"
#include "main/spline.h"

_Static_assert(SAVE_IMPORT_KIND_GAME == MEMCARD_FILE_GAME && SAVE_IMPORT_KIND_GHOST == MEMCARD_FILE_GHOST &&
                   SAVE_IMPORT_KIND_GARAGE == MEMCARD_FILE_GARAGE && SAVE_IMPORT_KIND_EMBLEM == MEMCARD_FILE_EMBLEM &&
                   SAVE_IMPORT_KIND_REPLAY == MEMCARD_FILE_REPLAY,
               "the kinds are the game's MEMCARD_FILE_*");

#define GCI_ENTRY 64u
#define BLOCK 8192u
#define HEADER ((size_t)sizeof(MemcardFileHeader))
#define GAME_PAYLOAD 0x59E0u /* MemcardSaveData without msg_shown (not part of the file) */
#define GARAGE_PAYLOAD (4u * (size_t)sizeof(CustomMachine))
#define GHOST_PAYLOAD ((size_t)MEMCARD_GHOST_DATA_SIZE)
#define GHOST_FRAMES 1000u
#define CARD_BLOCKS_MAX 2043u

/* The console's layouts: the same offsets and sizes as the port's structures. */
_Static_assert(sizeof(MemcardFileHeader) == 0x2060, "MemcardFileHeader");
_Static_assert(offsetof(MemcardSaveData, msg_shown) == GAME_PAYLOAD, "MemcardSaveData file part");
_Static_assert(offsetof(MemcardSaveData, serial_48) == 0x0006 && offsetof(MemcardSaveData, pad_gate) == 0x0008 &&
                   offsetof(MemcardSaveData, pad_deadzone) == 0x0048 &&
                   offsetof(MemcardSaveData, pad_config) == 0x0050 && offsetof(MemcardSaveData, serial_0) == 0x01A0 &&
                   offsetof(MemcardSaveData, progress) == 0x01C0 && offsetof(MemcardSaveData, serial_16) == 0x5520 &&
                   offsetof(MemcardSaveData, header) == 0x55C2,
               "MemcardSaveData layout");
_Static_assert(sizeof(PadConfig) == 0x1C && sizeof(PadConfigSet) == 3 * sizeof(PadConfig), "PadConfig");
_Static_assert(offsetof(MemcardSaveHeader, cup) == 0x08 && offsetof(MemcardSaveHeader, players) == 0x0E &&
                   sizeof(RaceSetupPlayer) == 0x20 && offsetof(RaceSetupPlayer, machine) == 0x02,
               "MemcardSaveHeader layout");
_Static_assert(sizeof(GameProgress) == 0x5360 && sizeof(((MemcardSaveData*)0)->progress) == sizeof(GameProgress),
               "GameProgress");
_Static_assert(offsetof(GameProgress, crypt_key) == 0x60 && offsetof(GameProgress, story) == 0x64 &&
                   sizeof(ProgressStory) == 0x30 && offsetof(GameProgress, unk_00F4) == 0xF4 &&
                   offsetof(GameProgress, records) == 0xF8 && sizeof(ProgressRecord) == 0x180 &&
                   sizeof(ProgressRecordEntry) == 0x20 && offsetof(ProgressRecord, max_speed) == 0x160 &&
                   offsetof(GameProgress, tickets) == 0x48F8 && offsetof(GameProgress, bgm_unlocked) == 0x4914 &&
                   offsetof(GameProgress, extra) == 0x4B5C && offsetof(GameProgressExtra, interview_flags) == 0xA,
               "GameProgress layout");
_Static_assert(sizeof(CustomMachine) == 0x81C0 && offsetof(CustomMachine, emblems) == 0x20 &&
                   sizeof(CustomEmblem) == 0x2060 && offsetof(CustomEmblem, rot) == 0x08 &&
                   offsetof(CustomEmblem, eye) == 0x28 && offsetof(CustomEmblem, half_height) == 0x44,
               "CustomMachine layout");
_Static_assert(sizeof(MemcardGhostRecord) == 0x28 && offsetof(MemcardGhostRecord, frame_num) == 0x18 &&
                   offsetof(MemcardGhostRecord, time_msec) == 0x26 && sizeof(GhostFrame) == 0x10 &&
                   GHOST_PAYLOAD == sizeof(MemcardGhostRecord) + GHOST_FRAMES * sizeof(GhostFrame),
               "MemcardGhostData layout");

/* ---- the multi-byte fields ------------------------------------------------------------------------------------------
 * A table entry: `count` values of `size` bytes, `stride` bytes apart, starting at `offset`; the whole row
 * `outer_count` times, `outer_stride` bytes apart (1 / 0: once). */
typedef struct SaveImportField {
    u32 offset;
    u8 size;
    u16 count;
    u16 stride;
    u16 outer_count;
    u32 outer_stride;
} SaveImportField;

#define ONE(off, size) {(off), (size), 1, 0, 1, 0}
#define ROW(off, size, count, stride) {(off), (size), (count), (stride), 1, 0}
#define GRID(off, size, count, stride, outer_count, outer_stride) \
    {(off), (size), (count), (stride), (outer_count), (outer_stride)}

#define SAVE_OFF(field) ((u32)offsetof(MemcardSaveData, field))
#define HEADER_OFF(field) (SAVE_OFF(header) + (u32)offsetof(MemcardSaveHeader, field))
#define PAD_OFF(field) (SAVE_OFF(pad_config) + (u32)offsetof(PadConfig, field))
#define PAD_CONFIGS (PAD_MAX_CONTROLLERS * 3) /* PadConfigSet: three PadConfigs in a row, four sets in a row */

/* MemcardSaveData without its progress (the bytes not listed are u8 / s8 / char: copied). save_time is declared
 * u16[2] but the game reads and writes it as one u32 (memcard_pack_time through g_save_header). */
static const SaveImportField s_save_data_fields[] = {
    ONE(SAVE_OFF(serial_32), 2),
    ONE(SAVE_OFF(serial_48), 2),
    ROW(PAD_OFF(steer), 2, PAD_CONFIGS, sizeof(PadConfig)),
    ROW(PAD_OFF(strafe), 2, PAD_CONFIGS, sizeof(PadConfig)),
    ROW(PAD_OFF(pitch), 2, PAD_CONFIGS, sizeof(PadConfig)),
    ROW(PAD_OFF(dir), 2, PAD_CONFIGS, sizeof(PadConfig)),
    ROW(PAD_OFF(accel), 4, PAD_CONFIGS, sizeof(PadConfig)),
    ROW(PAD_OFF(brake), 4, PAD_CONFIGS, sizeof(PadConfig)),
    ROW(PAD_OFF(action_x), 4, PAD_CONFIGS, sizeof(PadConfig)),
    ROW(PAD_OFF(action_z), 4, PAD_CONFIGS, sizeof(PadConfig)),
    ROW(PAD_OFF(action_y), 4, PAD_CONFIGS, sizeof(PadConfig)),
    ONE(SAVE_OFF(serial_0), 2),
    ONE(SAVE_OFF(serial_16), 2),
    ONE(HEADER_OFF(save_time), 4),
    ONE(HEADER_OFF(cup), 2),
    ONE(HEADER_OFF(cup_course), 2),
    ONE(HEADER_OFF(course), 2),
    ROW(HEADER_OFF(players) + (u32)offsetof(RaceSetupPlayer, machine), 2, PAD_MAX_CONTROLLERS,
        sizeof(RaceSetupPlayer)),
};

#define PROG_OFF(field) ((u32)offsetof(GameProgress, field))
#define STORY_OFF(field) (PROG_OFF(story) + (u32)offsetof(ProgressStory, field))
#define RECORD_OFF(field) (PROG_OFF(records) + (u32)offsetof(ProgressRecordEntry, field))

/* GameProgress (decrypted). ProgressStory's union: its typed member best_times. A ProgressRecord: ranking[10] and
 * lap_record are 11 ProgressRecordEntry in a row. */
static const SaveImportField s_progress_fields[] = {
    ONE(PROG_OFF(pilots_unlocked), 8),
    ROW(PROG_OFF(parts_unlocked), 8, 2, 8),
    ONE(PROG_OFF(pilots_available), 8),
    ROW(PROG_OFF(parts_available), 8, 2, 8),
    ONE(PROG_OFF(pilots_new), 8),
    ROW(PROG_OFF(parts_new), 8, 2, 8),
    ONE(PROG_OFF(crypt_key), 4),
    ROW(STORY_OFF(chapters_unlocked), 2, PROGRESS_STORY_DIFFICULTY_NUM, sizeof(ProgressStory)),
    ROW(STORY_OFF(chapters_cleared), 2, PROGRESS_STORY_DIFFICULTY_NUM, sizeof(ProgressStory)),
    ROW(STORY_OFF(chapters_available), 2, PROGRESS_STORY_DIFFICULTY_NUM, sizeof(ProgressStory)),
    ROW(STORY_OFF(chapters_new), 2, PROGRESS_STORY_DIFFICULTY_NUM, sizeof(ProgressStory)),
    GRID(STORY_OFF(best_times) + (u32)offsetof(ProgressStoryTime, msec), 2, PROGRESS_STORY_CHAPTER_NUM,
         sizeof(ProgressStoryTime), PROGRESS_STORY_DIFFICULTY_NUM, sizeof(ProgressStory)),
    ONE(PROG_OFF(unk_00F4), 4),
    GRID(RECORD_OFF(time), 4, PROGRESS_RECORD_RANK_NUM + 1, sizeof(ProgressRecordEntry), PROGRESS_RECORD_NUM,
         sizeof(ProgressRecord)),
    GRID(RECORD_OFF(best_lap), 4, PROGRESS_RECORD_RANK_NUM + 1, sizeof(ProgressRecordEntry), PROGRESS_RECORD_NUM,
         sizeof(ProgressRecord)),
    GRID(RECORD_OFF(max_speed), 2, PROGRESS_RECORD_RANK_NUM + 1, sizeof(ProgressRecordEntry), PROGRESS_RECORD_NUM,
         sizeof(ProgressRecord)),
    ROW(PROG_OFF(records) + (u32)offsetof(ProgressRecord, max_speed), 2, PROGRESS_RECORD_NUM, sizeof(ProgressRecord)),
    ONE(PROG_OFF(tickets), 4),
    ONE(PROG_OFF(ax_courses), 4),
    ONE(PROG_OFF(ax_courses_available), 4),
    ONE(PROG_OFF(reward_flags), 4),
    ONE(PROG_OFF(bgm_unlocked), 4),
    ROW(PROG_OFF(extra) + (u32)offsetof(GameProgressExtra, interview_flags), 2, MAIN_PILOT_NUM, 2),
};

#define EMBLEM_OFF(field) ((u32)offsetof(CustomMachine, emblems) + (u32)offsetof(CustomEmblem, field))
#define EMBLEM_ROW(off, size) GRID((off), (size), 1, 0, CUSTOM_EMBLEM_NUM, sizeof(CustomEmblem))

/* One CustomMachine: the fields of replay.c replay_custom_emblem_from_stream. The union at 0x4 (GameRacerMachine
 * or its bytes), the parts and colours, the emblem images (big-endian GX texels on both machines) are bytes. */
static const SaveImportField s_machine_fields[] = {
    ONE((u32)offsetof(CustomMachine, flags), 4),
    EMBLEM_ROW(EMBLEM_OFF(part), 2),
    EMBLEM_ROW(EMBLEM_OFF(flags), 4),
    EMBLEM_ROW(EMBLEM_OFF(rot) + 0, 2), /* S16Vec rot (the typed member): x, y, z */
    EMBLEM_ROW(EMBLEM_OFF(rot) + 2, 2),
    EMBLEM_ROW(EMBLEM_OFF(rot) + 4, 2),
    EMBLEM_ROW(EMBLEM_OFF(fade_scale), 4),
    EMBLEM_ROW(EMBLEM_OFF(fade_offset), 4),
    EMBLEM_ROW(EMBLEM_OFF(eye) + 0, 4),
    EMBLEM_ROW(EMBLEM_OFF(eye) + 4, 4),
    EMBLEM_ROW(EMBLEM_OFF(eye) + 8, 4),
    EMBLEM_ROW(EMBLEM_OFF(at) + 0, 4),
    EMBLEM_ROW(EMBLEM_OFF(at) + 4, 4),
    EMBLEM_ROW(EMBLEM_OFF(at) + 8, 4),
    EMBLEM_ROW(EMBLEM_OFF(half_width), 4),
    EMBLEM_ROW(EMBLEM_OFF(half_height), 4),
};

#define GHOST_REC_OFF(field) ((u32)offsetof(MemcardGhostData, record) + (u32)offsetof(MemcardGhostRecord, field))
#define GHOST_FRAME_OFF(field) ((u32)offsetof(MemcardGhostData, stream) + (u32)offsetof(GhostFrame, field))

/* MemcardGhostData: the record, then the stream of GhostFrames (ghost.c ghost_record_from_file, ghost_frame_from_file:
 * the game's own reading of the disc's big-endian ghosts). */
static const SaveImportField s_ghost_fields[] = {
    ONE(GHOST_REC_OFF(frame_num), 2),
    ONE(GHOST_REC_OFF(time_frames), 4),
    ONE(GHOST_REC_OFF(time_frac), 4),
    ONE(GHOST_REC_OFF(time_msec), 2),
    ROW(GHOST_FRAME_OFF(rot_y), 2, GHOST_FRAMES, sizeof(GhostFrame)),
    ROW(GHOST_FRAME_OFF(lap_pos), 2, GHOST_FRAMES, sizeof(GhostFrame)),
    ROW(GHOST_FRAME_OFF(pos) + 0, 4, GHOST_FRAMES, sizeof(GhostFrame)),
    ROW(GHOST_FRAME_OFF(pos) + 4, 4, GHOST_FRAMES, sizeof(GhostFrame)),
};

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* ---- byte orders ------------------------------------------------------------------------------------------------ */

static u64 get_be(const u8* p, u32 size) {
    u64 v = 0;
    u32 i;
    for (i = 0; i < size; i++) {
        v = (v << 8) | p[i];
    }
    return v;
}

static u64 get_le(const u8* p, u32 size) {
    u64 v = 0;
    u32 i;
    for (i = size; i-- > 0;) {
        v = (v << 8) | p[i];
    }
    return v;
}

static u64 get_order(const u8* p, u32 size, int big_endian) { return big_endian ? get_be(p, size) : get_le(p, size); }

/* Stores `v` in the host's byte order (as the port's structures hold it). */
static void put_host(u8* p, u64 v, u32 size) {
    if (size == 2) {
        u16 x = (u16)v;
        memcpy(p, &x, 2);
    } else if (size == 4) {
        u32 x = (u32)v;
        memcpy(p, &x, 4);
    } else {
        memcpy(p, &v, 8);
    }
}

/* The big-endian values of `fields` in `base` (`room` bytes) into the host's byte order. */
static void swap_fields(u8* base, size_t room, const SaveImportField* fields, size_t n) {
    size_t f;
    for (f = 0; f < n; f++) {
        const SaveImportField* d = &fields[f];
        u32 o, i;
        for (o = 0; o < d->outer_count; o++) {
            for (i = 0; i < d->count; i++) {
                const size_t at = (size_t)d->offset + (size_t)o * d->outer_stride + (size_t)i * d->stride;
                if (at + d->size <= room) {
                    put_host(base + at, get_be(base + at, d->size), d->size);
                }
            }
        }
    }
}

static void print_fields(FILE* out, const char* name, const SaveImportField* fields, size_t n) {
    size_t f;
    for (f = 0; f < n; f++) {
        const SaveImportField* d = &fields[f];
        u32 o, i;
        for (o = 0; o < d->outer_count; o++) {
            for (i = 0; i < d->count; i++) {
                fprintf(out, "%s 0x%04X %u\n", name, (unsigned)(d->offset + o * d->outer_stride + i * d->stride),
                        (unsigned)d->size);
            }
        }
    }
}

void save_import_print_table(FILE* out) {
    print_fields(out, "MemcardSaveData", s_save_data_fields, COUNT(s_save_data_fields));
    print_fields(out, "GameProgress", s_progress_fields, COUNT(s_progress_fields));
    print_fields(out, "CustomMachine", s_machine_fields, COUNT(s_machine_fields));
    print_fields(out, "MemcardGhostData", s_ghost_fields, COUNT(s_ghost_fields));
}

/* ---- the progress' encryption (spline.c progress_encrypt / progress_decrypt with their own random numbers: the
 * game's g_rand_seed is not touched). Every byte except the key's four is XOR-ed with (random % 255) + 1, the random
 * numbers seeded with key ^ 0xCAE87FB5; the key's bytes take none. The same loop encrypts and decrypts. */
static void progress_crypt(u8* progress, u32 key) {
    u32 seed = key ^ 0xCAE87FB5u;
    u32 i;
    for (i = 0; i < sizeof(GameProgress); i++) {
        if (i >= PROG_OFF(crypt_key) && i < PROG_OFF(crypt_key) + 4) {
            continue;
        }
        seed = seed * 0x676A4B6Bu + 0x33CBu;
        progress[i] ^= (u8)(((seed >> 16) & 0x7FFF) % 255 + 1);
    }
}

/* ---- identify ------------------------------------------------------------------------------------------------- */

/* The digits of the sizes in file names: the game reads only '0'-'9' and upper-case 'A'-'F' (memcard.c
 * memcard_hex_digit); the files it writes have no other. */
static int is_hex(u8 c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'); }

static u32 hex_value(const u8* p, u32 n) {
    u32 v = 0;
    u32 i;
    for (i = 0; i < n; i++) {
        const u8 c = p[i];
        v = (v << 4) | (u32)(c <= '9' ? c - '0' : c - 'A' + 10);
    }
    return v;
}

static void printable(char* out, const u8* in, size_t n) {
    size_t i;
    for (i = 0; i < n && in[i] != 0; i++) {
        out[i] = (in[i] >= 0x20 && in[i] < 0x7F) ? (char)in[i] : '?';
    }
    out[i] = '\0';
}

/* The 16-bit checksum of the memory card's system blocks (header, directory, block table): the sum of the big-endian
 * words and the sum of their complements, 0xFFFF counted as 0. */
static int card_block_checksum_ok(const u8* p, size_t n, const u8* stored) {
    u32 a = 0, b = 0;
    size_t i;
    for (i = 0; i + 1 < n; i += 2) {
        const u32 w = (u32)get_be(p + i, 2);
        a = (a + w) & 0xFFFF;
        b = (b + (~w & 0xFFFF)) & 0xFFFF;
    }
    if (a == 0xFFFF) a = 0;
    if (b == 0xFFFF) b = 0;
    return a == get_be(stored, 2) && b == get_be(stored + 2, 2);
}

/* A raw memory card image (Dolphin's MemoryCardA.USA.raw, a .raw / .gcp dump): 4..128 Mbit, and an intact copy of
 * its directory (blocks 1 and 2) and of its block table (blocks 3 and 4). */
static int is_card_image(const u8* file, size_t size) {
    size_t mbit;
    int dir_ok, bat_ok;
    for (mbit = 4; mbit <= 128 && mbit * 128 * 1024 != size; mbit *= 2) {
    }
    if (mbit > 128) {
        return 0;
    }
    dir_ok = card_block_checksum_ok(file + 1 * BLOCK, 0x1FFC, file + 1 * BLOCK + 0x1FFC) ||
             card_block_checksum_ok(file + 2 * BLOCK, 0x1FFC, file + 2 * BLOCK + 0x1FFC);
    bat_ok = card_block_checksum_ok(file + 3 * BLOCK + 4, BLOCK - 4, file + 3 * BLOCK) ||
             card_block_checksum_ok(file + 4 * BLOCK + 4, BLOCK - 4, file + 4 * BLOCK);
    return dir_ok && bat_ok;
}

/* The kind of a file by its name on the card (memcard.c: "<desc name><suffix>.dat"); 0: not a save. */
static int kind_of_name(const char* name) {
    const size_t len = strlen(name);
    if (len < 4 || strcmp(name + len - 4, ".dat") != 0) {
        return 0; /* "<name>.000": an interrupted save of the game; another name */
    }
    if (strcmp(name, "f_zero.dat") == 0) return SAVE_IMPORT_KIND_GAME;
    if (strcmp(name, "fzc.dat") == 0) return SAVE_IMPORT_KIND_GARAGE;
    if (len > 7 && strncmp(name, "fzg", 3) == 0) return SAVE_IMPORT_KIND_GHOST;
    if (len > 7 && strncmp(name, "fze", 3) == 0) return SAVE_IMPORT_KIND_EMBLEM;
    if (len > 7 && strncmp(name, "fzr", 3) == 0) return SAVE_IMPORT_KIND_REPLAY;
    return 0; /* "f_zero_debug.dat" (the debug word) and other names */
}

/* The header version of each kind (memcard.c s_memcard_file_descs). */
static u8 kind_version(int kind) {
    switch (kind) {
    case SAVE_IMPORT_KIND_GAME: return 0x0B;
    case SAVE_IMPORT_KIND_REPLAY: return 0x04;
    default: return 0x01;
    }
}

static size_t blocks_for(size_t payload) { return (HEADER + payload + BLOCK - 1) / BLOCK; }

/* Whether the payload of the file's kind fits its blocks (the game reads that many bytes after the header): the game
 * data, garage and ghosts have their own size and number of blocks; an emblem and a replay carry their size in their
 * name ("fze" + 5 hex digits, "fzr" + 8; memcard.c memcard_list_add_load), at most what their blocks hold.
 * 1 fits, 0 does not fit (damaged), -1 the name holds no size (no file of the game's). */
static int size_fits(int kind, const char* name, size_t blocks) {
    switch (kind) {
    case SAVE_IMPORT_KIND_GAME: return blocks == blocks_for(GAME_PAYLOAD);
    case SAVE_IMPORT_KIND_GARAGE: return blocks == blocks_for(GARAGE_PAYLOAD);
    case SAVE_IMPORT_KIND_GHOST: return blocks == blocks_for(GHOST_PAYLOAD);
    case SAVE_IMPORT_KIND_EMBLEM:
    case SAVE_IMPORT_KIND_REPLAY: {
        const u32 digits = kind == SAVE_IMPORT_KIND_EMBLEM ? 5 : 8;
        const size_t room = blocks * BLOCK > HEADER ? blocks * BLOCK - HEADER : 0;
        u32 i, size;
        if (strlen(name) < 3 + digits + 4) {
            return -1;
        }
        for (i = 0; i < digits; i++) {
            if (!is_hex((u8)name[3 + i])) {
                return -1;
            }
        }
        size = hex_value((const u8*)name + 3, digits);
        return size > 0 && (size_t)size <= room;
    }
    default: return 0;
    }
}

/* Bytes at..at+n-1 of the encrypted progress `stored` decrypted with `key` into `out` (progress_crypt's stream). */
static void progress_peek(const u8* stored, u32 key, u32 at, u32 n, u8* out) {
    u32 seed = key ^ 0xCAE87FB5u;
    u32 i;
    for (i = 0; i < at + n; i++) {
        u8 x = 0;
        if (i < PROG_OFF(crypt_key) || i >= PROG_OFF(crypt_key) + 4) {
            seed = seed * 0x676A4B6Bu + 0x33CBu;
            x = (u8)(((seed >> 16) & 0x7FFF) % 255 + 1);
        }
        if (i >= at) {
            out[i - at] = stored[i] ^ x;
        }
    }
}

/* Whether the encrypted progress `stored`, its key and values read in one byte order, looks like a game's: no pilot
 * beyond the 41, no story bit below chapter 9's (0x8000 >> 9), at most PROGRESS_TICKETS_MAX tickets. */
static int progress_plausible(const u8* stored, int big_endian) {
    u8 head[PROG_OFF(story) + PROGRESS_STORY_DIFFICULTY_NUM * sizeof(ProgressStory)];
    u8 tickets[4];
    const u32 key = (u32)get_order(stored + PROG_OFF(crypt_key), 4, big_endian);
    u32 d;
    progress_peek(stored, key, 0, sizeof(head), head);
    progress_peek(stored, key, PROG_OFF(tickets), sizeof(tickets), tickets);
    if (get_order(head + PROG_OFF(pilots_unlocked), 8, big_endian) >> MAIN_PILOT_NUM) {
        return 0;
    }
    for (d = 0; d < PROGRESS_STORY_DIFFICULTY_NUM; d++) {
        const u8* s = head + PROG_OFF(story) + d * sizeof(ProgressStory);
        if ((get_order(s + offsetof(ProgressStory, chapters_unlocked), 2, big_endian) & 0x3F) != 0 ||
            (get_order(s + offsetof(ProgressStory, chapters_cleared), 2, big_endian) & 0x3F) != 0) {
            return 0;
        }
    }
    return get_order(tickets, 4, big_endian) <= PROGRESS_TICKETS_MAX;
}

/* A file whose checksum matches in both byte orders (its two checksum bytes are equal, about one file in 256): which
 * one it is, by its contents. 1 console, 0 the port's, -1 cannot tell. Emblems and replays are the same bytes in both
 * formats (converting them only stores the checksum anew). */
static int palindrome_is_console(int kind, const u8* payload) {
    switch (kind) {
    case SAVE_IMPORT_KIND_EMBLEM:
    case SAVE_IMPORT_KIND_REPLAY: return 1;
    case SAVE_IMPORT_KIND_GAME: {
        const u8* stored = payload + SAVE_OFF(progress);
        const int be_ok = progress_plausible(stored, 1);
        const int le_ok = progress_plausible(stored, 0);
        return be_ok == le_ok ? -1 : be_ok;
    }
    case SAVE_IMPORT_KIND_GHOST: {
        const int be_ok = get_be(payload + GHOST_REC_OFF(frame_num), 2) <= GHOST_FRAMES;
        const int le_ok = get_le(payload + GHOST_REC_OFF(frame_num), 2) <= GHOST_FRAMES;
        return be_ok == le_ok ? -1 : be_ok;
    }
    case SAVE_IMPORT_KIND_GARAGE: {
        /* CustomMachine.flags: only CUSTOM_MACHINE_FLAG_VALID and 0x40000000 are used */
        int be_ok = 1, le_ok = 1;
        u32 m;
        for (m = 0; m < 4; m++) {
            const u8* f = payload + m * sizeof(CustomMachine) + offsetof(CustomMachine, flags);
            be_ok = be_ok && (get_be(f, 4) & 0x3FFFFFFFu) == 0;
            le_ok = le_ok && (get_le(f, 4) & 0x3FFFFFFFu) == 0;
        }
        return be_ok == le_ok ? -1 : be_ok;
    }
    default: return -1;
    }
}

int save_import_equal_checksum_order(const char* name, const uint8_t* data, size_t size) {
    char local[CARD_FILENAME_MAX + 1];
    size_t len = 0, payload;
    int kind;
    if (name == NULL || data == NULL) {
        return SAVE_IMPORT_ORDER_UNCLEAR;
    }
    while (len < CARD_FILENAME_MAX && name[len] != '\0') {
        local[len] = name[len];
        len++;
    }
    local[len] = '\0';
    kind = kind_of_name(local);
    switch (kind) {
    case SAVE_IMPORT_KIND_EMBLEM:
    case SAVE_IMPORT_KIND_REPLAY: return SAVE_IMPORT_ORDER_SAME;
    case SAVE_IMPORT_KIND_GAME: payload = GAME_PAYLOAD; break;
    case SAVE_IMPORT_KIND_GHOST: payload = GHOST_PAYLOAD; break;
    case SAVE_IMPORT_KIND_GARAGE: payload = GARAGE_PAYLOAD; break;
    default: return SAVE_IMPORT_ORDER_UNCLEAR;
    }
    if (size < HEADER + payload || data[offsetof(MemcardFileHeader, type)] != kind) {
        return SAVE_IMPORT_ORDER_UNCLEAR;
    }
    switch (palindrome_is_console(kind, data + HEADER)) {
    case 1: return SAVE_IMPORT_ORDER_CONSOLE;
    case 0: return SAVE_IMPORT_ORDER_HOST;
    default: return SAVE_IMPORT_ORDER_UNCLEAR;
    }
}

int save_import_identify(const uint8_t* file, size_t size, SaveImportInfo* info) {
    SaveImportInfo local;
    size_t blocks, data_size;
    const u8* data;
    u16 crc, stored_be, stored_le;
    int kind, fits;

    if (info == NULL) {
        info = &local;
    }
    memset(info, 0, sizeof(*info));
    if (file == NULL) {
        return SAVE_IMPORT_NOT_GCI;
    }
    /* containers: by their magic, a card image by its size and system blocks (before anything about a GCI) */
    if (size >= 6 && memcmp(file, "GCSAVE", 6) == 0) {
        info->container = 1;
        return SAVE_IMPORT_CONTAINER;
    }
    if (size >= 12 && memcmp(file, "DATELGC_SAVE", 12) == 0) {
        info->container = 2;
        return SAVE_IMPORT_CONTAINER;
    }
    if (size >= 5 * BLOCK && is_card_image(file, size)) {
        info->container = 3;
        return SAVE_IMPORT_CONTAINER;
    }
    /* a GCI file: the entry (big-endian), length blocks of data */
    if (size < GCI_ENTRY + BLOCK) {
        return SAVE_IMPORT_NOT_GCI;
    }
    printable(info->game, file, 4);
    printable(info->maker, file + 4, 2);
    printable(info->name, file + 8, CARD_FILENAME_MAX);
    blocks = (size_t)get_be(file + 0x38, 2);
    if (blocks == 0 || blocks > CARD_BLOCKS_MAX || size != GCI_ENTRY + blocks * BLOCK || file[0] == 0xFF ||
        file[8] == 0 || file[8] == 0xFF) {
        return SAVE_IMPORT_NOT_GCI;
    }
    if (memcmp(file + 4, "8P", 2) != 0 || memcmp(file, "GFZ", 3) != 0) {
        return SAVE_IMPORT_OTHER_GAME;
    }
    if (file[3] == 'J' || file[3] == 'P') {
        return SAVE_IMPORT_OTHER_REGION;
    }
    if (file[3] != 'E') {
        return SAVE_IMPORT_OTHER_GAME;
    }
    kind = kind_of_name(info->name);
    /* a name with characters printable() replaced is no name of the game's */
    if (kind == 0 || strncmp(info->name, (const char*)file + 8, strlen(info->name)) != 0) {
        return SAVE_IMPORT_NOT_A_SAVE;
    }
    info->kind = kind;
    fits = size_fits(kind, info->name, blocks);
    if (fits < 0) {
        return SAVE_IMPORT_NOT_A_SAVE;
    }
    if (fits == 0) {
        info->damage = "its size does not fit what it holds";
        return SAVE_IMPORT_DAMAGED;
    }
    data = file + GCI_ENTRY;
    data_size = blocks * BLOCK;
    crc = crc16_calc(data + 2, (s32)(data_size - 2));
    stored_be = (u16)get_be(data, 2);
    stored_le = (u16)get_le(data, 2);
    if (crc != stored_be && crc != stored_le) {
        info->damage = "its checksum does not match";
        return SAVE_IMPORT_DAMAGED;
    }
    if (data[offsetof(MemcardFileHeader, type)] != kind) {
        return SAVE_IMPORT_NOT_A_SAVE;
    }
    if (crc != stored_be) {
        return SAVE_IMPORT_ALREADY_NATIVE;
    }
    if (crc == stored_le) {
        const int console = palindrome_is_console(kind, data + HEADER);
        if (console < 0) {
            return SAVE_IMPORT_UNCLEAR_ORDER;
        }
        if (!console) {
            return SAVE_IMPORT_ALREADY_NATIVE;
        }
    }
    if (data[offsetof(MemcardFileHeader, version)] != kind_version(kind)) {
        return SAVE_IMPORT_OTHER_VERSION;
    }
    return SAVE_IMPORT_OK;
}

/* ---- convert -------------------------------------------------------------------------------------------------- */

/* The stick calibration and dead zones of a new game data (_prolog.c g_pad_gate / g_pad_deadzone: an octagon of
 * radius 75, dead zone 8). */
static const s8 s_pad_gate_new[PAD_GATE_POINTS][2] = {{75, 0},  {53, 53},   {0, 75},  {-53, 53},
                                                      {-75, 0}, {-53, -53}, {0, -75}, {53, -53}};
#define PAD_DEADZONE_NEW 8

/* The port's game data file `replaced` if it is an intact one (its payload), else NULL. */
static const u8* native_game_payload(const u8* replaced, size_t size) {
    const size_t blocks = blocks_for(GAME_PAYLOAD);
    const u8* data;
    u16 stored;
    if (replaced == NULL || size != GCI_ENTRY + blocks * BLOCK || get_be(replaced + 0x38, 2) != blocks) {
        return NULL;
    }
    data = replaced + GCI_ENTRY;
    memcpy(&stored, data, 2);
    if (stored != crc16_calc(data + 2, (s32)(blocks * BLOCK - 2)) ||
        data[offsetof(MemcardFileHeader, type)] != SAVE_IMPORT_KIND_GAME) {
        return NULL;
    }
    return data + HEADER;
}

static void convert_game(u8* payload, uint64_t card_serial, const u8* replaced, size_t replaced_size) {
    u8* progress = payload + SAVE_OFF(progress);
    const u8* keep = native_game_payload(replaced, replaced_size);
    u32 key, p;

    /* the progress: decrypt with the key as the console stored it, swap, encrypt with the same key value */
    key = (u32)get_be(progress + PROG_OFF(crypt_key), 4);
    progress_crypt(progress, key);
    swap_fields(progress, sizeof(GameProgress), s_progress_fields, COUNT(s_progress_fields));
    progress_crypt(progress, key);
    swap_fields(payload, GAME_PAYLOAD, s_save_data_fields, COUNT(s_save_data_fields));
    /* the destination card's serial number (memcard.c: serial_0 + serial_16 << 16 + serial_32 << 32 + serial_48 << 48) */
    put_host(payload + SAVE_OFF(serial_0), (u16)card_serial, 2);
    put_host(payload + SAVE_OFF(serial_16), (u16)(card_serial >> 16), 2);
    put_host(payload + SAVE_OFF(serial_32), (u16)(card_serial >> 32), 2);
    put_host(payload + SAVE_OFF(serial_48), (u16)(card_serial >> 48), 2);
    /* this PC's stick calibration and dead zones */
    if (keep != NULL) {
        memcpy(payload + SAVE_OFF(pad_gate), keep + SAVE_OFF(pad_gate), sizeof(((MemcardSaveData*)0)->pad_gate));
        memcpy(payload + SAVE_OFF(pad_deadzone), keep + SAVE_OFF(pad_deadzone),
               sizeof(((MemcardSaveData*)0)->pad_deadzone));
    } else {
        for (p = 0; p < PAD_MAX_CONTROLLERS; p++) {
            memcpy(payload + SAVE_OFF(pad_gate) + p * sizeof(s_pad_gate_new), s_pad_gate_new, sizeof(s_pad_gate_new));
            payload[SAVE_OFF(pad_deadzone) + p * 2] = PAD_DEADZONE_NEW;
            payload[SAVE_OFF(pad_deadzone) + p * 2 + 1] = PAD_DEADZONE_NEW;
        }
    }
}

int save_import_convert(const uint8_t* file, size_t size, uint64_t card_serial, const uint8_t* replaced,
                        size_t replaced_size, uint8_t* out) {
    SaveImportInfo info;
    const int verdict = save_import_identify(file, size, &info);
    u8* data;
    u8* payload;
    size_t m, data_size;
    u16 crc;

    if (verdict != SAVE_IMPORT_OK || out == NULL) {
        return verdict;
    }
    memcpy(out, file, size);
    data = out + GCI_ENTRY;
    data_size = size - GCI_ENTRY;
    payload = data + HEADER;
    switch (info.kind) {
    case SAVE_IMPORT_KIND_GAME: convert_game(payload, card_serial, replaced, replaced_size); break;
    case SAVE_IMPORT_KIND_GARAGE:
        for (m = 0; m < 4; m++) {
            swap_fields(payload + m * sizeof(CustomMachine), sizeof(CustomMachine), s_machine_fields,
                        COUNT(s_machine_fields));
        }
        break;
    case SAVE_IMPORT_KIND_GHOST: swap_fields(payload, GHOST_PAYLOAD, s_ghost_fields, COUNT(s_ghost_fields)); break;
    default: break; /* emblem, replay: bytes */
    }
    crc = crc16_calc(data + 2, (s32)(data_size - 2));
    memcpy(data, &crc, 2); /* the host's byte order, as the game writes it natively */
    return SAVE_IMPORT_OK;
}

uint64_t save_import_game_serial(const uint8_t* file, size_t size) {
    const size_t payload = GCI_ENTRY + HEADER;
    u16 part[4];
    if (file == NULL || size < payload + GAME_PAYLOAD || file[GCI_ENTRY + offsetof(MemcardFileHeader, type)] !=
                                                             SAVE_IMPORT_KIND_GAME) {
        return 0;
    }
    memcpy(&part[0], file + payload + SAVE_OFF(serial_0), 2);
    memcpy(&part[1], file + payload + SAVE_OFF(serial_16), 2);
    memcpy(&part[2], file + payload + SAVE_OFF(serial_32), 2);
    memcpy(&part[3], file + payload + SAVE_OFF(serial_48), 2);
    return (u64)part[0] | ((u64)part[1] << 16) | ((u64)part[2] << 32) | ((u64)part[3] << 48);
}
