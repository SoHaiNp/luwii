/* Unit tests for src/core/audio_ring.c. Run by `make test`. */
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "core/audio_ring.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

/* Fills n stereo frames with L = base + i, R = -(base + i). */
static void make_frames(int16_t *buf, size_t n, int base)
{
	size_t i;

	for (i = 0; i < n; i++) {
		buf[2 * i] = (int16_t)(base + (int)i);
		buf[2 * i + 1] = (int16_t)-(base + (int)i);
	}
}

static int frames_equal(const int16_t *buf, size_t n, int base)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (buf[2 * i] != (int16_t)(base + (int)i) ||
		    buf[2 * i + 1] != (int16_t)-(base + (int)i))
			return 0;
	return 1;
}

static void test_init(void)
{
	int16_t storage[16];
	struct lw_audio_ring ring;

	CHECK(!lw_audio_ring_init(&ring, storage, 0));
	CHECK(!lw_audio_ring_init(&ring, storage, 6));
	CHECK(!lw_audio_ring_init(&ring, NULL, 8));
	CHECK(lw_audio_ring_init(&ring, storage, 8));
	CHECK(lw_audio_ring_fill(&ring) == 0);
}

static void test_push_pop_wrap(void)
{
	int16_t storage[8 * 2], in[8 * 2], out[8 * 2];
	struct lw_audio_ring ring;
	int round;

	lw_audio_ring_init(&ring, storage, 8);
	/* Chunks of 5 into a ring of 8: every other round wraps at the end. */
	for (round = 0; round < 20; round++) {
		make_frames(in, 5, round * 10);
		CHECK(lw_audio_ring_push(&ring, in, 5) == 5);
		CHECK(lw_audio_ring_fill(&ring) == 5);
		memset(out, 0x55, sizeof out);
		CHECK(lw_audio_ring_pop(&ring, out, 5) == 5);
		CHECK(frames_equal(out, 5, round * 10));
		CHECK(lw_audio_ring_fill(&ring) == 0);
	}
	CHECK(ring.dropped == 0 && ring.missing == 0);
}

static void test_full_drops_newest(void)
{
	int16_t storage[8 * 2], in[10 * 2], out[8 * 2];
	struct lw_audio_ring ring;

	lw_audio_ring_init(&ring, storage, 8);
	make_frames(in, 10, 100);
	CHECK(lw_audio_ring_push(&ring, in, 10) == 8);
	CHECK(ring.dropped == 2);
	CHECK(lw_audio_ring_push(&ring, in, 1) == 0);
	CHECK(ring.dropped == 3);
	CHECK(lw_audio_ring_pop(&ring, out, 8) == 8);
	CHECK(frames_equal(out, 8, 100)); /* the oldest 8 survived */
}

static void test_empty_gives_silence(void)
{
	int16_t storage[8 * 2], in[3 * 2], out[6 * 2];
	struct lw_audio_ring ring;
	size_t i;

	lw_audio_ring_init(&ring, storage, 8);
	make_frames(in, 3, 7);
	lw_audio_ring_push(&ring, in, 3);
	memset(out, 0x55, sizeof out);
	CHECK(lw_audio_ring_pop(&ring, out, 6) == 3);
	CHECK(frames_equal(out, 3, 7));
	for (i = 3 * 2; i < 6 * 2; i++)
		CHECK(out[i] == 0);
	CHECK(ring.missing == 3);
	/* Zero-length calls are allowed, with NULL buffers. */
	CHECK(lw_audio_ring_push(&ring, NULL, 0) == 0);
	CHECK(lw_audio_ring_pop(&ring, NULL, 0) == 0);
}

static void test_counter_overflow(void)
{
	int16_t storage[8 * 2], in[6 * 2], out[6 * 2];
	struct lw_audio_ring ring;

	lw_audio_ring_init(&ring, storage, 8);
	/* Start the free-running counters just below the wrap of size_t. */
	ring.read = ring.write = (size_t)-3;
	make_frames(in, 6, 1000);
	CHECK(lw_audio_ring_push(&ring, in, 6) == 6);
	CHECK(lw_audio_ring_fill(&ring) == 6);
	CHECK(lw_audio_ring_pop(&ring, out, 6) == 6);
	CHECK(frames_equal(out, 6, 1000));
	CHECK(lw_audio_ring_fill(&ring) == 0);
}

int main(void)
{
	test_init();
	test_push_pop_wrap();
	test_full_drops_newest();
	test_empty_gives_silence();
	test_counter_overflow();
	if (failures) {
		printf("FAIL audio_ring: %d checks failed\n", failures);
		return 1;
	}
	printf("PASS audio_ring\n");
	return 0;
}
