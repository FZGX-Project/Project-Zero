/* arc.c - the SDK ARC library: read access to "U8" archives in memory (main.dol 0x8006A3DC-0x8006AA1F;
 * see arc.h). */
/* Subsystem document: docs/game/files.md */
/* clang-format off */
#include "game.h"
#include <ctype.h>
#include "dol/arc.h"
/* clang-format on */

/* FST entry fields (big-endian in the archive). */
static BOOL arc_entry_is_dir(const ArcFstEntry* fst, u32 entry) {
    return (read_be_u32(fst[entry].info) & ARC_FST_DIR_MASK) ? TRUE : FALSE;
}

/* Offset of entry `entry`'s name in the archive's string table (FSTStringStart): the low 24 bits
 * (ARC_FST_NAME_MASK) of its info field. Used by ARCConvertPathToEntrynum and arc_entry_to_path. */
static u32 arc_string_offset(const ArcFstEntry* fst, u32 entry) {
    return read_be_u32(fst[entry].info) & ARC_FST_NAME_MASK;
}

/* Directory entries: offset is the parent directory, length the first entry after the directory. */
static u32 arc_parent_dir(const ArcFstEntry* fst, u32 entry) { return read_be_u32(fst[entry].offset); }

/* A directory entry's length field: the index of the first entry after the directory. ARCConvertPathToEntrynum
 * uses it as the end of a directory and to skip over subdirectories. */
static u32 arc_next_dir(const ArcFstEntry* fst, u32 entry) { return read_be_u32(fst[entry].length); }

/* Opens an archive that is in memory at `arcStart` (panics on a bad magic number). */
/* @orig main 0x8006A3DC */
BOOL ARCInitHandle(void* arcStart, ARCHandle* handle) {
    const ArcFileHeader* header = (const ArcFileHeader*)arcStart;
    ArcFstEntry* fst;

    if (read_be_u32(header->magic) != ARC_MAGIC) {
        GAME_PANIC_AT("arc.c", 59, "ARCInitHandle: bad archive format");
    }
    handle->archiveStartAddr = arcStart;
    fst = (ArcFstEntry*)((u8*)arcStart + read_be_u32(header->fst_offset));
    handle->FSTStart = fst;
    handle->fileStart = (u8*)arcStart + read_be_u32(header->data_offset);
    handle->entryNum = read_be_u32(fst[0].length);
    handle->FSTStringStart = (char*)(handle->FSTStart + handle->entryNum);
    handle->FSTLength = read_be_u32(header->fst_size);
    handle->currDir = 0;
    return TRUE;
}

/* Opens the file `fileName` (relative to the current directory) of an archive. */
/* @orig main 0x8006A480 */
BOOL ARCOpen(ARCHandle* handle, const char* fileName, ARCFileInfo* af) {
    s32 entry;
    char currentDir[128];
    ArcFstEntry* fst = handle->FSTStart;

    entry = ARCConvertPathToEntrynum(handle, fileName);
    if (entry < 0) {
        ARCGetCurrentDir(handle, currentDir, sizeof(currentDir));
        OSReport("Warning: ARCOpen(): file '%s' was not found under %s in the archive.\n", fileName, currentDir);
        return FALSE;
    }
    if (entry < 0 || arc_entry_is_dir(fst, (u32)entry)) {
        return FALSE;
    }
    af->handle = handle;
    af->startOffset = read_be_u32(fst[entry].offset);
    af->length = read_be_u32(fst[entry].length);
    return TRUE;
}

/* The FST entry of a path ('/' from the root, "." and ".." allowed, names compared without case),
 * -1 when it does not exist. */
