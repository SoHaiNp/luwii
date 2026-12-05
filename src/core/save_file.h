/* A save file written so that a crash or a power cut never destroys it
 * (#30): the battery save (.srm) and the cartridge clock (.rtc).
 *
 * Writing goes through a temporary file next to it, path.tmp:
 *
 *   1. path.tmp written whole and synced (fsync), then closed;
 *   2. path replaced by it: rename. On the Wii, libfat's rename refuses an
 *      existing name (EEXIST), so path is deleted first, then path.tmp
 *      renamed. libfat syncs its cache at each delete and rename.
 *
 * Whatever moment the power goes, the card holds path (the old save, or
 * the new one) or, between the delete and the rename, path.tmp whole. So
 * loading looks at both:
 *
 *   - path and path.tmp: the write stopped in step 1 (path.tmp may be
 *     cut short); path is the save, path.tmp is deleted;
 *   - path.tmp alone: the write stopped between the delete and the
 *     rename; path.tmp is whole, and becomes path.
 *
 * The same holds when the rename itself fails (a card failing): path.tmp
 * is then the only copy, and the next write first puts it in place, never
 * writing over it.
 *
 * Any thread: no state of its own (the log is thread safe).
 */
#ifndef LUWII_CORE_SAVE_FILE_H
#define LUWII_CORE_SAVE_FILE_H

#include <stdbool.h>
#include <stddef.h>

#define LW_SAVE_PATH_MAX 512
#define LW_SAVE_KEEP_MAX 9 /* path.kept, path.kept2 ... path.kept9 */
/* The longest path these functions take: path.kept9 must fit too. */
#define LW_SAVE_PATH_LEN_MAX (LW_SAVE_PATH_MAX - sizeof ".kept9")

enum lw_save_load {
	LW_SAVE_LOADED,     /* the file filled the memory */
	LW_SAVE_NONE,       /* no file yet: the memory is left as it was */
	LW_SAVE_KEPT_ASIDE, /* a file of another size, renamed to kept and left
	                       alone; the memory is left as it was */
	LW_SAVE_KEEP_FULL,  /* a file of another size, and LW_SAVE_KEEP_MAX kept
	                       aside already: never write over it (the memory is
	                       left as it was) */
	LW_SAVE_FAILED      /* could not be read, or not kept aside, or a path
	                       longer than LW_SAVE_PATH_LEN_MAX: never write over
	                       it (the memory is left as it was) */
};

/* Fills mem (size bytes) from path, as described above. kept receives the
 * new name of a file kept aside (kept_size bytes, may be 0). Logs what it
 * did, except a plain LW_SAVE_NONE. */
enum lw_save_load lw_save_file_load(const char *path, void *mem, size_t size, char *kept,
                                    size_t kept_size);

/* Writes size bytes to path, as described above. false (logged) if any step
 * failed: path then holds the old save, or path.tmp the new one whole (or,
 * if path.tmp was already the only copy and could not be put in place, that
 * one, untouched). */
bool lw_save_file_write(const char *path, const void *data, size_t size);

#endif
