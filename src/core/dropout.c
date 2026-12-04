#include "core/dropout.h"

#include <stdio.h>
#include <string.h>

#include "core/log.h"

#define MOD "pad"

void lw_dropout_init(struct lw_dropout *d, const char *name)
{
	memset(d, 0, sizeof *d);
	d->name = name;
}

/* "451.2" from 451234 ms (truncated, as core/missed.c). */
static void seconds(char *buf, size_t size, uint32_t ms)
{
	snprintf(buf, size, "%lu.%lu", (unsigned long)(ms / 1000), (unsigned long)(ms % 1000 / 100));
}

static void hold(struct lw_dropout *d, uint32_t ms)
{
	if (!d->held_runs)
		d->held_first_ms = d->run_start_ms;
	d->held_runs++;
	if (ms > d->held_longest_ms)
		d->held_longest_ms = ms;
}

/* ", before it 3 more from 12.0 s, not detailed (the longest 150 ms)" */
static void held_text(struct lw_dropout *d, char *buf, size_t size, const char *lead)
{
	char from[16];

	buf[0] = '\0';
	if (!d->held_runs)
		return;
	seconds(from, sizeof from, d->held_first_ms);
	snprintf(buf, size, "%s%lu more from %s s, not detailed (the longest %lu ms)", lead,
	         d->held_runs, from, (unsigned long)d->held_longest_ms);
	d->held_runs = 0;
	d->held_longest_ms = 0;
}

static void end_run(struct lw_dropout *d, uint32_t now_ms)
{
	uint32_t ms = now_ms - d->run_start_ms;

	if (d->run_polls < LW_DROPOUT_MIN_POLLS) {
		d->blips++;
	} else {
		d->dropouts++;
		if (ms > d->longest_ms)
			d->longest_ms = ms;
		if (d->lines < LW_DROPOUT_MAX_LINES &&
		    (d->lines == 0 || now_ms - d->last_line_ms >= LW_DROPOUT_LINE_MS)) {
			char from[16], held[128];

			seconds(from, sizeof from, d->run_start_ms);
			held_text(d, held, sizeof held, "; before it, ");
			LW_LOGI(MOD, "%s not readable for %u polls (%lu ms) from %s s: %s%s%s%s", d->name,
			        d->run_polls, (unsigned long)ms, from, d->run_what,
			        d->run_busy ? "; network busy" : "", held,
			        d->lines + 1 == LW_DROPOUT_MAX_LINES
			                ? "; the last line: later dropouts are only counted"
			                : "");
			d->lines++;
			d->last_line_ms = now_ms;
		} else {
			hold(d, ms);
		}
	}
	d->run_polls = 0;
}

void lw_dropout_poll(struct lw_dropout *d, bool readable, const char *what, bool busy,
                     uint32_t now_ms)
{
	if (readable) {
		if (d->run_polls)
			end_run(d, now_ms);
		return;
	}
	if (!d->run_polls) {
		d->run_start_ms = now_ms;
		d->run_busy = false;
		snprintf(d->run_what, sizeof d->run_what, "%s", what && what[0] ? what : "unknown");
	}
	d->run_polls++;
	d->run_busy = d->run_busy || busy;
}

void lw_dropout_cancel(struct lw_dropout *d)
{
	d->run_polls = 0;
}

void lw_dropout_finish(struct lw_dropout *d)
{
	char held[128];

	if (d->finished)
		return;
	d->finished = true;
	held_text(d, held, sizeof held, "; ");
	if (!d->dropouts) {
		LW_LOGI(MOD, "%s: no dropouts; %lu blip%s of one poll", d->name, d->blips,
		        d->blips == 1 ? "" : "s");
		return;
	}
	LW_LOGI(MOD, "%s: %lu dropout%s, the longest %lu ms; %lu blip%s of one poll%s", d->name,
	        d->dropouts, d->dropouts == 1 ? "" : "s", (unsigned long)d->longest_ms, d->blips,
	        d->blips == 1 ? "" : "s", held);
}
