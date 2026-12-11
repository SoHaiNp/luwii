/* The game list (#78): which files are games, sorting, the selection,
 * moving with repeat and pages, the pick only after the button was seen
 * released, scrolling, the rows on several screens, and the drawn screen
 * compared with reference images (tests/osd/list-*.ppm, made by this
 * program and checked by eye; regenerate with:
 * test_game_list tests/osd OUT --update). tests/dolphin.py compares the
 * Wii's screen with list-640x480.ppm.
 *
 * Usage: test_game_list REFERENCE_DIR OUTPUT_DIR [--update] */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/game_list.h"
#include "core/osd.h"

static int failures;

/* Gambatte's valid_extensions. */
#define GB "gb|gbc|dmg"

#define CHECK(cond)                                                      \
	do {                                                             \
		if (!(cond)) {                                           \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                      \
		}                                                        \
	} while (0)

#define MAX_W 1280
#define MAX_H 960

static uint32_t pix[MAX_W * MAX_H];

/* The three games of the Dolphin case "game-list", as named on its card. */
static const char *const dolphin_names[] = { "dmg-acid2.gb", "counter.gb", "cgb-acid2.gbc" };

static bool write_ppm(const char *path, const uint32_t *buf, int w, int h)
{
	FILE *f = fopen(path, "wb");
	int i;

	if (!f)
		return false;
	fprintf(f, "P6\n%d %d\n255\n", w, h);
	for (i = 0; i < w * h; i++) {
		fputc((int)(buf[i] >> 16 & 0xFF), f);
		fputc((int)(buf[i] >> 8 & 0xFF), f);
		fputc((int)(buf[i] & 0xFF), f);
	}
	return fclose(f) == 0;
}

static bool same_file(const char *a, const char *b)
{
	FILE *fa = fopen(a, "rb"), *fb = fopen(b, "rb");
	bool same = fa && fb;
	int ca, cb;

	while (same) {
		ca = fgetc(fa);
		cb = fgetc(fb);
		if (ca != cb)
			same = false;
		if (ca == EOF || cb == EOF)
			break;
	}
	if (fa)
		fclose(fa);
	if (fb)
		fclose(fb);
	return same;
}

static void reference(const char *ref, const char *out, bool update, const char *name,
                      struct lw_game_list *l, int w, int h)
{
	char rpath[512], opath[512];

	snprintf(rpath, sizeof rpath, "%s/%s", ref, name);
	snprintf(opath, sizeof opath, "%s/%s", out, name);
	lw_game_list_draw(l, pix, (size_t)w, w, h);
	CHECK(write_ppm(update ? rpath : opath, pix, w, h));
	if (!update && !same_file(rpath, opath)) {
		fprintf(stderr, "%s differs from %s (look at both; --update if the change is right)\n",
		        opath, rpath);
		failures++;
	}
}

static size_t count_color(int w, int h, int y0, int y1, uint32_t color)
{
	size_t n = 0;
	int x, y;

	for (y = y0; y < y1 && y < h; y++)
		for (x = 0; x < w; x++)
			n += pix[(size_t)y * (size_t)w + (size_t)x] == color;
	return n;
}

static void fill_list(struct lw_game_list *l, size_t n)
{
	char name[64];
	size_t i;

	lw_game_list_init(l);
	for (i = 0; i < n; i++) {
		snprintf(name, sizeof name, "Game %02lu.gb", (unsigned long)i);
		CHECK(lw_game_list_add(l, name));
	}
	lw_game_list_sort(l);
}

