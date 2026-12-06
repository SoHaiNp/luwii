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
 * Buttons go by their printed names (A is A), not by position. HOME (on
 * the Wii Remote or the Classic Controller), or Start + Z held for a
 * second on a GameCube controller, is the HOME button (lw_wii_input_home):
 * in a game it opens the HOME menu, in the game list it goes back to the
 * loader. The console's Reset button quits at once.
 *
 * In the list and the menu (lw_wii_input_nav, core/nav.h): the D-pad or a
 * stick moves, A chooses (not Start: Start + Z is the GameCube's HOME),
 * B or HOME goes back. The login's keyboard also takes + and -, and L, R
 * and X (the sideways Wii Remote's B and A).
 *
 * For validation on a real Wii, the log (module "pad") records each
 * controller connected or disconnected (any port, with the Wii Remote's
 * expansion), once the change has lasted half a second, never per frame
 * (at most MAX_CHANGES lines a port); and at exit, player 1's controllers
 * that were used, with their presses (any button, HOME included). The HOME
 * button that left the list goes to main.c's exit line
 * (lw_wii_input_home_reason).
 *
 * The health overlay (#13) is toggled by holding, for a second, L + R on
 * the Classic Controller or the GameCube controller, or A + B on the Wii
 * Remote (held sideways, A and B are under the player's fingers but play
 * nothing): buttons the Game Boy has not, so the game sees nothing it
 * uses (the core gets L and R, and ignores them: a core that uses them,
 * such as a Game Boy Advance one, will need another combination). Once
 * per hold; release to toggle again.
 *
 * And for the player's Wii Remote (#75), as it happens:
 * - why it disconnected (libogc's reason: idle for 5 minutes, its power
 *   button, the batteries, the signal lost), logged at once, before the
 *   connection line;
 * - a moment libogc said it could not be read, shorter than the half
 *   second a connection change needs (core/dropout.h: one line per
 *   dropout, a summary at exit). Rare: libogc 3.2.1 says so only on a
 *   real disconnection or a Classic Controller's contact;
 * - the Bluetooth link's delay. The remote sends a report only when
 *   something changes (libogc's default format), so a report held up on
 *   the way leaves no trace in the data: a stop the player feels with
 *   "no dropouts" logged. So every LINK_PING_MS a status report is asked
 *   (WPAD_PadStatus: the answer carries the buttons too, and libogc then
 *   sets the same report mode again) and its round trip timed: one of
 *   LINK_SLOW_MS or more, or none within LINK_LOST_MS, is a line; a
 *   summary at exit;
 * - its battery level (from those status reports): when first known, when
 *   the raw level falls BATTERY_STEP, when it becomes critical, and at
 *   exit (the last level known: a disconnection clears libogc's).
 */
#include "platform/wii/wii.h"

#include <stdarg.h>
#include <stdio.h>

#include <gccore.h>
#include <ogc/lwp_watchdog.h>       /* gettime */
#include <ogc/machine/processor.h> /* _CPU_ISR_Disable */
#include <wiiuse/wpad.h>

#include "core/dropout.h"
#include "core/log.h"
#include "core/nav.h"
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
#define BATTERY_STEP 8     /* raw level fall to be logged again (about 8% by the fit below) */
#define LINK_PING_MS 1000u /* a status report asked this often */
#define LINK_SLOW_MS 100u  /* a round trip this long is a line: a stop a player feels */
#define LINK_LOST_MS 1000u /* no answer by then: a line, and the next ask */
#define LINK_MAX_LINES 100
#define TEST_DROPOUT_AT 120 /* --test-pad-dropout: after this many polls of a connected remote */
#define TEST_DISCONNECT_AT 300 /* --test-pad-disconnect: the Wii closes the link then */

static uint16_t state;
static bool home;
static const char *home_reason;
static unsigned gc_home_polls;
static unsigned test_home_polls; /* --test-menu: HOME held for these polls */
static uint16_t masked; /* held when the menu closed: not the game's until released */
static unsigned overlay_polls;
static bool overlay_toggled;
static const char *overlay_by;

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
static int battery_logged = -1;    /* raw level last logged, or -1 */
static u8 battery_last;            /* last non-zero level seen */
static bool battery_critical;
static unsigned long dropped_reports;
/* The link's round trips (see the top). The status callback runs in an
 * interrupt: it only stamps the time of the answer. */
static volatile u64 link_answer_ticks;
static volatile unsigned long link_answers;
static unsigned long link_asked;   /* asks so far (main thread) */
static bool link_waiting;
static u64 link_ask_ticks;
static uint32_t link_ask_ms;
static bool link_ask_busy;
static unsigned long link_trips, link_slow, link_lost;
static uint32_t link_slowest_ms;
static long link_last_ms = -1;
static unsigned link_lines;
static bool test_disconnect;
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
	 * passed on, as before (libogc's own default before main.c sets one). */
	if (reason == WPAD_DISCON_POWER_OFF) {
		if (remote_power)
			remote_power(chan);
		else
			SYS_DoPowerCB();
	}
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
		return "closed by the Wii (no button touched for 5 minutes, to save the "
		       "batteries; or LuWii closing it)";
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

static void on_status(s32 chan)
{
	if (chan == 0) {
		link_answer_ticks = gettime();
		link_answers++;
	}
}

static void link_line(const char *fmt, ...) LW_PRINTF(1, 2);

static void link_line(const char *fmt, ...)
{
	char buf[160];
	va_list ap;

	if (link_lines >= LINK_MAX_LINES)
		return;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	link_lines++;
	LW_LOGI(MOD, "%s%s", buf,
	        link_lines == LINK_MAX_LINES ? "; the last line: later ones are only counted" : "");
}

/* Wii Remote 1's link, while it is connected (see the top). */
static void watch_link(void)
{
	uint32_t now = clock_ms ? clock_ms() : 0;

	unsigned long answers;
	u64 answer_ticks;
	u32 level;

	_CPU_ISR_Disable(level); /* a 64-bit stamp, written by an interrupt */
	answers = link_answers;
	answer_ticks = link_answer_ticks;
	_CPU_ISR_Restore(level);
	if (link_waiting && answers >= link_asked) {
		uint32_t ms = (uint32_t)ticks_to_millisecs(answer_ticks - link_ask_ticks);

		link_waiting = false;
		link_trips++;
		link_last_ms = (long)ms;
		if (ms > link_slowest_ms)
			link_slowest_ms = ms;
		if (ms >= LINK_SLOW_MS) {
			link_slow++;
			link_line("Wii Remote 1 slow link: a status report came back after %lu ms, asked "
			          "at %lu.%lu s%s", (unsigned long)ms, (unsigned long)(link_ask_ms / 1000),
			          (unsigned long)(link_ask_ms % 1000 / 100),
			          link_ask_busy ? "; network busy" : "");
		}
	} else if (link_waiting && now - link_ask_ms >= LINK_LOST_MS) {
		link_waiting = false;
		link_lost++;
		link_line("Wii Remote 1 slow link: no answer to a status report in %u ms, asked at "
		          "%lu.%lu s%s", LINK_LOST_MS, (unsigned long)(link_ask_ms / 1000),
		          (unsigned long)(link_ask_ms % 1000 / 100), link_ask_busy ? "; network busy" : "");
		link_asked = answers; /* a late answer is not the next one's (or rarely is) */
	}
	if (!link_waiting && now - link_ask_ms >= LINK_PING_MS) {
		link_waiting = true;
		link_asked = answers + 1;
		link_ask_ms = now;
		link_ask_busy = net_busy;
		link_ask_ticks = gettime();
		WPAD_PadStatus(0);
	}
}

/* Wii Remote 1's battery, while it is connected (see the top). */
static void watch_battery(void)
{
	u8 level = WPAD_BatteryLevel(0);
	bool critical;

	if (level) {
		battery_last = level;
		if (battery_logged < 0 || (int)level <= battery_logged - BATTERY_STEP) {
			LW_LOGI(MOD, "Wii Remote 1 battery: about %u%% (level %u)", battery_percent(level),
			        level);
			battery_logged = level;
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
			link_waiting = false; /* its answer will not come */
			link_last_ms = -1;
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
	if (probe1 == WPAD_ERR_NONE) {
		watch_battery();
		watch_link();
	}
	if (test_disconnect && polls1 == TEST_DISCONNECT_AT)
		WPAD_Disconnect(0);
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
	WPAD_SetStatusCallback(on_status);
	PAD_Init();
	for (i = 0; i < REMOTES; i++)
		remotes[i].logged = remotes[i].pending = NOT_CONNECTED;
	for (i = 0; i < GC_PORTS; i++)
		gc_ports[i].logged = gc_ports[i].pending = NOT_CONNECTED;
}

/* Wii Remote 1's buttons at the last poll, for lw_wii_input_nav. */
static u32 nav_remote;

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
	nav_remote = remote;
	gc = PAD_ButtonsHeld(0);
	s_remote = apply(remote_sideways, sizeof remote_sideways / sizeof remote_sideways[0], remote);
	s_classic = apply(classic, sizeof classic / sizeof classic[0], remote);
	s_classic |= classic_stick(WPAD_Data(0));
	s_gc = apply(gamecube, sizeof gamecube / sizeof gamecube[0], gc);
	s_gc |= gamecube_stick();
	state = (uint16_t)(s_remote | s_classic | s_gc);
	masked &= state; /* released: the game's again */
	state &= (uint16_t)~masked;
	/* Every button counts (HOME too), and a stick as its directions. */
	count_presses(0, remote & 0xffffu);
	count_presses(1, WPAD_Data(0) && WPAD_Data(0)->exp.type == WPAD_EXP_CLASSIC
	                     ? (remote & 0xffff0000u) | classic_stick(WPAD_Data(0))
	                     : 0); /* a Nunchuk's buttons sit there too */
	count_presses(2, (gc & 0xffffu) | ((u32)gamecube_stick() << 16));

	if ((gc & (PAD_BUTTON_START | PAD_TRIGGER_Z)) == (PAD_BUTTON_START | PAD_TRIGGER_Z))
		gc_home_polls++;
	else
		gc_home_polls = 0;
	if (remote & WPAD_BUTTON_HOME)
		home_reason = "HOME on Wii Remote 1";
	else if (remote & WPAD_CLASSIC_BUTTON_HOME)
		home_reason = "HOME on the Classic Controller";
	else if (gc_home_polls >= QUIT_HOLD_POLLS)
		home_reason = "Start + Z held on the GameCube controller";
	else
		home_reason = NULL;
	if (test_home_polls) {
		test_home_polls--;
		home_reason = "HOME (a test's)";
	}
	home = home_reason != NULL;

	{
		const char *by = NULL;

		if ((remote & (WPAD_CLASSIC_BUTTON_FULL_L | WPAD_CLASSIC_BUTTON_FULL_R)) ==
		    (WPAD_CLASSIC_BUTTON_FULL_L | WPAD_CLASSIC_BUTTON_FULL_R))
			by = "L + R on the Classic Controller";
		else if ((gc & (PAD_TRIGGER_L | PAD_TRIGGER_R)) == (PAD_TRIGGER_L | PAD_TRIGGER_R))
			by = "L + R on the GameCube controller";
		else if ((remote & (WPAD_BUTTON_A | WPAD_BUTTON_B)) == (WPAD_BUTTON_A | WPAD_BUTTON_B))
			by = "A + B on Wii Remote 1";
		if (!by)
			overlay_polls = 0;
		else if (++overlay_polls == QUIT_HOLD_POLLS) { /* a second, once per hold */
			overlay_toggled = true;
			overlay_by = by;
		}
	}
}

const char *lw_wii_input_overlay_toggle(void)
{
	if (!overlay_toggled)
		return NULL;
	overlay_toggled = false;
	return overlay_by;
}

long lw_wii_input_link_ms(void)
{
	return link_last_ms;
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

bool lw_wii_input_home(void)
{
	return home;
}

const char *lw_wii_input_home_reason(void)
{
	return home_reason;
}

void lw_wii_input_test_home(unsigned polls)
{
	test_home_polls = polls;
}

void lw_wii_input_mask_held(void)
{
	masked = state;
	state = 0;
}

unsigned lw_wii_input_nav(void)
{
	static const struct {
		unsigned id, nav;
	} map[] = {
		{ RETRO_DEVICE_ID_JOYPAD_UP, LW_NAV_UP },
		{ RETRO_DEVICE_ID_JOYPAD_DOWN, LW_NAV_DOWN },
		{ RETRO_DEVICE_ID_JOYPAD_LEFT, LW_NAV_LEFT },
		{ RETRO_DEVICE_ID_JOYPAD_RIGHT, LW_NAV_RIGHT },
		{ RETRO_DEVICE_ID_JOYPAD_A, LW_NAV_PICK },
		{ RETRO_DEVICE_ID_JOYPAD_B, LW_NAV_BACK },
		{ RETRO_DEVICE_ID_JOYPAD_START, LW_NAV_PLUS },
		{ RETRO_DEVICE_ID_JOYPAD_SELECT, LW_NAV_MINUS },
		{ RETRO_DEVICE_ID_JOYPAD_L, LW_NAV_L },
		{ RETRO_DEVICE_ID_JOYPAD_R, LW_NAV_R },
		{ RETRO_DEVICE_ID_JOYPAD_X, LW_NAV_X },
	};
	unsigned b = home ? LW_NAV_HOME : 0;
	size_t i;

	for (i = 0; i < sizeof map / sizeof map[0]; i++)
		if (state & (1u << map[i].id))
			b |= map[i].nav;
	/* The Wii Remote held sideways has no L, R or X: its A and B (which
	 * play nothing in a game) are the keyboard's X and R. */
	if (nav_remote & WPAD_BUTTON_A)
		b |= LW_NAV_X;
	if (nav_remote & WPAD_BUTTON_B)
		b |= LW_NAV_R;
	return b;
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
		LW_LOGI(MOD, "Wii Remote 1 link: %lu status round trips, the slowest %lu ms; %lu of "
		        "%u ms or more, %lu unanswered", link_trips, (unsigned long)link_slowest_ms,
		        link_slow, LINK_SLOW_MS, link_lost);
		if (battery_last) /* the last known: a disconnection clears libogc's */
			LW_LOGI(MOD, "Wii Remote 1 battery, last known: about %u%% (level %u)",
			        battery_percent(battery_last), battery_last);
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

void lw_wii_input_test_disconnect(void)
{
	test_disconnect = true;
}
