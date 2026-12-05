/* Unit tests for src/core/missed.c. Run by `make test`. */
#include <stdio.h>
#include <string.h>

#include "core/log.h"
#include "core/missed.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

#define MAX_LINES 300

static char lines[MAX_LINES][1024];
static int line_count;

static void sink(void *user, const char *line)
{
	(void)user;
	if (line_count < MAX_LINES)
		snprintf(lines[line_count], sizeof lines[0], "%s", line);
	line_count++;
}

static void reset_log(void)
{
	lw_log_init(NULL, sink, NULL);
	line_count = 0;
}

static int has(int i, const char *text)
{
	return i < line_count && i < MAX_LINES && strstr(lines[i], text) != NULL;
}

/* On time: nothing logged, nothing counted, whatever the parts took. */
static void test_on_time(void)
{
	struct lw_missed m;
	int i;

	reset_log();
	lw_missed_init(&m);
	for (i = 0; i < 1000; i++) {
		lw_missed_add(&m, LW_MISSED_CORE, 9000);
		lw_missed_mark(&m, LW_MISSED_NETWORK);
		lw_missed_end(&m, 1, 15000, (uint32_t)i * 17, (unsigned long)i);
	}
	lw_missed_end(&m, 0, 15000, 20000, 1000); /* 0 counts as 1 */
	lw_missed_finish(&m);
	CHECK(line_count == 0);
	CHECK(m.misses == 0);
}

/* One miss: one line with the time, the frame, every part, the card
 * writes, the frames and the marks. */
static void test_one_line(void)
{
	struct lw_missed m;

	reset_log();
	lw_missed_init(&m);
	lw_missed_add(&m, LW_MISSED_LOG, 12150);
	lw_missed_add(&m, LW_MISSED_SERVER, 120);
	lw_missed_add(&m, LW_MISSED_CORE, 3000);
	lw_missed_add(&m, LW_MISSED_CORE, 3100); /* two frames: added up */
	lw_missed_add(&m, LW_MISSED_ACHIEVEMENTS, 249);
	lw_missed_add(&m, LW_MISSED_SOUND, 450);
	lw_missed_add(&m, LW_MISSED_DRAW, 1900);
	lw_missed_add(&m, LW_MISSED_COPY, 300);
	lw_missed_card(&m, 11000);
	lw_missed_frames(&m, 2);
	lw_missed_mark(&m, LW_MISSED_NETWORK | LW_MISSED_NEW_POPUP | LW_MISSED_OVERLAY);
	lw_missed_end(&m, 2, 21269, 62345, 3712);
	CHECK(line_count == 1);
	CHECK(has(0, "[pace] I missed 1 refresh at 62.3 s, frame 3712: pass 21.3 ms = "
	             "log 12.2, save 0.0, server 0.1, core 6.1, achievements 0.2, sound 0.5, popup 0.0, "
	             "draw 1.9, copy 0.3; card writes 11.0; 2 frames; network busy; new popup; "
	             "overlay redrawn"));
	CHECK(m.misses == 1);

	/* The next pass starts clean. */
	lw_missed_end(&m, 3, 40000, 64000, 3713);
	CHECK(line_count == 2);
	CHECK(has(1, "missed 2 refreshes at 64.0 s, frame 3713: pass 40.0 ms = log 0.0,"));
	CHECK(has(1, "copy 0.0; card writes 0.0; 0 frames"));
	CHECK(!has(1, "network") && !has(1, "popup;") && !has(1, "new popup") && !has(1, "overlay"));
	CHECK(m.misses == 3);
	lw_missed_finish(&m); /* nothing held: nothing more */
	CHECK(line_count == 2);
}

/* A part given several times is added up; an unknown part is ignored. */
static void test_parts(void)
{
	struct lw_missed m;

	reset_log();
	lw_missed_init(&m);
	lw_missed_add(&m, LW_MISSED_COPY, 999);
	lw_missed_add(&m, LW_MISSED_COPY, 1);
	lw_missed_add(&m, LW_MISSED_PARTS, 5000);
	lw_missed_end(&m, 2, 1000, 1000, 1);
	CHECK(has(0, "pass 1.0 ms = log 0.0, save 0.0, server 0.0, core 0.0, achievements 0.0, "
	             "sound 0.0, popup 0.0, draw 0.0, copy 1.0; card writes 0.0; 0 frames"));
}

