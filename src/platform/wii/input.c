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
 *
 * For validation on a real Wii, the log (module "pad") records each
 * controller connected or disconnected (any port, with the Wii Remote's
 * expansion), once the change has lasted half a second, never per frame
 * (at most MAX_CHANGES lines a port); and at exit, player 1's controllers
 * that were used, with their presses (any button, HOME included). The quit
 * button goes to main.c's exit line (lw_wii_input_quit_reason).
 */
#include "platform/wii/wii.h"

#include <gccore.h>
#include <wiiuse/wpad.h>

#include "core/log.h"
#include "libretro/libretro.h"

#define MOD "pad"

#define STICK_THRESHOLD 48 /* of 127, GameCube stick */
#define CLASSIC_STICK_MAG 0.5f
#define QUIT_HOLD_POLLS 60 /* about a second */
#define SETTLE_POLLS 30    /* a connection change must last this long */
#define REMOTES 4
#define GC_PORTS 4
#define NOT_CONNECTED (-1)
#define MAX_CHANGES 20     /* log lines a port, against a loose cable */

static uint16_t state;
static bool quit;
static const char *quit_reason;
static unsigned gc_quit_polls;

/* A port's connection: what the log last said, and a change waiting to
 * last SETTLE_POLLS (libogc reports a moment's error as "not connected"). */
struct port {
	int logged;  /* NOT_CONNECTED, or the expansion (WPAD_EXP_*; 0 for GameCube) */
	int pending;
	unsigned polls;
	unsigned changes; /* lines logged */
};

static struct port remotes[REMOTES], gc_ports[GC_PORTS];

/* Player 1's controllers: buttons last poll, presses so far. */
static struct {
	const char *name;
	u32 held;
	unsigned long presses;
} used[] = { { "Wii Remote 1 (sideways)", 0, 0 },
	     { "Classic Controller on Wii Remote 1", 0, 0 },
	     { "GameCube controller in port 1", 0, 0 } };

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

static const char *expansion_name(int exp)
{
	switch (exp) {
	case WPAD_EXP_NONE:
		return "with nothing attached";
	case WPAD_EXP_NUNCHUK:
		return "with a Nunchuk (not read)";
	case WPAD_EXP_CLASSIC:
		return "with a Classic Controller";
	case WPAD_EXP_GUITARHERO3:
		return "with a guitar (not read)";
	case WPAD_EXP_WIIBOARD:
		return "with a Balance Board (not read)";
	default:
		return "with an unknown expansion";
	}
}

/* true when now (different from what was logged) has lasted SETTLE_POLLS;
 * it becomes what was logged. */
static bool settled_change(struct port *p, int now)
{
	if (now == p->logged) {
		p->pending = now;
		p->polls = 0;
		return false;
	}
	if (now != p->pending) {
		p->pending = now;
		p->polls = 0;
	}
	if (++p->polls < SETTLE_POLLS)
		return false;
	p->logged = now; /* followed even when no longer logged */
	p->polls = 0;
	return true;
}

/* settled_change, while the port may still log: after MAX_CHANGES lines,
 * one more says so and the port is followed silently. */
static bool settled(struct port *p, int now, const char *name, int number)
{
	if (!settled_change(p, now) || p->changes > MAX_CHANGES)
		return false;
	if (++p->changes > MAX_CHANGES) {
		LW_LOGW(MOD, "%s %d: too many connection changes, no more logged", name, number);
		return false;
	}
	return true;
}

