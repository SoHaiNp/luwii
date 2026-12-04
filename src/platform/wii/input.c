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
 *
 * And for the player's Wii Remote (#75), as it happens:
 * - why it disconnected (libogc's reason: idle for 5 minutes, its power
 *   button, the batteries, the signal lost), logged at once, before the
 *   connection line;
 * - a moment it could not be read, shorter than the half second a
 *   connection change needs (core/dropout.h: one line per dropout, a
 *   summary at exit);
 * - its battery level: when first known, when it falls 10 points, when it
 *   becomes critical, and at exit (a status report is asked every
 *   BATTERY_ASK_MS; libogc keeps the level of the last one).
 */
#include "platform/wii/wii.h"

#include <stdio.h>

#include <gccore.h>
#include <wiiuse/wpad.h>

#include "core/dropout.h"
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
#define BATTERY_STEP 10    /* percentage points a fall must reach to be logged */
#define BATTERY_ASK_MS (5u * 60u * 1000u)
#define TEST_DROPOUT_AT 120 /* --test-pad-dropout: after this many polls of a connected remote */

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

/* Wii Remote 1, the player's: its probe this poll, and its watch (#75). */
static s32 probe1;
static u32 type1;
static struct lw_dropout dropout1;
static lw_clock_ms_fn clock_ms;
static bool net_busy;
static unsigned long polls1;       /* polls with Wii Remote 1 connected */
static unsigned test_dropout_polls;
static int battery_logged = -1;    /* percent last logged, or -1 */
static bool battery_critical;
static uint32_t battery_asked_ms;
static unsigned long dropped_reports;
/* Set by libogc's disconnect callback (not in a context that may log):
 * the reason, read and logged by the next poll. */
static volatile int disconnect_reason[REMOTES] = { -1, -1, -1, -1 };
static void (*remote_power)(s32 chan);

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

static void on_disconnect(s32 chan, u8 reason)
{
	if (chan >= 0 && chan < REMOTES)
		disconnect_reason[chan] = reason;
	/* With this callback set, libogc no longer calls the power button's:
	 * passed on, as before. */
	if (reason == WPAD_DISCON_POWER_OFF && remote_power)
		remote_power(chan);
}

static const char *disconnect_text(int reason)
{
	switch (reason) {
	case WPAD_DISCON_TIMEOUT:
		return "the signal was lost (the Bluetooth link timed out)";
	case WPAD_DISCON_SYNC_PRESSED:
		return "its sync button";
	case WPAD_DISCON_BATTERY_DIED:
		return "its batteries ran out";
	case WPAD_DISCON_POWER_OFF:
		return "its power button";
	case WPAD_DISCON_IDLE_TIMEOUT:
		return "turned off by the Wii (no button touched for 5 minutes, to save the "
		       "batteries; or at exit)";
	case WPAD_DISCON_AUTH_FAILURE:
		return "an authentication failure";
	case WPAD_DISCON_REPEATED_ATTEMPTS:
		return "repeated attempts";
	default:
		return NULL;
	}
}

static void log_disconnects(void)
{
	int i;

	for (i = 0; i < REMOTES; i++) {
		int reason = disconnect_reason[i];
		const char *text;

		if (reason < 0)
			continue;
		disconnect_reason[i] = -1;
		text = disconnect_text(reason);
		if (text)
			LW_LOGI(MOD, "Wii Remote %d link closed: %s", i + 1, text);
		else
			LW_LOGI(MOD, "Wii Remote %d link closed (reason 0x%02x)", i + 1, reason);
	}
}

/* The charge from the raw level of the Wii Remote's status report, by
 * Dolphin's linear fit of the Wii's HOME menu battery bars
 * (WiimoteReport.h: charge = level / 255 * 2.46 - 0.013): about 104 is
 * full; the remote flags itself low below 32 (about 30%). */
static unsigned battery_percent(u8 level)
{
	long p = ((long)level * 24600 / 255 - 130) / 100;

	return p < 0 ? 0 : p > 100 ? 100 : (unsigned)p;
}

