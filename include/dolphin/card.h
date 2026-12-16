/* Memory cards. Natively each slot is a folder of .gci files (src/port/card,
 * docs/INPUT_AND_SAVES.md): <save_dir>/card_a and <save_dir>/card_b by default.
 *
 * Semantics follow the console library the game links (main.dol 0x8002A0A4..0x800307CC): result
 * codes, the "one operation per slot" BUSY rule, access rules (own game/company or PUBLIC files),
 * 8 KB blocks, 127 directory entries, CARDGetXferredBytes progress. Asynchronous calls complete at
 * the next safe point (like the EXI interrupt); their callbacks run there with interrupts disabled. */
#ifndef DOLPHIN_CARD_H
#define DOLPHIN_CARD_H

#include "dolphin/dvd.h"
#include "dolphin/types.h"

DOLPHIN_EXTERN_C_BEGIN

#define CARD_SLOT_A 0
#define CARD_SLOT_B 1
#define CARD_NUM_CHANS 2

#define CARD_RESULT_UNLOCKED 1
#define CARD_RESULT_READY 0
#define CARD_RESULT_BUSY (-1)
#define CARD_RESULT_WRONGDEVICE (-2)
#define CARD_RESULT_NOCARD (-3)
#define CARD_RESULT_NOFILE (-4)
#define CARD_RESULT_IOERROR (-5)
#define CARD_RESULT_BROKEN (-6)
#define CARD_RESULT_EXIST (-7)
#define CARD_RESULT_NOENT (-8)
#define CARD_RESULT_INSSPACE (-9)
#define CARD_RESULT_NOPERM (-10)
#define CARD_RESULT_LIMIT (-11)
#define CARD_RESULT_NAMETOOLONG (-12)
#define CARD_RESULT_ENCODING (-13)
#define CARD_RESULT_CANCELED (-14)
#define CARD_RESULT_FATAL_ERROR (-128)

#define CARD_WORKAREA_SIZE (5 * 8 * 1024) /* the game allocates 0xA000; unused natively */
#define CARD_SYSTEM_BLOCK_SIZE (8 * 1024)
#define CARD_SECTOR_SIZE (8 * 1024)       /* every official card uses 8 KB blocks */
#define CARD_READ_SIZE 512                /* CARDReadAsync offset/length granularity */
#define CARD_MAX_FILE 127
#define CARD_NUM_SYSTEM_BLOCK 5
#define CARD_FILENAME_MAX 32
#define CARD_ICON_MAX 8
#define CARD_ICON_WIDTH 32
#define CARD_ICON_HEIGHT 32
#define CARD_BANNER_WIDTH 96
#define CARD_BANNER_HEIGHT 32
#define CARD_COMMENT_SIZE 64

#define CARD_ENCODE_ANSI 0u
#define CARD_ENCODE_SJIS 1u

/* Card sizes CARDProbeEx reports in *memSize (megabits). Natively each card folder keeps its size in its
 * card.ini; new cards get memcard.ini's new_card_size_mbit (default 16 = 251 blocks). */
#define CARD_SIZE_MBIT_4 4      /* "Memory Card 59" */
#define CARD_SIZE_MBIT_8 8      /* 123 blocks */
#define CARD_SIZE_MBIT_16 16    /* "Memory Card 251" (default) */
#define CARD_SIZE_MBIT_32 32    /* 507 blocks */
#define CARD_SIZE_MBIT_64 64    /* "Memory Card 1019" */
#define CARD_SIZE_MBIT_128 128  /* 2043 blocks */

#define CARD_ATTR_PUBLIC 0x04u
#define CARD_ATTR_NO_COPY 0x08u
#define CARD_ATTR_NO_MOVE 0x10u
#define CARD_ATTR_GLOBAL 0x20u
#define CARD_ATTR_COMPANY 0x40u

