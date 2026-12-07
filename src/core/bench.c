/* The benchmark bench (#18): see bench.h. */
#include "core/bench.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libretro/libretro.h"

static const char *const part_names[LW_BENCH_PARTS] = { "core", "picture", "sound", "pass" };

bool lw_bench_init(struct lw_bench *b, size_t frames)
{
	size_t i;

	memset(b, 0, sizeof *b);
	if (frames == 0 || frames > LW_BENCH_MAX_FRAMES)
		return false;
	for (i = 0; i < LW_BENCH_PARTS; i++) {
		b->us[i] = malloc(frames * sizeof *b->us[i]);
		if (!b->us[i]) {
			lw_bench_free(b);
			return false;
		}
	}
	b->cap = frames;
	return true;
}

void lw_bench_free(struct lw_bench *b)
{
	size_t i;

	for (i = 0; i < LW_BENCH_PARTS; i++)
		free(b->us[i]);
	memset(b, 0, sizeof *b);
}

void lw_bench_add(struct lw_bench *b, const uint32_t us[LW_BENCH_PARTS])
{
	size_t i;

	if (b->n >= b->cap)
		return;
	for (i = 0; i < LW_BENCH_PARTS; i++)
		b->us[i][b->n] = us[i];
	b->n++;
}

static int compare_u32(const void *x, const void *y)
{
	uint32_t a = *(const uint32_t *)x, b = *(const uint32_t *)y;

	return a < b ? -1 : a > b;
}

/* The nearest-rank percentile of sorted[0..n): the smallest time with at
 * least pct percent of the frames at or under it. */
static uint32_t rank(const uint32_t *sorted, size_t n, unsigned pct)
{
	size_t k = ((uint64_t)n * pct + 99) / 100; /* ceil(n * pct / 100) */

	return sorted[k ? k - 1 : 0];
}

void lw_bench_summarize(struct lw_bench *b, uint32_t budget_us, struct lw_bench_summary *out)
{
	size_t i, f;

	memset(out, 0, sizeof *out);
	out->frames = b->n;
	out->budget_us = budget_us;
	if (b->n == 0)
		return;
	for (f = 0; f < b->n; f++)
		out->over_budget += b->us[LW_BENCH_PASS][f] > budget_us;
	for (i = 0; i < LW_BENCH_PARTS; i++) {
		uint64_t sum = 0;

		for (f = 0; f < b->n; f++)
			sum += b->us[i][f];
		if (i == LW_BENCH_PASS)
			out->total_us = sum;
		qsort(b->us[i], b->n, sizeof *b->us[i], compare_u32);
		out->part[i].average = (uint32_t)((sum + b->n / 2) / b->n);
		out->part[i].median = rank(b->us[i], b->n, 50);
		out->part[i].p99 = rank(b->us[i], b->n, 99);
		out->part[i].worst = b->us[i][b->n - 1];
	}
}

/* printf into out at *n; false once it no longer fits (out stays a string). */
static bool put(char *out, size_t size, size_t *n, const char *fmt, ...)
{
	va_list ap;
	int w;

	if (*n >= size)
		return false;
	va_start(ap, fmt);
	w = vsnprintf(out + *n, size - *n, fmt, ap);
	va_end(ap);
	if (w < 0 || (size_t)w >= size - *n) {
		*n = size;
		return false;
	}
	*n += (size_t)w;
	return true;
}

static const char *or_unknown(const char *s)
{
	return s && *s ? s : "unknown";
}

/* Microseconds as milliseconds, "16.683". */
#define MS(us) (unsigned long)((us) / 1000), (unsigned long)((us) % 1000)

