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
 * Where the games are (#113): each console's folder, base/roms/<system>
 * ("gb", "nes"; made at start) or the one set in settings.cfg
 * (roms.<system>, in place of it), then base/roms itself, the one folder
 * of v0.1 and v0.2, still read for every console: a loose file goes to the
 * console whose extensions it has, a zip to each console it holds a game
 * of. A name in both is listed once, from the console's folder. LuWii never
 * moves a player's games.
 *
 * What each zip holds (#114: a zip shows only in the list of a core that
 * can play it, and counts only for its console) is kept per folder, in
 * base/cache/zips.txt (base/roms) and base/cache/zips-<system>.txt (a
 * console's folder), core/zip_index.h.
 */
#define _DEFAULT_SOURCE
#include "platform/wii/wii.h"

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <gccore.h>

#include "core/console_list.h"
#include "core/game_list.h"
#include "core/log.h"
#include "core/battery.h"
#include "core/save_file.h"
#include "core/savestate.h"
#include "core/settings.h"
#include "core/state_file.h"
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
#define INDEX_FLAT INDEX_DIR "/zips.txt" /* base/roms's */
#define INDEX_NAME_LEN 64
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

/* The folder numbers of core/game_list.h's names. */
#define FROM_OWN 0  /* the console's folder */
#define FROM_FLAT 1 /* base/roms */
#define ALL_CONSOLES ((size_t)-1)

/* What each zip in a folder holds (#114), kept in base/cache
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

static struct lw_zip_index *index_load(const char *base, const char *file)
{
	char path[PATH_LEN], tmp[PATH_LEN + 8];
	struct lw_zip_index *ix = lw_zip_index_new();

	if (!ix)
		return NULL;
	snprintf(path, sizeof path, "%s/%s", base, file);
	/* Only path.tmp, after a power cut between core/save_file.h's delete
	 * and rename: it is whole, and the next write puts it in place. */
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	if (!read_whole(path, ix))
		read_whole(tmp, ix); /* none: the first run, the scan writes it */
	return ix;
}

static void index_save(const char *base, const char *file, const struct lw_zip_index *ix)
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
	snprintf(path, sizeof path, "%s/%s", base, file);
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

/* Reads one folder, dir, into lists (one per console, n), with its zips'
 * index in base/index:
 *   only < n: console only's folder, its games only (FROM_OWN);
 *   ALL_CONSOLES: base/roms, each file to every console whose game it is
 *   (all: their extensions together), unless that console's list holds the
 *   name already among its first own[i] (its folder's, sorted); want <
 *   n: only that console's list is filled.
 * false if the folder cannot be read (errno set). */
static bool scan_dir(const char *base, const char *dir, const char *index,
                     const struct lw_wii_console *consoles, size_t n, size_t only, size_t want,
                     const char *all, struct lw_game_list *lists, const size_t *own)
{
	DIR *d;
	struct dirent *e;
	struct lw_zip_index *ix;
	unsigned long others = 0, too_long = 0, not_theirs = 0, shadowed = 0;
	uint32_t start = lw_log_now_ms();
	const char *exts = only < n ? consoles[only].extensions : all;
	size_t i, total = 0;

	d = opendir(dir);
	if (!d)
		return false;
	ix = index_load(base, index);
	if (ix)
		lw_zip_index_begin(ix);
	zips_read = zips_known = 0;
	while ((e = readdir(d)) != NULL) {
		/* Full lists take no more: no zip is opened for them, but the
		 * index still answers (and keeps its zips). */
		bool full = true, known = true, other = false, counted = false, zip;
		enum lw_zip_result r = LW_ZIP_OK;
		struct lw_zip_kinds k;

		for (i = 0; i < n; i++)
			if ((only < n ? i == only : want >= n || i == want) &&
			    lists[i].count < LW_GAME_LIST_MAX)
				full = false;
		if (!lw_game_list_is_game(e->d_name, exts)) {
			/* In a console's folder, another console's game. */
			if (only < n && lw_game_list_is_game(e->d_name, all))
				not_theirs++;
			continue;
		}
		/* A name the list cannot keep is not counted either: a card
		 * never says "1 game" for a list that shows none. */
		if (strlen(e->d_name) > LW_GAME_LIST_NAME_MAX) {
			too_long++;
			continue;
		}
		zip = lw_zip_is_zip_name(e->d_name);
		if (zip) {
			known = zip_kinds(ix, dir, e, !full, &r, &k);
			if (known && !lw_cli_zip_listed(r, &k, exts, &other))
				other = true;
		}
		if (other) {
			if (++others <= LEFT_OUT_NAMED) {
				if (only < n)
					LW_LOGI(MOD, "left out: %s (no %s game inside)", e->d_name,
					        consoles[only].name);
				else
					LW_LOGI(MOD, "left out: %s (no game for any core inside)", e->d_name);
			}
			continue;
		}
		for (i = 0; i < n; i++) {
			bool game, unused;

			if (only < n ? i != only : want < n && i != want)
				continue;
			if (!zip)
				game = lw_game_list_is_game(e->d_name, consoles[i].extensions);
			else
				game = !known || lw_cli_zip_listed(r, &k, consoles[i].extensions, &unused);
			if (!game)
				continue;
			if (only >= n && own && lw_game_list_contains(&lists[i], own[i], e->d_name)) {
				if (++shadowed <= LEFT_OUT_NAMED)
					LW_LOGI(MOD, "%s/%s: listed from %s", dir, e->d_name,
					        consoles[i].shown);
				continue;
			}
			if (!counted)
				total++; /* files: a zip with two consoles' games once */
			counted = true;
			/* Past the limit: counted as left out. */
			lw_game_list_add_from(&lists[i], e->d_name, only < n ? FROM_OWN : FROM_FLAT);
		}
	}
	closedir(d);
	if (ix) {
		index_save(base, index, ix);
		lw_zip_index_free(ix);
	}
	/* The time it takes, and how many zips had to be opened (#114). */
	LW_LOGI(MOD, "%s read in %lu ms: %lu games; zips: %lu known, %lu read", dir,
	        (unsigned long)(lw_log_now_ms() - start), (unsigned long)total, zips_known,
	        zips_read);
	if (others && only < n)
		LW_LOGI(MOD, "%lu zip%s in %s left out: no %s game inside%s", others,
		        others == 1 ? "" : "s", dir, consoles[only].name,
		        others > LEFT_OUT_NAMED ? " (the first named above)" : "");
	else if (others)
		LW_LOGI(MOD, "%lu zip%s left out: no game for any core inside%s", others,
		        others == 1 ? "" : "s", others > LEFT_OUT_NAMED ? " (the first named above)" : "");
	if (not_theirs)
		LW_LOGI(MOD, "%lu file%s in %s left out: another console's games", not_theirs,
		        not_theirs == 1 ? "" : "s", dir);
	if (shadowed)
		LW_LOGI(MOD, "%lu game%s in %s also in a console's folder: listed once, from there",
		        shadowed, shadowed == 1 ? "" : "s", dir);
	if (too_long)
		LW_LOGW(MOD, "%lu files in %s left out: names longer than %d bytes", too_long, dir,
		        LW_GAME_LIST_NAME_MAX);
	return true;
}

/* Every console's games (want >= n) or only console want's, into lists
 * (n, freed by the caller): each console's folder, then base/roms.
 * problem[i] (may be NULL): console i's folder, set in settings.cfg,
 * cannot be read (its default folder missing is no problem: base/roms may
 * have its games). */
static void scan(const char *base, const struct lw_wii_console *consoles, size_t n,
                 const char *all, size_t want, struct lw_game_list *lists, bool *problem)
{
	char flat[PATH_LEN], index[INDEX_NAME_LEN];
	size_t own[LW_CONSOLE_LIST_MAX] = { 0 }, i;

	for (i = 0; i < n; i++) {
		lw_game_list_init(&lists[i]);
		own[i] = 0;
		if (problem)
			problem[i] = false;
	}
	for (i = 0; i < n; i++) {
		if (want < n && i != want)
			continue;
		snprintf(index, sizeof index, INDEX_DIR "/zips-%s.txt", consoles[i].system);
		if (!scan_dir(base, consoles[i].folder, index, consoles, n, i, want, all, lists, NULL)) {
			int err = errno;

			if (consoles[i].folder_set) {
				LW_LOGW(MOD, "%s (roms.%s in " LW_SETTINGS_FILE ") cannot be read: %s",
				        consoles[i].folder, consoles[i].system, strerror(err));
				if (problem)
					problem[i] = true;
			} else if (err == ENOENT) {
				LW_LOGI(MOD, "%s: no such folder", consoles[i].folder);
			} else {
				LW_LOGW(MOD, "%s cannot be read: %s", consoles[i].folder, strerror(err));
			}
		}
		lw_game_list_sort(&lists[i]);
		own[i] = lists[i].count;
	}
	snprintf(flat, sizeof flat, "%s/roms", base);
	if (!scan_dir(base, flat, INDEX_FLAT, consoles, n, ALL_CONSOLES, want, all, lists, own)) {
		int err = errno;

		if (err == ENOENT)
			LW_LOGI(MOD, "%s: no such folder", flat);
		else
			LW_LOGW(MOD, "%s cannot be read: %s", flat, strerror(err));
	}
	for (i = 0; i < n; i++)
		if (lists[i].left_out)
			LW_LOGW(MOD, "%lu %s games left out of the list (more than %d, or a name too "
			        "long)", (unsigned long)lists[i].left_out, consoles[i].name,
			        LW_GAME_LIST_MAX);
}

static void free_lists(struct lw_game_list *lists, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		lw_game_list_free(&lists[i]);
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
	void (*draw)(void *ctx, uint32_t *pixels, int w, int h, uint32_t now_ms);
	/* Whether to draw again with no input (the game list's marquee), or NULL. */
	bool (*due)(void *ctx, int w, int h, uint32_t now_ms);
	/* HOME pressed: true if the screen took it (a game's details closed:
	 * draw again), else it leaves the screen. NULL: it always leaves. */
	bool (*home)(void *ctx);
	void *ctx;
};

static enum lw_wii_list run_screen(const struct screen *sc, bool (*stop)(void),
                                   const char *test_keys, const char *test_shot)
{
	struct lw_test_keys keys;
	unsigned refresh;
	uint32_t now, slowest = 0; /* the slowest redraw, for the log */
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
	sc->draw(sc->ctx, pixels, w, h, lw_log_now_ms());
	if (!lw_wii_video_screen(pixels))
		goto done;

	for (refresh = 0;; refresh++) {
		unsigned buttons;
		enum screen_step step;
		bool taken = false; /* HOME taken by the screen: draw again */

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
			if (!sc->home || !sc->home(sc->ctx)) {
				result = LW_WII_LIST_BACK;
				break;
			}
			/* Taken: it must be up again before it counts again. */
			home_up = false;
			taken = true;
		}
		buttons = lw_wii_input_nav();
		if (test) {
			if (refresh == TEST_LIMIT) {
				LW_LOGE(MOD, "%s: nothing picked in %d refreshes", sc->flag, TEST_LIMIT);
				break;
			}
			buttons |= lw_test_keys_buttons(&keys, refresh) & ~LW_TEST_KEY_HOME;
		}
		now = lw_log_now_ms();
		step = sc->input(sc->ctx, buttons, now);
		if (step == STEP_PICKED) {
			result = LW_WII_LIST_PICKED;
			break;
		}
		if (step == STEP_DRAW || taken || (sc->due && sc->due(sc->ctx, w, h, now))) {
			uint32_t t0 = lw_log_now_ms(), took;

			sc->draw(sc->ctx, pixels, w, h, now);
			lw_wii_video_screen(pixels); /* the texture exists: cannot fail */
			took = lw_log_now_ms() - t0;
			if (took > slowest)
				slowest = took;
		}
		lw_wii_video_draw();
		if (test_shot && refresh == TEST_SHOT && !lw_wii_video_screenshot(test_shot))
			LW_LOGE(MOD, "%s: the screenshot failed", sc->flag);
		lw_wii_video_show();
	}
done:
	lw_wii_video_screen_end();
	free(pixels);
	LW_LOGI(MOD, "%s: the slowest redraw took %lu ms", sc->flag + 7, (unsigned long)slowest);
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

static void consoles_draw(void *ctx, uint32_t *pixels, int w, int h, uint32_t now_ms)
{
	(void)now_ms;
	lw_console_list_draw(ctx, pixels, (size_t)w, w, h);
}

enum lw_wii_list lw_wii_consoles(const char *base, const struct lw_wii_console *consoles, size_t n,
                                 const char *all, size_t *console, bool (*stop)(void),
                                 const char *test_keys, const char *test_shot)
{
	static struct lw_console_list l;
	static unsigned shown;
	static struct lw_game_list lists[LW_CONSOLE_LIST_MAX];
	bool problem[LW_CONSOLE_LIST_MAX], any_problem = false;
	size_t i;
	struct screen sc = { "--test-consoles", &shown, consoles_input, consoles_draw, NULL, NULL, &l };
	enum lw_wii_list result;
	int w, h;

	if (n > LW_CONSOLE_LIST_MAX)
		n = LW_CONSOLE_LIST_MAX;
	scan(base, consoles, n, all, ALL_CONSOLES, lists, problem);
	lw_console_list_init(&l);
	for (i = 0; i < n; i++) {
		size_t games = lists[i].count;

		lw_console_list_add(&l, consoles[i].name, consoles[i].subtitle, consoles[i].extensions,
		                    consoles[i].shown, games);
		LW_LOGI(MOD, "consoles: %s, %lu game%s", consoles[i].name, (unsigned long)games,
		        games == 1 ? "" : "s");
		/* A folder set by hand that cannot be read: said on its card,
		 * never a silently empty list (#113). */
		if (problem[i]) {
			char line1[LW_CONSOLE_MESSAGE_MAX + 1], line2[LW_CONSOLE_MESSAGE_MAX + 1];

			if (snprintf(line1, sizeof line1, "Cannot read %s", consoles[i].folder) >
			    LW_CONSOLE_MESSAGE_FITS)
				snprintf(line1, sizeof line1, "Cannot read the %s games' folder",
				         consoles[i].name);
			snprintf(line2, sizeof line2, "Check roms.%s in luwii/" LW_SETTINGS_FILE ".",
			         consoles[i].system);
			lw_console_list_problem(&l, i, line1, line2);
			any_problem = true;
		}
	}
	free_lists(lists, n);
	/* No games anywhere: the "no game" screen, unless a card has a
	 * problem to show. */
	if (!lw_console_list_games(&l) && !any_problem) {
		LW_LOGI(MOD, "consoles: no games");
		return LW_WII_LIST_EMPTY;
	}
	lw_console_list_select(&l, *console);
	/* No card to start on has games: start on one with a problem, so that
	 * its message shows at once. */
	if (!l.cards[l.selected].games && !l.cards[l.selected].problem)
		for (i = 0; i < l.count; i++)
			if (l.cards[i].problem) {
				l.selected = i;
				break;
			}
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

/* The game list's screen: the list, and where its console's saves are. */
struct list_screen {
	struct lw_game_list *l;
	const char *base;
	const struct lw_wii_console *console;
	int state; /* Last state: the slot; else -1 */
};

/* The largest battery save and state read to compare them (bigger: not
 * compared, so Last state asks). */
#define HELD_SAVE_MAX (1u << 20)
#define HELD_STATE_MAX (8u << 20)

/* Whether file (its .tmp from a write stopped before its rename too)
 * exists: dir/<game without its extension><ext>; *when its time, and
 * path (LW_SAVE_PATH_MAX + 8 bytes) the one found. */
static bool save_there(const char *dir, const char *game, const char *ext, long long *when,
                       char *path)
{
	struct stat st;
	size_t n;

	if (!lw_battery_path(path, LW_SAVE_PATH_MAX + 4, dir, game, ext))
		return false;
	if (stat(path, &st) != 0) {
		n = strlen(path);
		memcpy(path + n, ".tmp", 5);
		if (stat(path, &st) != 0)
			return false;
	}
	*when = (long long)st.st_mtime;
	return true;
}

/* A whole file of at most max bytes (malloc'd), or NULL. */
static unsigned char *read_small(const char *path, size_t max, size_t *size)
{
	FILE *f = fopen(path, "rb");
	unsigned char *data = NULL;
	long n;

	if (!f)
		return NULL;
	if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) >= 0 && (size_t)n <= max &&
	    fseek(f, 0, SEEK_SET) == 0 && (data = malloc(n ? (size_t)n : 1)) &&
	    fread(data, 1, (size_t)n, f) != (size_t)n) {
		free(data);
		data = NULL;
	}
	if (data)
		*size = (size_t)n;
	fclose(f);
	return data;
}

