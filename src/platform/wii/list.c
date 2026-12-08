/* The game list on the Wii (#78): core/game_list.h on the screen, driven
 * by the controllers, before the game starts. See wii.h.
 *
 * The last game picked is kept in base/last-game.dat: its file name in a
 * fixed record of LAST_BYTES bytes (NUL-padded), written through
 * core/save_file.h, so that a power cut never leaves a broken one. Only a
 * pick in the list writes it, once the game has loaded (a damaged zip is
 * not remembered): a game given in args.txt or by wiiload does not move
 * the list.
 *
 * What each zip holds (#114: a zip shows only in the list of a core that
 * can play it) is kept in base/cache/zips.txt, core/zip_index.h.
 */
#define _DEFAULT_SOURCE
#include "platform/wii/wii.h"

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <gccore.h>

#include "core/game_list.h"
#include "core/log.h"
#include "core/save_file.h"
#include "core/extensions.h"
#include "core/test_keys.h"
#include "core/zip.h"
#include "core/zip_index.h"
#include "platform/common/cli.h"

#define MOD "list"
#define LAST_FILE "last-game.dat"
#define LAST_BYTES (LW_GAME_LIST_NAME_MAX + 1)
#define PATH_LEN 512
#define INDEX_DIR "cache"
#define INDEX_FILE INDEX_DIR "/zips.txt"
#define INDEX_BYTES_MAX (8L << 20) /* LW_ZIP_INDEX_MAX lines of the longest names */
#define LEFT_OUT_NAMED 10 /* zips left out named in the log, each time the list is read */

/* --test-list (core/test_keys.h: one script each time the list shows):
 * the screenshot at this refresh; without a pick by TEST_LIMIT refreshes,
 * the list gives up (a test never hangs). */
#define TEST_SHOT 10
#define TEST_LIMIT 600

bool lw_wii_list_test_valid(const char *keys)
{
	return lw_test_keys_valid(keys);
}

/* What each zip in roms/ holds (#114), kept in base/INDEX_FILE
 * (core/zip_index.h): reading a zip's directory costs about 3 ms on a card,
 * so seconds for hundreds; a zip the same size and time as last time is
 * not opened again. Read at each scan and freed after it (nothing kept in
 * memory while a game runs); written when a scan changed it. */
static unsigned long zips_read, zips_known;

/* A file's size and time: the folder's own entry on the Wii (libdvm fills
 * d_stat while reading the folder, so no file is looked up by name). */
static bool entry_stat(const char *dir, const struct dirent *e, struct stat *st)
{
#ifdef _DIRENT_HAVE_D_STAT
	(void)dir;
	*st = e->d_stat;
	return true;
#else
	char path[PATH_LEN];

	return snprintf(path, sizeof path, "%s/%s", dir, e->d_name) < (int)sizeof path &&
	       stat(path, st) == 0;
#endif
}

static bool read_whole(const char *path, struct lw_zip_index *ix)
{
	FILE *f = fopen(path, "rb");
	long len = 0;
	char *text = NULL;
	bool ok = false;

	if (!f)
		return false;
	if (fseek(f, 0, SEEK_END) == 0 && (len = ftell(f)) > 0 && len <= INDEX_BYTES_MAX &&
	    fseek(f, 0, SEEK_SET) == 0 && (text = malloc((size_t)len)) != NULL &&
	    fread(text, 1, (size_t)len, f) == (size_t)len) {
		LW_LOGI(MOD, "%s: %lu zips", path,
		        (unsigned long)lw_zip_index_parse(ix, text, (size_t)len));
		ok = true;
	} else {
		LW_LOGW(MOD, "%s: cannot read it (%ld bytes); the zips are read again", path, len);
	}
	free(text);
	fclose(f);
	return ok;
}

static struct lw_zip_index *index_load(const char *base)
{
	char path[PATH_LEN], tmp[PATH_LEN + 8];
	struct lw_zip_index *ix = lw_zip_index_new();

	if (!ix)
		return NULL;
	snprintf(path, sizeof path, "%s/%s", base, INDEX_FILE);
	/* Only path.tmp, after a power cut between core/save_file.h's delete
	 * and rename: it is whole, and the next write puts it in place. */
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	if (!read_whole(path, ix))
		read_whole(tmp, ix); /* none: the first run, the scan writes it */
	return ix;
}

