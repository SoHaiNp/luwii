/* Controllers on the Wii, all read as player 1 at once:
 *
 *   Wii Remote, held sideways (D-pad on the left):
 *     D-pad = D-pad (turned a quarter), 2 = A, 1 = B, + = Start, - = Select
 *   Classic Controller (or Pro):
 *     D-pad or left stick, a = A, b = B, x = X, y = Y, L = L, R = R,
 *     ZL = L2, ZR = R2, + = Start, - = Select
 *   GameCube controller:
 *     D-pad or stick, A = A, B = B, X = X, Y = Y, L = L, R = R, Z = Select,
 *     Start = Start
 *
 * Buttons go by their printed names (A is A), not by position. To quit:
 * HOME, or Start + Z held for a second on a GameCube controller, or the
 * console's Reset button.
 */
#include "platform/wii/wii.h"

#include <gccore.h>
#include <wiiuse/wpad.h>

#include "libretro/libretro.h"

#define STICK_THRESHOLD 48 /* of 127, GameCube stick */
#define CLASSIC_STICK_MAG 0.5f
#define QUIT_HOLD_POLLS 60 /* about a second */

static uint16_t state;
static bool quit;
static unsigned gc_quit_polls;

struct map {
	u32 from;
	unsigned to;
};

static const struct map remote_sideways[] = {
	{ WPAD_BUTTON_UP, RETRO_DEVICE_ID_JOYPAD_LEFT },
	{ WPAD_BUTTON_DOWN, RETRO_DEVICE_ID_JOYPAD_RIGHT },
	{ WPAD_BUTTON_LEFT, RETRO_DEVICE_ID_JOYPAD_DOWN },
	{ WPAD_BUTTON_RIGHT, RETRO_DEVICE_ID_JOYPAD_UP },
	{ WPAD_BUTTON_2, RETRO_DEVICE_ID_JOYPAD_A },
	{ WPAD_BUTTON_1, RETRO_DEVICE_ID_JOYPAD_B },
	{ WPAD_BUTTON_PLUS, RETRO_DEVICE_ID_JOYPAD_START },
	{ WPAD_BUTTON_MINUS, RETRO_DEVICE_ID_JOYPAD_SELECT },
};

static const struct map classic[] = {
	{ WPAD_CLASSIC_BUTTON_UP, RETRO_DEVICE_ID_JOYPAD_UP },
	{ WPAD_CLASSIC_BUTTON_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN },
	{ WPAD_CLASSIC_BUTTON_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT },
	{ WPAD_CLASSIC_BUTTON_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT },
	{ WPAD_CLASSIC_BUTTON_A, RETRO_DEVICE_ID_JOYPAD_A },
	{ WPAD_CLASSIC_BUTTON_B, RETRO_DEVICE_ID_JOYPAD_B },
	{ WPAD_CLASSIC_BUTTON_X, RETRO_DEVICE_ID_JOYPAD_X },
	{ WPAD_CLASSIC_BUTTON_Y, RETRO_DEVICE_ID_JOYPAD_Y },
	{ WPAD_CLASSIC_BUTTON_FULL_L, RETRO_DEVICE_ID_JOYPAD_L },
	{ WPAD_CLASSIC_BUTTON_FULL_R, RETRO_DEVICE_ID_JOYPAD_R },
	{ WPAD_CLASSIC_BUTTON_ZL, RETRO_DEVICE_ID_JOYPAD_L2 },
	{ WPAD_CLASSIC_BUTTON_ZR, RETRO_DEVICE_ID_JOYPAD_R2 },
	{ WPAD_CLASSIC_BUTTON_PLUS, RETRO_DEVICE_ID_JOYPAD_START },
	{ WPAD_CLASSIC_BUTTON_MINUS, RETRO_DEVICE_ID_JOYPAD_SELECT },
};