/* Whether the battery save at save_path is inside the state of slot (from
 * 0) in dir: a state loaded since wrote its save over it, so it is newer
 * but loses nothing. Unread or too big: not held (Last state asks). */
static bool save_held(const char *save_path, const char *dir, const char *game, unsigned slot)
{
	char path[LW_SAVE_PATH_MAX + 8], ext[16];
	unsigned char *save, *state = NULL;
	size_t save_size = 0, state_size = 0;
	long long when;
	bool held = false;

	snprintf(ext, sizeof ext, ".state%u", slot + 1);
	save = read_small(save_path, HELD_SAVE_MAX, &save_size);
	if (save && save_there(dir, game, ext, &when, path))
		state = read_small(path, HELD_STATE_MAX, &state_size);
	if (save && state)
		held = lw_state_holds(state, state_size, save, save_size);
	free(save);
	free(state);
	return held;
}

/* The selected game's battery save and save states, for its details:
 * where play_game (main.c) and core/savestate.h look for them. */
static void find_saves(struct list_screen *ls)
{
	const struct lw_wii_console *c = ls->console;
	const char *name = lw_game_list_selected(ls->l);
	char dir[LW_SAVE_PATH_MAX], srm[LW_SAVE_PATH_MAX + 8];
	struct lw_list_saves v;
	time_t when = 0;
	bool compared = false;

	memset(&v, 0, sizeof v);
	if (snprintf(dir, sizeof dir, "%s/saves/%s/%s", ls->base, c->system, c->core_id) <
	    (int)sizeof dir)
		v.battery = save_there(dir, name, ".srm", &v.battery_time, srm);
	if (!v.battery && c->adopts_old_saves &&
	    snprintf(dir, sizeof dir, "%s/saves", ls->base) < (int)sizeof dir)
		v.battery = save_there(dir, name, ".srm", &v.battery_time, srm); /* moved at its next start (#109) */
	if (snprintf(dir, sizeof dir, "%s/states/%s/%s", ls->base, c->system, c->core_id) <
	    (int)sizeof dir)
		v.states = lw_savestate_find(dir, name, &v.newest, &when);
	v.state_time = (long long)when;
	lw_game_list_set_saves(ls->l, &v);
	/* Newer by the times: read both, only then (a state loaded since
	 * wrote its own save over the battery save; a write handed over just
	 * before the state may land just after it). */
	if (lw_game_list_save_newer(ls->l)) {
		v.held = save_held(srm, dir, name, v.newest);
		compared = true;
		lw_game_list_set_saves(ls->l, &v);
	}
	LW_LOGI(MOD, "game list: details of %s: battery save %s, save states 0x%03x (newest slot %u)%s",
	        name, v.battery ? "yes" : "none", v.states, v.states ? v.newest + 1 : 0,
	        !compared  ? ""
	        : v.held   ? "; the battery save is newer than that state, but the one inside it"
	                   : "; the battery save is newer than that state");
}

