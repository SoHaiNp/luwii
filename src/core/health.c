/* The health overlay's text: see health.h. */
#include "core/health.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "core/log.h" /* LW_PRINTF */

void lw_health_init(struct lw_health *h, uint32_t period_ms)
{
	memset(h, 0, sizeof *h);
	h->period_ms = period_ms;
}

void lw_health_pass(struct lw_health *h, const uint32_t part_us[LW_MISSED_PARTS],
                    unsigned frames, unsigned refreshes, uint32_t pass_us)
{
	uint32_t core = part_us[LW_MISSED_CORE];
	uint32_t video = part_us[LW_MISSED_DRAW] + part_us[LW_MISSED_COPY];

	h->frames += frames;
	h->passes++;
	h->misses += refreshes > 1 ? refreshes - 1 : 0;
	h->core_us += core;
	h->video_us += video;
	h->pass_us += pass_us;
	if (core > h->core_max_us)
		h->core_max_us = core;
	if (video > h->video_max_us)
		h->video_max_us = video;
	if (pass_us > h->pass_max_us)
		h->pass_max_us = pass_us;
}

bool lw_health_due(struct lw_health *h, uint32_t now_ms)
{
	if (!h->started) {
		h->started = true;
		h->period_start_ms = now_ms;
		return false;
	}
	return now_ms - h->period_start_ms >= h->period_ms;
}

/* Adds a line, cut at LW_HEALTH_COLS characters. */
static void line(struct lw_health *h, const char *fmt, ...) LW_PRINTF(2, 3);

static void line(struct lw_health *h, const char *fmt, ...)
{
	char tmp[128];
	va_list ap;

	if (h->count >= LW_HEALTH_LINES)
		return;
	va_start(ap, fmt);
	vsnprintf(tmp, sizeof tmp, fmt, ap);
	va_end(ap);
	tmp[LW_HEALTH_COLS] = '\0';
	memcpy(h->lines[h->count++], tmp, strlen(tmp) + 1); /* at most LW_HEALTH_COLS + 1 */
}

/* "  2.1" from microseconds: milliseconds, one decimal, rounded. */
static void ms(char *buf, size_t size, uint64_t us)
{
	unsigned long tenths = (unsigned long)((us + 50) / 100);

	snprintf(buf, size, "%3lu.%lu", tenths / 10, tenths % 10);
}

static void timing(struct lw_health *h, const char *name, uint64_t sum, uint32_t max)
{
	char avg[48], top[48];

	ms(avg, sizeof avg, h->passes ? sum / h->passes : 0);
	ms(top, sizeof top, max);
	line(h, "%-5s%s ms  max%s", name, avg, top);
}

void lw_health_update(struct lw_health *h, uint32_t now_ms, const struct lw_health_extra *x)
{
	uint32_t elapsed = now_ms - h->period_start_ms;
	unsigned long tenths = elapsed ? (h->frames * 10000ul + elapsed / 2) / elapsed : 0;
	h->count = 0;
	line(h, "FPS %lu.%lu   missed %lu", tenths / 10, tenths % 10, h->misses);
	timing(h, "core", h->core_us, h->core_max_us);
	timing(h, "video", h->video_us, h->video_max_us);
	timing(h, "pass", h->pass_us, h->pass_max_us);
	if (x && x->mem1_free_kb >= 0 && x->mem2_free_kb >= 0)
		line(h, "free MEM1 %ld MEM2 %ld KB", x->mem1_free_kb, x->mem2_free_kb);
	else if (x && (x->mem1_free_kb >= 0 || x->mem2_free_kb >= 0))
		line(h, "free %ld KB", x->mem1_free_kb >= 0 ? x->mem1_free_kb : x->mem2_free_kb);
	if (x && x->heap_used_kb >= 0)
		line(h, "heap %ld KB used", x->heap_used_kb);
	if (x && (x->network || x->link_ms >= 0)) {
		char net[48] = "", pad[48] = "";

		if (x->network)
			snprintf(net, sizeof net, "net %.20s", x->network);
		if (x->link_ms >= 0)
			snprintf(pad, sizeof pad, "pad %ld ms", x->link_ms);
		line(h, "%s%s%s", net, net[0] && pad[0] ? "   " : "", pad);
	}

	h->period_start_ms = now_ms;
	h->frames = h->passes = h->misses = 0;
	h->core_us = h->video_us = h->pass_us = 0;
	h->core_max_us = h->video_max_us = h->pass_max_us = 0;
}

void lw_health_join(const struct lw_health *h, char *buf, size_t size)
{
	size_t used = 0;
	unsigned i;

	if (!size)
		return;
	buf[0] = '\0';
	for (i = 0; i < h->count; i++) {
		const char *p = h->lines[i];

		if (i) {
			if (used + 3 >= size)
				break; /* no room for "; " and a character */
			buf[used++] = ';';
			buf[used++] = ' ';
		}
		for (; *p && used + 1 < size; p++) {
			if (*p == ' ' && (used == 0 || buf[used - 1] == ' '))
				continue;
			buf[used++] = *p;
		}
		if (used && buf[used - 1] == ' ')
			used--;
	}
	buf[used] = '\0';
}
