/* The health overlay's text (#13): what the program is doing, over the
 * last second, for a look on the TV without the log.
 *
 *   FPS 60.0   missed 0
 *   core   2.1 ms  max  2.4
 *   video  0.6 ms  max  0.8
 *   pass   3.0 ms  max  3.5
 *   free MEM1 19312 MEM2 55001 KB
 *   heap 1234 KB used
 *   net idle   pad 12 ms
 *
 * FPS: game frames run per second (the Wii: one per refresh, 59.94 with
 * the TV); missed: display refreshes missed in that second (core/missed.h
 * says why, in the log). core: the game's frames, per pass (one refresh's
 * work), average and longest; video: drawing and copying the picture; pass:
 * the whole pass, everything but the wait for the next refresh (with the
 * overlay on, once a second that includes drawing it again: about 2.5 ms
 * in Dolphin, so "max" shows it). The last lines are the platform's, each
 * omitted when unknown: free memory (the Wii's two arenas, not yet claimed
 * by the heap: memory freed back to the heap is not counted), the heap in
 * use, the network (achievements' requests)
 * and the controller link's last round trip (platform/wii/input.c).
 *
 * The main loop hands over each pass's parts (lw_health_pass, before
 * lw_missed_end clears them); once a period (lw_health_due) it gives the
 * platform's numbers and the text is made again (lw_health_update).
 * Counting goes on with the overlay hidden: showing it gives the last full
 * second at once. The same text over a longer period (5 minutes on the
 * Wii) goes to the log, one line (lw_health_join), so a session's health
 * is in the log whether or not the overlay was on. Pure: no clock (times are passed in), no allocation;
 * unit tested (tests/unit/test_health.c).
 */
#ifndef LUWII_CORE_HEALTH_H
#define LUWII_CORE_HEALTH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/missed.h"

#define LW_HEALTH_OVERLAY_MS 1000u
#define LW_HEALTH_LOG_MS (5u * 60u * 1000u)
#define LW_HEALTH_LINES 7
#define LW_HEALTH_COLS 30 /* characters a line, at most */

/* The platform's numbers; a negative value (or NULL) leaves its line or
 * part out. */
struct lw_health_extra {
	long mem1_free_kb, mem2_free_kb;
	long heap_used_kb;
	const char *network; /* "idle", "busy", "off" ... */
	long link_ms;        /* the controller's last round trip */
};

struct lw_health {
	uint32_t period_ms;
	bool started;
	uint32_t period_start_ms;
	/* This period. */
	unsigned long frames, passes, misses;
	uint64_t core_us, video_us, pass_us;
	uint32_t core_max_us, video_max_us, pass_max_us;
	/* The text of the last full period. */
	char lines[LW_HEALTH_LINES][LW_HEALTH_COLS + 1];
	unsigned count;
};

void lw_health_init(struct lw_health *h, uint32_t period_ms);

/* One pass: its parts (core/missed.h's, in microseconds), the game frames
 * it ran, the refreshes it took (1 on time; 0 counts as 1) and its length. */
void lw_health_pass(struct lw_health *h, const uint32_t part_us[LW_MISSED_PARTS],
                    unsigned frames, unsigned refreshes, uint32_t pass_us);

/* A period has passed since the last update (the first call starts the
 * count and says false). */
bool lw_health_due(struct lw_health *h, uint32_t now_ms);

/* Makes the text from the period that ends now, and starts the next. */
void lw_health_update(struct lw_health *h, uint32_t now_ms, const struct lw_health_extra *x);

/* The text as one line, its lines joined by "; " and runs of spaces made
 * one: "FPS 59.9 missed 0; core 2.1 ms max 2.4; ...". */
void lw_health_join(const struct lw_health *h, char *buf, size_t size);

#endif