static enum screen_step list_input(void *ctx, unsigned buttons, uint32_t now_ms)
{
	struct list_screen *ls = ctx;
	bool asking = ls->l->asking;
	enum lw_list_action action = lw_game_list_input(ls->l, buttons, now_ms);

	if (!asking && ls->l->asking)
		LW_LOGI(MOD, "game list: Last state asks first (the battery save is newer)");
	else if (asking && !ls->l->asking)
		LW_LOGI(MOD, "game list: Last state %s", action == LW_LIST_CONTINUE
		                                               ? "confirmed: the battery save will be replaced"
		                                               : "not asked: back to the details");
	switch (action) {
	case LW_LIST_DETAILS:
		find_saves(ls);
		return STEP_DRAW;
	case LW_LIST_PICKED:
		ls->state = -1;
		return STEP_PICKED;
	case LW_LIST_CONTINUE:
		ls->state = (int)ls->l->saves.newest;
		return STEP_PICKED;
	case LW_LIST_MOVED:
		return STEP_DRAW;
	case LW_LIST_NONE:
		break;
	}
	return STEP_NONE;
}

/* HOME in a game's details: back to the list. */
static bool list_home(void *ctx)
{
	struct list_screen *ls = ctx;
	bool asking = ls->l->asking;

	if (!lw_game_list_close_details(ls->l))
		return false;
	LW_LOGI(MOD, "game list: %s by HOME",
	        asking ? "Last state not asked: back to the details" : "details closed");
	return true;
}

