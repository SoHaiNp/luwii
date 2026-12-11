/* The consoles screen (#115): adding consoles, where it starts, moving
 * (stopping at the ends), the pick only after the button was seen
 * released, a console with no games refused with its message, the screens
 * it fits, and the drawn screen compared with reference images
 * (tests/osd/consoles-*.ppm, made by this program and checked by eye;
 * regenerate with: test_console_list tests/osd OUT --update).
 * tests/dolphin.py compares the Wii's screen with consoles-640x480.ppm.
 *
 * Usage: test_console_list REFERENCE_DIR OUTPUT_DIR [--update] */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/console_list.h"
#include "core/osd.h"

static int failures;

#define CHECK(cond)                                                      \
	do {                                                             \
		if (!(cond)) {                                           \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                      \
		}                                                        \
	} while (0)

#define MAX_W 1280
#define MAX_H 960
#define DIM 0xFF7A6A5Au

/* The cores' valid_extensions. */
#define GB "gb|gbc|dmg"
#define NES "fds|nes|unf|unif"

static uint32_t pix[MAX_W * MAX_H];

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
                      const struct lw_console_list *l, int w, int h)
{
	char rpath[512], opath[512];

	snprintf(rpath, sizeof rpath, "%s/%s", ref, name);
	snprintf(opath, sizeof opath, "%s/%s", out, name);
	lw_console_list_draw(l, pix, (size_t)w, w, h);
	CHECK(write_ppm(update ? rpath : opath, pix, w, h));
	if (!update && !same_file(rpath, opath)) {
		fprintf(stderr, "%s differs from %s (look at both; --update if the change is right)\n",
		        opath, rpath);
		failures++;
	}
}

static size_t count_color(int w, int x0, int x1, int y0, int y1, uint32_t color)
{
	size_t n = 0;
	int x, y;

	for (y = y0; y < y1; y++)
		for (x = x0; x < x1; x++)
			n += pix[(size_t)y * (size_t)w + (size_t)x] == color;
	return n;
}

/* Game Boy and NES, as the program's cores, with these game counts. */
static void two(struct lw_console_list *l, size_t gb, size_t nes)
{
	lw_console_list_init(l);
	CHECK(lw_console_list_add(l, "Game Boy", "Game Boy and Game Boy Color", GB, "luwii/roms/gb", gb));
	CHECK(lw_console_list_add(l, "NES", "NES and Famicom", NES, "luwii/roms/nes", nes));
}

