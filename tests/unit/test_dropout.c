/* Unit tests for src/core/dropout.c. Run by `make test`. */
#include <stdio.h>
#include <string.h>

#include "core/dropout.h"
#include "core/log.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

#define MAX_LINES 200

static char lines[MAX_LINES][512];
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

/* n unreadable polls from t, 17 ms apart, then one readable. */
static uint32_t run(struct lw_dropout *d, uint32_t t, unsigned n, const char *what, bool busy)
{
	unsigned i;

	for (i = 0; i < n; i++, t += 17)
		lw_dropout_poll(d, false, what, busy && i == 1, t);
	lw_dropout_poll(d, true, NULL, false, t);
	return t;
}

/* Always readable: no line until the summary, which says so. */
static void test_clean(void)
{
	struct lw_dropout d;
	uint32_t t;

	reset_log();
	lw_dropout_init(&d, "Wii Remote 1");
	for (t = 0; t < 100000; t += 17)
		lw_dropout_poll(&d, true, NULL, true, t);
	CHECK(line_count == 0);
	lw_dropout_finish(&d);
	CHECK(line_count == 1);
	CHECK(has(0, "[pad ] I Wii Remote 1: no dropouts; 0 blips of one poll"));
	lw_dropout_finish(&d); /* once */
	CHECK(line_count == 1);
}

/* A run: one line when the controller reads again, with what its first
 * poll saw, the network mark from any of its polls; a blip is only
 * counted; the summary adds them up. */
static void test_run_and_blip(void)
{
	struct lw_dropout d;

	reset_log();
	lw_dropout_init(&d, "Wii Remote 1");
	run(&d, 451234, 12, "not ready", true);
	CHECK(line_count == 1);
	CHECK(has(0, "[pad ] I Wii Remote 1 not readable for 12 polls (204 ms) from 451.2 s: "
	             "not ready; network busy"));
	run(&d, 460000, 1, "no controller", false); /* a blip */
	CHECK(line_count == 1);
	run(&d, 470000, 2, "expansion gone (was Classic Controller)", false);
	CHECK(line_count == 2);
	CHECK(has(1, "not readable for 2 polls (34 ms) from 470.0 s: expansion gone (was Classic "
	             "Controller)"));
	CHECK(!has(1, "network"));
	lw_dropout_finish(&d);
	CHECK(has(2, "Wii Remote 1: 2 dropouts, the longest 204 ms; 1 blip of one poll"));
}

/* Disconnected for good: the run is forgotten, nothing counted. */
static void test_cancel(void)
{
	struct lw_dropout d;
	uint32_t t;

	reset_log();
	lw_dropout_init(&d, "Wii Remote 1");
	for (t = 1000; t < 1600; t += 17)
		lw_dropout_poll(&d, false, "no controller", false, t);
	lw_dropout_cancel(&d);
	lw_dropout_poll(&d, true, NULL, false, 200000); /* connected again later */
	CHECK(line_count == 0);
	lw_dropout_finish(&d);
	CHECK(has(0, "no dropouts; 0 blips"));
}

/* A burst: one line a second; the runs between are counted into the next
 * line, with the longest; held at the end, into the summary. */
static void test_burst(void)
{
	struct lw_dropout d;
	uint32_t t = 5000;
	int i;

	reset_log();
	lw_dropout_init(&d, "Wii Remote 1");
	t = run(&d, t, 3, "not ready", false); /* logged */
	for (i = 0; i < 4; i++)                /* within the second: held */
		t = run(&d, t + 100, i == 2 ? 9 : 3, "not ready", false);
	CHECK(line_count == 1);
	run(&d, 6100, 2, "not ready", false); /* a second later: logged */
	CHECK(line_count == 2);
	CHECK(has(1, "not readable for 2 polls (34 ms) from 6.1 s: not ready; before it, 4 more "
	             "from 5.1 s, not detailed (the longest 153 ms)"));
	run(&d, 6200, 4, "not ready", false); /* held to the end */
	lw_dropout_finish(&d);
	CHECK(line_count == 3);
	CHECK(has(2, "Wii Remote 1: 7 dropouts, the longest 153 ms; 0 blips of one poll; 1 more "
	             "from 6.2 s, not detailed (the longest 68 ms)"));
}

/* A long bad session: LW_DROPOUT_MAX_LINES lines, the last saying so. */
static void test_max_lines(void)
{
	struct lw_dropout d;
	unsigned i;

	reset_log();
	lw_dropout_init(&d, "Wii Remote 1");
	for (i = 0; i < LW_DROPOUT_MAX_LINES + 10; i++)
		run(&d, i * LW_DROPOUT_LINE_MS, 2, "not ready", false);
	CHECK(line_count == LW_DROPOUT_MAX_LINES);
	CHECK(has(LW_DROPOUT_MAX_LINES - 1, "; the last line: later dropouts are only counted"));
	CHECK(!has(LW_DROPOUT_MAX_LINES - 2, "the last line"));
	lw_dropout_finish(&d);
	CHECK(has(LW_DROPOUT_MAX_LINES, "110 dropouts, the longest 34 ms; 0 blips of one poll; 10 more"));
}

/* The clock wrapping (after ~49 days) does not break the duration. */
static void test_clock_wrap(void)
{
	struct lw_dropout d;

	reset_log();
	lw_dropout_init(&d, "Wii Remote 1");
	run(&d, 0xfffffff0u, 3, "not ready", false);
	CHECK(has(0, "not readable for 3 polls (51 ms)"));
}

int main(void)
{
	test_clean();
	test_run_and_blip();
	test_cancel();
	test_burst();
	test_max_lines();
	test_clock_wrap();
	if (failures) {
		fprintf(stderr, "test_dropout: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_dropout: ok\n");
	return 0;
}