static void index_save(const char *base, const struct lw_zip_index *ix)
{
	char path[PATH_LEN];
	char *text;
	size_t len;

	if (!lw_zip_index_changed(ix))
		return;
	text = lw_zip_index_text(ix, &len);
	if (!text)
		return;
	snprintf(path, sizeof path, "%s/%s", base, INDEX_DIR);
	mkdir(path, 0777); /* there already, most times */
	snprintf(path, sizeof path, "%s/%s", base, INDEX_FILE);
	if (lw_save_file_write(path, text, len)) /* a failure is logged */
		LW_LOGI(MOD, "%s written: %lu zips", path, (unsigned long)lw_zip_index_count(ix));
	free(text);
}

/* Whether the zip e goes in the list (ix may be NULL: no memory for it).
 * read says whether a zip may be opened to find out: not once the list is
 * full, where only the index answers. */
static bool zip_listed(struct lw_zip_index *ix, const char *dir, const struct dirent *e,
                       const char *extensions, bool read, bool *other)
{
	char path[PATH_LEN];
	struct stat st;
	struct lw_zip_kinds k;
	enum lw_zip_result r = LW_ZIP_OK;
	bool have_stat = ix && entry_stat(dir, e, &st);

	*other = false;
	if (have_stat &&
	    lw_zip_index_find(ix, e->d_name, (uint64_t)st.st_size, (int64_t)st.st_mtime, &k)) {
		zips_known++;
		return lw_cli_zip_listed(r, &k, extensions, other);
	}
	if (!read)
		return true;
	if (snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path)
		return true; /* opening it says what is wrong */
	zips_read++;
	r = lw_cli_zip_kinds(path, &k);
	/* Damaged for good (not a read that failed this time): kept as "may
	 * hold anything", so it stays listed everywhere and opening it says
	 * why. */
	if (r != LW_ZIP_OK && r != LW_ZIP_READ_ERROR && r != LW_ZIP_NO_MEMORY) {
		k.exts[0] = '\0';
		k.unknown = true;
		r = LW_ZIP_OK;
	}
	if (r == LW_ZIP_OK && have_stat)
		lw_zip_index_put(ix, e->d_name, (uint64_t)st.st_size, (int64_t)st.st_mtime, &k);
	return lw_cli_zip_listed(r, &k, extensions, other);
}

static bool scan(const char *base, const char *extensions, struct lw_game_list *list)
{
	char dir[PATH_LEN];
	DIR *d;
	struct dirent *e;
	struct lw_zip_index *ix;
	unsigned long others = 0;
	uint32_t start = lw_log_now_ms();

	snprintf(dir, sizeof dir, "%s/roms", base);
	d = opendir(dir);
	if (!d)
		return false;
	ix = index_load(base);
	if (ix)
		lw_zip_index_begin(ix);
	zips_read = zips_known = 0;
	while ((e = readdir(d)) != NULL) {
		/* A full list takes no more: no zip is opened for it, but the
		 * index still answers (and keeps its zips: the other programs'
		 * lists may not be full). */
		bool full = list->count >= LW_GAME_LIST_MAX, other = false, game;

		if (!lw_game_list_is_game(e->d_name, extensions))
			continue;
		if (lw_zip_is_zip_name(e->d_name))
			game = zip_listed(ix, dir, e, extensions, !full, &other);
		else
			game = true;
		if (game)
			lw_game_list_add(list, e->d_name); /* past the limit, counted as left out */
		if (other && ++others <= LEFT_OUT_NAMED)
			LW_LOGI(MOD, "left out: %s (no game for this core inside)", e->d_name);
	}
	closedir(d);
	if (ix) {
		index_save(base, ix);
		lw_zip_index_free(ix);
	}
	/* The time it takes, and how many zips had to be opened (#114). */
	LW_LOGI(MOD, "%s read in %lu ms: %lu games; zips: %lu known, %lu read", dir,
	        (unsigned long)(lw_log_now_ms() - start), (unsigned long)list->count, zips_known,
	        zips_read);
	if (others)
		LW_LOGI(MOD, "%lu zip%s left out: no game for this core inside%s", others,
		        others == 1 ? "" : "s", others > LEFT_OUT_NAMED ? " (the first named above)" : "");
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