static void watch_ports(u32 gc_connected)
{
	int i;

	for (i = 0; i < REMOTES; i++) {
		u32 type = 0;
		int now = WPAD_Probe(i, &type) == WPAD_ERR_NONE ? (int)type : NOT_CONNECTED;
		int was = remotes[i].logged;

		if (!settled(&remotes[i], now, "Wii Remote", i + 1))
			continue;
		if (now == NOT_CONNECTED)
			LW_LOGI(MOD, "Wii Remote %d disconnected", i + 1);
		else if (was == NOT_CONNECTED)
			LW_LOGI(MOD, "Wii Remote %d connected, %s%s", i + 1, expansion_name(now),
			        i ? "; only Wii Remote 1 plays" : "");
		else
			LW_LOGI(MOD, "Wii Remote %d now %s", i + 1, expansion_name(now));
	}
	for (i = 0; i < GC_PORTS; i++) {
		int now = gc_connected & (1u << i) ? 0 : NOT_CONNECTED;

		if (!settled(&gc_ports[i], now, "GameCube port", i + 1))
			continue;
		if (now == NOT_CONNECTED)
			LW_LOGI(MOD, "GameCube controller in port %d disconnected", i + 1);
		else
			LW_LOGI(MOD, "GameCube controller in port %d connected%s", i + 1,
			        i ? "; only port 1 plays" : "");
	}
}

static unsigned bits(u32 v)
{
	unsigned n = 0;

	for (; v; v &= v - 1)
		n++;
	return n;
}

static void count_presses(size_t which, u32 held)
{
	used[which].presses += bits(held & ~used[which].held);
	used[which].held = held;
}

void lw_wii_input_init(void)
{
	int i;

	WPAD_Init();
	PAD_Init();
	for (i = 0; i < REMOTES; i++)
		remotes[i].logged = remotes[i].pending = NOT_CONNECTED;
	for (i = 0; i < GC_PORTS; i++)
		gc_ports[i].logged = gc_ports[i].pending = NOT_CONNECTED;
}

void lw_wii_input_poll(void *user)
{
	u32 remote, gc, gc_connected;
	unsigned s_remote, s_classic, s_gc;

	(void)user;
	WPAD_ScanPads();
	gc_connected = PAD_ScanPads();
	watch_ports(gc_connected);
	remote = WPAD_ButtonsHeld(0);
	gc = PAD_ButtonsHeld(0);
	s_remote = apply(remote_sideways, sizeof remote_sideways / sizeof remote_sideways[0], remote);
	s_classic = apply(classic, sizeof classic / sizeof classic[0], remote);
	s_classic |= classic_stick(WPAD_Data(0));
	s_gc = apply(gamecube, sizeof gamecube / sizeof gamecube[0], gc);
	s_gc |= gamecube_stick();
	state = (uint16_t)(s_remote | s_classic | s_gc);
	/* Every button counts (HOME too), and a stick as its directions. */
	count_presses(0, remote & 0xffffu);
	count_presses(1, WPAD_Data(0) && WPAD_Data(0)->exp.type == WPAD_EXP_CLASSIC
	                     ? (remote & 0xffff0000u) | classic_stick(WPAD_Data(0))
	                     : 0); /* a Nunchuk's buttons sit there too */
	count_presses(2, (gc & 0xffffu) | ((u32)gamecube_stick() << 16));

	if ((gc & (PAD_BUTTON_START | PAD_TRIGGER_Z)) == (PAD_BUTTON_START | PAD_TRIGGER_Z))
		gc_quit_polls++;
	else
		gc_quit_polls = 0;
	if (remote & WPAD_BUTTON_HOME)
		quit_reason = "HOME on Wii Remote 1";
	else if (remote & WPAD_CLASSIC_BUTTON_HOME)
		quit_reason = "HOME on the Classic Controller";
	else if (gc_quit_polls >= QUIT_HOLD_POLLS)
		quit_reason = "Start + Z held on the GameCube controller";
	else
		quit_reason = NULL;
	quit = quit_reason != NULL;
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

const char *lw_wii_input_quit_reason(void)
{
	return quit_reason;
}

void lw_wii_input_report(void)
{
	size_t i;
	bool any = false;

	for (i = 0; i < sizeof used / sizeof used[0]; i++) {
		if (!used[i].presses)
			continue;
		LW_LOGI(MOD, "used: %s, %lu presses", used[i].name, used[i].presses);
		any = true;
	}
	if (!any)
		LW_LOGI(MOD, "no controller was used");
}
