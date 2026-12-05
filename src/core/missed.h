/* Why a display refresh was missed.
 *
 * A platform that shows one picture per display refresh (the Wii, see
 * core/pace.h) must do all the work of one pass of its main loop, from one
 * refresh to the next, in one refresh: 16.7 ms at 59.94 Hz. A pass that
 * takes longer misses a refresh: the last picture stays on screen one
 * refresh more, and the game loses that frame (a stutter). The exit
 * summary only counts them; this module says when each happened and why.
 *
 * The main loop times each part of a pass (lw_missed_add), marks what was
 * going on (lw_missed_mark), and ends the pass with how many refreshes
 * passed (lw_missed_end). For a pass that missed one or more, one log line
 * (module "pace", info):
 *
 *   missed 1 refresh at 62.3 s, frame 3712: pass 21.4 ms = log 12.2,
 *   save 0.0, server 0.1, core 6.1, achievements 0.2, sound 0.4, popup 0.0,
 *   draw 1.9, copy 0.3; card writes 12.0; 1 frame; network busy
 *
 * (one line in the log). The caller times the whole pass in parts, so they
 * add up to it (give or take the rounding). "card writes" is time spent
 * writing log lines and battery saves to the card, by any thread, since
 * the last pass ended: on the main thread it is also inside a part ("log"
 * or "save", above all).
 *
 * A bad moment cannot flood the log: at most one line per
 * LW_MISSED_LINE_MS, and none after LW_MISSED_MAX_LINES lines. Misses not
 * detailed are counted, and the next line (or lw_missed_finish) says how
 * many, over how many passes, and the longest of those passes.
 *
 * Pure: no clock (the caller passes times in), output only through
 * core/log; unit tested (tests/unit/test_missed.c).
 */
#ifndef LUWII_CORE_MISSED_H
#define LUWII_CORE_MISSED_H

#include <stdint.h>

#define LW_MISSED_LINE_MS 1000
#define LW_MISSED_MAX_LINES 200

/* The parts of a pass, in the order the Wii runs them. */
enum lw_missed_part {
	LW_MISSED_LOG,          /* the last pass's line, if it missed; on the
	                         * Wii, asking the writer thread for a sync */
	LW_MISSED_SAVE,         /* the battery save checked (core/battery.h): once
	                         * a second, the memory compared and copied */
	LW_MISSED_SERVER,       /* answers from the server delivered */
	LW_MISSED_CORE,         /* the game's frames */
	LW_MISSED_ACHIEVEMENTS, /* the achievements checked after each frame */
	LW_MISSED_SOUND,        /* the sound handed to the hardware */
	LW_MISSED_POPUP,        /* the on-screen note drawn */
	LW_MISSED_DRAW,         /* the picture drawn, the GPU waited for */
	LW_MISSED_COPY,         /* the picture copied to the TV's framebuffer */
	LW_MISSED_PARTS
};

/* What was going on during a pass (lw_missed_mark). */
#define LW_MISSED_NETWORK 1u   /* a request in flight or waiting, or (offline)
                                * an unlock waiting for its retry */
#define LW_MISSED_NEW_POPUP 2u /* a new note was drawn */
#define LW_MISSED_OVERLAY 4u   /* the health overlay was drawn again (core/health.h) */

struct lw_missed {
	/* This pass. */
	uint32_t part_us[LW_MISSED_PARTS];
	uint32_t card_us;
	unsigned marks, frames;
	/* Misses not detailed yet. */
	unsigned long held_misses, held_passes;
	uint32_t held_first_ms, held_worst_us;
	/* The lines so far. */
	unsigned lines;
	uint32_t last_line_ms;
	/* The whole run. */
	unsigned long misses;
};

void lw_missed_init(struct lw_missed *m);

/* Time spent in a part of this pass, in microseconds (added up). */
void lw_missed_add(struct lw_missed *m, enum lw_missed_part part, uint32_t us);
/* Time spent writing to the card during this pass, by any thread. */
void lw_missed_card(struct lw_missed *m, uint32_t us);
/* Marks something going on during this pass (LW_MISSED_*). */
void lw_missed_mark(struct lw_missed *m, unsigned marks);
/* Game frames run in this pass. */
void lw_missed_frames(struct lw_missed *m, unsigned frames);

/* Ends the pass: refreshes is how many display refreshes it took (1 on
 * time; 0 counts as 1), pass_us how long it took, from the refresh that
 * started it to the moment it began waiting for the next (the parts' sum,
 * when they timed all of it), now_ms the time (as in the log), frame the
 * game frames run so far. Logs a line if the pass missed refreshes (see
 * above), then starts a new pass. */
void lw_missed_end(struct lw_missed *m, unsigned refreshes, uint32_t pass_us, uint32_t now_ms,
                   unsigned long frame);

/* At exit: logs the misses not detailed yet, if any. */
void lw_missed_finish(struct lw_missed *m);

#endif
