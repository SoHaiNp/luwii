/* The game list on the Wii (#78): core/game_list.h on the screen, driven
 * by the controllers, before the game starts. See wii.h.
 *
 * The last game picked is kept in base/last-game.dat: its file name in a
 * fixed record of LAST_BYTES bytes (NUL-padded), written through
 * core/save_file.h, so that a power cut never leaves a broken one. Only a
 * pick in the list writes it, once the game has loaded (a damaged zip is
 * not remembered): a game given in args.txt or by wiiload does not move
 * the list.
 */
#define _DEFAULT_SOURCE
#include "platform/wii/wii.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <gccore.h>

#include "core/game_list.h"
#include "core/log.h"
#include "core/save_file.h"
#include "core/test_keys.h"
#include "platform/common/cli.h"

#define MOD "list"
#define LAST_FILE "last-game.dat"
#define LAST_BYTES (LW_GAME_LIST_NAME_MAX + 1)
#define PATH_LEN 512

/* --test-list (core/test_keys.h: one script each time the list shows):
 * the screenshot at this refresh; without a pick by TEST_LIMIT refreshes,
 * the list gives up (a test never hangs). */
#define TEST_SHOT 10
#define TEST_LIMIT 600

bool lw_wii_list_test_valid(const char *keys)
{
	return lw_test_keys_valid(keys);
}

static bool scan(const char *base, const char *extensions, struct lw_game_list *list)
{
	char dir[PATH_LEN];
	DIR *d;
	struct dirent *e;
	unsigned long others = 0;
	uint32_t start = lw_log_now_ms();
	bool other;

	snprintf(dir, sizeof dir, "%s/roms", base);
	d = opendir(dir);
	if (!d)
		return false;
	while ((e = readdir(d)) != NULL) {
		if (lw_cli_is_game_file(dir, e->d_name, extensions, &other))
			lw_game_list_add(list, e->d_name);
		others += other;
	}
	closedir(d);
	/* Each zip's directory read (#114): the time it takes, for a big card. */
	LW_LOGI(MOD, "%s read in %lu ms: %lu games", dir,
	        (unsigned long)(lw_log_now_ms() - start), (unsigned long)list->count);
	if (others)
		LW_LOGI(MOD, "%lu zip%s left out: no game for this core inside",
		        others, others == 1 ? "" : "s");
	if (list->left_out)
		LW_LOGW(MOD, "%lu games in %s left out of the list (more than %d, or a name too long)",
		        (unsigned long)list->left_out, dir, LW_GAME_LIST_MAX);
	return true;
}

static void last_path(const char *base, char *out, size_t size)
{
	snprintf(out, size, "%s/%s", base, LAST_FILE);
}

/* The last game's name ("" if none). false if the file must not be
 * written over (core/save_file.h: unreadable, or no room to keep it aside). */
static bool read_last(const char *base, char *name)
{
	char path[PATH_LEN];
	enum lw_save_load r;

	last_path(base, path, sizeof path);
	memset(name, 0, LAST_BYTES);
	r = lw_save_file_load(path, name, LAST_BYTES, NULL, 0);
	if (r != LW_SAVE_LOADED)
		memset(name, 0, LAST_BYTES);
	name[LAST_BYTES - 1] = '\0';
	return r != LW_SAVE_FAILED && r != LW_SAVE_KEEP_FULL;
}

/* Picked in the list, written to last-game.dat once it has loaded. */
static char pending[LAST_BYTES];
static bool pending_may_write;

static void write_last(const char *base, const char *picked)
{
	char path[PATH_LEN], name[LAST_BYTES];

	last_path(base, path, sizeof path);
	memset(name, 0, sizeof name);
	snprintf(name, sizeof name, "%s", picked);
	lw_save_file_write(path, name, sizeof name); /* a failure is logged; the game still starts */
}

void lw_wii_list_remember(const char *base)
{
	if (pending[0] && pending_may_write)
		write_last(base, pending);
	pending[0] = '\0';
}

