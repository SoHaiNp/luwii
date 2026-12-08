/* The consoles screen and the game list on the Wii (#78, #115):
 * core/console_list.h and core/game_list.h on the screen, driven by the
 * controllers, before the game starts. See wii.h.
 *
 * The last game picked of each console is kept in
 * base/last-game/<console>.dat, the console's CORE_SYSTEM ("gb"): its file
 * name in a fixed record of LAST_BYTES bytes (NUL-padded), written through
 * core/save_file.h, so that a power cut never leaves a broken one. A
 * console with none yet starts on the game named in base/last-game.dat,
 * the one file of v0.1.0 and of the program before the consoles screen,
 * if its list has that game; that file is never written again. The last
 * console used is kept the same way in base/last-console.dat. Only a pick
 * in the list writes them, once the game has loaded (a damaged zip is not
 * remembered), and only what changed: a game given in args.txt or by
 * wiiload moves neither.
 *
 * What each zip holds (#114: a zip shows only in the list of a core that
 * can play it, and counts only for its console) is kept in
 * base/cache/zips.txt, core/zip_index.h.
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

#include "core/console_list.h"
#include "core/game_list.h"
#include "core/log.h"
#include "core/save_file.h"
#include "core/extensions.h"
#include "core/test_keys.h"
#include "core/zip.h"
#include "core/zip_index.h"
#include "platform/common/cli.h"

#define MOD "list"
#define LAST_DIR "last-game"
#define OLD_LAST_FILE "last-game.dat" /* v0.1.0's: read, never written */
#define LAST_BYTES (LW_GAME_LIST_NAME_MAX + 1)
#define CONSOLE_FILE "last-console.dat"
#define CONSOLE_BYTES 32 /* the console's CORE_SYSTEM, NUL-padded */
#define PATH_LEN 512
#define INDEX_DIR "cache"
#define INDEX_FILE INDEX_DIR "/zips.txt"
#define INDEX_BYTES_MAX (8L << 20) /* LW_ZIP_INDEX_MAX lines of the longest names */
#define LEFT_OUT_NAMED 10 /* zips left out named in the log, each time the folder is read */

/* --test-list and --test-consoles (core/test_keys.h: one script each time
 * the screen shows): the screenshot at this refresh; without a pick by
 * TEST_LIMIT refreshes, the screen gives up (a test never hangs). */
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

/* What the zip e holds (ix may be NULL: no memory for it), into r and k.
 * read says whether it may be opened to find out: not once the list is
 * full, where only the index answers. false: not known (shown in every
 * list; opening it says what is wrong). */
static bool zip_kinds(struct lw_zip_index *ix, const char *dir, const struct dirent *e, bool read,
                      enum lw_zip_result *r, struct lw_zip_kinds *k)
{
	char path[PATH_LEN];
	struct stat st;
	bool have_stat = ix && entry_stat(dir, e, &st);

	*r = LW_ZIP_OK;
	if (have_stat &&
	    lw_zip_index_find(ix, e->d_name, (uint64_t)st.st_size, (int64_t)st.st_mtime, k)) {
		zips_known++;
		return true;
	}
	if (!read || snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path)
		return false;
	zips_read++;
	*r = lw_cli_zip_kinds(path, k);
	/* Damaged for good (not a read that failed this time): kept as "may
	 * hold anything", so it stays listed everywhere and opening it says
	 * why. */
	if (*r != LW_ZIP_OK && *r != LW_ZIP_READ_ERROR && *r != LW_ZIP_NO_MEMORY) {
		k->exts[0] = '\0';
		k->unknown = true;
		*r = LW_ZIP_OK;
	}
	if (*r == LW_ZIP_OK && have_stat)
		lw_zip_index_put(ix, e->d_name, (uint64_t)st.st_size, (int64_t)st.st_mtime, k);
	return true;
}

/* Reads base/roms once: how many games each console has (counts[i], by
 * consoles[i].extensions), and, if list, the names of the games of console
 * want into it. all: every console's extensions together (a zip with none
 * of them inside is left out, and named in the log). */
