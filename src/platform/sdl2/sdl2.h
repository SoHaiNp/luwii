/* Linux SDL2 backend: shared declarations between its files. */
#ifndef LUWII_PLATFORM_SDL2_H
#define LUWII_PLATFORM_SDL2_H

#define SDL_MAIN_HANDLED
#include <SDL.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- audio.c ---------------------------------------------------------- */

#define LW_AUDIO_LATENCY_DEFAULT_MS 64
#define LW_AUDIO_LATENCY_MAX_MS 250

/* Opens the default output device for the core's sample rate (SDL converts
 * to the device's rate). Playback starts once latency_ms of audio is queued.
 * false if no device could be opened (the caller then paces by timer). */
bool lw_sdl_audio_open(double sample_rate, unsigned latency_ms);
/* lw_platform.audio: queues the frames; always reports them all consumed
 * (frames that do not fit are dropped and counted). */
size_t lw_sdl_audio_push(void *user, const int16_t *frames, size_t count);
/* Blocks until the queue is back down to the target latency, which paces
 * the emulation to the audio clock. false if the device stopped consuming
 * (no progress for 250 ms): pace by timer from then on. */
bool lw_sdl_audio_wait(void);
/* Logs the statistics (dropped and missing audio) and closes the device. */
void lw_sdl_audio_close(void);

/* ---- input.c ---------------------------------------------------------- */

/* Keyboard (RetroArch's default keys) and the first game controller. */
void lw_sdl_input_event(const SDL_Event *e); /* controller hot-plug */
void lw_sdl_input_poll(void *user);          /* lw_platform.input_poll */
int16_t lw_sdl_input_state(void *user, unsigned port, unsigned device,
                           unsigned index, unsigned id); /* lw_platform.input_state */
void lw_sdl_input_close(void);

#endif
