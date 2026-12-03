/* Unit tests for src/core/pace.c. Run by `make test`. */
#include <math.h>
#include <stdio.h>

#include "core/pace.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

#define GB_FPS 59.7275
#define NTSC_HZ 59.94
#define GB_RATE 32768.0

static int near(double a, double b, double tolerance)
{
	return fabs(a - b) <= tolerance;
}

static void test_init(void)
{
	struct lw_pace p;

	CHECK(!lw_pace_init(&p, 0, NTSC_HZ));
	CHECK(!lw_pace_init(&p, GB_FPS, 0));
	CHECK(!lw_pace_init(&p, GB_FPS, -1));
	CHECK(!lw_pace_init(&p, NAN, NTSC_HZ));
	CHECK(lw_pace_init(&p, GB_FPS, NTSC_HZ) && p.locked);
	CHECK(lw_pace_init(&p, GB_FPS, 60.0) && p.locked);
	CHECK(lw_pace_init(&p, GB_FPS, 50.0) && !p.locked);
	/* The edges of the locked range. */
	CHECK(lw_pace_init(&p, 61.0, 60.0) && p.locked);   /* +1.7% */
	CHECK(lw_pace_init(&p, 61.5, 60.0) && !p.locked);  /* +2.5% */
	CHECK(lw_pace_init(&p, 58.9, 60.0) && p.locked);   /* -1.8% */
	CHECK(lw_pace_init(&p, 58.5, 60.0) && !p.locked);  /* -2.5% */
}

/* Locked: one frame per refresh, always. */
static void test_locked(void)
{
	struct lw_pace p;
	int i, ok = 1;

	lw_pace_init(&p, GB_FPS, NTSC_HZ);
	for (i = 0; i < 10000; i++)
		ok &= lw_pace_frames(&p, 1) == 1;
	CHECK(ok);
}

/* Free at 50 Hz: over a long run, the game's own frame rate, never more
 * than 2 frames per refresh, never a refresh without a frame. */
static void test_free_50hz(void)
{
	struct lw_pace p;
	unsigned long total = 0, twos = 0, zeros = 0;
	int i, refreshes = 50 * 600; /* ten minutes */

	lw_pace_init(&p, GB_FPS, 50.0);
	for (i = 0; i < refreshes; i++) {
		unsigned n = lw_pace_frames(&p, 1);
		total += n;
		twos += n == 2;
		zeros += n == 0;
		CHECK(n <= LW_PACE_MAX_FRAMES);
	}
	CHECK(near((double)total, GB_FPS * 600, 1.0));
	CHECK(zeros == 0);
	CHECK(twos > 0);
}

/* Free, display faster than the game (a 50 fps core on 60 Hz): some
 * refreshes run nothing (the last picture stays). */
static void test_free_faster_display(void)
{
	struct lw_pace p;
	unsigned long total = 0, zeros = 0;
	int i;

	lw_pace_init(&p, 50.0, 60.0);
	for (i = 0; i < 6000; i++) {
		unsigned n = lw_pace_frames(&p, 1);
		total += n;
		zeros += n == 0;
	}
	CHECK(near((double)total, 5000, 1.0));
	CHECK(zeros > 0);
}

/* Behind by many frames: at most 2 run, 3 (and the fraction) are kept
 * as owed, the rest is forgotten. */
static void test_no_catch_up(void)
{
	struct lw_pace p;

	lw_pace_init(&p, GB_FPS, 50.0);
	p.due = 10.25;
	CHECK(lw_pace_frames(&p, 1) == 2);
	/* 10.25 + 1.19455 -> kept 3 + 0.44455, ran 2: 1.44455 left. */
	CHECK(near(p.due, 0.25 + GB_FPS / 50.0, 1e-9));
}

/* Free at 50 Hz with every third refresh missed: the game time of the
 * missed refreshes is run on the next one, so the game keeps its speed;
 * locked, a missed refresh is not made up. */
