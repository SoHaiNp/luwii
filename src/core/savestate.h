/* Save states (#103): the game's whole moment in one of LW_SAVESTATE_SLOTS
 * slots per game, saved and loaded from the HOME menu (casual only: a
 * state may not be loaded in hardcore, RetroAchievements' rule).
 *
 * Files, in the folder given (on the Wii luwii/states/<console>/<core>/,
 * as the battery saves'): <game file name without its extension>.stateN
 * for slot N (1 to 10), as RetroArch names slot N (its slot 0, a .state
 * with no number, is not one of them), in its format with the
 * achievements' progress inside (core/state_file.h), and the picture of
 * that moment as <that file>.png (core/png.h), as RetroArch keeps it. Each
 * written with lw_save_file_write (save_file.h: never destroys the file),
 * in this order: the old picture deleted, the state written, then the new
 * picture; so whenever the writes stop (a power cut, a failing card), a
 * slot's picture is its state's moment, or there is none.
 *
 * Saving and loading happen with the game paused under the HOME menu. The
 * state and its picture are made on the calling thread; the writes go
 * through the platform's io, on the Wii the save writer's thread, so that
 * the menu keeps reading the controllers and drawing while the card takes
 * its time (~130 ms per sync, three syncs a file): lw_savestate_save then
 * answers LW_SAVESTATE_SAVING, and lw_savestate_poll the outcome once the
 * writes are over. Without io (the PC programs) they happen at once.
 * Loading reads the file at once. A state that the core refuses leaves the
 * game as it was: the moment before is kept in memory and put back.
 *
 * Loading a state brings back the save RAM of that moment too, as on
 * RetroArch: the battery save (core/battery.h) then writes it, as if the
 * game had saved.
 *
 * Main thread only (the core's and the achievements' functions).
 */
#ifndef LUWII_CORE_SAVESTATE_H
#define LUWII_CORE_SAVESTATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "core/frontend.h"

#define LW_SAVESTATE_SLOTS 10

enum lw_savestate_result {
	LW_SAVESTATE_SAVED,
	LW_SAVESTATE_SAVING,       /* handed to the io's writer: lw_savestate_poll */
	LW_SAVESTATE_LOADED,
	LW_SAVESTATE_EMPTY,        /* load: no state in the slot */
	LW_SAVESTATE_UNSUPPORTED,  /* the core cannot save states */
	LW_SAVESTATE_HARDCORE,     /* load refused: hardcore is on */
	LW_SAVESTATE_NO_MEMORY,
	LW_SAVESTATE_WRITE_FAILED, /* the card (logged): the slot holds what it held (or,
	                              if only the last rename failed, the new state,
	                              put in place at the next read: save_file.h) */
	LW_SAVESTATE_READ_FAILED,  /* the card (logged) */
	LW_SAVESTATE_COMPRESSED,   /* RetroArch's compressed state: not read */
	LW_SAVESTATE_REFUSED,      /* a damaged file, or one the core refuses (another
	                              game's, another core version's): the game
	                              goes on as it was */
	LW_SAVESTATE_NO_GAME       /* not open */
};

/* The writes, through the platform (as core/battery.h's io). */
enum { LW_SAVESTATE_WRITE_PICTURE, LW_SAVESTATE_WRITE_STATE };
struct lw_savestate_io {
	void *user;
	/* Hands size bytes to be written to path with lw_save_file_write, now
	 * or on another thread, copied first; data NULL: path is deleted
	 * instead (not there: fine). which: one of the two above, one write in
	 * flight for each; those handed over together are done in that order.
	 * false: that one's last write is still going. */
	bool (*write)(void *user, unsigned which, const char *path, const void *data, size_t size);
	/* That one's last write is over. */
	bool (*done)(void *user, unsigned which);
	/* The writes of that one that failed so far. */
	unsigned (*failures)(void *user, unsigned which);
};

/* The game's frame, for the picture (pixels NULL: none). */
struct lw_savestate_frame {
	const void *pixels;
	unsigned width, height;
	size_t pitch;
	enum lw_pixel_format format;
};

/* What the HOME menu shows of a slot. */
struct lw_savestate_slot {
	bool used;
	time_t saved;            /* the state file's time (the console's clock) */
	const uint32_t *picture; /* ARGB, width x height, or NULL; valid until
	                            the next lw_savestate_slot_info or close */
	unsigned width, height;
};

/* The game's slots in dir (made if missing, with its parents from
 * keep_len: the part of dir that must exist already). The current slot
 * starts on the one saved last (by its file's time), or the first. io
 * NULL: written at once. false (logged) if a path does not fit. */
bool lw_savestate_open(const char *dir, size_t keep_len, const char *game_path,
                       const struct lw_savestate_io *io);
void lw_savestate_close(void);
/* The slots holding a state of the game in dir, from the folder alone
 * (nothing opened nor renamed: the game list's details, #16): bit k for
 * slot k + 1, a state file or its .tmp alone (a write stopped before its
 * rename, put in place when loaded); *newest the one saved last, by its
 * file's time (0 if none): the slot lw_savestate_open starts on, which
 * uses this. when (or NULL): that file's time (0 if none). */
unsigned lw_savestate_find(const char *dir, const char *game_path, unsigned *newest, time_t *when);

/* The slot the menu shows (0 to LW_SAVESTATE_SLOTS - 1): the last one
 * saved or loaded. */
unsigned lw_savestate_current(void);

/* The core's state and the achievements' progress into slot (0-based),
 * with frame as its picture. SAVING with an io (then lw_savestate_poll
 * until it says otherwise; nothing else is saved or loaded meanwhile), else
 * the outcome. Logged with its size and time once written. */
enum lw_savestate_result lw_savestate_save(unsigned slot, const struct lw_savestate_frame *frame);
/* The save under way: SAVING, then SAVED or WRITE_FAILED (the slot keeps
 * its old state, without a picture), once. SAVED when none is. */
enum lw_savestate_result lw_savestate_poll(void);

/* Slot's state into the core, and its progress into the achievements (a
 * state without one starts them over). hardcore: refused. SAVING while a
 * save is under way. Logged. */
enum lw_savestate_result lw_savestate_load(unsigned slot, bool hardcore);

/* Slot's file and picture, read from the card (the picture decoded). */
void lw_savestate_slot_info(unsigned slot, struct lw_savestate_slot *out);

/* The outcome as the menu says it, e.g. "Saved to slot 3" (slot 0-based). */
void lw_savestate_message(enum lw_savestate_result r, unsigned slot, char *out, size_t size);

#endif
