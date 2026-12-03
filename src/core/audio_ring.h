/* Ring buffer of interleaved stereo int16 frames, between the emulation
 * (producer, main thread) and the audio device (consumer, often a callback
 * on another thread).
 *
 * Not thread-safe by itself: the platform holds its audio lock around every
 * call (SDL_LockAudioDevice on Linux; the Wii backend will do the same with
 * its own lock). Storage is supplied by the caller; nothing allocates.
 */
#ifndef LUWII_CORE_AUDIO_RING_H
#define LUWII_CORE_AUDIO_RING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct lw_audio_ring {
	int16_t *samples;   /* capacity * 2 values (L, R) */
	size_t capacity;    /* in frames; a power of two */
	size_t read, write; /* free-running frame counters */
	/* Statistics, in frames. */
	unsigned long dropped; /* pushed while full (newest frames are lost) */
	unsigned long missing; /* popped while empty (filled with silence) */
};

/* storage holds capacity * 2 int16 values. Returns false if capacity is not
 * a non-zero power of two. */
bool lw_audio_ring_init(struct lw_audio_ring *ring, int16_t *storage, size_t capacity);
void lw_audio_ring_clear(struct lw_audio_ring *ring);
size_t lw_audio_ring_fill(const struct lw_audio_ring *ring);

/* Copies up to count frames in; frames that do not fit are dropped and
 * counted. Returns the frames stored. */
size_t lw_audio_ring_push(struct lw_audio_ring *ring, const int16_t *frames, size_t count);
/* Copies count frames out; if fewer are stored, the rest is silence and is
 * counted as missing. Returns the frames that came from the ring. */
size_t lw_audio_ring_pop(struct lw_audio_ring *ring, int16_t *out, size_t count);

#endif
