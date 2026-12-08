/* Battery saves (#30): the cartridge's save RAM and clock, kept on the card
 * so that a game's progress survives quitting, as on the real cartridge.
 *
 * Files: <save dir>/<game file name without its extension> plus ".srm"
 * (the save RAM) or ".rtc" (the clock), as RetroArch names them, with the
 * same contents (the core's memory, byte for byte), so saves move between
 * the two. The clock is the core's own format: Gambatte keeps a 64-bit
 * time in the machine's byte order, so a .rtc does not move between a PC
 * and a Wii (RetroArch's neither).
 *
 *   lw_battery_open(...)    after the game is loaded, before its first
 *                           frame: fills the memory from the files
 *   lw_battery_tick(now)    every pass of the main loop; cheap except once
 *                           a second (LW_BATTERY_CHECK_MS), when it compares
 *                           the memory with the last copy
 *   lw_battery_flush(now)   at exit, before the core goes: everything not
 *                           yet written is handed over at once
 *   lw_battery_close()
 *
 * When to write: once the memory changed and then stayed the same for
 * LW_BATTERY_QUIET_MS (the game finished saving), or after
 * LW_BATTERY_MAX_WAIT_MS of changes without a pause (a game that uses its
 * save RAM as work memory). So a save reaches the card 2 to 3 s after the
 * game made it, and a power cut loses at most that. A memory with no file
 * yet is written once, as soon as the game starts (after the same quiet
 * time): the clock, above all, would otherwise start again each time.
 *
 * Writing is the platform's (struct lw_battery_io): the Wii writes on a
 * thread of its own, since a real card at times takes ~130 ms per sync
 * (#73); the PC programs write at once (io NULL). Each write is
 * lw_save_file_write (save_file.h: never destroys the file).
 *
 * A file that could not be read is never written over: that memory is not
 * saved this session, and the player is told (core/osd.h), as when a file
 * of another size is kept aside, or a write fails (then everything is
 * written again after LW_BATTERY_RETRY_MS).
 *
 * Main thread only (the io's write may hand the work to another).
 */
#ifndef LUWII_CORE_BATTERY_H
#define LUWII_CORE_BATTERY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/save_file.h"

#define LW_BATTERY_CHECK_MS 1000
#define LW_BATTERY_QUIET_MS 2000
#define LW_BATTERY_MAX_WAIT_MS 30000
#define LW_BATTERY_RETRY_MS 30000
#define LW_BATTERY_WARN_MS 300000 /* at most one "could not write" note per 5 min */

enum lw_battery_kind {
	LW_BATTERY_SAVE_RAM, /* .srm */
	LW_BATTERY_CLOCK,    /* .rtc */
	LW_BATTERY_KINDS
};

struct lw_battery_io {
	void *user;
	/* Writes size bytes to path with lw_save_file_write, now or on another
	 * thread, copying them first (data changes as soon as it returns).
	 * slot: the kind, one write in flight per slot. false: the slot's
	 * last write is still going; tried again at the next check. */
	bool (*write)(void *user, unsigned slot, const char *path, const void *data, size_t size);
	/* Writes that failed so far, all slots. */
	unsigned (*failures)(void *user);
};

struct lw_battery_part {
	unsigned char *mem;  /* the core's */
	size_t size;
	unsigned char *seen; /* the memory at the last check */
	char path[LW_SAVE_PATH_MAX];
	bool on;             /* saved this session */
	bool dirty;          /* seen not yet handed over for writing */
	uint32_t changed_ms; /* the last check that saw a change */
	uint32_t dirty_ms;   /* the first change not yet handed over */
};

struct lw_battery {
	struct lw_battery_part part[LW_BATTERY_KINDS];
	struct lw_battery_io io;
	bool own_io;            /* io is the built-in one: writes at once */
	unsigned own_failures;
	unsigned failures_seen;
	bool retry_wait;        /* a write failed: none before retry_ms */
	uint32_t next_check_ms, retry_ms, warned_ms;
	bool warned;
	unsigned long writes;   /* handed over */
};

/* <save_dir>/<game file name without its extension><ext>. false if it
 * does not fit in size. */
bool lw_battery_path(char *out, size_t size, const char *save_dir, const char *game_path,
                     const char *ext);

/* The saves of before #109 (v0.1.0 kept them all in one folder,
 * luwii/saves, so a Game Boy and a NES game of the same name shared one):
 * the game's .srm and .rtc still in old_dir move to dir, each with its
 * .tmp (save_file.h), unless dir holds that kind already (file or .tmp:
 * then the old one stays, logged). If a move fails, those made are undone
 * and old_dir is returned, so the game keeps its saves where they are this
 * time; dir instead if a kind was skipped or an undo failed (some of the
 * game's saves are in dir then). Else dir. Logged. */
const char *lw_battery_adopt(const char *old_dir, const char *dir, const char *game_path);

/* io NULL: written at once, on the calling thread. */
void lw_battery_init(struct lw_battery *b, const struct lw_battery_io *io);

/* One memory, filled from path now (see save_file.h). size 0: the game has
 * none, nothing done. false only when out of memory (logged). */
bool lw_battery_add(struct lw_battery *b, enum lw_battery_kind kind, const char *path,
                    void *mem, size_t size, uint32_t now_ms);

/* init, then add for the save RAM and the clock (NULL or size 0: none),
 * named after game_path in save_dir. save_dir NULL: nothing is saved. */
bool lw_battery_open(struct lw_battery *b, const struct lw_battery_io *io, const char *save_dir,
                     const char *game_path, void *save_ram, size_t save_ram_size, void *rtc,
                     size_t clock_size, uint32_t now_ms);

/* true if something is saved (a game with a battery, a save_dir). */
bool lw_battery_active(const struct lw_battery *b);

void lw_battery_tick(struct lw_battery *b, uint32_t now_ms);

/* Hands over every change not yet handed over, without waiting for the
 * game to finish. true when nothing is left; false if a slot was busy:
 * call again once the platform's writer has moved on. */
bool lw_battery_flush(struct lw_battery *b, uint32_t now_ms);

/* The io's failures so far (to see whether the last writes went through). */
unsigned lw_battery_failures(struct lw_battery *b);

void lw_battery_close(struct lw_battery *b);

#endif