bool lw_bench_report(const struct lw_bench_summary *s, const struct lw_bench_info *info,
                     char *out, size_t size)
{
	size_t n = 0, i;
	bool ok = true;

	if (size == 0)
		return false;
	out[0] = '\0';
	/* "name: value" lines, one fact each (tools/bench-table.py reads them),
	 * then the table. */
	ok = ok && put(out, size, &n, "LuWii benchmark (#18)\n");
	ok = ok && put(out, size, &n, "build: %s\n", or_unknown(info->build));
	ok = ok && put(out, size, &n, "platform: %s\n", or_unknown(info->platform));
	ok = ok && put(out, size, &n, "core: %s\n", or_unknown(info->core));
	ok = ok && put(out, size, &n, "game: %s\n", or_unknown(info->game));
	ok = ok && put(out, size, &n, "game bytes: %lu\n", (unsigned long)info->game_bytes);
	ok = ok && put(out, size, &n, "game crc32: %08lx\n", (unsigned long)info->game_crc32);
	ok = ok && put(out, size, &n, "input: %s\n", info->keys && *info->keys ? info->keys : "none");
	ok = ok && put(out, size, &n, "frames: %lu\n", (unsigned long)s->frames);
	ok = ok && put(out, size, &n, "core rate: %.4f fps\n", info->core_fps);
	ok = ok && put(out, size, &n, "tv refresh: %.2f Hz\n", info->refresh_hz);
	ok = ok && put(out, size, &n, "budget: %lu.%03lu ms\n", MS(s->budget_us));
	ok = ok && put(out, size, &n, "passes over budget: %lu\n", (unsigned long)s->over_budget);
	ok = ok && put(out, size, &n, "total: %lu.%03lu s\n", MS(s->total_us / 1000));
	if (s->total_us)
		ok = ok && put(out, size, &n, "passes per second: %.1f\n",
		               (double)s->frames * 1e6 / (double)s->total_us);
	if (info->frame_hashed)
		ok = ok && put(out, size, &n, "last frame: %016llx %ux%u\n",
		               (unsigned long long)info->frame_hash, info->frame_width,
		               info->frame_height);
	else
		ok = ok && put(out, size, &n, "last frame: none\n");
	if (info->mem1_free_kb >= 0)
		ok = ok && put(out, size, &n, "mem1 free: %ld KB\n", info->mem1_free_kb);
	if (info->mem2_free_kb >= 0)
		ok = ok && put(out, size, &n, "mem2 free: %ld KB\n", info->mem2_free_kb);
	if (info->code_data_kb >= 0)
		ok = ok && put(out, size, &n, "program code and data: %ld KB\n", info->code_data_kb);
	if (info->bss_kb >= 0)
		ok = ok && put(out, size, &n, "program bss: %ld KB\n", info->bss_kb);
	ok = ok && put(out, size, &n, "\n%-8s %9s %9s %9s %9s  (ms)\n", "part", "average", "median",
	               "p99", "worst");
	for (i = 0; i < LW_BENCH_PARTS && ok; i++) {
		const struct lw_bench_stats *p = &s->part[i];

		ok = put(out, size, &n, "%-8s %5lu.%03lu %5lu.%03lu %5lu.%03lu %5lu.%03lu\n",
		         part_names[i], MS(p->average), MS(p->median), MS(p->p99), MS(p->worst));
	}
	return ok;
}

static bool fat_refuses(char c)
{
	return (unsigned char)c < 0x20 || c == 0x7f || strchr("\\/:*?\"<>|", c) != NULL;
}

bool lw_bench_file_name(const char *core, const char *game, unsigned n, char *out, size_t size)
{
	char core_part[32], game_part[128];
	const char *dot = strrchr(game, '.');
	size_t len = dot && dot != game ? (size_t)(dot - game) : strlen(game), i, k = 0;
	int w;

	for (i = 0; core && core[i] && k + 1 < sizeof core_part; i++) {
		char c = core[i];

		if (c >= 'A' && c <= 'Z')
			c = (char)(c - 'A' + 'a');
		if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
			core_part[k++] = c;
	}
	if (k == 0)
		memcpy(core_part, "core", k = 4);
	core_part[k] = '\0';
	if (len >= sizeof game_part)
		len = sizeof game_part - 1;
	for (i = 0; i < len; i++)
		game_part[i] = fat_refuses(game[i]) ? '_' : game[i];
	game_part[len] = '\0';
	if (len == 0)
		memcpy(game_part, "game", 5);
	w = snprintf(out, size, "%s-%s-%u.txt", core_part, game_part, n);
	return w > 0 && (size_t)w < size;
}