static const struct map gamecube[] = {
	{ PAD_BUTTON_UP, RETRO_DEVICE_ID_JOYPAD_UP },
	{ PAD_BUTTON_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN },
	{ PAD_BUTTON_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT },
	{ PAD_BUTTON_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT },
	{ PAD_BUTTON_A, RETRO_DEVICE_ID_JOYPAD_A },
	{ PAD_BUTTON_B, RETRO_DEVICE_ID_JOYPAD_B },
	{ PAD_BUTTON_X, RETRO_DEVICE_ID_JOYPAD_X },
	{ PAD_BUTTON_Y, RETRO_DEVICE_ID_JOYPAD_Y },
	{ PAD_TRIGGER_L, RETRO_DEVICE_ID_JOYPAD_L },
	{ PAD_TRIGGER_R, RETRO_DEVICE_ID_JOYPAD_R },
	{ PAD_TRIGGER_Z, RETRO_DEVICE_ID_JOYPAD_SELECT },
	{ PAD_BUTTON_START, RETRO_DEVICE_ID_JOYPAD_START },
};

static unsigned apply(const struct map *m, size_t n, u32 held)
{
	unsigned s = 0;
	size_t i;

	for (i = 0; i < n; i++)
		if (held & m[i].from)
			s |= 1u << m[i].to;
	return s;
}

/* The Classic's left stick as a D-pad: wiiuse gives its angle (degrees,
 * clockwise from up) and how far it is pushed (0 to 1). */
static unsigned classic_stick(const WPADData *d)
{
	const joystick_t *js;
	float a;
	unsigned s = 0;

	if (!d || d->exp.type != WPAD_EXP_CLASSIC)
		return 0;
	js = &d->exp.classic.ljs;
	if (!(js->mag >= CLASSIC_STICK_MAG))
		return 0;
	a = js->ang;
	while (a < 0)
		a += 360;
	while (a >= 360)
		a -= 360;
	/* Eight 45-degree sectors, diagonals pressing two directions. */
	if (a >= 292.5f || a < 67.5f)
		s |= 1u << RETRO_DEVICE_ID_JOYPAD_UP;
	if (a >= 22.5f && a < 157.5f)
		s |= 1u << RETRO_DEVICE_ID_JOYPAD_RIGHT;
	if (a >= 112.5f && a < 247.5f)
		s |= 1u << RETRO_DEVICE_ID_JOYPAD_DOWN;
	if (a >= 202.5f && a < 337.5f)
		s |= 1u << RETRO_DEVICE_ID_JOYPAD_LEFT;
	return s;
}

static unsigned gamecube_stick(void)
{
	int x = PAD_StickX(0), y = PAD_StickY(0);
	unsigned s = 0;

	if (x <= -STICK_THRESHOLD)
		s |= 1u << RETRO_DEVICE_ID_JOYPAD_LEFT;
	if (x >= STICK_THRESHOLD)
		s |= 1u << RETRO_DEVICE_ID_JOYPAD_RIGHT;
	if (y >= STICK_THRESHOLD) /* up is positive */
		s |= 1u << RETRO_DEVICE_ID_JOYPAD_UP;
	if (y <= -STICK_THRESHOLD)
		s |= 1u << RETRO_DEVICE_ID_JOYPAD_DOWN;
	return s;
}

void lw_wii_input_init(void)
{
	WPAD_Init();
	PAD_Init();
}

void lw_wii_input_poll(void *user)
{
	u32 remote, gc;
	unsigned s;

	(void)user;
	WPAD_ScanPads();
	PAD_ScanPads();
	remote = WPAD_ButtonsHeld(0);
	gc = PAD_ButtonsHeld(0);
	s = apply(remote_sideways, sizeof remote_sideways / sizeof remote_sideways[0], remote);
	s |= apply(classic, sizeof classic / sizeof classic[0], remote);
	s |= classic_stick(WPAD_Data(0));
	s |= apply(gamecube, sizeof gamecube / sizeof gamecube[0], gc);
	s |= gamecube_stick();
	state = (uint16_t)s;

	if ((gc & (PAD_BUTTON_START | PAD_TRIGGER_Z)) == (PAD_BUTTON_START | PAD_TRIGGER_Z))
		gc_quit_polls++;
	else
		gc_quit_polls = 0;
	quit = (remote & (WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME)) ||
	       gc_quit_polls >= QUIT_HOLD_POLLS;
}

int16_t lw_wii_input_state(void *user, unsigned port, unsigned device, unsigned index,
                           unsigned id)
{
	(void)user, (void)index;
	if (port != 0 || (device & RETRO_DEVICE_MASK) != RETRO_DEVICE_JOYPAD)
		return 0;
	if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
		return (int16_t)state;
	return id < 16 ? (int16_t)((state >> id) & 1) : 0;
}

bool lw_wii_input_quit(void)
{
	return quit;
}
