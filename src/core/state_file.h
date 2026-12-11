/* A save state's file (#103): RetroArch's format, so that a state moves
 * between LuWii and RetroArch with the same core (as battery saves do).
 *
 * RetroArch 1.17 and later write "RASTATE" and a version byte (1), then
 * blocks, each an 8-byte header (four letters, then the size as 32 bits,
 * little-endian) and its bytes, padded with zeros to a multiple of 8:
 *
 *   "MEM "  the core's state, as retro_serialize wrote it (its size is the
 *           exact one: some cores refuse any other)
 *   "ACHV"  rcheevos' progress (rc_client_serialize_progress_sized), when
 *           a game's achievements are loaded
 *   "END "  size 0, the last block
 *
 * RetroArch also knows "RPLY" (a replay's), skipped here as by RetroArch
 * when it does not record. Older states are the core's bytes alone, with
 * no header: they load too, with the achievements' progress reset (as
 * RetroArch does). RetroArch may compress its states ("#RZIPv", the
 * setting savestate_file_compression): not read here; LuWii writes
 * uncompressed ones.
 *
 * Pure C, no I/O: unit tested (tests/unit/test_state_file.c).
 */
#ifndef LUWII_CORE_STATE_FILE_H
#define LUWII_CORE_STATE_FILE_H

#include <stdbool.h>
#include <stddef.h>

/* Where each part goes in a file of this layout. */
struct lw_state_layout {
	size_t mem_at, mem_size;   /* the core's bytes */
	size_t achv_at, achv_size; /* rcheevos', size 0: no ACHV block */
	size_t total;
};

/* The layout for a core state of mem_size bytes and a progress block of
 * achv_size (0: none). false if mem_size is 0 or a size does not fit in
 * the format's 32 bits. */
bool lw_state_layout(struct lw_state_layout *out, size_t mem_size, size_t achv_size);

/* Writes the header, the block headers and the padding of l into buf
 * (l->total bytes): the caller writes the core's bytes at l->mem_at and
 * the progress at l->achv_at (before or after). */
void lw_state_frame(unsigned char *buf, const struct lw_state_layout *l);

enum lw_state_kind {
	LW_STATE_RASTATE,    /* RetroArch's format: mem, and achv if any */
	LW_STATE_RAW,        /* no header: the whole file is the core's */
	LW_STATE_COMPRESSED, /* "#RZIPv": RetroArch's compressed state */
	LW_STATE_BAD         /* RASTATE cut short, of another version, or with no
	                        MEM block */
};

/* The parts of a state file (pointers into data). */
struct lw_state_parts {
	const unsigned char *mem;
	size_t mem_size;
	const unsigned char *achv; /* NULL: no progress block */
	size_t achv_size;
};

/* Reads data (size bytes) as above. */
enum lw_state_kind lw_state_parse(const void *data, size_t size, struct lw_state_parts *out);

/* Whether a state file (RetroArch's or the core's bytes alone) holds this
 * battery save, byte for byte, in its core's bytes: then loading the state
 * loses nothing of it (#16: Last state asks only when it would). Gambatte
 * and FCEUmm keep their save RAM as it is in their states (checked on
 * both); a core that keeps it another way is never matched, so the
 * question comes, on the safe side. An empty save is held by any state;
 * a compressed or bad file holds none. Linear time (a rolling hash). */
bool lw_state_holds(const void *state, size_t state_size, const void *save, size_t save_size);

#endif