int main(int argc, char **argv)
{
	struct lw_game_list l;
	bool update = argc > 3 && strcmp(argv[3], "--update") == 0;
	char long_name[LW_GAME_LIST_NAME_MAX + 2];
	size_t i;

	if (argc < 3) {
		fprintf(stderr, "usage: test_game_list REFERENCE_DIR OUTPUT_DIR [--update]\n");
		return 2;
	}

	/* Which files. */
	CHECK(lw_game_list_is_game("a.gb", GB) && lw_game_list_is_game("A.GBC", GB) &&
	      lw_game_list_is_game("x.dmg", GB) && lw_game_list_is_game("Game.ZIP", GB));
	CHECK(!lw_game_list_is_game("._a.gb", GB) && !lw_game_list_is_game(".gb", GB) &&
	      !lw_game_list_is_game("a.gba", GB) && !lw_game_list_is_game("noext", GB) &&
	      !lw_game_list_is_game("a.gb.txt", GB) && !lw_game_list_is_game("a.srm", GB) &&
	      !lw_game_list_is_game("._a.zip", GB) && !lw_game_list_is_game("a.7z", GB));
	/* Another core's extensions (#101): its games, never a Game Boy's. */
	CHECK(lw_game_list_is_game("Mario.nes", "nes|fds|unf|unif") &&
	      lw_game_list_is_game("Mario.zip", "nes|fds|unf|unif") &&
	      !lw_game_list_is_game("Zelda.gb", "nes|fds|unf|unif"));

	/* Sorting: case ignored, ties in byte order; the selection to the top. */
	lw_game_list_init(&l);
	CHECK(lw_game_list_selected(&l) == NULL);
	CHECK(lw_game_list_add(&l, "zelda.gb") && lw_game_list_add(&l, "alleyway.gb") &&
	      lw_game_list_add(&l, "Kirby.gbc") && lw_game_list_add(&l, "Alleyway.gb"));
	l.selected = 3;
	lw_game_list_sort(&l);
	CHECK(l.count == 4 && strcmp(l.names[0], "Alleyway.gb") == 0 &&
	      strcmp(l.names[1], "alleyway.gb") == 0 && strcmp(l.names[2], "Kirby.gbc") == 0 &&
	      strcmp(l.names[3], "zelda.gb") == 0);
	CHECK(l.selected == 0 && strcmp(lw_game_list_selected(&l), "Alleyway.gb") == 0);

	/* The last game played: selected if it is there, exact name. */
	CHECK(lw_game_list_select(&l, "Kirby.gbc") && l.selected == 2);
	CHECK(!lw_game_list_select(&l, "kirby.gbc") && !lw_game_list_select(&l, NULL) &&
	      l.selected == 2);

	/* Names left out: empty, too long. */
	memset(long_name, 'x', sizeof long_name - 1);
	long_name[sizeof long_name - 1] = '\0';
	CHECK(!lw_game_list_add(&l, "") && !lw_game_list_add(&l, long_name) && l.left_out == 2 &&
	      l.count == 4);
	lw_game_list_free(&l);
	CHECK(l.count == 0 && l.names == NULL);

	/* Two folders (#113): each name keeps its folder through the sort; a
	 * name of the first folder (sorted) is found, case ignored (FAT's). */
	lw_game_list_init(&l);
	CHECK(lw_game_list_selected_folder(&l) == 0);
	CHECK(lw_game_list_add_from(&l, "Metroid.nes", 0) && lw_game_list_add_from(&l, "Kirby.nes", 0) &&
	      lw_game_list_add_from(&l, "Contra.nes", 0) && lw_game_list_add_from(&l, "kirby.nes", 0));
	lw_game_list_sort(&l);
	CHECK(lw_game_list_contains(&l, l.count, "Kirby.nes") &&
	      lw_game_list_contains(&l, l.count, "kirby.nes") &&
	      lw_game_list_contains(&l, l.count, "Contra.nes") &&
	      lw_game_list_contains(&l, l.count, "Metroid.nes") &&
	      lw_game_list_contains(&l, l.count, "KIRBY.NES") &&
	      lw_game_list_contains(&l, l.count, "contra.NES") &&
	      !lw_game_list_contains(&l, l.count, "Kirby.ne") &&
	      !lw_game_list_contains(&l, l.count, "Zelda.nes") &&
	      !lw_game_list_contains(&l, l.count, "") && !lw_game_list_contains(&l, 0, "Kirby.nes"));
	CHECK(lw_game_list_add(&l, "Battletoads.nes") && lw_game_list_add_from(&l, "Zelda.nes", 1));
	CHECK(lw_game_list_contains(&l, 99, "Metroid.nes")); /* n past the count: the count */
	lw_game_list_sort(&l);
	CHECK(strcmp(lw_game_list_selected(&l), "Battletoads.nes") == 0 &&
	      lw_game_list_selected_folder(&l) == 0);
	CHECK(lw_game_list_select(&l, "Zelda.nes") && lw_game_list_selected_folder(&l) == 1);
	CHECK(lw_game_list_select(&l, "kirby.nes") && lw_game_list_selected_folder(&l) == 0);
	lw_game_list_free(&l);

	/* At most LW_GAME_LIST_MAX. */
	fill_list(&l, LW_GAME_LIST_MAX);
	CHECK(!lw_game_list_add(&l, "one more.gb") && l.count == LW_GAME_LIST_MAX && l.left_out == 1);
	lw_game_list_free(&l);

	/* The pick: not while the button that started the program is still
	 * held (seen at the first input); once released, a press picks, and
	 * holding it picks once. */
	fill_list(&l, 3);
	CHECK(lw_game_list_input(&l, LW_LIST_PICK, 0) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_PICK, 16) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, 0, 33) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_PICK, 50) == LW_LIST_PICKED);
	CHECK(lw_game_list_input(&l, LW_LIST_PICK, 66) == LW_LIST_NONE);
	lw_game_list_free(&l);

	/* A direction held from before the list: no move, no repeat, until it
	 * is released and pressed again. */
	fill_list(&l, 10);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN, 0) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN, 16) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN, 5000) == LW_LIST_NONE && l.selected == 0);
	CHECK(lw_game_list_input(&l, 0, 5016) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN, 5032) == LW_LIST_MOVED && l.selected == 1);
	/* The newest press repeats: up held, down added, down repeats. */
	CHECK(lw_game_list_input(&l, 0, 5048) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_UP, 5064) == LW_LIST_MOVED && l.selected == 0);
	CHECK(lw_game_list_input(&l, LW_LIST_UP | LW_LIST_DOWN, 5080) == LW_LIST_MOVED &&
	      l.selected == 1);
	CHECK(lw_game_list_input(&l, LW_LIST_UP | LW_LIST_DOWN,
	                         5080 + LW_GAME_LIST_REPEAT_DELAY_MS) == LW_LIST_MOVED &&
	      l.selected == 2);
	/* Down released, up still held: no repeat until up is pressed again. */
	CHECK(lw_game_list_input(&l, LW_LIST_UP, 6000) == LW_LIST_NONE && l.selected == 2);
	CHECK(lw_game_list_input(&l, LW_LIST_UP, 7000) == LW_LIST_NONE && l.selected == 2);
	lw_game_list_free(&l);

	/* Moving: a press moves at once; held, it repeats after the delay, then
	 * at the repeat rate; the ends hold. */
	fill_list(&l, 40);
	CHECK(lw_game_list_input(&l, 0, 1000) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN, 1000) == LW_LIST_MOVED && l.selected == 1);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN, 1000 + LW_GAME_LIST_REPEAT_DELAY_MS - 1) ==
	      LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN, 1000 + LW_GAME_LIST_REPEAT_DELAY_MS) ==
	      LW_LIST_MOVED && l.selected == 2);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN,
	                         1000 + LW_GAME_LIST_REPEAT_DELAY_MS + LW_GAME_LIST_REPEAT_MS - 1) ==
	      LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN,
	                         1000 + LW_GAME_LIST_REPEAT_DELAY_MS + LW_GAME_LIST_REPEAT_MS) ==
	      LW_LIST_MOVED && l.selected == 3);
	CHECK(lw_game_list_input(&l, 0, 2000) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_UP, 2016) == LW_LIST_MOVED && l.selected == 2);
	CHECK(lw_game_list_input(&l, 0, 2032) == LW_LIST_NONE);
	/* Two held at once: one move, in a fixed order (up first). */
	CHECK(lw_game_list_input(&l, LW_LIST_UP | LW_LIST_DOWN, 2048) == LW_LIST_MOVED &&
	      l.selected == 1);
	CHECK(lw_game_list_input(&l, 0, 2064) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_UP, 2080) == LW_LIST_MOVED && l.selected == 0);
	CHECK(lw_game_list_input(&l, 0, 2096) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_UP, 2112) == LW_LIST_NONE && l.selected == 0);
	CHECK(lw_game_list_input(&l, 0, 2128) == LW_LIST_NONE);
	/* Pages: a screen's rows (set by drawing it), stopping at the ends. */
	CHECK(lw_game_list_rows(640, 480) == 14);
	lw_game_list_draw(&l, pix, 640, 640, 480);
	CHECK(l.rows == 14);
	CHECK(lw_game_list_input(&l, LW_LIST_RIGHT, 3000) == LW_LIST_MOVED && l.selected == 14);
	CHECK(lw_game_list_input(&l, 0, 3016) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_RIGHT, 3032) == LW_LIST_MOVED && l.selected == 28);
	CHECK(lw_game_list_input(&l, 0, 3048) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_RIGHT, 3064) == LW_LIST_MOVED && l.selected == 39);
	CHECK(lw_game_list_input(&l, 0, 3080) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN, 3096) == LW_LIST_NONE && l.selected == 39);
	CHECK(lw_game_list_input(&l, 0, 3112) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_LEFT, 3128) == LW_LIST_MOVED && l.selected == 25);
	/* The clock wraps: a repeat still comes after the delay. */
	CHECK(lw_game_list_input(&l, 0, 0xFFFFFF00u) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_UP, 0xFFFFFF00u) == LW_LIST_MOVED && l.selected == 24);
	CHECK(lw_game_list_input(&l, LW_LIST_UP, 0xFFFFFF00u + LW_GAME_LIST_REPEAT_DELAY_MS) ==
	      LW_LIST_MOVED && l.selected == 23);

	/* Scrolling keeps the selection in view, and the last page full. */
	l.selected = 39;
	lw_game_list_draw(&l, pix, 640, 640, 480);
	CHECK(l.top == 26);
	l.selected = 30;
	lw_game_list_draw(&l, pix, 640, 640, 480);
	CHECK(l.top == 26);
	l.selected = 5;
	lw_game_list_draw(&l, pix, 640, 640, 480);
	CHECK(l.top == 5);
	lw_game_list_free(&l);

	/* Rows on other screens: PAL, twice the size, too small. */
	CHECK(lw_game_list_rows(640, 528) == 16);
	CHECK(lw_game_list_rows(1280, 960) == 14);
	CHECK(lw_game_list_rows(160, 144) == 0);
	/* An empty list draws and picks nothing. */
	lw_game_list_init(&l);
	CHECK(lw_game_list_input(&l, 0, 0) == LW_LIST_NONE &&
	      lw_game_list_input(&l, LW_LIST_PICK, 16) == LW_LIST_NONE);
	lw_game_list_draw(&l, pix, 640, 640, 480);
	lw_game_list_free(&l);

	/* The console's name in the title (#115): upper case, cut to fit. */
	lw_game_list_init(&l);
	CHECK(l.title[0] == '\0');
	lw_game_list_set_console(&l, "Game Boy");
	CHECK(strcmp(l.title, "GAME BOY: CHOOSE A GAME") == 0);
	lw_game_list_set_console(&l, "A console with a name far too long for the title");
	CHECK(strlen(l.title) == LW_GAME_LIST_TITLE_MAX);
	lw_game_list_free(&l);
	CHECK(l.title[0] == '\0');

	/* The Dolphin case's screen: three games of the Game Boy (from the
	 * consoles screen), the second selected. */
	lw_game_list_init(&l);
	for (i = 0; i < sizeof dolphin_names / sizeof dolphin_names[0]; i++)
		CHECK(lw_game_list_add(&l, dolphin_names[i]));
	lw_game_list_sort(&l);
	lw_game_list_set_console(&l, "Game Boy");
	CHECK(lw_game_list_select(&l, "counter.gb") && l.selected == 1);
	reference(argv[1], argv[2], update, "list-640x480.ppm", &l, 640, 480);
	/* Negative control: the comparison can fail (one pixel changed). */
	if (!update) {
		char rpath[512], cpath[512];

		snprintf(rpath, sizeof rpath, "%s/list-640x480.ppm", argv[1]);
		snprintf(cpath, sizeof cpath, "%s/list-changed.ppm", argv[2]);
		pix[640 * 100 + 300] ^= 0x00010000u;
		CHECK(write_ppm(cpath, pix, 640, 480) && !same_file(rpath, cpath));
		pix[640 * 100 + 300] ^= 0x00010000u;
	}
	/* The selection is a gold bar (its row only), the rest the panel. */
	CHECK(count_color(640, 480, 66 + 24, 66 + 48, LW_OSD_COLOR_GOLD) > 560 * 20);
	CHECK(count_color(640, 480, 66, 66 + 24, LW_OSD_COLOR_GOLD) == 0);
	lw_game_list_free(&l);

	/* A long list on a PAL screen: scrolled, names cut with "...", one
	 * with letters outside ASCII; the title and footer of a program with
	 * one console (no consoles screen). */
	fill_list(&l, 40);
	CHECK(lw_game_list_add(&l, "Pokemon - Gold Version (USA, Europe) (SGB Enhanced) (GB "
	                           "Compatible) (and a much longer name than fits).gbc"));
	CHECK(lw_game_list_add(&l, "Pok\xC3\xA9mon - Edi\xC3\xA7\xC3\xA3o Ouro.gbc"));
	lw_game_list_sort(&l);
	l.selected = 41;
	reference(argv[1], argv[2], update, "list-long-640x528.ppm", &l, 640, 528);
	CHECK(l.rows == 16 && l.top == 41 - 16 + 1);
	lw_game_list_free(&l);

	if (failures) {
		fprintf(stderr, "test_game_list: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_game_list: all checks passed\n");
	return 0;
}