static bool scan(const char *base, const struct lw_wii_console *consoles, size_t n,
                 const char *all, size_t *counts, size_t want, struct lw_game_list *list)
{
	char dir[PATH_LEN];
	DIR *d;
	struct dirent *e;
	struct lw_zip_index *ix;
	unsigned long others = 0, too_long = 0;
	uint32_t start = lw_log_now_ms();
	size_t i, total = 0;

	snprintf(dir, sizeof dir, "%s/roms", base);
	d = opendir(dir);
	if (!d)
		return false;
	ix = index_load(base);
	if (ix)
		lw_zip_index_begin(ix);
	zips_read = zips_known = 0;
	memset(counts, 0, n * sizeof *counts);
	while ((e = readdir(d)) != NULL) {
		/* A full list takes no more: no zip is opened for it, but the
		 * index still answers (and keeps its zips: the other consoles'
		 * lists may not be full). */
		bool full = list && list->count >= LW_GAME_LIST_MAX, known = true, other = false;
		enum lw_zip_result r = LW_ZIP_OK;
		struct lw_zip_kinds k;
		bool zip;

		bool counted = false;

		if (!lw_game_list_is_game(e->d_name, all))
			continue;
		/* A name the list cannot keep is not counted either: a card
		 * never says "1 game" for a list that shows none. */
		if (strlen(e->d_name) > LW_GAME_LIST_NAME_MAX) {
			too_long++;
			continue;
		}
		zip = lw_zip_is_zip_name(e->d_name);
		if (zip) {
			known = zip_kinds(ix, dir, e, !full, &r, &k);
			if (known && !lw_cli_zip_listed(r, &k, all, &other))
				other = true;
		}
		if (other) {
			if (++others <= LEFT_OUT_NAMED)
				LW_LOGI(MOD, "left out: %s (no game for any core inside)", e->d_name);
			continue;
		}
		for (i = 0; i < n; i++) {
			bool game, unused;

			if (!zip)
				game = lw_game_list_is_game(e->d_name, consoles[i].extensions);
			else
				game = !known || lw_cli_zip_listed(r, &k, consoles[i].extensions, &unused);
			if (!game)
				continue;
			counts[i]++;
			if (!counted)
				total++; /* files: a zip with two consoles' games once */
			counted = true;
			if (list && i == want)
				lw_game_list_add(list, e->d_name); /* past the limit, counted as left out */
		}
	}
	closedir(d);
	if (ix) {
		index_save(base, ix);
		lw_zip_index_free(ix);
	}
	/* The time it takes, and how many zips had to be opened (#114). */
	LW_LOGI(MOD, "%s read in %lu ms: %lu games; zips: %lu known, %lu read", dir,
	        (unsigned long)(lw_log_now_ms() - start), (unsigned long)total, zips_known,
	        zips_read);
	if (others)
		LW_LOGI(MOD, "%lu zip%s left out: no game for any core inside%s", others,
		        others == 1 ? "" : "s", others > LEFT_OUT_NAMED ? " (the first named above)" : "");
	if (too_long)
		LW_LOGW(MOD, "%lu files in %s left out: names longer than %d bytes", too_long, dir,
		        LW_GAME_LIST_NAME_MAX);
	if (list && list->left_out)
		LW_LOGW(MOD, "%lu games in %s left out of the list (more than %d, or a name too long)",
		        (unsigned long)list->left_out, dir, LW_GAME_LIST_MAX);
	return true;
}

/* A record of size bytes from base/name: a NUL-terminated name ("" if
 * none). Returns core/save_file.h's answer. */
static enum lw_save_load read_record(const char *base, const char *name, char *out, size_t size)
{
	char path[PATH_LEN];
	enum lw_save_load r;

	snprintf(path, sizeof path, "%s/%s", base, name);
	memset(out, 0, size);
	r = lw_save_file_load(path, out, size, NULL, 0);
	if (r != LW_SAVE_LOADED)
		memset(out, 0, size);
	out[size - 1] = '\0';
	return r;
}

