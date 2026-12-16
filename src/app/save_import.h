/* Importing saves of a GameCube or Dolphin: a console .gci file of F-Zero GX (US) -> the port's .gci file
 * (docs/INPUT_AND_SAVES.md "Importing GameCube / Dolphin saves"). Pure functions: bytes in, bytes out; no file
 * access, no game state. The card layer places the result (src/port/card card_internal.h import_file), the walk
 * (save_import_walk.h) asks the player.
 *
 * A console file and the port's file have the same layout (the GCI directory entry, the game's file header, the
 * payload); the console stores every multi-byte value big-endian, the port in the host's byte order (docs/
 * INPUT_AND_SAVES.md "Byte order"). The conversion swaps the multi-byte values of the payload by field tables (game
 * data, garage, ghosts; emblems and replays hold no multi-byte value outside their byte streams), re-encrypts the game
 * progress, writes the destination card's serial number into the game data and recomputes the header's checksum. */
#ifndef FZGX_APP_SAVE_IMPORT_H
#define FZGX_APP_SAVE_IMPORT_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The kinds of file: the game's MEMCARD_FILE_* (main/memcard.h; save_import.c checks these copies against them). */
#define SAVE_IMPORT_KIND_GAME 1   /* "f_zero.dat": the game data (records, unlocks and options) */
#define SAVE_IMPORT_KIND_GHOST 2  /* "fzg<n>.dat": a ghost */
#define SAVE_IMPORT_KIND_GARAGE 3 /* "fzc.dat": the garage (four custom machines) */
#define SAVE_IMPORT_KIND_EMBLEM 4 /* "fze<n>.dat": an emblem */
#define SAVE_IMPORT_KIND_REPLAY 5 /* "fzr<n>.dat": a replay */

/* The largest GCI file (a file of all 2043 blocks of a 128 Mbit card) and the largest whole memory card image
 * (128 Mbit): a reader reads at most SAVE_IMPORT_READ_MAX bytes of a file, so that a card image is still told. */
#define SAVE_IMPORT_GCI_MAX ((size_t)64 + (size_t)2043 * 8192)
#define SAVE_IMPORT_READ_MAX ((size_t)16 * 1024 * 1024 + 64 * 1024)

enum SaveImportVerdict {
    SAVE_IMPORT_OK = 0,         /* a save of the US game made by a GameCube or Dolphin: it can be converted */
    SAVE_IMPORT_NOT_GCI,        /* no GCI file: too short, its size does not match its directory entry, no name */
    SAVE_IMPORT_CONTAINER,      /* a GameShark (.gcs) or MaxDrive (.sav) file, or a whole memory card image */
    SAVE_IMPORT_OTHER_GAME,     /* a file of another game (game code not GFZ?, or maker not 8P) */
    SAVE_IMPORT_OTHER_REGION,   /* a save of the Japanese (GFZJ) or European (GFZP) version */
    SAVE_IMPORT_NOT_A_SAVE,     /* a file of the game that holds no save (f_zero_debug.dat, "*.000", another name,
                                   a header whose type is not its name's) */
    SAVE_IMPORT_DAMAGED,        /* its checksum matches in neither byte order, or its size does not fit its kind */
    SAVE_IMPORT_OTHER_VERSION,  /* its header's version is not the game's for its kind */
    SAVE_IMPORT_ALREADY_NATIVE, /* the checksum matches in the host's byte order: already a file of the port */
    SAVE_IMPORT_UNCLEAR_ORDER   /* the checksum matches in both byte orders (about one file in 256) and its contents
                                   do not tell which one it is */
};

/* What save_import_identify found out about a file (for the player's words). */
typedef struct SaveImportInfo {
    int kind;            /* SAVE_IMPORT_KIND_*, 0 when not known */
    char game[5];        /* its game code ("GFZE"), printable characters only; "" when the file has no entry */
    char maker[3];       /* its maker code ("8P") */
    char name[33];       /* its file name on the card ("f_zero.dat"), printable characters only */
    int container;       /* SAVE_IMPORT_CONTAINER: 1 GameShark (.gcs), 2 MaxDrive (.sav), 3 a memory card image */
    const char* damage;  /* SAVE_IMPORT_DAMAGED: what is wrong ("its checksum does not match", ...) */
} SaveImportInfo;

/* Tells what `file` (`size` bytes, read whole up to SAVE_IMPORT_READ_MAX) is: a SaveImportVerdict. `info` (may be
 * NULL) gets the details. Reads nothing outside file[0 .. size). */
int save_import_identify(const uint8_t* file, size_t size, SaveImportInfo* info);

/* The byte order of a file of the game whose checksum matches in both byte orders (its two checksum bytes are
 * equal, about one file in 256): its contents decide, by the same rule as save_import_identify (the game data's
 * progress decrypted with its key read both ways, a ghost's frame count, the garage's machine flags). `name` = its
 * file name on the card ("f_zero.dat"), `data` = the file after the GCI directory entry (the game's file header and
 * the payload, `size` bytes). For the card layer's check (save_check.c): a save of a GameCube or Dolphin copied
 * straight into a card folder. Reads nothing outside data[0 .. size). */
#define SAVE_IMPORT_ORDER_UNCLEAR (-1) /* both readings look valid, or neither does; also: not a save of the game */
#define SAVE_IMPORT_ORDER_HOST 0       /* the port's byte order */
#define SAVE_IMPORT_ORDER_CONSOLE 1    /* the console's byte order: a save of a GameCube or Dolphin */
#define SAVE_IMPORT_ORDER_SAME 2       /* emblems and replays: the same bytes in both formats */
int save_import_equal_checksum_order(const char* name, const uint8_t* data, size_t size);

/* Converts the console file `file` into the port's file in `out` (`size` bytes, the same size). `card_serial` = the
 * serial number of the memory card it goes to (card.ini; the game data holds it and the game refuses game data of
 * another card). `replaced` = the port's game data file (the whole .gci) that the import replaces on that card, or
 * NULL: its stick calibration and dead zones are kept (a console controller's calibration is not this PC's), else the
 * game's values of a new game data. Returns the verdict of save_import_identify; `out` is written only with
 * SAVE_IMPORT_OK. Deterministic: the same input gives the same bytes. */
int save_import_convert(const uint8_t* file, size_t size, uint64_t card_serial, const uint8_t* replaced,
                        size_t replaced_size, uint8_t* out);

/* The serial number in the game data `file` (a whole .gci of the port's byte order, e.g. a converted one); 0 if it
 * is no game data. */
uint64_t save_import_game_serial(const uint8_t* file, size_t size);

/* Every multi-byte value the conversion swaps, one line each: "<structure> 0x<offset> <size>" (the game data's
 * MemcardSaveData without its progress, GameProgress, one CustomMachine of the garage, MemcardGhostData). For the
 * layout check (tools/test/check_save_import_layout.py). */
void save_import_print_table(FILE* out);

#ifdef __cplusplus
}
#endif

#endif