/* @orig main 0x8006A554 */
s32 ARCConvertPathToEntrynum(ARCHandle* handle, const char* pathPtr) {
    const char* ptr;
    const char* stringPtr;
    const char* pathName;
    BOOL isDir;
    BOOL same;
    u32 length;
    u32 dirLookAt;
    u32 i;
    ArcFstEntry* fst;

    dirLookAt = handle->currDir;
    fst = handle->FSTStart;
    while (1) {
        if (*pathPtr == '\0') {
            return (s32)dirLookAt;
        } else if (*pathPtr == '/') {
            dirLookAt = 0;
            pathPtr++;
            continue;
        } else if (*pathPtr == '.') {
            if (*(pathPtr + 1) == '.') {
                if (*(pathPtr + 2) == '/') {
                    dirLookAt = arc_parent_dir(fst, dirLookAt);
                    pathPtr += 3;
                    continue;
                } else if (*(pathPtr + 2) == '\0') {
                    return (s32)arc_parent_dir(fst, dirLookAt);
                }
            } else if (*(pathPtr + 1) == '/') {
                pathPtr += 2;
                continue;
            } else if (*(pathPtr + 1) == '\0') {
                return (s32)dirLookAt;
            }
        }

        for (ptr = pathPtr; *ptr != '\0' && *ptr != '/'; ptr++) {
        }
        isDir = (*ptr == '\0') ? FALSE : TRUE;
        length = (u32)(ptr - pathPtr);

        for (i = dirLookAt + 1; i < arc_next_dir(fst, dirLookAt);
             i = arc_entry_is_dir(fst, i) ? arc_next_dir(fst, i) : (i + 1)) {
            if (arc_entry_is_dir(fst, i) == FALSE && isDir == TRUE) {
                continue;
            }
            /* names compared without case; the path name ends at '/' or the end */
            stringPtr = handle->FSTStringStart + arc_string_offset(fst, i);
            pathName = pathPtr;
            same = TRUE;
            while (*stringPtr != '\0') {
                if (tolower((u8)*stringPtr++) != tolower((u8)*pathName++)) {
                    same = FALSE;
                    break;
                }
            }
            if (same == TRUE && (*pathName == '/' || *pathName == '\0')) {
                same = TRUE;
            } else {
                same = FALSE;
            }
            if (same == TRUE) {
                break;
            }
        }
        if (i >= arc_next_dir(fst, dirLookAt)) {
            return -1;
        }

        if (isDir == FALSE) {
            return (s32)i;
        }
        dirLookAt = i;
        pathPtr += length + 1;
    }
}

/* Copies at most maxlen characters of src (stops at its end); returns the number copied. */
static u32 arc_strncpy(char* dest, const char* src, u32 maxlen) {
    u32 i = maxlen;

    while (i > 0 && *src != '\0') {
        *dest++ = *src++;
        i--;
    }
    return maxlen - i;
}

/* Writes the path of `entry` ("/dir/name", no terminator) into path[maxlen]; returns its length
 * (maxlen when it was cut). The original inlines one level of the recursion. */
/* @orig main 0x8006A768 */
static u32 arc_entry_to_path(ARCHandle* handle, u32 entry, char* path, u32 maxlen) {
    const char* name;
    u32 loc;
    ArcFstEntry* fst = handle->FSTStart;

    if (entry == 0) {
        return 0;
    }
    name = handle->FSTStringStart + arc_string_offset(fst, entry);
    loc = arc_entry_to_path(handle, arc_parent_dir(fst, entry), path, maxlen);
    if (loc == maxlen) {
        return loc;
    }
    path[loc++] = '/';
    loc += arc_strncpy(path + loc, name, maxlen - loc);
    return loc;
}

/* The path of the current directory ("/dir/" form, terminated) into path[maxlen]; FALSE when it was
 * cut. */
/* @orig main 0x8006A8CC */
BOOL ARCGetCurrentDir(ARCHandle* handle, char* path, u32 maxlen) {
    u32 loc;
    u32 entry = handle->currDir;
    ArcFstEntry* fst = handle->FSTStart;

    loc = arc_entry_to_path(handle, entry, path, maxlen);
    if (loc == maxlen) {
        path[maxlen - 1] = '\0';
        return FALSE;
    }
    if (arc_entry_is_dir(fst, entry)) {
        if (loc == maxlen - 1) {
            path[loc] = '\0';
            return FALSE;
        }
        path[loc++] = '/';
    }
    path[loc] = '\0';
    return TRUE;
}

/* The address of an open archive file in memory: the archive's start plus the file's offset. Called by
 * archive_get_file_addr. */
/* @orig main 0x8006A998 */
void* ARCGetStartAddrInMem(ARCFileInfo* af) { return (u8*)af->handle->archiveStartAddr + af->startOffset; }

/* The length in bytes of an open archive file. Called by archive_get_file_length and archive_get_read_length. */
/* @orig main 0x8006A9AC */
u32 ARCGetLength(ARCFileInfo* af) { return af->length; }

/* Makes a directory the current one; FALSE when the path is not a directory. */
/* @orig main 0x8006A9B4 */
BOOL ARCChangeDir(ARCHandle* handle, const char* dirName) {
    s32 entry;
    ArcFstEntry* fst;

    entry = ARCConvertPathToEntrynum(handle, dirName);
    fst = handle->FSTStart;
    if (entry < 0 || !arc_entry_is_dir(fst, (u32)entry)) {
        return FALSE;
    }
    handle->currDir = (u32)entry;
    return TRUE;
}
