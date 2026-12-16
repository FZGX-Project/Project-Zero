/* arc.h - main.dol arc.c: the SDK ARC library, read access to archives in the "U8" format (a header,
 * a file system table (FST) of 12-byte entries followed by the name strings, then the file data).
 * main.dol 0x8006A3DC-0x8006AA1F (arc.c). The archive stays in memory as read from the disc
 * (big-endian); the functions read the header and FST entries with read_be_u32. Names are case
 * insensitive; paths use '/', "." and "..".
 * Declares the archive records (ArcFileHeader, ArcFstEntry) and the ARC API (ARCHandle, ARCFileInfo); used by arc.c
 * and main.rel's archive.c and load.c. Where the files come from: docs/ARCHITECTURE.md "Data". */
/* Subsystem document: docs/game/files.md */
#ifndef FZGX_DOL_ARC_H
#define FZGX_DOL_ARC_H

#define UNIT_main_arc

#include "game.h"

/* Magic number of an archive (first word of the file). */
#define ARC_MAGIC 0x55AA382Du

/* Archive header as stored in the file (big-endian, read the fields with read_be_u32). */
typedef struct ArcFileHeader {
    /* 0x00 */ u8 magic[4];       /* ARC_MAGIC */
    /* 0x04 */ u8 fst_offset[4];  /* offset of the FST from the start of the archive */
    /* 0x08 */ u8 fst_size[4];    /* size of the FST including its name strings */
    /* 0x0C */ u8 data_offset[4]; /* offset of the file data */
    /* 0x10 */ u8 reserved[16];
} ArcFileHeader; /* size = 0x20 */

/* One FST entry as stored in the file (big-endian, read the fields with read_be_u32). Entry 0 is the
 * root directory; its `length` is the number of entries. */
typedef struct ArcFstEntry {
    /* 0x00 */ u8 info[4];   /* ARC_FST_DIR_MASK: non-zero for a directory; ARC_FST_NAME_MASK: offset of
                                the name in the string table */
    /* 0x04 */ u8 offset[4]; /* file: offset of its data from the start of the archive;
                                directory: index of the parent directory */
    /* 0x08 */ u8 length[4]; /* file: length in bytes; directory: index of the first entry after it */
} ArcFstEntry;               /* size = 0xC */

#define ARC_FST_DIR_MASK 0xFF000000u
#define ARC_FST_NAME_MASK 0x00FFFFFFu

/* An open archive (ARCInitHandle, main.dol 0x8006A3DC). */
typedef struct ARCHandle {
    /* 0x00 */ void* archiveStartAddr;
    /* 0x04 */ ArcFstEntry* FSTStart; /* [entryNum] */
    /* 0x08 */ void* fileStart;
    /* 0x0C */ u32 entryNum;
    /* 0x10 */ char* FSTStringStart; /* name strings (after the last FST entry) */
    /* 0x14 */ u32 FSTLength;
    /* 0x18 */ u32 currDir;
} ARCHandle; /* size = 0x1C (console) */

/* A file of an open archive (ARCOpen, main.dol 0x8006A480): ARCGetStartAddrInMem (0x8006A998) is
 * handle->archiveStartAddr + startOffset, ARCGetLength (0x8006A9AC) is length. */
typedef struct ARCFileInfo {
    /* 0x00 */ ARCHandle* handle;
    /* 0x04 */ u32 startOffset; /* from the start of the archive (native byte order) */
    /* 0x08 */ u32 length;
} ARCFileInfo; /* size = 0xC (console) */

BOOL ARCInitHandle(void* arcStart, ARCHandle* handle);
BOOL ARCOpen(ARCHandle* handle, const char* fileName, ARCFileInfo* af);
s32 ARCConvertPathToEntrynum(ARCHandle* handle, const char* pathPtr);
BOOL ARCGetCurrentDir(ARCHandle* handle, char* path, u32 maxlen);
void* ARCGetStartAddrInMem(ARCFileInfo* af);
u32 ARCGetLength(ARCFileInfo* af);
BOOL ARCChangeDir(ARCHandle* handle, const char* dirName);

#endif
