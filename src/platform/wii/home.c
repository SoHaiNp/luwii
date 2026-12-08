/* The HOME menu on the Wii (#79): core/menu.h over the paused game, and
 * from its Achievements item the Achievements screen and the login's
 * on-screen keyboard (#80, core/keyboard.h). See wii.h.
 *
 * Paused means: no frame runs (the core is not called), the sound stops
 * at once, and the game's last picture stays under the menu, dimmed. What
 * goes on meanwhile is the caller's tick: the achievements' timers and the
 * server's answers (rc_client_idle, so that an unlock earned just before
 * still reaches the server, and a login's answer comes), the battery save
 * and the log.
 *
 * The screens are drawn by the CPU into a buffer of the EFB's size,
 * allocated with the first game (lw_wii_home_prepare): opening the menu
 * never allocates. A screen is drawn again only when it changes (a move,
 * the clock's minute, the keyboard's cursor blinking, the account's state).
 *
 * The password typed on the keyboard is handed to the login and wiped at
 * once; it is never drawn (dots) or logged.
 */
#include "platform/wii/wii.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "core/keyboard.h"
#include "core/log.h"
#include "core/menu.h"
#include "core/osd.h"
#include "core/test_keys.h"
#include "core/ui.h"

#define MOD "home"
/* --test-menu: the menu's screenshot at this refresh; nothing chosen by
 * TEST_LIMIT refreshes is a failure (a test never hangs). */
#define TEST_SHOT 10
#define TEST_LIMIT 3000
#define TEST_SHOTS 4
#define BLINK_MS 500

static uint32_t *pixels;
static int screen_w, screen_h;
static unsigned shots_slot; /* --test-menu-shot's slot screenshots, all openings */

enum screen { SCREEN_MENU, SCREEN_ACCOUNT, SCREEN_KEYBOARD };

/* Everything the menu's loop keeps. */
static struct {
	struct lw_menu menu, account;
	struct lw_keyboard keyboard;
	enum screen screen;
	const struct lw_wii_home_hooks *hooks;
	bool logging_in; /* the keyboard's login is under way */
	bool saving;     /* a Save state's writes are under way (#103) */
	bool test;
	char clock[8];
	bool has_clock;
	bool cursor;
	uint32_t blink_at;
} h;

bool lw_wii_home_prepare(void)
{
	if (pixels)
		return true;
	lw_wii_video_size(&screen_w, &screen_h);
	if (screen_w <= 0 || screen_h <= 0)
		return false;
	pixels = malloc(sizeof *pixels * (size_t)screen_w * (size_t)screen_h);
	if (!pixels) {
		LW_LOGW(MOD, "no memory for the HOME menu (%lu bytes): it will not show",
		        (unsigned long)(sizeof *pixels * (size_t)screen_w * (size_t)screen_h));
		return false;
	}
	return true;
}

/* "HH:MM" from the Wii's clock; false if it has none. */
static bool clock_text(char *out, size_t size)
{
	time_t now = time(NULL);
	struct tm tm;

	if (now == (time_t)-1 || !localtime_r(&now, &tm))
		return false;
	snprintf(out, size, "%02d:%02d", tm.tm_hour, tm.tm_min);
	return true;
}

/* The account's lines: a heading, then up to three. */
static void status_lines(const struct lw_wii_account *a, const char *heading,
                         struct lw_menu_status *st)
{
	const struct lw_cheevos_summary *sum = &a->sum;
	unsigned n = 0;

