#include "core/pace.h"

bool lw_pace_init(struct lw_pace *pace, double core_fps, double display_hz)
{
	double ratio;

	if (!(core_fps > 0) || !(display_hz > 0))
		return false;
	ratio = core_fps / display_hz;
	pace->core_fps = core_fps;
	pace->display_hz = display_hz;
	pace->locked = ratio >= 1 - LW_PACE_LOCK_RANGE && ratio <= 1 + LW_PACE_LOCK_RANGE;
	pace->due = 0;
	return true;
}

unsigned lw_pace_frames(struct lw_pace *pace, unsigned refreshes)
{
	unsigned n;

	if (pace->locked)
		return 1;
	if (refreshes == 0)
		refreshes = 1;
	if (refreshes > LW_PACE_MAX_FRAMES + 1)
		refreshes = LW_PACE_MAX_FRAMES + 1; /* more is forgotten anyway */
	pace->due += refreshes * (pace->core_fps / pace->display_hz);
	if (pace->due >= LW_PACE_MAX_OWED) /* keep LW_PACE_MAX_OWED - 1 and the fraction */
		pace->due -= (unsigned)pace->due - (LW_PACE_MAX_OWED - 1);
	n = (unsigned)pace->due;
	if (n > LW_PACE_MAX_FRAMES)
		n = LW_PACE_MAX_FRAMES;
	pace->due -= n;
	return n;
}

double lw_pace_audio_rate(const struct lw_pace *pace, double core_rate, size_t fill,
                          size_t target)
{
	double rate = core_rate, error;

	if (pace->locked)
		rate *= pace->display_hz / pace->core_fps;
	if (target == 0)
		return rate;
	error = ((double)fill - (double)target) / (double)target;
	if (error > 1)
		error = 1;
	else if (error < -1)
		error = -1;
	return rate * (1 + LW_PACE_AUDIO_ADJUST * error);
}