/* The list's covers (#16): each one the screen shows read if it was not
 * yet (its shape moves its frame: the slots asked again), then handed to
 * the video with the screen. */
static void list_draw(void *ctx, uint32_t *pixels, int w, int h, uint32_t now_ms)
{
	struct lw_game_list *l = ((struct list_screen *)ctx)->l;
	struct lw_list_slot slots[LW_GAME_LIST_SLOTS];
	struct lw_wii_video_cover shown[LW_GAME_LIST_SLOTS];
	size_t n, i, k = 0;
	int pass;

	lw_wii_covers_frame();
	for (pass = 0; pass < 3; pass++) {
		bool changed = false;

		n = lw_game_list_slots(l, w, h, slots, LW_GAME_LIST_SLOTS);
		/* The covers loaded already marked as drawn first: reading a new
		 * one never drops one of this screen. */
		for (i = 0; i < n; i++) {
			struct lw_wii_video_cover c;

			if (lw_game_list_cover_state(l, slots[i].game) == LW_COVER_SHOWN)
				lw_wii_covers_get(slots[i].game, &slots[i].cover, &c);
		}
		for (i = 0; i < n; i++) {
			size_t game = slots[i].game;
			enum lw_cover_state state = lw_game_list_cover_state(l, game);
			struct lw_wii_video_cover c;
			unsigned cw, ch;

			/* Not looked for, or dropped for room since: read. */
			if (state == LW_COVER_UNKNOWN ||
			    (state == LW_COVER_SHOWN && !lw_wii_covers_get(game, &slots[i].cover, &c))) {
				if (!lw_wii_covers_load(game, l->names[game], &cw, &ch))
					cw = ch = 0;
				lw_game_list_set_cover(l, game, cw, ch);
				changed = true;
			}
		}
		if (!changed)
			break;
	}
	lw_game_list_draw(l, pixels, (size_t)w, w, h, now_ms);
	n = lw_game_list_slots(l, w, h, slots, LW_GAME_LIST_SLOTS);
	for (i = 0; i < n; i++)
		if (lw_game_list_cover_state(l, slots[i].game) == LW_COVER_SHOWN &&
		    lw_wii_covers_get(slots[i].game, &slots[i].cover, &shown[k]))
			k++;
	lw_wii_video_covers(shown, k);
}

