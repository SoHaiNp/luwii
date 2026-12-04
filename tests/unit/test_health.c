/* Unit tests for src/core/health.c. Run by `make test`. */
#include <stdio.h>
#include <string.h>

#include "core/health.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

static void pass(struct lw_health *h, uint32_t core, uint32_t draw, uint32_t copy, unsigned frames,
                 unsigned refreshes, uint32_t pass_us)
{
	uint32_t parts[LW_MISSED_PARTS] = { 0 };

	parts[LW_MISSED_CORE] = core;
	parts[LW_MISSED_DRAW] = draw;
	parts[LW_MISSED_COPY] = copy;
	lw_health_pass(h, parts, frames, refreshes, pass_us);
}

static const struct lw_health_extra full = { 19312, 55001, 1234, "idle", 12 };

/* A second of 60 passes: the core example of health.h. */
static void test_second(void)
{
	struct lw_health h;
	char joined[512];
	int i;

	lw_health_init(&h, LW_HEALTH_OVERLAY_MS);
	CHECK(!lw_health_due(&h, 5000)); /* starts the count */
	for (i = 0; i < 59; i++)
		pass(&h, 2000, 400, 200, 1, 1, 3000);
	pass(&h, 2400, 500, 300, 1, 3, 3500); /* the longest, 2 refreshes missed */
	CHECK(!lw_health_due(&h, 5999));
	CHECK(lw_health_due(&h, 6000));
	lw_health_update(&h, 6000, &full);
	CHECK(h.count == 7);
	CHECK(strcmp(h.lines[0], "FPS 60.0   missed 2") == 0);
	CHECK(strcmp(h.lines[1], "core   2.0 ms  max  2.4") == 0);
	CHECK(strcmp(h.lines[2], "video  0.6 ms  max  0.8") == 0);
	CHECK(strcmp(h.lines[3], "pass   3.0 ms  max  3.5") == 0);
	CHECK(strcmp(h.lines[4], "free MEM1 19312 MEM2 55001 KB") == 0);
	CHECK(strcmp(h.lines[5], "heap 1234 KB used") == 0);
	CHECK(strcmp(h.lines[6], "net idle   pad 12 ms") == 0);
	for (i = 0; i < (int)h.count; i++)
		CHECK(strlen(h.lines[i]) <= LW_HEALTH_COLS);
	lw_health_join(&h, joined, sizeof joined);
	CHECK(strcmp(joined, "FPS 60.0 missed 2; core 2.0 ms max 2.4; video 0.6 ms max 0.8; "
	                     "pass 3.0 ms max 3.5; free MEM1 19312 MEM2 55001 KB; heap 1234 KB "
	                     "used; net idle pad 12 ms") == 0);

	/* The next period starts clean; nothing known from the platform: the
	 * timing lines only. */
	CHECK(!lw_health_due(&h, 6999));
	pass(&h, 1000, 0, 0, 2, 1, 1000);
	lw_health_update(&h, 7000, NULL);
	CHECK(h.count == 4);
	CHECK(strcmp(h.lines[0], "FPS 2.0   missed 0") == 0);
	CHECK(strcmp(h.lines[1], "core   1.0 ms  max  1.0") == 0);
}

/* Some of the platform's numbers missing: their parts left out. */
static void test_partial(void)
{
	struct lw_health h;
	struct lw_health_extra x = { -1, 55001, -1, NULL, 12 };

	lw_health_init(&h, LW_HEALTH_OVERLAY_MS);
	lw_health_due(&h, 0);
	lw_health_update(&h, 1000, &x);
	CHECK(h.count == 6);
	CHECK(strcmp(h.lines[0], "FPS 0.0   missed 0") == 0); /* no pass at all */
	CHECK(strcmp(h.lines[3], "pass   0.0 ms  max  0.0") == 0);
	CHECK(strcmp(h.lines[4], "free 55001 KB") == 0);
	CHECK(strcmp(h.lines[5], "pad 12 ms") == 0);
	x.link_ms = -1;
	x.network = "busy";
	lw_health_update(&h, 2000, &x);
	CHECK(strcmp(h.lines[5], "net busy") == 0);
}

/* A long period (the log's), across the clock's wrap: 5 minutes at 59.94. */
static void test_long_period(void)
{
	struct lw_health h;
	uint32_t t0 = 0xFFFFFFFFu - 1000;
	unsigned long i;

	lw_health_init(&h, LW_HEALTH_LOG_MS);
	lw_health_due(&h, t0);
	for (i = 0; i < 17982; i++)
		pass(&h, 2100, 600, 0, 1, 1, 3000);
	CHECK(!lw_health_due(&h, t0 + LW_HEALTH_LOG_MS - 1));
	CHECK(lw_health_due(&h, t0 + LW_HEALTH_LOG_MS));
	lw_health_update(&h, t0 + LW_HEALTH_LOG_MS, NULL);
	CHECK(strcmp(h.lines[0], "FPS 59.9   missed 0") == 0);
	CHECK(strcmp(h.lines[1], "core   2.1 ms  max  2.1") == 0);
}

/* Joining into a small buffer: cut, always terminated. */
static void test_join_small(void)
{
	struct lw_health h;
	char buf[12];

	lw_health_init(&h, LW_HEALTH_OVERLAY_MS);
	lw_health_due(&h, 0);
	lw_health_update(&h, 1000, &full);
	lw_health_join(&h, buf, sizeof buf);
	CHECK(strcmp(buf, "FPS 0.0 mis") == 0);
	lw_health_join(&h, buf, 1);
	CHECK(buf[0] == '\0');
}

int main(void)
{
	test_second();
	test_partial();
	test_long_period();
	test_join_small();
	if (failures) {
		fprintf(stderr, "test_health: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_health: ok\n");
	return 0;
}
