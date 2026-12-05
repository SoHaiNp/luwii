#include "core/missed.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "core/log.h"

#define MOD "pace"
#define LINE_BYTES 512

static const char *const part_names[LW_MISSED_PARTS] = {
	"log", "save", "server", "core", "achievements", "sound", "popup", "draw", "copy",
};

/* Appends to buf (of LINE_BYTES), cutting if full. */
static void append(char *buf, size_t *used, const char *fmt, ...) LW_PRINTF(3, 4);

static void append(char *buf, size_t *used, const char *fmt, ...)
{
	va_list ap;
	int n;

	if (*used >= LINE_BYTES - 1)
		return;
	va_start(ap, fmt);
	n = vsnprintf(buf + *used, LINE_BYTES - *used, fmt, ap);
	va_end(ap);
	if (n > 0)
		*used += (size_t)n < LINE_BYTES - *used ? (size_t)n : LINE_BYTES - 1 - *used;
}

/* Microseconds as milliseconds with one decimal, rounded. */
static void append_ms(char *buf, size_t *used, uint32_t us)
{
	unsigned long tenths = ((unsigned long)us + 50) / 100;

	append(buf, used, "%lu.%lu", tenths / 10, tenths % 10);
}

/* Milliseconds as seconds with one decimal (truncated: "at 62.3 s"). */
static void append_s(char *buf, size_t *used, uint32_t ms)
{
	append(buf, used, "%lu.%lu", (unsigned long)(ms / 1000), (unsigned long)(ms % 1000 / 100));
}

static void append_held(char *buf, size_t *used, const struct lw_missed *m)
{
	append(buf, used, "%lu more in %lu pass%s from ", m->held_misses, m->held_passes,
	       m->held_passes == 1 ? "" : "es");
	append_s(buf, used, m->held_first_ms);
	append(buf, used, " s, not detailed (the longest pass ");
	append_ms(buf, used, m->held_worst_us);
	append(buf, used, " ms)");
}

static void clear_pass(struct lw_missed *m)
{
	memset(m->part_us, 0, sizeof m->part_us);
	m->card_us = 0;
	m->marks = 0;
	m->frames = 0;
}

void lw_missed_init(struct lw_missed *m)
{
	memset(m, 0, sizeof *m);
}

void lw_missed_add(struct lw_missed *m, enum lw_missed_part part, uint32_t us)
{
	if ((unsigned)part < LW_MISSED_PARTS)
		m->part_us[part] += us;
}

void lw_missed_card(struct lw_missed *m, uint32_t us)
{
	m->card_us += us;
}

void lw_missed_mark(struct lw_missed *m, unsigned marks)
{
	m->marks |= marks;
}

void lw_missed_frames(struct lw_missed *m, unsigned frames)
{
	m->frames += frames;
}

static void log_pass(struct lw_missed *m, unsigned long missed, uint32_t pass_us, uint32_t now_ms,
                     unsigned long frame)
{
	char buf[LINE_BYTES];
	size_t used = 0;
	unsigned i;

	append(buf, &used, "missed %lu refresh%s at ", missed, missed == 1 ? "" : "es");
	append_s(buf, &used, now_ms);
	append(buf, &used, " s, frame %lu: pass ", frame);
	append_ms(buf, &used, pass_us);
	append(buf, &used, " ms =");
	for (i = 0; i < LW_MISSED_PARTS; i++) {
		append(buf, &used, "%s %s ", i ? "," : "", part_names[i]);
		append_ms(buf, &used, m->part_us[i]);
	}
	append(buf, &used, "; card writes ");
	append_ms(buf, &used, m->card_us);
	append(buf, &used, "; %u frame%s", m->frames, m->frames == 1 ? "" : "s");
	if (m->marks & LW_MISSED_NETWORK)
		append(buf, &used, "; network busy");
	if (m->marks & LW_MISSED_NEW_POPUP)
		append(buf, &used, "; new popup");
	if (m->marks & LW_MISSED_OVERLAY)
		append(buf, &used, "; overlay redrawn");
	if (m->held_misses) {
		append(buf, &used, "; before it, ");
		append_held(buf, &used, m);
		m->held_misses = m->held_passes = 0;
		m->held_worst_us = 0;
	}
	if (m->lines + 1 == LW_MISSED_MAX_LINES)
		append(buf, &used, "; the last line: later misses are only counted");
	LW_LOGI(MOD, "%s", buf);
	m->lines++;
	m->last_line_ms = now_ms;
}

void lw_missed_end(struct lw_missed *m, unsigned refreshes, uint32_t pass_us, uint32_t now_ms,
                   unsigned long frame)
{
	if (refreshes > 1) {
		unsigned long missed = refreshes - 1;

		m->misses += missed;
		if (m->lines < LW_MISSED_MAX_LINES &&
		    (m->lines == 0 || now_ms - m->last_line_ms >= LW_MISSED_LINE_MS)) {
			log_pass(m, missed, pass_us, now_ms, frame);
		} else {
			if (!m->held_misses)
				m->held_first_ms = now_ms;
			m->held_misses += missed;
			m->held_passes++;
			if (pass_us > m->held_worst_us)
				m->held_worst_us = pass_us;
		}
	}
	clear_pass(m);
}

void lw_missed_finish(struct lw_missed *m)
{
	char buf[LINE_BYTES];
	size_t used = 0;

	if (!m->held_misses)
		return;
	append(buf, &used, "missed ");
	append_held(buf, &used, m);
	LW_LOGI(MOD, "%s", buf);
	m->held_misses = m->held_passes = 0;
	m->held_worst_us = 0;
}