static void test_missed_refreshes(void)
{
	struct lw_pace p;
	unsigned long total = 0;
	unsigned refreshes = 0;
	int i;

	lw_pace_init(&p, GB_FPS, 50.0);
	for (i = 0; refreshes < 50 * 600; i++) { /* ten minutes: 1, 1, 2, 1, 1, 2... */
		unsigned passed = i % 3 == 2 ? 2 : 1;
		unsigned n = lw_pace_frames(&p, passed);
		total += n;
		refreshes += passed;
		CHECK(n <= LW_PACE_MAX_FRAMES);
	}
	CHECK(near((double)total, GB_FPS * 600, 1.0));
	/* Zero counts as one. */
	lw_pace_init(&p, GB_FPS, 50.0);
	p.due = 0.9;
	CHECK(lw_pace_frames(&p, 0) == 2);
	lw_pace_init(&p, GB_FPS, NTSC_HZ);
	CHECK(lw_pace_frames(&p, 3) == 1);
}

static void test_audio_rate(void)
{
	struct lw_pace p;
	double speed_up = NTSC_HZ / GB_FPS;

	lw_pace_init(&p, GB_FPS, NTSC_HZ);
	/* On target: the core's rate times the speed-up (0.36%). */
	CHECK(near(lw_pace_audio_rate(&p, GB_RATE, 2048, 2048), GB_RATE * speed_up, 1e-6));
	/* Fuller than the target: plays faster; emptier: slower. */
	CHECK(lw_pace_audio_rate(&p, GB_RATE, 3000, 2048) > GB_RATE * speed_up);
	CHECK(lw_pace_audio_rate(&p, GB_RATE, 1000, 2048) < GB_RATE * speed_up);
	/* Never more than 0.5% either way, however far off. */
	CHECK(near(lw_pace_audio_rate(&p, GB_RATE, 1000000, 2048), GB_RATE * speed_up * 1.005, 1e-6));
	CHECK(near(lw_pace_audio_rate(&p, GB_RATE, 0, 2048), GB_RATE * speed_up * 0.995, 1e-6));
	/* Free: no speed-up. */
	lw_pace_init(&p, GB_FPS, 50.0);
	CHECK(near(lw_pace_audio_rate(&p, GB_RATE, 2048, 2048), GB_RATE, 1e-6));
	CHECK(near(lw_pace_audio_rate(&p, GB_RATE, 0, 0), GB_RATE, 1e-6));
}

/* The loop the Wii runs: the device drains at the rate we set, the game
 * fills at its speed. With the nudge, the fill settles near the target
 * however far the device's real clock is from what we think (here 0.3%
 * off); without it, the fill would drift away. */
static void test_closed_loop(void)
{
	struct lw_pace p;
	double fill = 1000, device_error = 1.003, produced = GB_RATE / GB_FPS;
	size_t target = 2048;
	int i;

	lw_pace_init(&p, GB_FPS, NTSC_HZ);
	for (i = 0; i < 60 * 600; i++) { /* ten minutes of refreshes */
		double rate = lw_pace_audio_rate(&p, GB_RATE, (size_t)fill, target);
		fill += produced - rate * device_error / NTSC_HZ;
		if (fill < 0)
			fill = 0;
	}
	CHECK(fill > target * 0.25 && fill < target * 1.75);
	/* Control: the same loop without the nudge runs dry. */
	fill = 1000;
	for (i = 0; i < 60 * 600; i++) {
		fill += produced - GB_RATE * (NTSC_HZ / GB_FPS) * device_error / NTSC_HZ;
		if (fill < 0)
			fill = 0;
	}
	CHECK(fill == 0);
}

int main(void)
{
	test_init();
	test_locked();
	test_free_50hz();
	test_free_faster_display();
	test_no_catch_up();
	test_missed_refreshes();
	test_audio_rate();
	test_closed_loop();
	if (failures) {
		printf("FAIL pace: %d checks failed\n", failures);
		return 1;
	}
	printf("PASS pace\n");
	return 0;
}
