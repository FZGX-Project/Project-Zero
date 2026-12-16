/* fzc_file.h - port: the machine state files of the arcade controls explanation (operation/op_fzc_<name>.bin, read by
 * the title module's operation.c) as native Car records, and the copies that put such a state into a machine.
 *
 * The file (0xC30 bytes, big-endian) is a memory image of the console's records of the player's machine at the start
 * of a demo race, one after the other:
 *   0x000 0x5A0 bytes  the first 0x5A0 bytes of the 0x620-byte Car (car.h; its pointers at 0x484..0x49F are the
 *                      recording's)
 *   0x5A0 0x1FC bytes  CarCourse (Car.course)
 *   0x79C 4 x 0xC0     CarTrackQuery (Car.track_queries[0..3]: a ColiTrackQuery and its two ColiTrackInfo records)
 *   0xA9C 0x194 bytes  CarCurveCache (Car.curve_cache: the ColiCurveCache of the machine's track searches)
 * On the console operation_menu_init copies those bytes into records it allocated with the console's sizes, and
 * operation_watch_update copies the records over the player's machine (keeping the machine's own Car pointers
 * 0x484..0x49F); the other pointers of the records are copied as they are, with the addresses of the session that
 * recorded the file.
 *
 * Natively fzc_file_read_* convert each record field by field (typed big-endian reads at the console offsets of the
 * car.h / stcoli_types.h comments) into the native records; unknown byte arrays are copied as bytes (nothing reads
 * them). Pointers are not taken from the file:
 *  - Car.cpu, track_queries, curve_cache, course: left as they are (operation_watch_update keeps the machine's own);
 *  - CarCourse.track_node / track_t point at nodes / node_t or alt_nodes / alt_node_t of the same record: alt_nodes
 *    exactly when alt_nodes[0] >= 0 (car_course_update and coli_car_course_reset keep that rule; only *track_node
 *    is read before car_course_update points them anew);
 *  - ColiTrackQuery.info / prev point at the record's own infos[] in the order the file's two words give (the
 *    query swaps them every frame; the larger address is infos[1]);
 *  - the ColiTrackSeg pointers of the ColiTrackInfo records and of the ColiCurveCache (addresses in the recording's
 *    course data) are NULL: the game only compares them with the segment it found (a NULL never matches, so the
 *    first search after the copy does not reuse a cached curve key and does not treat a segment as the one of the
 *    previous frame).
 * The record copies of operation_watch_update use fzc_file_copy_course / fzc_file_copy_track_query, which copy like the
 * console's mem_copy_fast and point the record's own pointers into the destination (the console's copied addresses
 * are those of the same records of the recording session).
 *
 * The GameCube disc (GFZE01) has no operation/ files: the controls explanation and the card presentation of the
 * F-ZERO AX arcade machine are left in the title module, but no scene leads to them. */
/* Subsystem document: docs/game/files.md */
#ifndef FZGX_MAIN_FZC_FILE_H
#define FZGX_MAIN_FZC_FILE_H

#include "game.h"
#include "main/car.h"

/* Console sizes of the records in the file, their offsets and the size of the file. */
#define FZC_FILE_CAR_SIZE 0x5A0u /* bytes of the Car record (the console's Car is 0x620 bytes) */
#define FZC_FILE_COURSE_SIZE 0x1FCu
#define FZC_FILE_TRACK_QUERY_SIZE 0xC0u
#define FZC_FILE_TRACK_QUERY_NUM 4
#define FZC_FILE_CURVE_CACHE_SIZE 0x194u
#define FZC_FILE_COURSE_OFFSET FZC_FILE_CAR_SIZE                                                     /* 0x5A0 */
#define FZC_FILE_TRACK_QUERY_OFFSET (FZC_FILE_COURSE_OFFSET + FZC_FILE_COURSE_SIZE)                  /* 0x79C */
#define FZC_FILE_CURVE_CACHE_OFFSET \
    (FZC_FILE_TRACK_QUERY_OFFSET + FZC_FILE_TRACK_QUERY_NUM * FZC_FILE_TRACK_QUERY_SIZE) /* 0xA9C */
#define FZC_FILE_SIZE (FZC_FILE_CURVE_CACHE_OFFSET + FZC_FILE_CURVE_CACHE_SIZE)          /* 0xC30 */

/* Converts the Car record at `src` (FZC_FILE_CAR_SIZE bytes) into `car`: every field up to console offset 0x5A0
 * (Car.respawn_to_mtx only its first three floats); the pointers and the fields after 0x5A0 are not written. */
void fzc_file_read_car(Car* car, const u8* src);
/* Converts the CarCourse record at `src` (FZC_FILE_COURSE_SIZE bytes) into `course` (track_node / track_t: see
 * above). */
void fzc_file_read_course(CarCourse* course, const u8* src);
/* Converts a CarTrackQuery record at `src` (FZC_FILE_TRACK_QUERY_SIZE bytes) into `rec` (query: see above; segs
 * NULL). */
void fzc_file_read_track_query(CarTrackQuery* rec, const u8* src);
/* Converts the CarCurveCache record at `src` (FZC_FILE_CURVE_CACHE_SIZE bytes) into `rec` (segs NULL). */
void fzc_file_read_curve_cache(CarCurveCache* rec, const u8* src);

/* Copies `src` over `dst` (the console's mem_copy_fast of the record); track_node / track_t of `dst` point into
 * `dst` the way those of `src` point into `src`. */
void fzc_file_copy_course(CarCourse* dst, const CarCourse* src);
/* Copies `src` over `dst`; the query of `dst` points at dst->infos the way the one of `src` points at src->infos. */
void fzc_file_copy_track_query(CarTrackQuery* dst, const CarTrackQuery* src);

#endif
