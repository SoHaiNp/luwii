/* SPDX-License-Identifier: MIT */
/* LuWii's replacement for Gambatte's libretro/cc_resampler.h (whose license
 * does not fit the rest of Gambatte; see cc_resampler.c next to this file).
 *
 * Copyright (c) 2026 LuWii contributors. MIT License (see LICENSE in the
 * LuWii repository).
 *
 * The interface Gambatte's libretro.cpp uses: the same names, types and
 * decimation rate, so the core compiles unchanged.
 */
#ifndef CC_RESAMPLER_H
#define CC_RESAMPLER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One stereo frame. */
typedef struct audio_frame {
	int16_t l;
	int16_t r;
} audio_frame_t;

/* Input frames per output frame. */
#define CC_DECIMATION_RATE 32

/* Provided by the core: takes num_samples stereo frames. */
extern void audio_out_buffer_write(int16_t *samples, size_t num_samples);

/* Forget any partial group. */
void CC_init(void);
/* Take samples stereo frames at the core's native rate. */
void CC_renderaudio(audio_frame_t *sound_buf, unsigned samples);

#ifdef __cplusplus
}
#endif

#endif /* CC_RESAMPLER_H */