enum lw_wii_list lw_wii_game_list(const char *base, const char *extensions, bool (*stop)(void),
                                  const char *test_keys, const char *test_shot, char *rom,
                                  size_t size)
{
	static struct lw_game_list list;
	static unsigned shown; /* times the list showed: the test's script */
	struct lw_test_keys keys;
	char last[LAST_BYTES];
	unsigned refresh;
	bool test = test_keys != NULL, may_write, home_up = false;
	uint32_t *pixels = NULL;
	int w, h;
	enum lw_wii_list result = LW_WII_LIST_FAILED;

	if (test && !lw_test_keys_parse(test_keys, shown, &keys)) {
		LW_LOGE(MOD, "--test-list has no script for the list's showing %u", shown + 1);
		return LW_WII_LIST_FAILED;
	}
	shown++;
	lw_game_list_init(&list);
	if (!scan(base, extensions, &list)) {
		LW_LOGE(MOD, "%s/roms cannot be read", base);
		result = LW_WII_LIST_EMPTY;
		goto done;
	}
	if (!list.count) {
		LW_LOGI(MOD, "game list: no games in %s/roms", base);
		result = LW_WII_LIST_EMPTY;
		goto done;
	}
	lw_game_list_sort(&list);
	may_write = read_last(base, last);
	if (last[0] && !lw_game_list_select(&list, last))
		LW_LOGI(MOD, "the last game picked (%s) is gone", last);
	LW_LOGI(MOD, "game list: %lu games, starting on %s", (unsigned long)list.count,
	        lw_game_list_selected(&list));

	lw_wii_video_size(&w, &h);
	if (!lw_game_list_rows(w, h)) {
		LW_LOGE(MOD, "the screen (%dx%d) is too small for the list", w, h);
		goto done;
	}
	pixels = malloc(sizeof *pixels * (size_t)w * (size_t)h);
	if (!pixels) {
		LW_LOGE(MOD, "out of memory for the list's screen (%lu bytes)",
		        (unsigned long)(sizeof *pixels * (size_t)w * (size_t)h));
		goto done;
	}
	lw_game_list_draw(&list, pixels, (size_t)w, w, h);
	if (!lw_wii_video_screen(pixels))
		goto done;

	for (refresh = 0;; refresh++) {
		unsigned buttons;

		if (stop()) {
			result = LW_WII_LIST_QUIT;
			break;
		}
		if (test && (lw_test_keys_pressed(&keys, refresh) & LW_TEST_KEY_HOME))
			lw_wii_input_test_home(LW_TEST_KEYS_HOLD);
		lw_wii_input_poll(NULL);
		/* A HOME still held from before the list (the one that closed an
		 * error screen) is not a way out: it must be up once first. */
		if (!lw_wii_input_home()) {
			home_up = true;
		} else if (home_up) {
			result = LW_WII_LIST_QUIT;
			break;
		}
		buttons = lw_wii_input_nav();
		if (test) {
			if (refresh == TEST_LIMIT) {
				LW_LOGE(MOD, "--test-list: nothing picked in %d refreshes", TEST_LIMIT);
				break;
			}
			buttons |= lw_test_keys_buttons(&keys, refresh) & ~LW_TEST_KEY_HOME;
		}
		switch (lw_game_list_input(&list, buttons, lw_log_now_ms())) {
		case LW_LIST_PICKED:
			result = LW_WII_LIST_PICKED;
			break;
		case LW_LIST_MOVED:
			lw_game_list_draw(&list, pixels, (size_t)w, w, h);
			lw_wii_video_screen(pixels); /* the texture exists: cannot fail */
			break;
		case LW_LIST_NONE:
			break;
		}
		if (result == LW_WII_LIST_PICKED)
			break;
		lw_wii_video_draw();
		if (test_shot && refresh == TEST_SHOT && !lw_wii_video_screenshot(test_shot))
			LW_LOGE(MOD, "the list's screenshot failed");
		lw_wii_video_show();
	}
	if (result == LW_WII_LIST_PICKED) {
		const char *name = lw_game_list_selected(&list);

		LW_LOGI(MOD, "game list: picked %s", name);
		if (snprintf(rom, size, "%s/roms/%s", base, name) >= (int)size) {
			LW_LOGE(MOD, "the path of %s is too long", name);
			result = LW_WII_LIST_FAILED;
		} else {
			snprintf(pending, sizeof pending, "%s", name);
			pending_may_write = may_write;
		}
	} else if (result == LW_WII_LIST_QUIT) {
		LW_LOGI(MOD, "game list: left without a game");
	}
done:
	lw_wii_video_screen_end();
	free(pixels);
	lw_game_list_free(&list);
	return result;
}
