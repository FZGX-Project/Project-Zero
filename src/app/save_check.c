/* The game's own check of its memory-card files, for the card layer's damage detection and recovery
 * (src/port/card/card_internal.h set_save_check, docs/INPUT_AND_SAVES.md "Backups and recovery"), and the player's
 * words for them in the damaged-save notices (set_save_describer, save_describe_game_file below). The card layer
 * knows only the GCI format; what makes a file of F-Zero GX intact, and what it is, is the game's knowledge, kept here.
 *
 * Every file the game writes (memcard.c: the game data "f_zero.dat", ghosts "fzg<n>.dat", the garage "fzc.dat",
 * emblems "fze<n>.dat", replays "fzr<n>.dat", the debug word "f_zero_debug.dat") starts with a MemcardFileHeader
 * whose checksum is crc16_calc (ranking.c, main_rel 0x1563E8) over the rest of the file: from byte 2 to the end of
 * its last block (memcard_file_set_stat, main_rel; checked by every load and listing of the file, MEMSUB_LOAD_FILE
 * etc., which report MEMCARD_RESULT_BROKEN_DATA when it does not match). The game writes a file first as
 * "<name>.000" and renames it to "<name>.dat" when it is complete; a ".000" file is the leftover of an interrupted
 * save, which the game deletes at its next save (MEMSUB_DELETE_TMP), so it is not checked.
 * Deliberately not part of the check: the header's version (another version is rewritten or reported as another
 * file, not as damage) and the card serial number in the game data (game data of another card is no damage). */
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "dolphin/dvd.h"
#include "main/background.h"
#include "main/burner.h"
#include "main/memcard.h"
#include "main/ranking.h"
#include "save_import.h"

/* 1: intact, 0: damaged, -1: not a file the game checks, 2: a save made by a GameCube or Dolphin (its checksum is
 * stored in the console's byte order, big-endian: the port's files store it in the host's; save_import.h converts
 * such a file). A file whose checksum reads the same in both orders (its two bytes are equal, about one file in 256)
 * is decided by its contents, by the save import's rule (save_import_equal_checksum_order): 2 when they are the
 * console's, else 1 (the port's, an emblem or a replay, or contents that cannot tell). */
int save_check_game_file(const u8 game_name[4], const u8 company[2], const char file_name[CARD_FILENAME_MAX],
                         const u8* data, size_t size) {
  const DVDDiskID* id = DVDGetCurrentDiskID();
  const MemcardFileHeader* header = (const MemcardFileHeader*)data;
  size_t len = 0;
  u16 checksum, crc;

  /* the game's own files: the disc's game code with the maker code "8P" (main_prolog gives the card slots this
   * ID; memcard_list_add lists only such files) */
  if (id == NULL || memcmp(game_name, id->gameName, sizeof(id->gameName)) != 0 || memcmp(company, "8P", 2) != 0) {
    return -1; /* another game's file */
  }
  while (len < CARD_FILENAME_MAX && file_name[len] != '\0') {
    len++;
  }
  if (len < 4 || memcmp(file_name + len - 4, ".dat", 4) != 0) {
    return -1; /* "<name>.000" (an interrupted save) or not a file of memcard.c */
  }
  if (size < sizeof(MemcardFileHeader)) {
    return 0;
  }
  memcpy(&checksum, &header->checksum, sizeof(checksum));
  crc = crc16_calc(data + sizeof(u16), (s32)(size - sizeof(u16)));
  if (checksum == crc) {
    if (data[0] == data[1] &&
        save_import_equal_checksum_order(file_name, data, size) == SAVE_IMPORT_ORDER_CONSOLE) {
      return 2;
    }
    return 1;
  }
  return (u16)((data[0] << 8) | data[1]) == crc ? 2 : 0;
}

/* ---- the player's words for a file (card_internal.h set_save_describer, src/app/save_notices.cpp) ---------------- */

/* "CASINO PALACE" -> "Casino Palace" */
static void save_title_case(const char* in, char* out, size_t out_size) {
  size_t i;
  int start = 1;
  for (i = 0; in[i] != '\0' && i + 1 < out_size; i++) {
    char ch = in[i];
    if (ch >= 'A' && ch <= 'Z' && !start) {
      ch = (char)(ch - 'A' + 'a');
    }
    start = ch == ' ' || ch == '-';
    out[i] = ch;
  }
  out[i] = '\0';
}

/* The course of a ghost: "Casino Palace - Split Oval" (venue from g_course_venue, name from g_course_names in
 * English), "" for an id without a name. */
