/* The HOME menu on the Wii (#79): core/menu.h over the paused game. See
 * wii.h.
 *
 * Paused means: no frame runs (the core is not called), the sound stops
 * at once, and the game's last picture stays under the menu, dimmed. What
 * goes on meanwhile is the caller's tick: the achievements' timers and the
 * server's answers (rc_client_idle, so that an unlock earned just before
 * still reaches the server), the battery save and the log.
 *
 * The menu's screen is drawn by the CPU into a buffer of the EFB's size,
 * allocated with the first game (lw_wii_home_prepare): opening the menu
 * never allocates. It is drawn again only when it changes (a move, the
 * clock's minute).
 */
#include "platform/wii/wii.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "core/log.h"
#include "core/menu.h"
#include "core/test_keys.h"

#define MOD "home"
/* --test-menu: the screenshot at this refresh; nothing chosen by
 * TEST_LIMIT refreshes is a failure (a test never hangs). */
#define TEST_SHOT 10
#define TEST_LIMIT 600

static uint32_t *pixels;
static int screen_w, screen_h;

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

static bool show(const struct lw_menu *m, const char *clock)
{
	lw_menu_draw(m, pixels, (size_t)screen_w, screen_w, screen_h, clock);
	return lw_wii_video_screen(pixels);
}

enum lw_wii_home lw_wii_home_menu(const char *game, const struct lw_menu_status *status,
                                  const struct lw_wii_home_hooks *hooks, const char *test_keys,
                                  const char *test_shot)
{
	static struct lw_menu menu;
	struct lw_test_keys keys;
	char clock[8] = "", now_clock[8];
	bool test = test_keys != NULL, has_clock;
	unsigned refresh;
	uint32_t opened = lw_log_now_ms();
	enum lw_wii_home result = LW_WII_HOME_RESUME;

	if (!pixels) {
		LW_LOGW(MOD, "HOME pressed, but the menu has no memory: the game goes on");
		return LW_WII_HOME_FAILED;
	}
	if (test && !lw_test_keys_parse(test_keys, 0, &keys)) {
		LW_LOGE(MOD, "--test-menu cannot be read");
		return LW_WII_HOME_FAILED;
	}
	lw_wii_audio_pause();
	lw_menu_open(&menu, game, status);
	has_clock = !test && clock_text(clock, sizeof clock);
	if (!show(&menu, has_clock ? clock : NULL)) {
		LW_LOGE(MOD, "the menu's screen cannot show: the game goes on");
		return LW_WII_HOME_FAILED;
	}
	LW_LOGI(MOD, "HOME menu opened");

	for (refresh = 0;; refresh++) {
		unsigned buttons;
		bool redraw = false;

		if (hooks->stop()) {
			result = LW_WII_HOME_STOP;
			break;
		}
		if (test && (lw_test_keys_pressed(&keys, refresh) & LW_TEST_KEY_HOME))
			lw_wii_input_test_home(LW_TEST_KEYS_HOLD); /* as a player would, held a while */
		lw_wii_input_poll(NULL);
		buttons = lw_wii_input_nav();
		if (test) {
			if (refresh == TEST_LIMIT) {
				LW_LOGE(MOD, "--test-menu: nothing chosen in %d refreshes", TEST_LIMIT);
				break;
			}
			buttons |= lw_test_keys_buttons(&keys, refresh) & ~LW_TEST_KEY_HOME;
		}
		switch (lw_menu_input(&menu, buttons, lw_log_now_ms())) {
		case LW_MENU_MOVED:
			redraw = true;
			break;
		case LW_MENU_BACK:
			result = LW_WII_HOME_RESUME;
			goto chosen;
		case LW_MENU_CHOSEN:
			LW_LOGI(MOD, "chosen: %s", lw_menu_item_name(menu.selected));
			switch (menu.selected) {
			case LW_MENU_RESUME:
				result = LW_WII_HOME_RESUME;
				goto chosen;
			case LW_MENU_RESET:
				result = LW_WII_HOME_RESET;
				goto chosen;
			case LW_MENU_QUIT:
				result = LW_WII_HOME_QUIT;
				goto chosen;
			default: /* Achievements: its status shows beside it; more with #80 */
				break;
			}
			break;
		case LW_MENU_NONE:
			break;
		}
		if (has_clock && clock_text(now_clock, sizeof now_clock) &&
		    strcmp(now_clock, clock) != 0) {
			memcpy(clock, now_clock, sizeof clock);
			redraw = true;
		}
		if (redraw)
			show(&menu, has_clock ? clock : NULL); /* the texture exists: cannot fail */
		hooks->tick();
		lw_wii_video_osd(lw_log_now_ms());
		lw_wii_video_draw();
		if (test_shot && refresh == TEST_SHOT && !lw_wii_video_screenshot(test_shot))
			LW_LOGE(MOD, "the menu's screenshot failed");
		lw_wii_video_show();
	}
chosen:
	lw_wii_video_screen_end();
	lw_wii_input_mask_held(); /* the A that chose Resume is not the game's */
	LW_LOGI(MOD, "HOME menu closed after %lu ms%s", (unsigned long)(lw_log_now_ms() - opened),
	        result == LW_WII_HOME_RESUME ? ": the game goes on" : "");
	return result;
}