/* Writes text to base/name as a record of size bytes, if it holds
 * something else and may be written over (core/save_file.h: not when
 * unreadable, or with no room to keep it aside). A failure is logged; the
 * game still starts. */
static void write_record(const char *base, const char *name, const char *text, size_t size)
{
	char path[PATH_LEN], old[LAST_BYTES], rec[LAST_BYTES];
	enum lw_save_load r = read_record(base, name, old, size);

	if ((r == LW_SAVE_LOADED && strcmp(old, text) == 0) || r == LW_SAVE_FAILED ||
	    r == LW_SAVE_KEEP_FULL)
		return;
	memset(rec, 0, sizeof rec);
	snprintf(rec, size, "%s", text);
	snprintf(path, sizeof path, "%s/%s", base, name);
	lw_save_file_write(path, rec, size);
}

static void last_name(const char *system, char *out, size_t size)
{
	snprintf(out, size, "%s/%s.dat", LAST_DIR, system);
}

/* The last game of that console ("" if none): its own record, else v0.1.0's
 * (from_old set). */
static void read_last(const char *base, const char *system, char *name, bool *from_old)
{
	char file[64];

	last_name(system, file, sizeof file);
	*from_old = false;
	if (read_record(base, file, name, LAST_BYTES) == LW_SAVE_NONE) {
		read_record(base, OLD_LAST_FILE, name, LAST_BYTES);
		*from_old = name[0] != '\0';
	}
}

/* Picked in the list, written once the game has loaded. */
static char pending[LAST_BYTES];
static char pending_system[CONSOLE_BYTES];

void lw_wii_list_remember(const char *base)
{
	char path[PATH_LEN], file[64];

	if (pending[0]) {
		snprintf(path, sizeof path, "%s/%s", base, LAST_DIR);
		mkdir(path, 0777); /* there already, most times */
		last_name(pending_system, file, sizeof file);
		write_record(base, file, pending, LAST_BYTES);
		write_record(base, CONSOLE_FILE, pending_system, CONSOLE_BYTES);
	}
	pending[0] = '\0';
}

size_t lw_wii_last_console(const char *base, const struct lw_wii_console *consoles, size_t n)
{
	char system[CONSOLE_BYTES];
	size_t i;

	read_record(base, CONSOLE_FILE, system, sizeof system);
	for (i = 0; system[0] && i < n; i++)
		if (strcmp(consoles[i].system, system) == 0)
			return i;
	return 0;
}

/* One screen (the consoles or a game list) until it is done: its input
 * and drawing, and what both screens share (HOME, the test's keys and
 * screenshot). */
enum screen_step {
	STEP_NONE,   /* nothing changed */
	STEP_DRAW,   /* draw again */
	STEP_PICKED  /* done: something was picked */
};

struct screen {
	const char *flag;   /* the test's option, for its errors: "--test-list" */
	unsigned *shown;    /* times this screen showed: the test's script */
	enum screen_step (*input)(void *ctx, unsigned buttons, uint32_t now_ms);
	void (*draw)(void *ctx, uint32_t *pixels, int w, int h);
	void *ctx;
};

