#include "platform/sdl2/sdl2.h"

#include <math.h>
#include <string.h>

#include "core/audio_ring.h"
#include "core/log.h"

#define MOD "aud"
/* 16384 stereo frames: 500 ms at 32768 Hz, 341 ms at 48 kHz; room for the
 * maximum latency plus a few frames of audio. */
#define RING_FRAMES 16384u
#define STALL_MS 250
#define MAX_STALLS 3

static struct {
	SDL_AudioDeviceID dev;
	struct lw_audio_ring ring;
	int16_t storage[RING_FRAMES * 2];
	double rate;
	size_t target; /* frames queued before playback starts and while pacing */
	bool playing;
	unsigned stalls;
} aud;

/* Runs on SDL's audio thread, with the device lock held. */
static void SDLCALL fill_device(void *user, Uint8 *stream, int len)
{
	(void)user;
	lw_audio_ring_pop(&aud.ring, (int16_t *)(void *)stream, (size_t)len / 4);
}

bool lw_sdl_audio_open(double sample_rate, unsigned latency_ms)
{
	SDL_AudioSpec want, have;

	memset(&aud, 0, sizeof aud);
	lw_audio_ring_init(&aud.ring, aud.storage, RING_FRAMES);
	if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
		LW_LOGW(MOD, "no audio (%s); pacing by timer", SDL_GetError());
		return false;
	}
	if (sample_rate < 8000 || sample_rate > 192000) {
		LW_LOGW(MOD, "core sample rate %.0f Hz is out of range; no audio", sample_rate);
		return false;
	}
	aud.rate = sample_rate;
	aud.target = (size_t)(sample_rate * latency_ms / 1000.0);
	if (aud.target * 2 > RING_FRAMES)
		aud.target = RING_FRAMES / 2;

	SDL_zero(want);
	want.freq = (int)lround(sample_rate);
	want.format = AUDIO_S16SYS;
	want.channels = 2;
	want.samples = 512;
	want.callback = fill_device;
	/* allowed_changes = 0: SDL converts to whatever the device really uses. */
	aud.dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
	if (!aud.dev) {
		LW_LOGW(MOD, "no audio device (%s); pacing by timer", SDL_GetError());
		return false;
	}
	LW_LOGI(MOD, "%s: %d Hz stereo, target latency %.0f ms (%u frames)",
	        SDL_GetCurrentAudioDriver(), want.freq, aud.target * 1000.0 / sample_rate,
	        (unsigned)aud.target);
	return true;
}

size_t lw_sdl_audio_push(void *user, const int16_t *frames, size_t count)
{
	(void)user;
	if (!aud.dev)
		return count;
	SDL_LockAudioDevice(aud.dev);
	lw_audio_ring_push(&aud.ring, frames, count);
	if (!aud.playing && lw_audio_ring_fill(&aud.ring) >= aud.target) {
		aud.playing = true;
		SDL_PauseAudioDevice(aud.dev, 0);
	}
	SDL_UnlockAudioDevice(aud.dev);
	/* Always "all consumed": Gambatte shrinks its batches for good if a
	 * frontend accepts fewer frames than offered. */
	return count;
}

/* The device stopped taking audio: drop what is queued and start over, so
 * that when it comes back the latency is the target again and not the whole
 * ring. Gives up after MAX_STALLS. */
static void handle_stall(void)
{
	aud.stalls++;
	if (aud.stalls >= MAX_STALLS) {
		LW_LOGW(MOD, "audio device stalled %u times; sound off, pacing by timer", aud.stalls);
		lw_sdl_audio_close();
		return;
	}
	LW_LOGW(MOD, "audio device stopped consuming for %d ms; restarting playback", STALL_MS);
	SDL_LockAudioDevice(aud.dev);
	SDL_PauseAudioDevice(aud.dev, 1);
	lw_audio_ring_clear(&aud.ring);
	aud.playing = false;
	SDL_UnlockAudioDevice(aud.dev);
}

bool lw_sdl_audio_active(void)
{
	return aud.dev != 0;
}

bool lw_sdl_audio_wait(void)
{
	Uint32 last_progress = SDL_GetTicks();
	size_t last_fill = (size_t)-1;

	if (!aud.dev)
		return false;
	if (!aud.playing)
		return true; /* still filling up to the target (the timer limits speed) */
	for (;;) {
		size_t fill;

		SDL_LockAudioDevice(aud.dev);
		fill = lw_audio_ring_fill(&aud.ring);
		SDL_UnlockAudioDevice(aud.dev);
		if (fill <= aud.target)
			return true;
		if (fill < last_fill) {
			last_fill = fill;
			last_progress = SDL_GetTicks();
		} else if (SDL_GetTicks() - last_progress > STALL_MS) {
			handle_stall();
			return false;
		}
		SDL_Delay(1);
	}
}

void lw_sdl_audio_close(void)
{
	if (!aud.dev)
		return;
	SDL_CloseAudioDevice(aud.dev); /* waits for the callback to finish */
	aud.dev = 0;
	LW_LOGI(MOD, "audio dropped %.0f ms, missing (silence) %.0f ms",
	        aud.ring.dropped * 1000.0 / aud.rate, aud.ring.missing * 1000.0 / aud.rate);
}
