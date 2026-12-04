/* Ring buffer of interleaved stereo int16 frames, between the emulation
 * (producer, main thread) and the audio device (consumer, often a callback
 * on another thread or in an interrupt).
 *
 * Not thread-safe by itself: the platform serializes every call. On Linux,
 * SDL_LockAudioDevice. On the Wii the audio DMA callback runs in interrupt
 * context, where a mutex cannot be taken: the producer must disable
 * interrupts around its calls (or the ring must become lock-free
 * single-producer/single-consumer). Storage is supplied by the caller;
 * nothing allocates.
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

/* frames of audio at rate Hz, in milliseconds (rounded down; 0 if rate is
 * not positive; ULONG_MAX if the result would not fit), for the
 * statistics. frames is 32 bits, like the Wii's counters, on every
 * platform, so the unit tests catch the bug of #65 on a PC too: never
 * frames * 1000 in an integer, which wraps after 2^32 / 1000 frames, 131 s
 * at 32768 Hz. */
unsigned long lw_audio_frames_to_ms(uint32_t frames, double rate);

#endif