static bool list_due(void *ctx, int w, int h, uint32_t now_ms)
{
	return lw_game_list_marquee_due(((struct list_screen *)ctx)->l, w, h, now_ms);
}

enum lw_wii_list lw_wii_game_list(const char *base, const struct lw_wii_console *consoles,
                                  size_t n, size_t console, const char *all,
                                  const struct lw_list_look *look, bool (*stop)(void),
                                  const char *test_keys, const char *test_shot, char *rom,
                                  size_t size, int *state)
{
	static struct lw_game_list lists[LW_CONSOLE_LIST_MAX];
	static struct lw_game_list list;
	static unsigned shown; /* times the list showed: the test's script */
	struct list_screen ls = { &list, base, NULL, -1 };
	struct screen sc = { "--test-list", &shown, list_input, list_draw, list_due, list_home, &ls };
	char last[LAST_BYTES];
	bool from_old;
	int w, h;
	enum lw_wii_list result = LW_WII_LIST_FAILED;

	if (n > LW_CONSOLE_LIST_MAX)
		n = LW_CONSOLE_LIST_MAX;
	*state = -1;
	if (console >= n)
		return LW_WII_LIST_FAILED;
	ls.console = &consoles[console];
	scan(base, consoles, n, all, console, lists, NULL);
	list = lists[console]; /* the others are empty */
	lw_game_list_init(&lists[console]);
	free_lists(lists, n);
	if (!list.count) {
		LW_LOGI(MOD, "game list: no %s games", consoles[console].name);
		result = LW_WII_LIST_EMPTY;
		goto done;
	}
	lw_game_list_sort(&list);
	lw_game_list_set_look(&list, look);
	LW_LOGI(MOD, "game list: shown as %s", lw_list_layout_name(look->layout));
	/* With a consoles screen (more than one console): its name in the
	 * title, and HOME goes back to it. */
	if (n > 1)
		lw_game_list_set_console(&list, consoles[console].name);
	else
		lw_game_list_set_console_name(&list, consoles[console].name);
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
	lw_wii_covers_open(base, consoles[console].system);
	result = run_screen(&sc, stop, test_keys, shown ? NULL : test_shot);
	lw_wii_covers_close(); /* their memory, for the game */
	if (result == LW_WII_LIST_PICKED) {
		const char *name = lw_game_list_selected(&list);
		bool own = lw_game_list_selected_folder(&list) == FROM_OWN;
		int len = own ? snprintf(rom, size, "%s/%s", consoles[console].folder, name)
		              : snprintf(rom, size, "%s/roms/%s", base, name);

		LW_LOGI(MOD, "game list: picked %s", name);
		if (ls.state >= 0)
			LW_LOGI(MOD, "game list: Last state, from its save state in slot %d", ls.state + 1);
		*state = ls.state;
		if (len < 0 || len >= (int)size) {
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
