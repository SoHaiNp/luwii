/* Pacing for a platform that draws once per display refresh (the Wii: one
 * picture per vertical blank), and the audio rate that goes with it.
 *
 * Two cases, by how close the core's frame rate is to the display's:
 *
 *  - Locked (within LW_PACE_LOCK_RANGE, e.g. a Game Boy at 59.73 fps on a
 *    59.94 Hz display): exactly one core frame per refresh. The game runs
 *    that much faster (0.35% here), and the sound follows: it is played that
 *    much faster too, which nobody hears. Every refresh shows a new frame:
 *    no stutter.
 *  - Free (e.g. the same game on a 50 Hz display): the game keeps its own
 *    speed; each refresh runs as many frames as are due (usually 1, at times
 *    2 at 50 Hz), so some frames are never shown. The sound is played at the
 *    core's rate.
 *
 * In both, the audio rate is then nudged by at most LW_PACE_AUDIO_ADJUST
 * (0.5%, inaudible) to keep the audio buffer near its target fill: the two
 * clocks (video and audio hardware) never agree exactly, and without this
 * the buffer would slowly empty (crackles) or fill up (growing delay). This
 * is "dynamic rate control"; ours is a simple proportional version.
 *
 * Pure arithmetic: no clock, no I/O; unit tested (tests/unit/test_pace.c).
 */
#ifndef LUWII_CORE_PACE_H
#define LUWII_CORE_PACE_H

#include <stdbool.h>
#include <stddef.h>

#define LW_PACE_LOCK_RANGE 0.02    /* +-2% */
#define LW_PACE_AUDIO_ADJUST 0.005 /* +-0.5% */
#define LW_PACE_MAX_FRAMES 2       /* per refresh, when free */
#define LW_PACE_MAX_OWED 4         /* frames owed beyond this are forgotten */

struct lw_pace {
	double core_fps, display_hz;
	bool locked;
	double due; /* frames owed, when free */
};

/* false (and nothing usable) if a rate is not positive. */
bool lw_pace_init(struct lw_pace *pace, double core_fps, double display_hz);

/* At each refresh: how many core frames to run before drawing (0 to
 * LW_PACE_MAX_FRAMES; always 1 when locked). refreshes is how many display
 * refreshes passed since the last call (1 normally, more after a late
 * frame; 0 counts as 1): when free, the game time of all of them is owed.
 * Behind by LW_PACE_MAX_OWED or more (the machine was busy), the excess
 * is forgotten rather than caught up. When locked, a missed refresh is lost
 * game time (the audio rate makes up for the sound). Owed: up to
 * LW_PACE_MAX_OWED frames are carried to the next refreshes. */
unsigned lw_pace_frames(struct lw_pace *pace, unsigned refreshes);

/* The rate to play the core's audio at, in Hz: the core's sample rate,
 * times the speed-up when locked, nudged by the buffer fill (in audio
 * frames) against its target. fill above target plays faster. */
double lw_pace_audio_rate(const struct lw_pace *pace, double core_rate, size_t fill,
                          size_t target);

#endif