	memset(st, 0, sizeof *st);
#define LINE(...) snprintf(st->lines[n++], sizeof st->lines[0], __VA_ARGS__)
	LINE("%s", heading);
	if (!a->available) {
		LINE("Turned off");
		LINE("(--no-achievements)");
	} else if (!a->on) {
		LINE("Achievements are off");
		LINE("Nothing is sent to");
		LINE("RetroAchievements.");
	} else if (!a->started) {
		LINE("Unavailable");
		LINE("(see the log)");
	} else if (sum->login_retrying) { /* no answer: tried again in the background (#92) */
		LINE("Login failed:");
		LINE("trying again");
	} else if (sum->logging_in) { /* a token login: the game may be loading */
		LINE("Logging in...");
	} else {
		switch (sum->state) {
		case LW_CHEEVOS_LOGGED_OUT:
		case LW_CHEEVOS_OFF:
			LINE("Not logged in");
			LINE("Log in to earn");
			LINE("achievements.");
			break;
		case LW_CHEEVOS_LOGGING_IN:
			LINE("Logging in...");
			break;
		case LW_CHEEVOS_FAILED:
			if (sum->logged_in) { /* the game's achievements failed */
				LINE("%s", sum->user);
				LINE("Unavailable");
				LINE("(see the log)");
			} else if (sum->login_error == LW_CHEEVOS_LOGIN_CREDENTIALS) {
				LINE("Login failed:");
				LINE("log in again");
			} else if (sum->login_error == LW_CHEEVOS_LOGIN_NO_ANSWER) {
				LINE("Login failed:");
				LINE(a->online ? "no answer" : "no network");
			} else {
				LINE("Login failed");
				LINE("(see the log)");
			}
			break;
		case LW_CHEEVOS_ACTIVE:
			LINE("%s", sum->user);
			LINE("%u of %u unlocked", sum->unlocked, sum->total);
			LINE("Casual mode");
			break;
		case LW_CHEEVOS_NO_GAME:
			LINE("%s", sum->user);
			LINE("No achievements");
			LINE("for this game");
			break;
		default: /* logged in, the game's achievements loading */
			LINE("%s", sum->user);
			LINE("%u points", sum->points);
			LINE("Loading...");
			break;
		}
	}
#undef LINE
	st->count = n;
}

static void account_now(struct lw_wii_account *a)
{
	memset(a, 0, sizeof *a);
	if (h.hooks->account)
		h.hooks->account(a);
}

static bool logged_in(const struct lw_wii_account *a)
{
	return a->started && a->sum.logged_in;
}

static bool show(void)
{
	const char *clock = h.has_clock ? h.clock : NULL;

	switch (h.screen) {
	case SCREEN_MENU:
		lw_menu_draw(&h.menu, pixels, (size_t)screen_w, screen_w, screen_h, clock);
		break;
	case SCREEN_ACCOUNT:
		lw_menu_draw(&h.account, pixels, (size_t)screen_w, screen_w, screen_h, clock);
		break;
	case SCREEN_KEYBOARD:
		lw_keyboard_draw(&h.keyboard, pixels, (size_t)screen_w, screen_w, screen_h, clock,
		                 h.cursor);
		break;
	}
	return lw_wii_video_screen(pixels);
}

/* The menu's item lines for the Achievements item, now. */
static void refresh_menu_status(void)
{
	struct lw_wii_account a;

	account_now(&a);
	status_lines(&a, "RetroAchievements", &h.menu.status);
}

static bool refresh_account(void)
{
	struct lw_wii_account a;
	struct lw_menu_status st;

	account_now(&a);
	status_lines(&a, "Account", &st);
	return lw_menu_update_account(&h.account, a.on, logged_in(&a), &st);
}

/* selected: the row the cursor starts on (kept if there is no such row). */
static void open_account(unsigned selected)
{
	struct lw_wii_account a;
	struct lw_menu_status st;

	account_now(&a);
	status_lines(&a, "Account", &st);
	lw_menu_open_account(&h.account, a.on, logged_in(&a), &st);
	if (selected < h.account.count)
		h.account.selected = selected;
	h.screen = SCREEN_ACCOUNT;
	LW_LOGI(MOD, "Achievements screen opened");
}

static void back_to_menu(void)
{
	lw_nav_init(&h.menu.nav); /* the B that came back is not the menu's */
	refresh_menu_status();
	h.screen = SCREEN_MENU;
}

