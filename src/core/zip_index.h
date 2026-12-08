/* What each zip in a folder holds, kept on the card between runs (#114).
 *
 * Finding out means opening the zip and reading its directory: on a Wii's
 * SD card, about 3 ms a zip once the folder is in the cache, so seconds
 * for hundreds. The index keeps each zip's kinds (core/zip.h's
 * lw_zip_kinds: the extensions of the files inside, not one core's
 * answer, so that every program shares it) with the zip's size and time:
 * a zip that is the same size and time is not opened again.
 *
 * The file is text, one line a zip:
 *
 *   luwii zip index 1
 *   <size> <time> <?|-> <exts|-> <name>
 *
 * "?" marks a zip that may hold anything (lw_zip_kinds' unknown). A line
 * that does not hold up is skipped, so a damaged file costs only a slower
 * list. Pure C, no I/O: the platform reads and writes the file. */
#ifndef LW_CORE_ZIP_INDEX_H
#define LW_CORE_ZIP_INDEX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/zip.h"

/* Zips the index holds at most; past that, new ones are not kept (they are
 * still read, each time). */
#define LW_ZIP_INDEX_MAX 8192

struct lw_zip_index;

struct lw_zip_index *lw_zip_index_new(void);
void lw_zip_index_free(struct lw_zip_index *ix);

/* Takes the lines of a file as lw_zip_index_text wrote it. Returns the
 * number of zips taken (a name twice: once, the last line's); bad lines
 * are skipped. */
size_t lw_zip_index_parse(struct lw_zip_index *ix, const char *text, size_t len);

/* Starts a scan of the folder: every zip counts as gone until found or
 * put again. */
void lw_zip_index_begin(struct lw_zip_index *ix);

/* name's kinds, if the index has it at this size and time: true, and the
 * zip counts as still there. */
bool lw_zip_index_find(struct lw_zip_index *ix, const char *name, uint64_t size, int64_t time,
                       struct lw_zip_kinds *out);

/* Keeps name's kinds at this size and time (a new zip, or one changed).
 * false if it cannot be kept: a name with a line break, no memory, or the
 * index full. */
bool lw_zip_index_put(struct lw_zip_index *ix, const char *name, uint64_t size, int64_t time,
                      const struct lw_zip_kinds *k);

/* Whether the file must be written again after the scan: a zip put, or one
 * of the file's not found. */
bool lw_zip_index_changed(const struct lw_zip_index *ix);

/* The file's text, with the zips found or put since lw_zip_index_begin
 * (malloc'd, *len bytes, NUL-terminated); NULL without memory. */
char *lw_zip_index_text(const struct lw_zip_index *ix, size_t *len);

/* Zips found or put since lw_zip_index_begin. */
size_t lw_zip_index_count(const struct lw_zip_index *ix);

#endif
