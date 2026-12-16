/* avfile.c - the AV engine's file layer (main.dol): open/close/read of disc files by name or entry
 * number, the replaceable synchronous read, and the current directory. */
/* Subsystem document: docs/game/files.md */
/* clang-format off */
#include "game.h"
#include "dol/avfile.h"
/* clang-format on */

/* Entry numbers with any of these bits set refer to the entry table of avfile_convert_path_to_entrynum
 * (index | AVFILE_ENTRY_TABLE_BITS), not to the disc. */
#define AVFILE_ENTRY_TABLE_BITS 0x7FFF0000

/* s_avfile_dir: the current directory, an absolute path without a trailing '/' (except "/"). */
static char s_avfile_dir[0x100];
/* s_avfile_read_func: the read function of avfile_read (avfile_dvd_read unless replaced). */
static AvFileReadFunc s_avfile_read_func;
/* s_avfile_use_entry_table: non-zero: file names are looked up in s_avfile_entry_names instead of the disc.
 * Nothing in the program sets it (nor the three below), so the table is never used. */
static u32 s_avfile_use_entry_table;
/* s_avfile_entry_count: number of names in s_avfile_entry_names. */
static s32 s_avfile_entry_count;
/* s_avfile_entry_names: full paths of the entries of the table. */
static char** s_avfile_entry_names;
/* s_avfile_entrynum_buffer: the entry table's buffer (only tested for NULL). */
static void* s_avfile_entrynum_buffer;

/* Forward declarations of the file's own functions. */
static s32 avfile_dvd_read(DVDFileInfo* file_info, void* addr, s32 length, s32 offset);
static void avfile_printf(const char* fmt, ...);
static BOOL avfile_fast_open_dvd(s32 entrynum, AvFile* file);

/* The current directory becomes "/" and reads go to the disc. */
/* @orig main 0x80006AFC */
void avfile_init(void) {
    strcpy(s_avfile_dir, "/");
    avfile_set_read_func(NULL);
}

/* Installs the synchronous read function (NULL: plain DVD reads). */
/* @orig main 0x80006B30 */
void avfile_set_read_func(AvFileReadFunc func) {
    if (func == NULL) {
        func = avfile_dvd_read;
    }
    s_avfile_read_func = func;
}

/* The default synchronous read of avfile_read (avfile_set_read_func(NULL)): DVDReadPrio at priority 2;
 * returns its result. */
/* @orig main 0x80006B4C */
static s32 avfile_dvd_read(DVDFileInfo* file_info, void* addr, s32 length, s32 offset) {
    return DVDReadPrio(file_info, addr, length, offset, 2);
}

/* Opens the disc file `path`. */
/* @orig main 0x80006B70 */
BOOL avfile_open(const char* path, AvFile* file) {
    avfile_printf("file:%s\n", path);
    avfile_printf("open from DVD...");
    file->type = AVFILE_TYPE_DVD;
    return DVDOpen(path, &file->dvd);
}

/* The debug output of this file, compiled out (the function only takes its arguments). */
/* @orig main 0x80006BDC */
static void avfile_printf(const char* fmt, ...) { (void)fmt; }

/* Opens the file with the disc entry number `entrynum`. */
/* @orig main 0x80006C2C */
BOOL avfile_fast_open(s32 entrynum, AvFile* file) { return avfile_fast_open_dvd(entrynum, file); }

/* Opens the disc file `entrynum`; FALSE for negative numbers and for numbers of the entry table. */
/* @orig main 0x80006C4C */
static BOOL avfile_fast_open_dvd(s32 entrynum, AvFile* file) {
    BOOL result = FALSE;

    if (entrynum < 0) {
        return FALSE;
    }
    avfile_printf("entry num:%08x\n", entrynum);
    if ((entrynum & AVFILE_ENTRY_TABLE_BITS) == 0) {
        avfile_printf("open from DVD...");
        result = DVDFastOpen(entrynum, &file->dvd);
        if (result) {
            file->type = AVFILE_TYPE_DVD;
        }
    }
    return result;
}

/* Closes the disc file of `file`; returns DVDClose's result (FALSE for an AVFILE_TYPE_OTHER file). Called by
 * load_close and load_update. */
/* @orig main 0x80006CE4 */
BOOL avfile_close(AvFile* file) {
    /* port: for AVFILE_TYPE_OTHER the console returns an uninitialised value */
    BOOL result = FALSE;

    if (file->type != AVFILE_TYPE_OTHER) {
        result = DVDClose(&file->dvd);
    }
    return result;
}

/* Reads `length` bytes at `offset` of the file through the installed read function. */
/* @orig main 0x80006D1C */
s32 avfile_read(AvFile* file, void* addr, s32 length, s32 offset) {
    /* port: for AVFILE_TYPE_OTHER the console returns an uninitialised value */
    s32 result = 0;

    if (file->type != AVFILE_TYPE_OTHER) {
        avfile_printf("reading from DVD...");
        result = s_avfile_read_func(&file->dvd, addr, length, offset);
    }
    avfile_printf("done(%x bytes).\n", result);
    return result;
}

