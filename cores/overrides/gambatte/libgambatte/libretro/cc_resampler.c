/* SPDX-License-Identifier: MIT */
/* LuWii's replacement for Gambatte's libretro/cc_resampler.c.
 *
 * Copyright (c) 2026 LuWii contributors. MIT License (see LICENSE in the
 * LuWii repository).
 *
 * Why: the upstream file's license cannot be combined with the rest of
 * Gambatte (GPL-2.0-only) in a program that is distributed (THIRD_PARTY.md,
 * #50; its wording is not repeated here, as tools/check-licenses.py would
 * read it as this file's). tools/build-core.sh copies this file over the
 * upstream one in its out-of-tree copy of the core; the submodule is not
 * changed. Written from the interface in cc_resampler.h only.
 *
 * What: the "Cosine" (cc) audio resampler option, which Gambatte also falls
 * back to when its default resampler cannot be allocated. It takes the
 * core's native-rate stereo frames and hands one frame per
 * CC_DECIMATION_RATE input frames to audio_out_buffer_write: the average
 * of those frames (a box filter, then decimation). Input that does not fill
 * a whole group is kept for the next call, so the output does not depend
 * on how the input is split.
 */
#include "cc_resampler.h"

#define OUT_FRAMES 64 /* output frames handed over at a time */

static int32_t sum_l, sum_r; /* of the frames of the current group */
static unsigned in_group;     /* frames in the current group */

void CC_init(void)
{
	sum_l = sum_r = 0;
	in_group = 0;
}

void CC_renderaudio(audio_frame_t *sound_buf, unsigned samples)
{
	int16_t out[OUT_FRAMES * 2];
	size_t n = 0;
	unsigned i;

	for (i = 0; i < samples; i++) {
		sum_l += sound_buf[i].l;
		sum_r += sound_buf[i].r;
		if (++in_group < CC_DECIMATION_RATE)
			continue;
		/* The average of 32 int16 values is an int16; division rounds
		 * toward zero, the same for both signs. */
		out[n * 2] = (int16_t)(sum_l / CC_DECIMATION_RATE);
		out[n * 2 + 1] = (int16_t)(sum_r / CC_DECIMATION_RATE);
		sum_l = sum_r = 0;
		in_group = 0;
		if (++n == OUT_FRAMES) {
			audio_out_buffer_write(out, n);
			n = 0;
		}
	}
	if (n)
		audio_out_buffer_write(out, n);
}