#define CARD_STAT_ICON_NONE 0
#define CARD_STAT_ICON_C8 1
#define CARD_STAT_ICON_RGB5A3 2
#define CARD_STAT_ICON_MASK 3
#define CARD_STAT_BANNER_NONE 0
#define CARD_STAT_BANNER_C8 1
#define CARD_STAT_BANNER_RGB5A3 2
#define CARD_STAT_BANNER_MASK 3
#define CARD_STAT_ANIM_LOOP 0x00
#define CARD_STAT_ANIM_BOUNCE 0x04
#define CARD_STAT_ANIM_MASK 0x04
#define CARD_STAT_SPEED_END 0
#define CARD_STAT_SPEED_FAST 1
#define CARD_STAT_SPEED_MIDDLE 2
#define CARD_STAT_SPEED_SLOW 3
#define CARD_STAT_SPEED_MASK 3

typedef void (*CARDCallback)(s32 chan, s32 result);

typedef struct CARDFileInfo {
    s32 chan;   /* -1 after CARDClose / a failed CARDOpen */
    s32 fileNo; /* directory index 0..126 */
    s32 offset;
    s32 length;
    u16 iBlock;
    u16 __padding;
} CARDFileInfo; /* 0x14 bytes */

/* Directory information of one file (CARDGetStatus / CARDSetStatusAsync), 0x6C bytes. */
typedef struct CARDStat {
    /* read-only (CARDGetStatus) */
    char fileName[CARD_FILENAME_MAX]; /* 0x00 */
    u32 length;                       /* 0x20 bytes */
    u32 time;                         /* 0x24 seconds since 2000-01-01 00:00 (console local time) */
    u8 gameName[4];                   /* 0x28 */
    u8 company[2];                    /* 0x2C */
    /* read/write (CARDGetStatus / CARDSetStatusAsync) */
    u8 bannerFormat;                  /* 0x2E */
    u8 __padding;
    u32 iconAddr;                     /* 0x30 offset of banner + icons in the file, 0xFFFFFFFF = none */
    u16 iconFormat;                   /* 0x34 2 bits per icon */
    u16 iconSpeed;                    /* 0x36 2 bits per icon */
    u32 commentAddr;                  /* 0x38 offset of the two 32-byte comment strings */
    /* read-only (computed from the formats by CARDGetStatus / CARDSetStatusAsync) */
    u32 offsetBanner;                 /* 0x3C */
    u32 offsetBannerTlut;             /* 0x40 */
    u32 offsetIcon[CARD_ICON_MAX];    /* 0x44 */
    u32 offsetIconTlut;               /* 0x64 */
    u32 offsetData;                   /* 0x68 */
} CARDStat;

#define CARDGetFileNo(fileInfo) ((fileInfo)->fileNo)
#define CARDGetBannerFormat(stat) (((stat)->bannerFormat) & CARD_STAT_BANNER_MASK)
#define CARDGetIconAnim(stat) (((stat)->bannerFormat) & CARD_STAT_ANIM_MASK)
#define CARDGetIconFormat(stat, n) (((stat)->iconFormat >> (2 * (n))) & CARD_STAT_ICON_MASK)
#define CARDGetIconSpeed(stat, n) (((stat)->iconSpeed >> (2 * (n))) & CARD_STAT_SPEED_MASK)
#define CARDSetBannerFormat(stat, f) \
    ((stat)->bannerFormat = (u8)(((stat)->bannerFormat & ~CARD_STAT_BANNER_MASK) | (f)))
#define CARDSetIconAnim(stat, f) ((stat)->bannerFormat = (u8)(((stat)->bannerFormat & ~CARD_STAT_ANIM_MASK) | (f)))
#define CARDSetIconFormat(stat, n, f) \
    ((stat)->iconFormat = (u16)(((stat)->iconFormat & ~(CARD_STAT_ICON_MASK << (2 * (n)))) | ((f) << (2 * (n)))))
#define CARDSetIconSpeed(stat, n, f) \
    ((stat)->iconSpeed = (u16)(((stat)->iconSpeed & ~(CARD_STAT_SPEED_MASK << (2 * (n)))) | ((f) << (2 * (n)))))
#define CARDSetIconAddress(stat, addr) ((stat)->iconAddr = (u32)(addr))
#define CARDSetCommentAddress(stat, addr) ((stat)->commentAddr = (u32)(addr))

/* ---- library ------------------------------------------------------------------------------ */

