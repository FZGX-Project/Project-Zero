/* avfile.h - the AV engine's file layer (main.dol avfile.c): files opened by name or entry number,
 * synchronous reads through a replaceable read function, asynchronous reads, and a current directory
 * kept as a normalised path string.
 * Declares AvFile and avfile.c's functions; used by main.dol's main.c and the loaders of main.rel and the menu
 * modules. How disc paths reach the extracted files: docs/ARCHITECTURE.md "Data". */
/* Subsystem document: docs/game/files.md */
#ifndef FZGX_DOL_AVFILE_H
#define FZGX_DOL_AVFILE_H

#define UNIT_main_avfile

#include "game.h"

/* AvFile.type */
#define AVFILE_TYPE_DVD 0 /* a file on the disc */
/* another source; never set in this program, every operation on it does nothing */
#define AVFILE_TYPE_OTHER 1

/* An open file. */
typedef struct AvFile {
    /* 0x00 */ s32 type;        /* AVFILE_TYPE_* */
    /* 0x04 */ DVDFileInfo dvd; /* the disc file (AVFILE_TYPE_DVD) */
} AvFile;                       /* size = 0x40 (console) */

/* The synchronous read used by avfile_read; same arguments as DVDRead, returns the bytes read (or
 * what the installed function returns). */
typedef s32 (*AvFileReadFunc)(DVDFileInfo* file_info, void* addr, s32 length, s32 offset);

void avfile_init(void);
void avfile_set_read_func(AvFileReadFunc func);
BOOL avfile_open(const char* path, AvFile* file);
BOOL avfile_fast_open(s32 entrynum, AvFile* file);
BOOL avfile_close(AvFile* file);
s32 avfile_read(AvFile* file, void* addr, s32 length, s32 offset);
BOOL avfile_read_async(AvFile* file, void* addr, s32 length, s32 offset, DVDCallback callback);
u32 avfile_get_length(AvFile* file);
u32 avfile_get_disc_offset(AvFile* file);
void avfile_change_dir(const char* path);
void avfile_get_dir(char* dst, size_t size);
s32 avfile_convert_path_to_entrynum(const char* path);

#endif
