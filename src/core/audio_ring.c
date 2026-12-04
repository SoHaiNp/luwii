#include "core/audio_ring.h"

#include <limits.h>
#include <string.h>

bool lw_audio_ring_init(struct lw_audio_ring *ring, int16_t *storage, size_t capacity)
{
	memset(ring, 0, sizeof *ring);
	if (!storage || capacity == 0 || (capacity & (capacity - 1)) != 0)
		return false;
	ring->samples = storage;
	ring->capacity = capacity;
	return true;
}

void lw_audio_ring_clear(struct lw_audio_ring *ring)
{
	ring->read = ring->write = 0;
}

size_t lw_audio_ring_fill(const struct lw_audio_ring *ring)
{
	/* Unsigned wrap-around keeps this right after the counters overflow. */
	return ring->write - ring->read;
}

/* The ring is contiguous except at the end of the storage, so each copy is
 * at most two pieces: from pos to the end, then from the start. */
static size_t first_piece(const struct lw_audio_ring *ring, size_t pos, size_t count)
{
	size_t to_end = ring->capacity - (pos & (ring->capacity - 1));

	return count < to_end ? count : to_end;
}

static void copy_in(struct lw_audio_ring *ring, const int16_t *src, size_t count)
{
	size_t start = ring->write & (ring->capacity - 1);
	size_t first = first_piece(ring, ring->write, count);

	if (count == 0)
		return; /* src may be NULL then; memcpy must not see it */
	memcpy(ring->samples + start * 2, src, first * 2 * sizeof *src);
	if (count > first)
		memcpy(ring->samples, src + first * 2, (count - first) * 2 * sizeof *src);
}

static void copy_out(const struct lw_audio_ring *ring, int16_t *dst, size_t count)
{
	size_t start = ring->read & (ring->capacity - 1);
	size_t first = first_piece(ring, ring->read, count);

	if (count == 0)
		return;
	memcpy(dst, ring->samples + start * 2, first * 2 * sizeof *dst);
	if (count > first)
		memcpy(dst + first * 2, ring->samples, (count - first) * 2 * sizeof *dst);
}

size_t lw_audio_ring_push(struct lw_audio_ring *ring, const int16_t *frames, size_t count)
{
	size_t space = ring->capacity - lw_audio_ring_fill(ring);
	size_t n = count < space ? count : space;

	copy_in(ring, frames, n);
	ring->write += n;
	ring->dropped += (unsigned long)(count - n);
	return n;
}

size_t lw_audio_ring_pop(struct lw_audio_ring *ring, int16_t *out, size_t count)
{
	size_t fill = lw_audio_ring_fill(ring);
	size_t n = count < fill ? count : fill;

	copy_out(ring, out, n);
	ring->read += n;
	if (n < count) {
		memset(out + n * 2, 0, (count - n) * 2 * sizeof(int16_t));
		ring->missing += (unsigned long)(count - n);
	}
	return n;
}

unsigned long lw_audio_frames_to_ms(uint32_t frames, double rate)
{
	double ms;

	if (!(rate > 0))
		return 0;
	ms = (double)frames * 1000.0 / rate;
	/* (double)ULONG_MAX rounds up: every ms below it fits. */
	return ms < (double)ULONG_MAX ? (unsigned long)ms : ULONG_MAX;
}