/* Wii Remote 1's battery, while it is connected (see the top). */
static void watch_battery(void)
{
	u8 level = WPAD_BatteryLevel(0);
	uint32_t now = clock_ms ? clock_ms() : 0;
	bool critical;

	if (now - battery_asked_ms >= BATTERY_ASK_MS) {
		battery_asked_ms = now;
		WPAD_PadStatus(0);
	}
	if (level) {
		unsigned p = battery_percent(level);

		if (battery_logged < 0 || (int)p <= battery_logged - BATTERY_STEP) {
			LW_LOGI(MOD, "Wii Remote 1 battery: about %u%% (level %u)", p, level);
			battery_logged = (int)p;
		}
	}
	critical = WPAD_IsBatteryCritical(0);
	if (critical && !battery_critical)
		LW_LOGW(MOD, "Wii Remote 1 battery critical: change the batteries");
	battery_critical = critical;
}

/* Wii Remote 1 this poll, if it was connected (see core/dropout.h). */
static void watch_dropouts(int was)
{
	const WPADData *d = WPAD_Data(0);
	char what[LW_DROPOUT_WHAT_BYTES];
	bool readable = true;

	if (remotes[0].logged != was) { /* disconnected or changed for good */
		lw_dropout_cancel(&dropout1);
		if (remotes[0].logged == NOT_CONNECTED) { /* new batteries, maybe: logged again */
			battery_logged = -1;
			battery_critical = false;
		}
		return;
	}
	if (was == NOT_CONNECTED)
		return;
	polls1++;
	if (probe1 != WPAD_ERR_NONE) {
		readable = false;
		snprintf(what, sizeof what, "%s",
		         probe1 == WPAD_ERR_NO_CONTROLLER ? "not connected"
		         : probe1 == WPAD_ERR_NOT_READY  ? "not ready"
		                                         : "error");
	} else if ((int)type1 != was) {
		readable = false;
		snprintf(what, sizeof what, "now %s, was %s", expansion_name((int)type1),
		         expansion_name(was));
	} else if (d && d->err != WPAD_ERR_NONE) {
		readable = false;
		snprintf(what, sizeof what, "data error %d", d->err);
	}
	if (test_dropout_polls && polls1 > TEST_DROPOUT_AT &&
	    polls1 <= TEST_DROPOUT_AT + test_dropout_polls) {
		readable = false;
		snprintf(what, sizeof what, "test: not ready");
	}
	lw_dropout_poll(&dropout1, readable, what, net_busy, clock_ms ? clock_ms() : 0);
	if (probe1 == WPAD_ERR_NONE)
		watch_battery();
	{
		s32 dropped = WPAD_DroppedEvents(0);

		if (dropped > 0)
			dropped_reports += (unsigned long)dropped;
	}
}

static void watch_ports(u32 gc_connected)
{
	int i;

	for (i = 0; i < REMOTES; i++) {
		u32 type = 0;
		s32 probe = WPAD_Probe(i, &type);
		int now = probe == WPAD_ERR_NONE ? (int)type : NOT_CONNECTED;
		int was = remotes[i].logged;

		if (i == 0) {
			probe1 = probe;
			type1 = type;
		}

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

void lw_wii_input_init(lw_clock_ms_fn clock)
{
	int i;

	clock_ms = clock;
	lw_dropout_init(&dropout1, "Wii Remote 1");
	WPAD_Init();
	WPAD_SetDisconnectCallback(on_disconnect);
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

	int was1 = remotes[0].logged;

	(void)user;
	WPAD_ScanPads();
	gc_connected = PAD_ScanPads();
	log_disconnects();
	watch_ports(gc_connected);
	watch_dropouts(was1);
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
	log_disconnects(); /* one that came after the last poll */
	if (polls1) {
		lw_dropout_finish(&dropout1);
		if (dropped_reports)
			LW_LOGW(MOD, "Wii Remote 1: %lu reports dropped (libogc's queue was full)",
			        dropped_reports);
		if (battery_logged >= 0 || WPAD_BatteryLevel(0))
			LW_LOGI(MOD, "Wii Remote 1 battery at exit: about %u%% (level %u)",
			        battery_percent(WPAD_BatteryLevel(0)), WPAD_BatteryLevel(0));
	}
}

void lw_wii_input_set_network_busy(bool busy)
{
	net_busy = busy;
}

void lw_wii_input_set_remote_power(void (*cb)(s32 chan))
{
	remote_power = cb;
}

void lw_wii_input_test_dropout(unsigned polls)
{
	test_dropout_polls = polls;
}