/* A burst: one line per second at most; the misses in between are
 * counted into the next line, with the longest pass. */
static void test_burst(void)
{
	struct lw_missed m;
	uint32_t t;

	reset_log();
	lw_missed_init(&m);
	lw_missed_end(&m, 2, 20000, 5000, 300); /* logged */
	for (t = 5100; t < 6000; t += 100)      /* 9 passes, 18 misses: held */
		lw_missed_end(&m, 3, t == 5500 ? 52000 : 35000, t, 301);
	CHECK(line_count == 1);
	CHECK(m.misses == 19);
	lw_missed_end(&m, 1, 15000, 6000, 310); /* on time: still held */
	CHECK(line_count == 1);
	lw_missed_end(&m, 2, 18000, 6000, 311); /* a second later: logged */
	CHECK(line_count == 2);
	CHECK(has(1, "missed 1 refresh at 6.0 s, frame 311:"));
	CHECK(has(1, "; before it, 18 more in 9 passes from 5.1 s, not detailed "
	             "(the longest pass 52.0 ms)"));
	CHECK(m.misses == 20);
	lw_missed_finish(&m); /* the held ones went into that line */
	CHECK(line_count == 2);

	/* Held at the end: the finish line. */
	lw_missed_end(&m, 2, 17000, 6500, 340);
	lw_missed_finish(&m);
	CHECK(line_count == 3);
	CHECK(has(2, "[pace] I missed 1 more in 1 pass from 6.5 s, not detailed "
	             "(the longest pass 17.0 ms)"));
	lw_missed_finish(&m); /* only once */
	CHECK(line_count == 3);
}

/* The clock wrapping (after ~49 days) does not stop the lines. */
static void test_clock_wrap(void)
{
	struct lw_missed m;

	reset_log();
	lw_missed_init(&m);
	lw_missed_end(&m, 2, 20000, 0xffffff00u, 1);
	lw_missed_end(&m, 2, 20000, 1000, 2); /* 1256 ms later */
	CHECK(line_count == 2);
}

/* A long bad session: LW_MISSED_MAX_LINES lines, the last one saying so;
 * after that only counted, and summed up at the finish. */
static void test_max_lines(void)
{
	struct lw_missed m;
	unsigned i;

	reset_log();
	lw_missed_init(&m);
	for (i = 0; i < LW_MISSED_MAX_LINES + 50; i++)
		lw_missed_end(&m, 2, 20000, i * LW_MISSED_LINE_MS, i);
	CHECK(line_count == LW_MISSED_MAX_LINES);
	CHECK(has(LW_MISSED_MAX_LINES - 1, "; the last line: later misses are only counted"));
	CHECK(!has(LW_MISSED_MAX_LINES - 2, "the last line"));
	CHECK(m.misses == LW_MISSED_MAX_LINES + 50);
	lw_missed_finish(&m);
	CHECK(line_count == LW_MISSED_MAX_LINES + 1);
	CHECK(has(LW_MISSED_MAX_LINES, "missed 50 more in 50 passes from 200.0 s"));
}

/* Only info lines: muted with the module's level. */
static void test_muted(void)
{
	struct lw_missed m;

	reset_log();
	CHECK(lw_log_set_levels("pace=warn"));
	lw_missed_init(&m);
	lw_missed_end(&m, 2, 20000, 1000, 1);
	CHECK(line_count == 0);
	CHECK(m.misses == 1);
}

int main(void)
{
	test_on_time();
	test_one_line();
	test_parts();
	test_burst();
	test_clock_wrap();
	test_max_lines();
	test_muted();
	if (failures) {
		fprintf(stderr, "test_missed: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_missed: ok\n");
	return 0;
}
