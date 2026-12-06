/* Audio on the Wii: libogc's AESND runs a mixer on the console's DSP, which
 * resamples each voice to the hardware's 48 kHz. We use one stereo voice in
 * streaming mode, played at the core's rate (32768 Hz for the Game Boy)
 * nudged by core/pace.h; the DSP does the resampling.
 *
 * The emulation pushes into a ring buffer (core/audio_ring.h); the voice's
 * callback, which AESND calls from the DSP interrupt whenever it has taken
 * all of the last block, pops the next block from it. The ring is not
 * thread-safe, so the main thread turns interrupts off around its calls
 * (a few microseconds). Missing audio becomes silence and is counted.
 */
#include "platform/wii/wii.h"

#include <string.h>

#include <aesndlib.h>
#include <gccore.h>
#include <ogc/machine/processor.h> /* _CPU_ISR_Disable */

#include "core/audio_ring.h"
#include "core/log.h"

#define MOD "aud"
#define RING_FRAMES 4096 /* 125 ms at 32768 Hz; a power of two */
#define TARGET_FRAMES 2048
/* AESND copies 1152 bytes at a time into its own buffer: a block that size
 * (288 stereo frames, 9 ms) is taken in one go. */
#define BLOCK_FRAMES 288

static int16_t ring_storage[RING_FRAMES * 2];
static struct lw_audio_ring ring;
static int16_t block[BLOCK_FRAMES * 2] ATTRIBUTE_ALIGN(32);
static AESNDPB *voice;
static double core_rate;
static bool playing;
static bool aesnd_on; /* AESND_Init once; later games unpause it */
static unsigned long last_missing, refills;

/* DSP interrupt: the voice has taken the previous block. AESND copies the
 * block before it calls here again, so one block is enough. */
static void on_voice(AESNDPB *pb, u32 state, void *arg)
{
	(void)arg;
	if (state != VOICE_STATE_STREAM)
		return;
	lw_audio_ring_pop(&ring, block, BLOCK_FRAMES);
	AESND_SetVoiceBuffer(pb, block, sizeof block);
}

bool lw_wii_audio_open(double rate)
{
	if (!(rate > 1000 && rate < 96000)) {
		LW_LOGE(MOD, "unusable sample rate %.1f Hz: no sound", rate);
		return false;
	}
	lw_audio_ring_init(&ring, ring_storage, RING_FRAMES);
	core_rate = rate;
	last_missing = refills = 0;
	playing = false;
	if (!aesnd_on) {
		AESND_Init();
		aesnd_on = true;
	} else {
		AESND_Pause(false); /* paused by the last game's lw_wii_audio_close */
	}
	voice = AESND_AllocateVoiceWithArg(on_voice, NULL);
	if (!voice) {
		LW_LOGE(MOD, "no AESND voice: no sound");
		return false;
	}
	memset(block, 0, sizeof block);
	AESND_SetVoiceFormat(voice, VOICE_STEREO16);
	AESND_SetVoiceFrequency(voice, (f32)rate);
	AESND_SetVoiceStream(voice, true);
	AESND_SetVoiceBuffer(voice, block, sizeof block);
	/* Stopped until the ring holds TARGET_FRAMES (lw_wii_audio_update). */
	LW_LOGI(MOD, "AESND: %.0f Hz stereo, resampled to 48 kHz by the DSP; buffer %d ms",
	        rate, (int)(TARGET_FRAMES * 1000 / rate));
	return true;
}

size_t lw_wii_audio_push(void *user, const int16_t *frames, size_t count)
{
	u32 level;

	(void)user;
	if (!voice)
		return count;
	_CPU_ISR_Disable(level);
	lw_audio_ring_push(&ring, frames, count);
	_CPU_ISR_Restore(level);
	return count; /* what does not fit is dropped and counted */
}

void lw_wii_audio_update(const struct lw_pace *pace)
{
	u32 level;
	size_t fill;

	unsigned long missing;

	if (!voice)
		return;
	_CPU_ISR_Disable(level);
	fill = lw_audio_ring_fill(&ring);
	missing = ring.missing;
	_CPU_ISR_Restore(level);
	/* Ran dry (a slow frame, a late refresh): rather than play on with an
	 * almost empty buffer, crackling for seconds, stop and refill to the
	 * target, as at the start. */
	if (playing && missing != last_missing) {
		AESND_SetVoiceStop(voice, true);
		_CPU_ISR_Disable(level);
		memset(block, 0, sizeof block); /* not the cut-short block again */
		_CPU_ISR_Restore(level);
		playing = false;
		refills++;
		LW_LOGD(MOD, "audio ran dry; refilling");
	}
	last_missing = missing;
	if (!playing && fill >= TARGET_FRAMES) {
		AESND_SetVoiceStop(voice, false);
		playing = true;
	}
	AESND_SetVoiceFrequency(voice, (f32)lw_pace_audio_rate(pace, core_rate, fill, TARGET_FRAMES));
}

void lw_wii_audio_pause(void)
{
	u32 level;

	if (!voice || !playing)
		return;
	AESND_SetVoiceStop(voice, true);
	_CPU_ISR_Disable(level);
	memset(block, 0, sizeof block); /* not the cut-short block again */
	_CPU_ISR_Restore(level);
	playing = false; /* lw_wii_audio_update plays again once refilled */
}

void lw_wii_audio_close(void)
{
	u32 level;
	unsigned long dropped, missing, played;
	size_t fill;

	if (!voice)
		return;
	AESND_SetVoiceStop(voice, true);
	_CPU_ISR_Disable(level);
	dropped = ring.dropped;
	missing = ring.missing;
	played = (unsigned long)ring.read; /* frames taken by the DSP, silence not counted */
	fill = lw_audio_ring_fill(&ring);
	_CPU_ISR_Restore(level);
	AESND_FreeVoice(voice);
	voice = NULL;
	AESND_Pause(true);
	LW_LOGI(MOD, "audio played %lu ms, dropped %lu ms, missing (silence) %lu ms; "
	             "%lu refills; buffer at %lu of %d frames",
	        lw_audio_frames_to_ms(played, core_rate), lw_audio_frames_to_ms(dropped, core_rate),
	        lw_audio_frames_to_ms(missing, core_rate), refills, (unsigned long)fill,
	        TARGET_FRAMES);
}