int main(int argc, char **argv)
{
	struct lw_console_list l;
	bool update = argc > 3 && strcmp(argv[3], "--update") == 0;
	char long_ext[400];
	size_t i;

	if (argc < 3) {
		fprintf(stderr, "usage: test_console_list REFERENCE_DIR OUTPUT_DIR [--update]\n");
		return 2;
	}

	/* Adding: the message each would show; at most LW_CONSOLE_LIST_MAX. */
	two(&l, 3, 0);
	CHECK(l.count == 2 && lw_console_list_games(&l) == 3);
	CHECK(strcmp(l.cards[0].why[0], "No Game Boy games") == 0 &&
	      strcmp(l.cards[0].why[1], "Put a .gb, .gbc, .dmg or .zip file in luwii/roms/gb.") == 0);
	CHECK(strcmp(l.cards[1].why[0], "No NES games") == 0 &&
	      strcmp(l.cards[1].why[1],
	             "Put a .fds, .nes, .unf, .unif or .zip file in luwii/roms/nes.") == 0);
	for (i = 2; i < LW_CONSOLE_LIST_MAX; i++)
		CHECK(lw_console_list_add(&l, "More", "More", GB, "luwii/roms/more", 1));
	CHECK(!lw_console_list_add(&l, "One too many", "", GB, "x", 1) && l.count == LW_CONSOLE_LIST_MAX);
	/* Too many extensions to name: none cut in the middle. */
	memset(long_ext, 'x', sizeof long_ext - 1);
	long_ext[sizeof long_ext - 1] = '\0';
	lw_console_list_init(&l);
	CHECK(lw_console_list_add(&l, "Odd", "Odd", long_ext, "luwii/roms/odd", 0));
	CHECK(strcmp(l.cards[0].why[1], "Put its games in luwii/roms/odd.") == 0);
	/* A folder set in settings.cfg (#113): named as written. */
	lw_console_list_init(&l);
	CHECK(lw_console_list_add(&l, "NES", "NES and Famicom", NES, "usb:/roms/nes", 0));
	CHECK(strcmp(l.cards[0].why[1],
	             "Put a .fds, .nes, .unf, .unif or .zip file in usb:/roms/nes.") == 0);

	/* Where it starts: the last used if it has games, else the first that
	 * has, else the first. */
	two(&l, 3, 1);
	lw_console_list_select(&l, 1);
	CHECK(l.selected == 1);
	lw_console_list_select(&l, 7); /* a console no longer there */
	CHECK(l.selected == 0);
	two(&l, 0, 1);
	lw_console_list_select(&l, 0);
	CHECK(l.selected == 1);
	two(&l, 0, 0);
	lw_console_list_select(&l, 1);
	CHECK(l.selected == 0 && lw_console_list_games(&l) == 0);

	/* The pick: not while the A that started the program is still held;
	 * once released, a press picks, and holding it picks once. */
	two(&l, 3, 1);
	CHECK(lw_console_list_input(&l, LW_NAV_PICK, 0) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_PICK, 16) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, 0, 33) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_PICK, 50) == LW_CONSOLES_PICKED && l.selected == 0);
	CHECK(lw_console_list_input(&l, LW_NAV_PICK, 66) == LW_CONSOLES_NONE);

	/* Moving: right and down forward, left and up back, stopping at the
	 * ends; B and others do nothing. */
	two(&l, 3, 1);
	CHECK(lw_console_list_input(&l, 0, 0) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_RIGHT, 16) == LW_CONSOLES_MOVED && l.selected == 1);
	CHECK(lw_console_list_input(&l, 0, 32) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_RIGHT, 48) == LW_CONSOLES_NONE && l.selected == 1);
	CHECK(lw_console_list_input(&l, 0, 64) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_UP, 80) == LW_CONSOLES_MOVED && l.selected == 0);
	CHECK(lw_console_list_input(&l, 0, 96) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_LEFT, 112) == LW_CONSOLES_NONE && l.selected == 0);
	CHECK(lw_console_list_input(&l, 0, 128) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_DOWN, 144) == LW_CONSOLES_MOVED && l.selected == 1);
	CHECK(lw_console_list_input(&l, 0, 160) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_BACK, 176) == LW_CONSOLES_NONE && l.selected == 1);
	CHECK(lw_console_list_input(&l, 0, 192) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_PICK, 208) == LW_CONSOLES_PICKED && l.selected == 1);

	/* A console with no games: its pick shows why and does not open it;
	 * the next move takes the message away. */
	two(&l, 3, 0);
	CHECK(lw_console_list_input(&l, 0, 0) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_RIGHT, 16) == LW_CONSOLES_MOVED && !l.message);
	CHECK(lw_console_list_input(&l, 0, 32) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_PICK, 48) == LW_CONSOLES_NO_GAMES && l.message);
	CHECK(lw_console_list_input(&l, 0, 64) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_PICK, 80) == LW_CONSOLES_NO_GAMES && l.message);
	CHECK(lw_console_list_input(&l, 0, 96) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_LEFT, 112) == LW_CONSOLES_MOVED && !l.message &&
	      l.selected == 0);
	/* An empty list picks nothing. */
	lw_console_list_init(&l);
	CHECK(lw_console_list_input(&l, 0, 0) == LW_CONSOLES_NONE &&
	      lw_console_list_input(&l, LW_NAV_PICK, 16) == LW_CONSOLES_NONE);

	/* The screens it fits. */
	CHECK(lw_console_list_fits(640, 480) && lw_console_list_fits(640, 528) &&
	      lw_console_list_fits(1280, 960));
	CHECK(!lw_console_list_fits(639, 480) && !lw_console_list_fits(640, 479) &&
	      !lw_console_list_fits(160, 144));

	/* The Dolphin case's screen: three Game Boy games and one NES game,
	 * the Game Boy selected. */
	two(&l, 3, 1);
	lw_console_list_select(&l, 0);
	reference(argv[1], argv[2], update, "consoles-640x480.ppm", &l, 640, 480);
	/* Negative control: the comparison can fail (one pixel changed). */
	if (!update) {
		char rpath[512], cpath[512];

		snprintf(rpath, sizeof rpath, "%s/consoles-640x480.ppm", argv[1]);
		snprintf(cpath, sizeof cpath, "%s/consoles-changed.ppm", argv[2]);
		pix[640 * 200 + 300] ^= 0x00010000u;
		CHECK(write_ppm(cpath, pix, 640, 480) && !same_file(rpath, cpath));
		pix[640 * 200 + 300] ^= 0x00010000u;
	}
	/* The selected card filled gold; the other outlined in gold (two
	 * pixels), empty inside but for its words; nothing under the cards. */
	CHECK(count_color(640, 40, 304, 110, 330, LW_OSD_COLOR_GOLD) > 264 * 220 * 9 / 10);
	CHECK(count_color(640, 336, 600, 110, 112, LW_OSD_COLOR_GOLD) == 264 * 2);
	CHECK(count_color(640, 338, 598, 112, 160, LW_OSD_COLOR_PANEL) == 260 * 48);
	CHECK(count_color(640, 40, 600, 340, 420, LW_OSD_COLOR_TEXT) == 0);

	/* No NES games, the NES picked: its card dim, the message under the
	 * cards. */
	two(&l, 3, 0);
	CHECK(lw_console_list_input(&l, 0, 0) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_RIGHT, 16) == LW_CONSOLES_MOVED);
	CHECK(lw_console_list_input(&l, 0, 32) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_PICK, 48) == LW_CONSOLES_NO_GAMES);
	CHECK(lw_console_list_input(&l, 0, 64) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_LEFT, 80) == LW_CONSOLES_MOVED);
	lw_console_list_draw(&l, pix, 640, 640, 480);
	CHECK(count_color(640, 336, 600, 110, 112, DIM) == 264 * 2);
	CHECK(count_color(640, 40, 600, 340, 420, LW_OSD_COLOR_TEXT) == 0);
	CHECK(lw_console_list_input(&l, 0, 96) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_RIGHT, 112) == LW_CONSOLES_MOVED);
	CHECK(lw_console_list_input(&l, 0, 128) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_PICK, 144) == LW_CONSOLES_NO_GAMES);
	reference(argv[1], argv[2], update, "consoles-no-games-640x480.ppm", &l, 640, 480);
	CHECK(count_color(640, 40, 600, 340, 420, LW_OSD_COLOR_TEXT) > 0);
	CHECK(count_color(640, 40, 304, 110, 112, LW_OSD_COLOR_GOLD) == 264 * 2);

	/* A console whose folder cannot be read (#113): its problem shows
	 * whenever it is selected, before any pick, games or not; the other
	 * card shows no message; a pick still opens it if it has games. */
	two(&l, 3, 2);
	lw_console_list_problem(&l, 1, "Cannot read usb:/roms/nes",
	                        "Check roms.nes in luwii/settings.cfg.");
	lw_console_list_problem(&l, 9, "no such card", "nothing happens");
	CHECK(l.cards[1].problem && !l.cards[0].problem &&
	      strcmp(l.cards[1].why[0], "Cannot read usb:/roms/nes") == 0);
	lw_console_list_select(&l, 0);
	lw_console_list_draw(&l, pix, 640, 640, 480);
	CHECK(count_color(640, 40, 600, 340, 420, LW_OSD_COLOR_TEXT) == 0);
	lw_console_list_select(&l, 1);
	reference(argv[1], argv[2], update, "consoles-problem-640x480.ppm", &l, 640, 480);
	CHECK(count_color(640, 40, 600, 340, 420, LW_OSD_COLOR_TEXT) > 0);
	CHECK(lw_console_list_input(&l, 0, 0) == LW_CONSOLES_NONE);
	CHECK(lw_console_list_input(&l, LW_NAV_PICK, 16) == LW_CONSOLES_PICKED);

	/* Twice the size: everything twice as large (the gold rule). */
	two(&l, 3, 1);
	lw_console_list_draw(&l, pix, 1280, 1280, 960);
	CHECK(count_color(1280, 80, 1200, 112, 116, LW_OSD_COLOR_GOLD) == 1120 * 4);
	CHECK(count_color(1280, 80, 1200, 110, 112, LW_OSD_COLOR_GOLD) == 0);

	/* Three consoles share the row inside the margins. */
	two(&l, 3, 1);
	CHECK(lw_console_list_add(&l, "Third", "A third console", GB, "luwii/roms/third", 2));
	lw_console_list_draw(&l, pix, 640, 640, 480);
	CHECK(count_color(640, 0, 40, 0, 480, LW_OSD_COLOR_PANEL) == 40 * 480);
	CHECK(count_color(640, 600, 640, 0, 480, LW_OSD_COLOR_PANEL) == 40 * 480);
	CHECK(count_color(640, 40, 600, 110, 112, LW_OSD_COLOR_GOLD) > 300);

	if (failures) {
		fprintf(stderr, "test_console_list: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_console_list: all checks passed\n");
	return 0;
}