/* A choice on the Achievements screen. */
static void account_chosen(void)
{
	struct lw_wii_account a;

	account_now(&a);
	if (h.account.selected == LW_ACCOUNT_TOGGLE) {
		bool saved = h.hooks->set_achievements && h.hooks->set_achievements(!a.on);

		LW_LOGI(MOD, "achievements turned %s%s", a.on ? "off" : "on",
		        saved ? "" : " (the setting could not be saved)");
		lw_menu_set_message(&h.account,
		                    !saved ? "Could not save the setting (see the log)."
		                           : (a.on ? "Achievements turned off." : "Achievements turned on."),
		                    saved ? LW_UI_GOLD : LW_UI_ACCENT);
		refresh_account();
		return;
	}
	if (logged_in(&a)) {
		bool deleted = lw_wii_ra_logout();

		lw_menu_set_message(&h.account,
		                    deleted ? "Logged out." : "Logged out (see the log).",
		                    deleted ? LW_UI_GOLD : LW_UI_ACCENT);
		refresh_account();
		return;
	}
	if (!a.started) {
		lw_menu_set_message(&h.account, "Achievements are unavailable (see the log).",
		                    LW_UI_ACCENT);
		return;
	}
	if (a.sum.logging_in) {
		lw_menu_set_message(&h.account, "Logging in: wait a moment.", LW_UI_GOLD);
		return;
	}
	lw_keyboard_open(&h.keyboard, lw_wii_ra_last_user());
	h.screen = SCREEN_KEYBOARD;
	h.cursor = true;
	h.blink_at = lw_log_now_ms() + BLINK_MS;
	LW_LOGI(MOD, "login keyboard opened");
}

static void submit_login(void)
{
	char text[LW_KEYBOARD_MESSAGE_MAX];
	struct lw_wii_account a;

	/* A background retry of the stored login is under way (#92; it was
	 * due as the keyboard opened): the typed text is kept, Done again
	 * once it is over. */
	account_now(&a);
	if (a.sum.logging_in) {
		LW_LOGI(MOD, "Done while a login is under way: wait");
		lw_keyboard_set_message(&h.keyboard, "Logging in: wait a moment.", LW_UI_GOLD);
		return;
	}
	LW_LOGI(MOD, "logging in as %s from the keyboard", h.keyboard.user);
	if (!lw_wii_ra_login(h.keyboard.user, h.keyboard.password)) {
		lw_keyboard_wipe_password(&h.keyboard);
		lw_keyboard_set_message(&h.keyboard, "Achievements are unavailable (see the log).",
		                        LW_UI_ACCENT);
		return;
	}
	lw_keyboard_wipe_password(&h.keyboard); /* the request holds its own copy */
	snprintf(text, sizeof text, "Logging in as %s...", h.keyboard.user);
	lw_keyboard_set_busy(&h.keyboard, true, text, LW_UI_TEXT);
	h.logging_in = true;
}

/* While the keyboard's login is under way: its outcome, once it comes. */
static bool login_outcome(void)
{
	struct lw_wii_account a;
	char text[LW_MENU_TEXT_MAX];

	account_now(&a);
	if (a.sum.logging_in)
		return false;
	h.logging_in = false;
	if (a.sum.logged_in) {
		LW_LOGI(MOD, "logged in from the keyboard");
		if (lw_wii_ra_token_saved())
			snprintf(text, sizeof text, "Logged in as %.32s.", a.sum.user);
		else
			snprintf(text, sizeof text, "Logged in, but the token was not saved.");
		lw_keyboard_close(&h.keyboard);
		open_account(LW_ACCOUNT_LOGIN); /* now Log out */
		lw_menu_set_message(&h.account, text, lw_wii_ra_token_saved() ? LW_UI_GOLD : LW_UI_ACCENT);
		return true;
	}
	switch (a.sum.login_error) {
	case LW_CHEEVOS_LOGIN_CREDENTIALS:
		snprintf(text, sizeof text, "Wrong user name or password.");
		break;
	case LW_CHEEVOS_LOGIN_NO_ANSWER:
		snprintf(text, sizeof text, "%s",
		         a.online ? "RetroAchievements did not answer. Try again later."
		                  : "No network: check the Wii's Internet settings.");
		break;
	default:
		snprintf(text, sizeof text, "Login failed (see the log).");
		break;
	}
	LW_LOGI(MOD, "the keyboard's login failed: %s", text);
	lw_keyboard_set_busy(&h.keyboard, false, text, LW_UI_ACCENT);
	return true;
}