void CARDInit(void);
s32 CARDGetResultCode(s32 chan); /* also a safe point: completes finished operations */
s32 CARDFreeBlocks(s32 chan, s32* bytesNotUsed, s32* filesNotUsed);
s32 CARDGetXferredBytes(s32 chan); /* bytes read + written since start (progress bars) */
s32 CARDGetSerialNo(s32 chan, u64* serialNo);

/* Encoding the card is formatted with (main.dol 0x8002A744 / 0x8002A74C). */
u16 __CARDGetFontEncode(void);
u16 __CARDSetFontEncode(u16 encode);

/* Game code and maker code files are created with and access-checked against (main.dol
 * 0x8002A7AC / 0x8002A7C4, names ours). Default: the disc's ID; F-Zero GX sets maker "8P".
 * Natively the ID is copied (the console kept the pointer; the game passed a stack copy). */
const DVDDiskID* CARDGetDiskID(s32 chan);
s32 CARDSetDiskID(s32 chan, const DVDDiskID* diskID);

/* ---- card ------------------------------------------------------------------------------------ */

s32 CARDProbeEx(s32 chan, s32* memSize, s32* sectorSize);
s32 CARDMountAsync(s32 chan, void* workArea, CARDCallback detachCallback, CARDCallback attachCallback);
s32 CARDMount(s32 chan, void* workArea, CARDCallback detachCallback);
s32 CARDUnmount(s32 chan);
s32 CARDCheckAsync(s32 chan, CARDCallback callback);
s32 CARDCheckExAsync(s32 chan, s32* xferBytes, CARDCallback callback);
s32 CARDCheck(s32 chan);
s32 CARDCheckEx(s32 chan, s32* xferBytes);
s32 CARDFormatAsync(s32 chan, CARDCallback callback);
s32 CARDFormat(s32 chan);

/* ---- files ----------------------------------------------------------------------------------- */

s32 CARDOpen(s32 chan, const char* fileName, CARDFileInfo* fileInfo);
s32 CARDFastOpen(s32 chan, s32 fileNo, CARDFileInfo* fileInfo);
s32 CARDClose(CARDFileInfo* fileInfo);
/* size: a positive multiple of CARD_SECTOR_SIZE. */
s32 CARDCreateAsync(s32 chan, const char* fileName, u32 size, CARDFileInfo* fileInfo, CARDCallback callback);
s32 CARDCreate(s32 chan, const char* fileName, u32 size, CARDFileInfo* fileInfo);
/* offset and length: multiples of CARD_READ_SIZE. */
s32 CARDReadAsync(CARDFileInfo* fileInfo, void* addr, s32 length, s32 offset, CARDCallback callback);
s32 CARDRead(CARDFileInfo* fileInfo, void* addr, s32 length, s32 offset);
/* offset and length: multiples of CARD_SECTOR_SIZE; also updates the file's time stamp. */
s32 CARDWriteAsync(CARDFileInfo* fileInfo, const void* addr, s32 length, s32 offset, CARDCallback callback);
s32 CARDWrite(CARDFileInfo* fileInfo, const void* addr, s32 length, s32 offset);
s32 CARDFastDeleteAsync(s32 chan, s32 fileNo, CARDCallback callback);
s32 CARDFastDelete(s32 chan, s32 fileNo);
s32 CARDDeleteAsync(s32 chan, const char* fileName, CARDCallback callback);
s32 CARDDelete(s32 chan, const char* fileName);
s32 CARDRenameAsync(s32 chan, const char* oldName, const char* newName, CARDCallback callback);
s32 CARDRename(s32 chan, const char* oldName, const char* newName);
s32 CARDGetStatus(s32 chan, s32 fileNo, CARDStat* stat);
s32 CARDSetStatusAsync(s32 chan, s32 fileNo, CARDStat* stat, CARDCallback callback);
s32 CARDSetStatus(s32 chan, s32 fileNo, CARDStat* stat);
s32 CARDGetAttributes(s32 chan, s32 fileNo, u8* attr);
s32 CARDSetAttributesAsync(s32 chan, s32 fileNo, u8 attr, CARDCallback callback);
s32 CARDSetAttributes(s32 chan, s32 fileNo, u8 attr);

DOLPHIN_EXTERN_C_END

#endif
