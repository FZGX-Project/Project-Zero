/* Disc file access. Natively: reads from the data folder extracted from the user's disc. */
#ifndef DOLPHIN_DVD_H
#define DOLPHIN_DVD_H

#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

typedef struct DVDDiskID {
    char gameName[4];
    char company[2];
    u8 diskNumber;
    u8 gameVersion;
    u8 streaming;
    u8 streamingBufSize;
    u8 padding[22];
} DVDDiskID;

typedef struct DVDCommandBlock DVDCommandBlock;
typedef struct DVDFileInfo DVDFileInfo;
typedef void (*DVDCBCallback)(s32 result, DVDCommandBlock* block);
typedef void (*DVDCallback)(s32 result, DVDFileInfo* fileInfo);

/* The layout differs from the console library; the game only uses the named fields.
 * FZGX_CONSOLE_LAYOUT (only the layout tools, tools/test/state_log.py): the console library's layout, so that the
 * offsets of game structures holding a DVDFileInfo come out as on the console. */
#ifdef FZGX_CONSOLE_LAYOUT
struct DVDCommandBlock {
    /* 0x00 */ DVDCommandBlock* next;
    /* 0x04 */ DVDCommandBlock* prev;
    /* 0x08 */ u32 command;
    /* 0x0C */ s32 state;
    /* 0x10 */ u32 offset;
    /* 0x14 */ u32 length;
    /* 0x18 */ void* addr;
    /* 0x1C */ u32 currTransferSize;
    /* 0x20 */ u32 transferredSize;
    /* 0x24 */ DVDDiskID* id;
    /* 0x28 */ DVDCBCallback callback;
    /* 0x2C */ void* userData;
}; /* size = 0x30 */
#else
struct DVDCommandBlock {
    s32 state;
    u32 offset;
    u32 length;
    void* addr;
    u32 transferredSize;
    DVDCBCallback callback;
    void* userData;
    void* host;  /* port-private */
};
#endif

struct DVDFileInfo {
    DVDCommandBlock cb;
    u32 startAddr;  /* offset of the file on the original disc (kept for the game's bookkeeping) */
    u32 length;
    DVDCallback callback;
};

#define DVD_STATE_FATAL_ERROR (-1)
#define DVD_STATE_END 0
#define DVD_STATE_BUSY 1
#define DVD_STATE_WAITING 2
#define DVD_STATE_COVER_CLOSED 3
#define DVD_STATE_NO_DISK 4
#define DVD_STATE_COVER_OPEN 5
#define DVD_STATE_WRONG_DISK 6
#define DVD_STATE_MOTOR_STOPPED 7
#define DVD_STATE_PAUSING 8
#define DVD_STATE_IGNORED 9
#define DVD_STATE_CANCELED 10
#define DVD_STATE_RETRY 11

#define DVD_RESULT_GOOD 0
#define DVD_RESULT_FATAL_ERROR (-1)
#define DVD_RESULT_IGNORED (-2)
#define DVD_RESULT_CANCELED (-3)

void DVDInit(void);
BOOL DVDOpen(const char* fileName, DVDFileInfo* fileInfo);
BOOL DVDFastOpen(s32 entrynum, DVDFileInfo* fileInfo);
BOOL DVDClose(DVDFileInfo* fileInfo);
s32 DVDConvertPathToEntrynum(const char* pathPtr);
BOOL DVDChangeDir(const char* dirName);
s32 DVDReadPrio(DVDFileInfo* fileInfo, void* addr, s32 length, s32 offset, s32 prio);
BOOL DVDReadAsyncPrio(DVDFileInfo* fileInfo, void* addr, s32 length, s32 offset, DVDCallback callback, s32 prio);
#define DVDRead(fileInfo, addr, length, offset) DVDReadPrio((fileInfo), (addr), (length), (offset), 2)
#define DVDReadAsync(fileInfo, addr, length, offset, callback) \
    DVDReadAsyncPrio((fileInfo), (addr), (length), (offset), (callback), 2)
BOOL DVDCancelAsync(DVDCommandBlock* block, DVDCBCallback callback);
s32 DVDGetDriveStatus(void);
s32 DVDGetCommandBlockStatus(const DVDCommandBlock* block);
#define DVDGetFileInfoStatus(fileInfo) DVDGetCommandBlockStatus(&(fileInfo)->cb)
DVDDiskID* DVDGetCurrentDiskID(void);

DOLPHIN_EXTERN_C_END

#endif
