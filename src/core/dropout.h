/* Brief moments when a controller could not be read.
 *
 * On the Wii, libogc reports a moment's trouble with a Wii Remote as "not
 * connected" or "not ready", and a Classic Controller's contact can come
 * and go; platform/wii/input.c logs a connection change only once it has
 * lasted half a second. A shorter dropout leaves no button pressed for a
 * few frames: the player feels the controls stop for a moment, and before
 * this module the log said nothing (#75). What it cannot see: a report
 * merely held up on the Bluetooth link (platform/wii/input.c times the
 * link apart).
 *
 * The caller reports each poll of a connected controller (lw_dropout_poll):
 * readable, or not with what was seen. A run of LW_DROPOUT_MIN_POLLS or more
 * unreadable polls, once the controller reads again, is one log line
 * (module "pad", info):
 *
 *   Wii Remote 1 not readable for 12 polls (200 ms) from 451.2 s: not ready;
 *   network busy
 *
 * A run of one poll is only counted (a blip). A run that ends with the
 * controller disconnected or changed for good is dropped (lw_dropout_cancel):
 * the connection line says it. At most one line per LW_DROPOUT_LINE_MS and
 * LW_DROPOUT_MAX_LINES lines; runs not detailed are counted into the next
 * line or the summary. lw_dropout_finish logs the summary, always (so a log
 * with no dropout says so):
 *
 *   Wii Remote 1: 2 dropouts, the longest 200 ms; 5 blips of one poll
 *   Wii Remote 1: no dropouts; 0 blips of one poll
 *
 * Pure: no clock (the caller passes times in), output only through
 * core/log; unit tested (tests/unit/test_dropout.c).
 */
#ifndef LUWII_CORE_DROPOUT_H
#define LUWII_CORE_DROPOUT_H

#include <stdbool.h>
#include <stdint.h>

#define LW_DROPOUT_MIN_POLLS 2
#define LW_DROPOUT_LINE_MS 1000
#define LW_DROPOUT_MAX_LINES 100
#define LW_DROPOUT_WHAT_BYTES 96

struct lw_dropout {
	const char *name; /* "Wii Remote 1": a string that outlives the struct */
	/* The run going on. */
	unsigned run_polls;
	uint32_t run_start_ms;
	bool run_busy;
	char run_what[LW_DROPOUT_WHAT_BYTES]; /* what its first poll saw */
	/* Runs not detailed yet. */
	unsigned long held_runs;
	uint32_t held_first_ms, held_longest_ms;
	/* The lines so far. */
	unsigned lines;
	uint32_t last_line_ms;
	/* The whole run of the program. */
	unsigned long dropouts, blips;
	uint32_t longest_ms;
	bool finished;
};

void lw_dropout_init(struct lw_dropout *d, const char *name);

/* One poll of a connected controller at now_ms (as in the log): readable,
 * or not, with what was seen (a short text, copied). busy: the network was
 * busy at that poll. A run that ends here is logged (see above). */
void lw_dropout_poll(struct lw_dropout *d, bool readable, const char *what, bool busy,
                     uint32_t now_ms);

/* The controller disconnected or changed for good: a run going on is
 * forgotten (the connection line covers it). */
void lw_dropout_cancel(struct lw_dropout *d);

/* At exit: the runs not detailed, then the summary line. Once. */
void lw_dropout_finish(struct lw_dropout *d);

#endif