static const struct {
	const char *word;
	unsigned id;
} buttons[] = {
	{ "up", RETRO_DEVICE_ID_JOYPAD_UP },       { "down", RETRO_DEVICE_ID_JOYPAD_DOWN },
	{ "left", RETRO_DEVICE_ID_JOYPAD_LEFT },   { "right", RETRO_DEVICE_ID_JOYPAD_RIGHT },
	{ "a", RETRO_DEVICE_ID_JOYPAD_A },         { "b", RETRO_DEVICE_ID_JOYPAD_B },
	{ "x", RETRO_DEVICE_ID_JOYPAD_X },         { "y", RETRO_DEVICE_ID_JOYPAD_Y },
	{ "l", RETRO_DEVICE_ID_JOYPAD_L },         { "r", RETRO_DEVICE_ID_JOYPAD_R },
	{ "l2", RETRO_DEVICE_ID_JOYPAD_L2 },       { "r2", RETRO_DEVICE_ID_JOYPAD_R2 },
	{ "start", RETRO_DEVICE_ID_JOYPAD_START }, { "select", RETRO_DEVICE_ID_JOYPAD_SELECT },
};

/* A frame number at *p, up to end; false if none or too large. */
static bool number(const char **p, const char *end, unsigned long *out)
{
	unsigned long v = 0;
	const char *s = *p;

	if (s == end || *s < '0' || *s > '9')
		return false;
	while (s < end && *s >= '0' && *s <= '9') {
		if (v > (LW_BENCH_MAX_FRAMES * 10ul))
			return false;
		v = v * 10 + (unsigned long)(*s - '0');
		s++;
	}
	*p = s;
	*out = v;
	return true;
}

/* "a+b+start" in [p, end). */
static bool button_set(const char *p, const char *end, unsigned *out)
{
	*out = 0;
	if (p == end)
		return false;
	while (p < end) {
		const char *plus = memchr(p, '+', (size_t)(end - p));
		size_t len = (size_t)((plus ? plus : end) - p), i;
		bool known = false;

		for (i = 0; i < sizeof buttons / sizeof buttons[0]; i++) {
			if (strlen(buttons[i].word) == len && memcmp(p, buttons[i].word, len) == 0) {
				*out |= 1u << buttons[i].id;
				known = true;
				break;
			}
		}
		if (!known)
			return false;
		if (!plus)
			break;
		p = plus + 1;
		if (p == end)
			return false; /* a trailing '+' */
	}
	return true;
}

bool lw_bench_keys_parse(const char *spec, struct lw_bench_keys *out)
{
	const char *p = spec;

	memset(out, 0, sizeof *out);
	if (!spec || !*spec)
		return false;
	for (;;) {
		const char *comma = strchr(p, ',');
		const char *end = comma ? comma : p + strlen(p);
		unsigned long first, last;
		unsigned set;

		if (out->n == LW_BENCH_KEYS_MAX || !number(&p, end, &first))
			return false;
		last = first + LW_BENCH_TAP_FRAMES - 1;
		if (p < end && *p == '-') {
			p++;
			if (!number(&p, end, &last) || last < first)
				return false;
		}
		if (p == end || *p != ':')
			return false;
		p++;
		if (!button_set(p, end, &set))
			return false;
		out->press[out->n].first = first;
		out->press[out->n].last = last;
		out->press[out->n].buttons = set;
		out->n++;
		if (!comma)
			return true;
		p = comma + 1;
		if (!*p)
			return false; /* a trailing comma */
	}
}

int16_t lw_bench_keys_state(const struct lw_bench_keys *k, unsigned long frame, unsigned port,
                            unsigned device, unsigned id)
{
	unsigned held;

	if (port != 0 || (device & RETRO_DEVICE_MASK) != RETRO_DEVICE_JOYPAD)
		return 0;
	held = lw_bench_keys_at(k, frame);
	if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
		return (int16_t)held;
	return id < 16 ? (int16_t)((held >> id) & 1) : 0;
}

unsigned lw_bench_keys_at(const struct lw_bench_keys *k, unsigned long frame)
{
	unsigned held = 0;
	size_t i;

	for (i = 0; i < k->n; i++)
		if (frame >= k->press[i].first && frame <= k->press[i].last)
			held |= k->press[i].buttons;
	return held;
}