/* --test-menu-shot FILE: FILE-<what>-<n>.ppm. */
static void test_shot_of(const char *test_shot, const char *what, unsigned n_shot)
{
	char path[512];
	size_t n = strlen(test_shot);

	if (n > 4 && strcmp(test_shot + n - 4, ".ppm") == 0)
		n -= 4;
	snprintf(path, sizeof path, "%.*s-%s-%u.ppm", (int)n, test_shot, what, n_shot);
	if (!lw_wii_video_screenshot(path))
		LW_LOGE(MOD, "the %s screenshot failed", what);
}

/* What the slot box shows of the current slot, from the card. */
static void slot_view(void)
{
	struct lw_menu_slot v;

	memset(&v, 0, sizeof v);
	if (h.hooks->slot)
		h.hooks->slot(h.menu.slot, &v);
	lw_menu_slot_shown(&h.menu, &v);
}

/* The outcome of Save state or Load state in the menu's message. */
static void state_outcome(enum lw_savestate_result r, unsigned slot)
{
	char text[LW_MENU_TEXT_MAX];

	lw_savestate_message(r, slot, text, sizeof text);
	lw_menu_set_message(&h.menu, text,
	                    r == LW_SAVESTATE_SAVED    ? LW_UI_GOLD
	                    : r == LW_SAVESTATE_SAVING ? LW_UI_TEXT
	                                               : LW_UI_ACCENT);
	if (r == LW_SAVESTATE_SAVED)
		slot_view();
}

/* Save state or Load state chosen (#103). true: a state was loaded (the
 * game goes on from it). A save's writes may go on (h.saving: the menu
 * waits for them, still reading the controllers and drawing). */
static bool state_chosen(bool save)
{
	enum lw_savestate_result r;
	unsigned slot = h.menu.slot;

	if (!h.hooks->save_state || !h.hooks->load_state)
		return false;
	r = save ? h.hooks->save_state(slot) : h.hooks->load_state(slot);
	if (r == LW_SAVESTATE_LOADED) {
		char text[LW_MENU_TEXT_MAX];

		lw_savestate_message(r, slot, text, sizeof text);
		lw_osd_push(LW_OSD_INFO, "SAVE STATE", text, NULL); /* over the game, once resumed */
		return true;
	}
	h.saving = r == LW_SAVESTATE_SAVING;
	state_outcome(r, slot);
	return false;
}

