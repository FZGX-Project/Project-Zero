/* fmi_file.h - port: the machine information files (".fmi": vehicle/<name>/<name>.fmi in the machine archives,
 * vehicle_parts/parts_<name>.fmi for the parts of custom machines) in native form, and the reader that converts
 * them.
 *
 * The file (big-endian, 0x2A0 bytes of fixed records followed by the part names; 672..733 bytes on the disc):
 *   0x000 u8 [2]            0
 *   0x002 s8 part_num       part records used (0..3 on the disc; the bodies of custom machines have 2)
 *   0x003 s8 burner_num     burner records used (0..6 on the disc)
 *   0x004 u8 [0x3C]         unknown (stale bytes of the tool that wrote the files; no code reads them)
 *   0x040 burner records [8] of 0x38 bytes (FmiBurner): s8 kind (0 on the disc) + 3 bytes 0, Vec offset, Vec dir,
 *                           f32 size, Vec colour, Vec boost colour
 *   0x200 part records [8] of 0x14 bytes (FmiPart): u32 (0 on the disc), u32 offset of the part's name in the
 *                           names, Vec pos
 *   0x2A0 the part names, 0-terminated one after the other (e.g. "steer_m1"; the bodies: "booster", "cockpit")
 * Unused records are zero.
 *
 * On the console the game reads the file into a 0x320-byte buffer (SelMachineModel.fmi, SelMachineDispRecord.fmi:
 * car.c main_rel 0x80294, sel_static_disp.c main_rel 0x14D728) and reads its fields in place: the part count
 * (car.c), the part positions (car.c's part poses, car_test.c's emblems, sel_static_disp.c's cockpit and booster
 * positions, which return pointers into the file) and the burner records (burner.c main_rel 0x983CC). Natively
 * fmi_file_read converts the file into a MachineFmi of the same layout in host byte order, so those readers use
 * the structure's fields and pointers into it stay pointers into it. */
/* Subsystem document: docs/game/files.md */
#ifndef FZGX_MAIN_FMI_FILE_H
#define FZGX_MAIN_FMI_FILE_H

#include "game.h"

/* Size of the console's buffer for a .fmi file (sizeof(MachineFmi)). */
#define FMI_FILE_SIZE 0x320
/* Burner records and part records the file has room for. */
#define FMI_BURNER_NUM 8
#define FMI_PART_NUM 8
/* Bytes of part names the buffer has room for. */
#define FMI_NAMES_SIZE 0x80

/* A burner of the machine (burner.c creates one Burner per record, see Burner for the meaning of the fields). */
typedef struct FmiBurner {
    /* 0x00 */ s8 kind; /* BURNER_KIND_* */
    /* 0x01 */ u8 unused_01[3]; /* not used by the game; fmi_file.c copies it */
    /* 0x04 */ Vec offset;      /* position in the machine's space */
    /* 0x10 */ Vec dir;         /* direction of the flame */
    /* 0x1C */ f32 size;        /* 14 times Burner.size */
    /* 0x20 */ Vec color;       /* components 0..255 */
    /* 0x2C */ Vec boost_color; /* while the machine boosts or flashes */
} FmiBurner;                    /* size = 0x38 */

/* A part of the machine: an extra model of a machine that car.c poses (steering parts, wings, ...), or for a body
 * of a custom machine where its booster (record 0) and its cockpit (record 1) sit. */
typedef struct FmiPart {
    /* 0x00 */ u32 unused_00; /* not used by the game; fmi_file.c copies it */
    /* 0x04 */ u32 name; /* offset of the part's name in MachineFmi.names */
    /* 0x08 */ Vec pos;  /* rest position in the machine's space */
} FmiPart;               /* size = 0x14 */

/* A .fmi file in native form (the console's layout, host byte order). */
typedef struct MachineFmi {
    /* 0x000 */ u8 unused_000[2]; /* not used by the game; fmi_file.c copies it */
    /* 0x002 */ s8 part_num;   /* records of parts used */
    /* 0x003 */ s8 burner_num; /* records of burners used */
    /* 0x004 */ u8 unused_004[0x3C]; /* not used by the game; fmi_file.c copies it */
    /* 0x040 */ FmiBurner burners[FMI_BURNER_NUM];
    /* 0x200 */ FmiPart parts[FMI_PART_NUM];
    /* 0x2A0 */ char names[FMI_NAMES_SIZE]; /* the part names (the bytes after the file's end are 0) */
} MachineFmi;                               /* size = 0x320 */

/* Converts the big-endian bytes of a .fmi file (`size` bytes; missing bytes count as 0, bytes after
 * FMI_FILE_SIZE are ignored) into *fmi. */
void fmi_file_convert(MachineFmi* fmi, const void* file, u32 size);
/* Reads the .fmi file `path` (from the current archive in archive mode, else from the disc, like
 * archive_read_file) into *fmi. A missing file leaves *fmi as it was (as archive_read_file leaves the console's
 * buffer). */
void fmi_file_read(const char* path, MachineFmi* fmi);

#endif /* FZGX_MAIN_FMI_FILE_H */