static enum lw_wii_list run_screen(const struct screen *sc, bool (*stop)(void),
                                   const char *test_keys, const char *test_shot)
{
	struct lw_test_keys keys;
	unsigned refresh;
	bool test = test_keys != NULL, home_up = false;
	uint32_t *pixels;
	int w, h;
	enum lw_wii_list result = LW_WII_LIST_FAILED;

	if (test && !lw_test_keys_parse(test_keys, *sc->shown, &keys)) {
		LW_LOGE(MOD, "%s has no script for the screen's showing %u", sc->flag, *sc->shown + 1);
		return LW_WII_LIST_FAILED;
	}
	(*sc->shown)++;
	lw_wii_video_size(&w, &h);
	pixels = malloc(sizeof *pixels * (size_t)w * (size_t)h);
	if (!pixels) {
		LW_LOGE(MOD, "out of memory for the screen (%lu bytes)",
		        (unsigned long)(sizeof *pixels * (size_t)w * (size_t)h));
		return LW_WII_LIST_FAILED;
	}
	sc->draw(sc->ctx, pixels, w, h);
	if (!lw_wii_video_screen(pixels))
		goto done;

	for (refresh = 0;; refresh++) {
		unsigned buttons;
		enum screen_step step;

		if (stop()) {
			result = LW_WII_LIST_QUIT;
			break;
		}
		if (test && (lw_test_keys_pressed(&keys, refresh) & LW_TEST_KEY_HOME))
			lw_wii_input_test_home(LW_TEST_KEYS_HOLD);
		lw_wii_input_poll(NULL);
		/* A HOME still held from before the screen (the one that closed
		 * an error screen, or left the game list) does nothing: it must
		 * be up once first. */
		if (!lw_wii_input_home()) {
			home_up = true;
		} else if (home_up) {
			result = LW_WII_LIST_BACK;
			break;
		}
		buttons = lw_wii_input_nav();
		if (test) {
			if (refresh == TEST_LIMIT) {
				LW_LOGE(MOD, "%s: nothing picked in %d refreshes", sc->flag, TEST_LIMIT);
				break;
			}
			buttons |= lw_test_keys_buttons(&keys, refresh) & ~LW_TEST_KEY_HOME;
		}
		step = sc->input(sc->ctx, buttons, lw_log_now_ms());
		if (step == STEP_PICKED) {
			result = LW_WII_LIST_PICKED;
			break;
		}
		if (step == STEP_DRAW) {
			sc->draw(sc->ctx, pixels, w, h);
			lw_wii_video_screen(pixels); /* the texture exists: cannot fail */
		}
		lw_wii_video_draw();
		if (test_shot && refresh == TEST_SHOT && !lw_wii_video_screenshot(test_shot))
			LW_LOGE(MOD, "%s: the screenshot failed", sc->flag);
		lw_wii_video_show();
	}
done:
	lw_wii_video_screen_end();
	free(pixels);
	return result;
}

/* ---- the consoles ------------------------------------------------------ */

static enum screen_step consoles_input(void *ctx, unsigned buttons, uint32_t now_ms)
{
	struct lw_console_list *l = ctx;

	switch (lw_console_list_input(l, buttons, now_ms)) {
	case LW_CONSOLES_PICKED:
		return STEP_PICKED;
	case LW_CONSOLES_NO_GAMES:
		LW_LOGI(MOD, "consoles: %s has no games", l->cards[l->selected].name);
		return STEP_DRAW;
	case LW_CONSOLES_MOVED:
		return STEP_DRAW;
	case LW_CONSOLES_NONE:
		break;
	}
	return STEP_NONE;
}

static void consoles_draw(void *ctx, uint32_t *pixels, int w, int h)
{
	lw_console_list_draw(ctx, pixels, (size_t)w, w, h);
}

enum lw_wii_list lw_wii_consoles(const char *base, const struct lw_wii_console *consoles, size_t n,
                                 const char *all, size_t *console, bool (*stop)(void),
                                 const char *test_keys, const char *test_shot)
{
	static struct lw_console_list l;
	static unsigned shown;
	size_t counts[LW_CONSOLE_LIST_MAX], i;
	struct screen sc = { "--test-consoles", &shown, consoles_input, consoles_draw, &l };
	enum lw_wii_list result;
	int w, h;

	if (n > LW_CONSOLE_LIST_MAX)
		n = LW_CONSOLE_LIST_MAX;
	if (!scan(base, consoles, n, all, counts, 0, NULL)) {
		LW_LOGE(MOD, "%s/roms cannot be read", base);
		return LW_WII_LIST_EMPTY;
	}
	lw_console_list_init(&l);
	for (i = 0; i < n; i++) {
		lw_console_list_add(&l, consoles[i].name, consoles[i].subtitle, consoles[i].extensions,
		                    counts[i]);
		LW_LOGI(MOD, "consoles: %s, %lu game%s", consoles[i].name, (unsigned long)counts[i],
		        counts[i] == 1 ? "" : "s");
	}
	if (!lw_console_list_games(&l)) {
		LW_LOGI(MOD, "consoles: no games in %s/roms", base);
		return LW_WII_LIST_EMPTY;
	}
	lw_console_list_select(&l, *console);
	LW_LOGI(MOD, "consoles: starting on %s", l.cards[l.selected].name);
	lw_wii_video_size(&w, &h);
	if (!lw_console_list_fits(w, h)) {
		LW_LOGE(MOD, "the screen (%dx%d) is too small for the consoles", w, h);
		return LW_WII_LIST_FAILED;
	}
	result = run_screen(&sc, stop, test_keys, shown ? NULL : test_shot);
	*console = l.selected;
	if (result == LW_WII_LIST_PICKED)
		LW_LOGI(MOD, "consoles: picked %s", l.cards[l.selected].name);
	else if (result != LW_WII_LIST_FAILED)
		LW_LOGI(MOD, "consoles: left without a console");
	return result;
}