enum lw_wii_home lw_wii_home_menu(const char *game, const struct lw_wii_home_hooks *hooks,
                                  const char *test_keys, unsigned test_which,
                                  const char *test_shot)
{
	struct lw_test_keys keys;
	char now_clock[8];
	unsigned refresh, script = 0;
	uint32_t opened = lw_log_now_ms();
	enum lw_wii_home result = LW_WII_HOME_RESUME;
	unsigned shots_account = 0, shots_keyboard = 0;

	if (!pixels) {
		LW_LOGW(MOD, "HOME pressed, but the menu has no memory: the game goes on");
		return LW_WII_HOME_FAILED;
	}
	memset(&h, 0, sizeof h);
	h.hooks = hooks;
	h.test = test_keys != NULL;
	if (h.test && !lw_test_keys_parse(test_keys, test_which, &keys)) {
		LW_LOGE(MOD, "--test-menu cannot be read");
		return LW_WII_HOME_FAILED;
	}
	lw_wii_audio_pause();
	lw_osd_pause(opened); /* a popup waits under the menu, its time kept */
	lw_menu_open(&h.menu, game, NULL);
	if (hooks->slot) {
		lw_menu_set_slots(&h.menu, LW_SAVESTATE_SLOTS, lw_savestate_current());
		slot_view();
	}
	refresh_menu_status();
	h.has_clock = !h.test && clock_text(h.clock, sizeof h.clock);
	h.screen = SCREEN_MENU;
	if (!show()) {
		LW_LOGE(MOD, "the menu's screen cannot show: the game goes on");
		return LW_WII_HOME_FAILED;
	}
	LW_LOGI(MOD, "HOME menu opened");

	for (refresh = 0;; refresh++) {
		unsigned buttons;
		bool redraw = false, done = false, saved_now = false;
		enum screen was = h.screen;

		if (hooks->stop()) {
			result = LW_WII_HOME_STOP;
			lw_keyboard_close(&h.keyboard);
			break;
		}
		/* The script's time stands still while a login is under way: its
		 * keys come after the answer, as a player's would. */
		if (h.test && !h.logging_in && !h.saving &&
		    (lw_test_keys_pressed(&keys, script) & LW_TEST_KEY_HOME))
			lw_wii_input_test_home(LW_TEST_KEYS_HOLD); /* as a player would, held a while */
		lw_wii_input_poll(NULL);
		buttons = lw_wii_input_nav();
		if (h.test) {
			if (refresh == TEST_LIMIT) {
				LW_LOGE(MOD, "--test-menu: nothing chosen in %d refreshes", TEST_LIMIT);
				lw_keyboard_close(&h.keyboard);
				break;
			}
			if (!h.logging_in && !h.saving)
				buttons |= lw_test_keys_buttons(&keys, script++) & ~LW_TEST_KEY_HOME;
		}
		switch (h.screen) {
		case SCREEN_MENU:
			if (h.saving) {
				/* Nothing chosen meanwhile; a button held through the save
				 * counts once released and pressed again. */
				enum lw_savestate_result r = lw_savestate_poll();

				if (r != LW_SAVESTATE_SAVING) {
					h.saving = false;
					state_outcome(r, h.menu.slot);
					lw_nav_init(&h.menu.nav);
					saved_now = true;
					redraw = true;
				}
				break;
			}
			switch (lw_menu_input(&h.menu, buttons, lw_log_now_ms())) {
			case LW_MENU_MOVED:
				lw_menu_set_message(&h.menu, "", 0); /* the last outcome: of another item */
				redraw = true;
				break;
			case LW_MENU_SLOT:
				lw_menu_set_message(&h.menu, "", 0);
				slot_view();
				redraw = true;
				break;
			case LW_MENU_BACK:
				result = LW_WII_HOME_RESUME;
				done = true;
				break;
			case LW_MENU_CHOSEN:
				LW_LOGI(MOD, "chosen: %s", lw_menu_item_name(h.menu.selected));
				switch (h.menu.selected) {
				case LW_MENU_RESUME:
					result = LW_WII_HOME_RESUME;
					done = true;
					break;
				case LW_MENU_SAVE_STATE:
					state_chosen(true);
					saved_now = !h.saving; /* else once written */
					redraw = true;
					break;
				case LW_MENU_LOAD_STATE:
					if (state_chosen(false)) {
						result = LW_WII_HOME_LOADED;
						done = true;
					} else {
						redraw = true;
					}
					break;
				case LW_MENU_RESET:
					result = LW_WII_HOME_RESET;
					done = true;
					break;
				case LW_MENU_QUIT:
					result = LW_WII_HOME_QUIT;
					done = true;
					break;
				default: { /* Achievements */
					struct lw_wii_account a;

					account_now(&a);
					if (a.available) {
						open_account(LW_ACCOUNT_TOGGLE);
						redraw = true;
					}
					break;
				}
				}
				break;
			case LW_MENU_NONE:
				break;
			}
			break;
		case SCREEN_ACCOUNT:
			switch (lw_menu_input(&h.account, buttons, lw_log_now_ms())) {
			case LW_MENU_MOVED:
			case LW_MENU_SLOT: /* never: no slots there */
				redraw = true;
				break;
			case LW_MENU_BACK:
				back_to_menu();
				redraw = true;
				break;
			case LW_MENU_CHOSEN:
				account_chosen();
				redraw = true;
				break;
			case LW_MENU_NONE:
				break;
			}
			if (h.screen == SCREEN_ACCOUNT && refresh_account())
				redraw = true;
			break;
		case SCREEN_KEYBOARD:
			if (h.logging_in) {
				/* Only HOME: the login given up (a slow network can take
				 * a minute to fail). */
				if (lw_keyboard_input(&h.keyboard, buttons, lw_log_now_ms()) ==
				    LW_KEYBOARD_CANCEL) {
					lw_cheevos_cancel_login();
					h.logging_in = false;
					lw_keyboard_set_busy(&h.keyboard, false, "Login cancelled.", LW_UI_GOLD);
					redraw = true;
				} else if (login_outcome()) {
					redraw = true;
				}
				break;
			}
			switch (lw_keyboard_input(&h.keyboard, buttons, lw_log_now_ms())) {
			case LW_KEYBOARD_CHANGED:
				redraw = true;
				break;
			case LW_KEYBOARD_SUBMIT:
				submit_login();
				redraw = true;
				break;
			case LW_KEYBOARD_CANCEL:
				LW_LOGI(MOD, "login keyboard cancelled");
				lw_keyboard_close(&h.keyboard);
				open_account(LW_ACCOUNT_LOGIN);
				redraw = true;
				break;
			case LW_KEYBOARD_NONE:
				break;
			}
			if (h.screen == SCREEN_KEYBOARD && !h.test &&
			    (int32_t)(lw_log_now_ms() - h.blink_at) >= 0) {
				h.cursor = !h.cursor;
				h.blink_at = lw_log_now_ms() + BLINK_MS;
				redraw = true;
			}
			break;
		}
		if (done)
			break;
		if (h.has_clock && clock_text(now_clock, sizeof now_clock) &&
		    strcmp(now_clock, h.clock) != 0) {
			memcpy(h.clock, now_clock, sizeof h.clock);
			redraw = true;
		}
		if (h.screen != was)
			redraw = true;
		if (redraw)
			show(); /* the texture exists: cannot fail */
		/* The stored login's retries wait while the keyboard is open: its
		 * own login comes (#92). */
		lw_cheevos_hold_retries(h.screen == SCREEN_KEYBOARD);
		hooks->tick();
		lw_wii_video_draw();
		if (test_shot) {
			if (refresh == TEST_SHOT && !lw_wii_video_screenshot(test_shot))
				LW_LOGE(MOD, "the menu's screenshot failed");
			/* Each time a screen shows (its first refresh), up to 4. */
			if (h.screen != was && h.screen == SCREEN_ACCOUNT && shots_account < TEST_SHOTS)
				test_shot_of(test_shot, "account", ++shots_account);
			if (h.screen != was && h.screen == SCREEN_KEYBOARD && shots_keyboard < TEST_SHOTS)
				test_shot_of(test_shot, "keyboard", ++shots_keyboard);
			/* After each Save state (its outcome and the slot's picture). */
			if (saved_now && shots_slot < TEST_SHOTS)
				test_shot_of(test_shot, "slot", ++shots_slot);
		}
		lw_wii_video_show();
	}
	lw_cheevos_hold_retries(false);
	lw_wii_video_screen_end();
	lw_osd_resume(lw_log_now_ms());
	lw_wii_input_mask_held(); /* the A that chose Resume is not the game's */
	LW_LOGI(MOD, "HOME menu closed after %lu ms%s", (unsigned long)(lw_log_now_ms() - opened),
	        result == LW_WII_HOME_RESUME ? ": the game goes on" : "");
	return result;
}