static void save_course_name(u32 course, char* out, size_t out_size) {
  const char* name;
  const char* venue = NULL;
  char venue_tc[48];
  out[0] = '\0';
  if (course >= COURSE_NAME_NUM || course >= COURSE_ID_NUM) {
    return;
  }
  name = g_course_names[course][0];
  if (name == NULL || name[0] == '\0' || strcmp(name, "---") == 0) {
    return;
  }
  if (g_course_venue[course] < BG_NUM) {
    venue = g_bg_venue_names[g_course_venue[course]];
  }
  if (venue != NULL && venue[0] != '\0' && strcmp(venue, "NULL") != 0) {
    save_title_case(venue, venue_tc, sizeof(venue_tc));
    snprintf(out, out_size, "%s - %s", venue_tc, name);
  } else {
    snprintf(out, out_size, "%s", name);
  }
}

/* Writes the player's words for a file of memcard.c into `out`: "your game data", "the ghost of Casino Palace - Split
 * Oval (1'24"354)", "a replay", "your garage (custom machines)", "an emblem", ...; "" for a file that is not one of
 * the game's (the card layer then names it by its file name). `data` = the file's data after the GCI directory entry
 * (`size` bytes; may be damaged, or NULL when only the name is known). */
void save_describe_game_file(const u8 game_name[4], const u8 company[2], const char file_name[CARD_FILENAME_MAX],
                             const u8* data, size_t size, char* out, size_t out_size) {
  const DVDDiskID* id = DVDGetCurrentDiskID();
  char name[CARD_FILENAME_MAX + 1];
  size_t len = 0;
  int unfinished;
  const char* what;

  if (out_size == 0) {
    return;
  }
  out[0] = '\0';
  /* the game's files: the disc's game code (without extracted game data, e.g. ProjectZero --restore-saves on a folder
   * without data: any F-Zero GX region) with the maker code "8P" */
  if (memcmp(company, "8P", 2) != 0) {
    return;
  }
  if (id != NULL && id->gameName[0] != 0) {
    if (memcmp(game_name, id->gameName, sizeof(id->gameName)) != 0) {
      return;
    }
  } else if (memcmp(game_name, "GFZ", 3) != 0) {
    return;
  }
  while (len < CARD_FILENAME_MAX && file_name[len] != '\0') {
    name[len] = file_name[len];
    len++;
  }
  name[len] = '\0';
  if (len < 4) {
    return;
  }
  /* "<name>.000": the game writes a file under this name first and renames it to "<name>.dat" when it is complete */
  unfinished = strcmp(name + len - 4, ".000") == 0;
  if (!unfinished && strcmp(name + len - 4, ".dat") != 0) {
    return;
  }
  name[len - 4] = '\0';
  if (strcmp(name, "f_zero") == 0) {
    what = "your game data (records, unlocks and options)";
  } else if (strcmp(name, "f_zero_debug") == 0) {
    what = "the game's debug settings";
  } else if (strcmp(name, "fzc") == 0) {
    what = "your garage (custom machines)";
  } else if (strncmp(name, "fze", 3) == 0) {
    what = "an emblem";
  } else if (strncmp(name, "fzr", 3) == 0) {
    what = "a replay";
  } else if (strncmp(name, "fzg", 3) == 0) {
    /* a ghost: its record (ghost.c) follows the file header; host order like the rest of the port's files */
    MemcardGhostRecord rec;
    char course[96];
    what = "a ghost";
    if (data != NULL && size >= sizeof(MemcardFileHeader) + sizeof(rec)) {
      memcpy(&rec, data + sizeof(MemcardFileHeader), sizeof(rec));
      save_course_name(rec.course, course, sizeof(course));
      if (course[0] != '\0') {
        if (rec.time_sec < 60 && rec.time_msec < 1000 && (rec.time_min | rec.time_sec | rec.time_msec) != 0) {
          snprintf(out, out_size, "%sthe ghost of %s (%u'%02u\"%03u)", unfinished ? "an unfinished save of " : "",
                   course, (unsigned)rec.time_min, (unsigned)rec.time_sec, (unsigned)rec.time_msec);
        } else {
          snprintf(out, out_size, "%sthe ghost of %s", unfinished ? "an unfinished save of " : "", course);
        }
        return;
      }
    }
  } else {
    return;
  }
  snprintf(out, out_size, "%s%s", unfinished ? "an unfinished save of " : "", what);
}