/* ---- a console's games ------------------------------------------------- */

static enum screen_step list_input(void *ctx, unsigned buttons, uint32_t now_ms)
{
	switch (lw_game_list_input(ctx, buttons, now_ms)) {
	case LW_LIST_PICKED:
		return STEP_PICKED;
	case LW_LIST_MOVED:
		return STEP_DRAW;
	case LW_LIST_NONE:
		break;
	}
	return STEP_NONE;
}

static void list_draw(void *ctx, uint32_t *pixels, int w, int h)
{
	lw_game_list_draw(ctx, pixels, (size_t)w, w, h);
}

enum lw_wii_list lw_wii_game_list(const char *base, const struct lw_wii_console *consoles,
                                  size_t n, size_t console, const char *all, bool (*stop)(void),
                                  const char *test_keys, const char *test_shot, char *rom,
                                  size_t size)
{
	static struct lw_game_list list;
	static unsigned shown; /* times the list showed: the test's script */
	size_t counts[LW_CONSOLE_LIST_MAX];
	struct screen sc = { "--test-list", &shown, list_input, list_draw, &list };
	char last[LAST_BYTES];
	bool from_old;
	int w, h;
	enum lw_wii_list result = LW_WII_LIST_FAILED;

	if (n > LW_CONSOLE_LIST_MAX)
		n = LW_CONSOLE_LIST_MAX;
	if (console >= n)
		return LW_WII_LIST_FAILED;
	lw_game_list_init(&list);
	if (!scan(base, consoles, n, all, counts, console, &list)) {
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
	/* With a consoles screen (more than one console): its name in the
	 * title, and HOME goes back to it. */
	if (n > 1)
		lw_game_list_set_console(&list, consoles[console].name);
	read_last(base, consoles[console].system, last, &from_old);
	if (last[0] && !lw_game_list_select(&list, last) && !from_old)
		LW_LOGI(MOD, "the last game picked (%s) is gone", last);
	LW_LOGI(MOD, "game list: %lu games, starting on %s", (unsigned long)list.count,
	        lw_game_list_selected(&list));

	lw_wii_video_size(&w, &h);
	if (!lw_game_list_rows(w, h)) {
		LW_LOGE(MOD, "the screen (%dx%d) is too small for the list", w, h);
		goto done;
	}
	result = run_screen(&sc, stop, test_keys, shown ? NULL : test_shot);
	if (result == LW_WII_LIST_PICKED) {
		const char *name = lw_game_list_selected(&list);

		LW_LOGI(MOD, "game list: picked %s", name);
		if (snprintf(rom, size, "%s/roms/%s", base, name) >= (int)size) {
			LW_LOGE(MOD, "the path of %s is too long", name);
			result = LW_WII_LIST_FAILED;
		} else {
			snprintf(pending, sizeof pending, "%s", name);
			snprintf(pending_system, sizeof pending_system, "%s", consoles[console].system);
		}
	} else if (result == LW_WII_LIST_BACK || result == LW_WII_LIST_QUIT) {
		LW_LOGI(MOD, "game list: left without a game");
	}
done:
	lw_game_list_free(&list);
	return result;
}
