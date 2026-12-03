/* LuWii's cc_resampler.c (cores/overrides/gambatte), which replaces
 * Gambatte's GPL-3.0 one: one output frame per CC_DECIMATION_RATE input
 * frames, their average, the same however the input is split. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cc_resampler.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

#define MAX_OUT 4096
static int16_t got[MAX_OUT * 2];
static size_t got_frames;

void audio_out_buffer_write(int16_t *samples, size_t num_samples)
{
	if (got_frames + num_samples > MAX_OUT) {
		failures++;
		return;
	}
	memcpy(got + got_frames * 2, samples, num_samples * 2 * sizeof *samples);
	got_frames += num_samples;
}

#define IN_FRAMES (CC_DECIMATION_RATE * 300 + 17) /* 17 left over */
static audio_frame_t in[IN_FRAMES];

/* Feed all of in[] in pieces of the given sizes (repeated), from a fresh
 * state; the output goes to got[]. */
static void run(const unsigned *pieces, size_t npieces)
{
	size_t at = 0, k = 0;

	got_frames = 0;
	CC_init();
	while (at < IN_FRAMES) {
		unsigned n = pieces[k++ % npieces];

		if (n > IN_FRAMES - at)
			n = (unsigned)(IN_FRAMES - at);
		CC_renderaudio(in + at, n);
		at += n;
	}
}

int main(void)
{
	static int16_t whole[MAX_OUT * 2];
	static const unsigned one[] = { IN_FRAMES }, odd[] = { 1, 7, 31, 32, 33, 100, 0, 5000 };
	size_t whole_frames, i;
	int ok;

	/* Constant input: constant output, one frame per group, the leftover
	 * frames not emitted. */
	for (i = 0; i < IN_FRAMES; i++) {
		in[i].l = 1000;
		in[i].r = -32768;
	}
	run(one, 1);
	CHECK(got_frames == 300);
	ok = 1;
	for (i = 0; i < got_frames; i++)
		ok &= got[i * 2] == 1000 && got[i * 2 + 1] == -32768;
	CHECK(ok);

	/* Each output frame is the average of its group (left: a ramp; right:
	 * extremes alternating, which average to -0.5 -> 0). */
	for (i = 0; i < IN_FRAMES; i++) {
		in[i].l = (int16_t)(i % 2000);
		in[i].r = i % 2 ? 32767 : -32768;
	}
	run(one, 1);
	CHECK(got_frames == 300);
	ok = 1;
	for (i = 0; i < got_frames; i++) {
		long sum = 0;
		unsigned j;

		for (j = 0; j < CC_DECIMATION_RATE; j++)
			sum += in[i * CC_DECIMATION_RATE + j].l;
		ok &= got[i * 2] == (int16_t)(sum / CC_DECIMATION_RATE) && got[i * 2 + 1] == 0;
	}
	CHECK(ok);

	/* Split into odd pieces (including empty ones): the same output. */
	memcpy(whole, got, got_frames * 2 * sizeof *got);
	whole_frames = got_frames;
	run(odd, sizeof odd / sizeof odd[0]);
	CHECK(got_frames == whole_frames);
	CHECK(memcmp(got, whole, whole_frames * 2 * sizeof *got) == 0);

	/* CC_init forgets a partial group. */
	got_frames = 0;
	CC_init();
	CC_renderaudio(in, CC_DECIMATION_RATE - 1);
	CC_init();
	CC_renderaudio(in, 1);
	CHECK(got_frames == 0);

	if (failures) {
		printf("FAIL cc_resampler: %d checks failed\n", failures);
		return 1;
	}
	printf("PASS cc_resampler\n");
	return 0;
}
