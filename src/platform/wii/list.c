/* The game list on the Wii (#78): core/game_list.h on the screen, driven
 * by the controllers, before the game starts. See wii.h.
 *
 * The last game picked is kept in base/last-game.dat: its file name in a
 * fixed record of LAST_BYTES bytes (NUL-padded), written through
 * core/save_file.h, so that a power cut never leaves a broken one. Only a
 * pick in the list writes it: a game given in args.txt or by wiiload does
 * not move the list.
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
#include "libretro/libretro.h"

#define MOD "list"
#define LAST_FILE "last-game.dat"
#define LAST_BYTES (LW_GAME_LIST_NAME_MAX + 1)
#define PATH_LEN 512

/* --test-list: the screenshot at this refresh, the keys from TEST_START
 * on, each held TEST_HOLD refreshes then released TEST_HOLD; "held-a"
 * holds A from the first refresh until TEST_HOLD before TEST_START (as the
 * A that started the program from the Homebrew Channel), so that the
 * first key is a new press. Without a pick by TEST_LIMIT refreshes, the
 * list gives up (a test never hangs). */
#define TEST_SHOT 10
#define TEST_START 20
#define TEST_HOLD 4
#define TEST_LIMIT 600
#define TEST_KEYS_MAX 32

static const struct {
	const char *word;
	unsigned button;
} test_words[] = {
	{ "up", LW_LIST_UP },     { "down", LW_LIST_DOWN }, { "left", LW_LIST_LEFT },
	{ "right", LW_LIST_RIGHT }, { "a", LW_LIST_PICK },
};

/* The keys of a --test-list value; false if a word is unknown, or too many.
 * held: it starts with "held-a". */
static bool parse_keys(const char *text, unsigned *keys, size_t *n, bool *held)
{
	char word[16];
	const char *p = text;

	*n = 0;
	*held = false;
	while (*p) {
		size_t len = strcspn(p, ","), i;
		bool known = false;

		if (len == 0 || len >= sizeof word)
			return false;
		memcpy(word, p, len);
		word[len] = '\0';
		p += len + (p[len] == ',');
		if (strcmp(word, "held-a") == 0 && *n == 0 && !*held) {
			*held = true;
			continue;
		}
		for (i = 0; i < sizeof test_words / sizeof test_words[0] && !known; i++) {
			if (strcmp(word, test_words[i].word) != 0)
				continue;
			if (*n == TEST_KEYS_MAX)
				return false;
			keys[(*n)++] = test_words[i].button;
			known = true;
		}
		if (!known)
			return false;
	}
	return *n > 0; /* "held-a" alone could never pick */
}

bool lw_wii_list_test_valid(const char *keys)
{
	unsigned k[TEST_KEYS_MAX];
	size_t n;
	bool held;

	return parse_keys(keys, k, &n, &held);
}

/* The test's buttons at this refresh. */
static unsigned test_buttons(const unsigned *keys, size_t n, bool held, unsigned refresh)
{
	unsigned step;

	if (refresh < TEST_START)
		return held && refresh < TEST_START - TEST_HOLD ? LW_LIST_PICK : 0;
	step = (refresh - TEST_START) / TEST_HOLD;
	if (step / 2 >= n || step % 2)
		return 0;
	return keys[step / 2];
}

/* Player 1's controllers (input.c: all read as one) as the list's buttons. */
static unsigned pad_buttons(void)
{
	unsigned s = (uint16_t)lw_wii_input_state(NULL, 0, RETRO_DEVICE_JOYPAD, 0,
	                                          RETRO_DEVICE_ID_JOYPAD_MASK);
	unsigned b = 0;

	if (s & (1u << RETRO_DEVICE_ID_JOYPAD_UP))
		b |= LW_LIST_UP;
	if (s & (1u << RETRO_DEVICE_ID_JOYPAD_DOWN))
		b |= LW_LIST_DOWN;
	if (s & (1u << RETRO_DEVICE_ID_JOYPAD_LEFT))
		b |= LW_LIST_LEFT;
	if (s & (1u << RETRO_DEVICE_ID_JOYPAD_RIGHT))
		b |= LW_LIST_RIGHT;
	if (s & (1u << RETRO_DEVICE_ID_JOYPAD_A)) /* not Start: Start + Z is the GameCube's way out */
		b |= LW_LIST_PICK;
	return b;
}

static bool scan(const char *base, struct lw_game_list *list)
{
	char dir[PATH_LEN];
	DIR *d;
	struct dirent *e;

	snprintf(dir, sizeof dir, "%s/roms", base);
	d = opendir(dir);
	if (!d)
		return false;
	while ((e = readdir(d)) != NULL)
		if (lw_game_list_is_game(e->d_name))
			lw_game_list_add(list, e->d_name);
	closedir(d);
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

static void write_last(const char *base, const char *picked)
{
	char path[PATH_LEN], name[LAST_BYTES];

	last_path(base, path, sizeof path);
	memset(name, 0, sizeof name);
	snprintf(name, sizeof name, "%s", picked);
	lw_save_file_write(path, name, sizeof name); /* a failure is logged; the game still starts */
}

enum lw_wii_list lw_wii_game_list(const char *base, bool (*stop)(void), const char *test_keys,
                                  const char *test_shot, char *rom, size_t size)
{
	static struct lw_game_list list;
	char last[LAST_BYTES];
	unsigned keys[TEST_KEYS_MAX], refresh;
	size_t nkeys = 0;
	bool held = false, test = test_keys != NULL, may_write;
	uint32_t *pixels = NULL;
	int w, h;
	enum lw_wii_list result = LW_WII_LIST_FAILED;

	if (test && !parse_keys(test_keys, keys, &nkeys, &held))
		return LW_WII_LIST_FAILED; /* checked with the arguments */
	lw_game_list_init(&list);
	if (!scan(base, &list)) {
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
		lw_wii_input_poll(NULL);
		if (lw_wii_input_quit()) {
			result = LW_WII_LIST_QUIT;
			break;
		}
		buttons = pad_buttons();
		if (test) {
			if (refresh == TEST_LIMIT) {
				LW_LOGE(MOD, "--test-list: nothing picked in %d refreshes", TEST_LIMIT);
				break;
			}
			buttons |= test_buttons(keys, nkeys, held, refresh);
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
		} else if (may_write) {
			write_last(base, name);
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