/* Starts an asynchronous read; `callback` is called when it is done. */
/* @orig main 0x80006DAC */
BOOL avfile_read_async(AvFile* file, void* addr, s32 length, s32 offset, DVDCallback callback) {
    /* port: for AVFILE_TYPE_OTHER the console returns an uninitialised value */
    BOOL result = FALSE;

    if (file->type != AVFILE_TYPE_OTHER) {
        result = DVDReadAsyncPrio(&file->dvd, addr, length, offset, callback, 2);
    }
    return result;
}

/* The length in bytes of the disc file of `file` (0 for an AVFILE_TYPE_OTHER file). Called by font_aram_init,
 * load_update and load_get_length. */
/* @orig main 0x80006DE8 */
u32 avfile_get_length(AvFile* file) {
    if (file->type == AVFILE_TYPE_OTHER) {
        /* port: the console returns the file pointer itself here */
        return 0;
    }
    return file->dvd.length;
}

/* Offset of the file on the disc. */
/* @orig main 0x80006DFC */
u32 avfile_get_disc_offset(AvFile* file) {
    if (file->type == AVFILE_TYPE_OTHER) {
        /* port: the console returns the file pointer itself here */
        return 0;
    }
    return file->dvd.startAddr;
}

/* Changes the current directory of the disc and of this file layer: `path` may be absolute or
 * relative and may contain "..". */
/* @orig main 0x80006E10 */
void avfile_change_dir(const char* path) {
    DVDChangeDir(path);
    while (*path != '\0') {
        if (*path == '/') {
            /* absolute path: skip repeated '/', the rest replaces the directory */
            const char* p = path + 1;
            u32 skip = 1;

            while (skip < strlen(path) + 1) {
                if (*p != '/') {
                    strcpy(s_avfile_dir, path + skip - 1);
                    path += skip;
                    break;
                }
                skip++;
                p++;
            }
        } else if (strncmp(path, "..", 2) == 0) {
            /* parent directory: cut at the last '/' */
            s32 i = (s32)strlen(s_avfile_dir) - 1;
            char* c = &s_avfile_dir[i];

            for (; i >= 0; i--, c--) {
                if (*c == '/') {
                    s_avfile_dir[i] = '\0';
                    path += 2;
                    break;
                }
            }
            if (s_avfile_dir[0] == '\0') {
                strcpy(s_avfile_dir, "/");
            }
        } else {
            /* relative name: append it */
            if (!(s_avfile_dir[0] == '/' && s_avfile_dir[1] == '\0')) {
                strcat(s_avfile_dir, "/");
            }
            strcat(s_avfile_dir, path);
            path += strlen(path);
        }
        /* no trailing '/' except for the root */
        if (!(s_avfile_dir[0] == '/' && s_avfile_dir[1] == '\0')) {
            size_t last = strlen(s_avfile_dir) - 1;

            if (s_avfile_dir[last] == '/') {
                s_avfile_dir[last] = '\0';
            }
        }
    }
}

/* Copies the current directory into `dst` (strncpy). */
/* @orig main 0x80006FE0 */
void avfile_get_dir(char* dst, size_t size) { strncpy(dst, s_avfile_dir, size); }

/* The entry number of the file `path` (relative to the current directory): the disc's
 * (DVDConvertPathToEntrynum), or, with the entry table enabled, index | AVFILE_ENTRY_TABLE_BITS or -1. */
/* @orig main 0x8000700C */
s32 avfile_convert_path_to_entrynum(const char* path) {
    char full_name[0x80];
    s32 result;
    s32 i;

    if (s_avfile_use_entry_table == 0) {
        return DVDConvertPathToEntrynum(path);
    }
    if (s_avfile_entrynum_buffer == NULL) {
        GAME_PANIC_AT("avfile.c", 749, "no initialize entrynum_buffer");
    }
    if (*path == '/') {
        const char* p = path + 1;
        u32 skip = 1;

        /* port: if path were all '/' the console would leave full_name uninitialised; the loop
         * always stops at the terminating '\0' */
        full_name[0] = '\0';
        while (skip < strlen(path) + 1) {
            if (*p != '/') {
                strcpy(full_name, path + skip - 1);
                break;
            }
            skip++;
            p++;
        }
    } else {
        strcpy(full_name, s_avfile_dir);
        if (!(s_avfile_dir[0] == '/' && s_avfile_dir[1] == '\0')) {
            strcat(full_name, "/");
        }
        strcat(full_name, path);
    }
    avfile_printf("filename:%s\n", path);
    avfile_printf("nowdir  :%s\n", s_avfile_dir);
    avfile_printf("fullname:%s\n", full_name);
    result = -1;
    for (i = 0; i < s_avfile_entry_count; i++) {
        if (strcmp(s_avfile_entry_names[i], full_name) == 0) {
            result = i | AVFILE_ENTRY_TABLE_BITS;
            break;
        }
    }
    avfile_printf("%s -> %08x\n", full_name, result | AVFILE_ENTRY_TABLE_BITS);
    return result;
}
