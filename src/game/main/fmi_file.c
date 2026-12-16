/* fmi_file.c - port: the machine information files (".fmi") converted into MachineFmi (main/fmi_file.h). The
 * console has no counterpart: it reads the file into its buffer and uses the bytes in place. */
/* Subsystem document: docs/game/files.md */
/* clang-format off */
#include "game.h"
#include "main/fmi_file.h"
#include "main/archive.h"
/* clang-format on */

#include <stddef.h>
#include <string.h>

/* The native structure keeps the console's layout (the readers' offsets in the comments stay valid). */
_Static_assert(sizeof(FmiBurner) == 0x38, "FmiBurner");
_Static_assert(sizeof(FmiPart) == 0x14, "FmiPart");
_Static_assert(sizeof(MachineFmi) == FMI_FILE_SIZE, "MachineFmi");
_Static_assert(offsetof(MachineFmi, burners) == 0x40, "MachineFmi.burners");
_Static_assert(offsetof(MachineFmi, parts) == 0x200, "MachineFmi.parts");
_Static_assert(offsetof(MachineFmi, names) == 0x2A0, "MachineFmi.names");

/* The three big-endian floats at `p` as x, y and z. Caller: fmi_file_convert. */
static void fmi_read_vec(Vec* out, const u8* p) {
    out->x = read_be_f32(p);
    out->y = read_be_f32(p + 4);
    out->z = read_be_f32(p + 8);
}

/* The console read these fields in place in the file; here each one is converted to host byte order into the
 * MachineFmi of the same layout. */
void fmi_file_convert(MachineFmi* fmi, const void* file, u32 size) {
    u8 bytes[FMI_FILE_SIZE];
    const u8* p;
    s32 i;

    /* the console's buffer: the file, then (natively) zeros */
    memset(bytes, 0, sizeof(bytes));
    memcpy(bytes, file, size < sizeof(bytes) ? size : sizeof(bytes));

    memcpy(fmi->unused_000, &bytes[0x000], sizeof(fmi->unused_000));
    fmi->part_num = (s8)bytes[0x002];
    fmi->burner_num = (s8)bytes[0x003];
    memcpy(fmi->unused_004, &bytes[0x004], sizeof(fmi->unused_004)); /* unknown bytes, copied as they are */
    for (i = 0; i < FMI_BURNER_NUM; i++) {
        FmiBurner* burner = &fmi->burners[i];

        p = &bytes[offsetof(MachineFmi, burners) + i * sizeof(FmiBurner)];
        burner->kind = (s8)p[0x00];
        memcpy(burner->unused_01, &p[0x01], sizeof(burner->unused_01));
        fmi_read_vec(&burner->offset, &p[0x04]);
        fmi_read_vec(&burner->dir, &p[0x10]);
        burner->size = read_be_f32(&p[0x1C]);
        fmi_read_vec(&burner->color, &p[0x20]);
        fmi_read_vec(&burner->boost_color, &p[0x2C]);
    }
    for (i = 0; i < FMI_PART_NUM; i++) {
        FmiPart* part = &fmi->parts[i];

        p = &bytes[offsetof(MachineFmi, parts) + i * sizeof(FmiPart)];
        part->unused_00 = read_be_u32(&p[0x00]);
        part->name = read_be_u32(&p[0x04]);
        fmi_read_vec(&part->pos, &p[0x08]);
    }
    memcpy(fmi->names, &bytes[offsetof(MachineFmi, names)], sizeof(fmi->names));
}

/* The console read the file into its buffer and used it in place; here it is converted (fmi_file_convert).
 * Callers: car_model_load_ex, sel_machine_disp_load. */
void fmi_file_read(const char* path, MachineFmi* fmi) {
    _Alignas(32) u8 file[FMI_FILE_SIZE];
    u32 length = archive_get_read_length(path);

    /* a missing file: nothing is read (archive_read_file). A file longer than the console's buffer (none on the
     * disc) would overrun it on the console; natively it is not read. */
    if (length == 0 || ((length + 31) & ~31u) > sizeof(file)) {
        return;
    }
    /* the console copies FMI_FILE_SIZE bytes from the archive (the file and whatever follows it); only the file's
     * bytes are read here, the rest of the buffer is 0 */
    memset(file, 0, sizeof(file));
    archive_read_file(path, file, length);
    fmi_file_convert(fmi, file, length);
}
