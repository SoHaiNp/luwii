/* The HOME menu (#79), core/nav and core/test_keys: presses and repeats,
 * buttons held from before ignored, the tests' button scripts, the menu's selection, choosing and going back, and the
 * drawn screen compared with reference images (tests/osd/menu-*.ppm, the
 * menu composed over a grey stand-in for the game (0x80), made by this
 * program and checked by eye; menu-dmg-acid2-640x480.ppm is also
 * tests/dolphin.py's: its pixels of value 36, the dimming over that grey,
 * are where the Wii shows the game dimmed); regenerate with: test_menu tests/osd OUT --update); no
 * text outside the CRT's safe area.
 *
 * Usage: test_menu REFERENCE_DIR OUTPUT_DIR [--update] */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/menu.h"
#include "core/nav.h"
#include "core/test_keys.h"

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
#define GAME_GREY 0x80u /* the stand-in game behind the menu */

static uint32_t pix[MAX_W * MAX_H];

/* The menu's ARGB over the grey game, as the GPU blends it. */
static uint8_t blend(uint32_t c, int shift)
{
	unsigned a = c >> 24, v = c >> shift & 0xFF;

	return (uint8_t)((v * a + GAME_GREY * (255 - a) + 127) / 255);
}

static bool write_ppm(const char *path, int w, int h)
{
	FILE *f = fopen(path, "wb");
	int i;

	if (!f)
		return false;
	fprintf(f, "P6\n%d %d\n255\n", w, h);
	for (i = 0; i < w * h; i++) {
		fputc(blend(pix[i], 16), f);
		fputc(blend(pix[i], 8), f);
		fputc(blend(pix[i], 0), f);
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
                      const struct lw_menu *m, int w, int h, const char *clock)
{
	char rpath[512], opath[512];

	snprintf(rpath, sizeof rpath, "%s/%s", ref, name);
	snprintf(opath, sizeof opath, "%s/%s", out, name);
	lw_menu_draw(m, pix, (size_t)w, w, h, clock);
	CHECK(write_ppm(update ? rpath : opath, w, h));
	if (!update && !same_file(rpath, opath)) {
		fprintf(stderr, "%s differs from %s (look at both; --update if the change is right)\n",
		        opath, rpath);
		failures++;
	}
}

/* Pixels in rows [y0, y1) and columns [x0, x1) that are not the dimming. */
static size_t drawn(int w, int x0, int x1, int y0, int y1)
{
	size_t n = 0;
	int x, y;

	for (y = y0; y < y1; y++)
		for (x = x0; x < x1; x++)
			n += pix[(size_t)y * (size_t)w + (size_t)x] != 0xB8000000u;
	return n;
}

/* Nothing drawn outside the safe area: 40 px each side, 28 at the bottom
 * (the prototype's legend band), 32 at the top; at scale s. */
static void safe_area(const struct lw_menu *m, int w, int h, int s)
{
	lw_menu_draw(m, pix, (size_t)w, w, h, "21:58");
	CHECK(drawn(w, 0, w, 0, 32 * s) == 0);
	CHECK(drawn(w, 0, w, h - 28 * s, h) == 0);
	CHECK(drawn(w, 0, 40 * s, 0, h) == 0);
	CHECK(drawn(w, w - 40 * s, w, 0, h) == 0);
}

int main(int argc, char **argv)
{
	struct lw_nav n;
	struct lw_menu m;
	struct lw_menu_status st;
	bool update = argc > 3 && strcmp(argv[3], "--update") == 0;

	if (argc < 3) {
		fprintf(stderr, "usage: test_menu REFERENCE_DIR OUTPUT_DIR [--update]\n");
		return 2;
	}

	/* nav: the first poll only learns what is held. */
	lw_nav_init(&n);
	CHECK(lw_nav_poll(&n, LW_NAV_BACK | LW_NAV_DOWN, 0) == 0);
	CHECK(lw_nav_poll(&n, LW_NAV_BACK | LW_NAV_DOWN, 5000) == 0); /* no repeat either */
	CHECK(lw_nav_poll(&n, 0, 5016) == 0);
	CHECK(lw_nav_poll(&n, LW_NAV_BACK, 5032) == LW_NAV_BACK);
	CHECK(lw_nav_poll(&n, LW_NAV_BACK, 5048) == 0);
	/* A press of PICK beats BACK and a move at the same poll. */
	CHECK(lw_nav_poll(&n, 0, 5064) == 0);
	CHECK(lw_nav_poll(&n, LW_NAV_PICK | LW_NAV_BACK | LW_NAV_UP, 5080) == LW_NAV_PICK);
	CHECK(lw_nav_poll(&n, LW_NAV_UP, 5096) == 0); /* up came with the pick: not a new press */
	CHECK(lw_nav_poll(&n, 0, 5112) == 0);
	CHECK(lw_nav_poll(&n, LW_NAV_DOWN, 6000) == LW_NAV_DOWN);
	CHECK(lw_nav_poll(&n, LW_NAV_DOWN, 6000 + LW_NAV_REPEAT_DELAY_MS - 1) == 0);
	CHECK(lw_nav_poll(&n, LW_NAV_DOWN, 6000 + LW_NAV_REPEAT_DELAY_MS) == LW_NAV_DOWN);
	CHECK(lw_nav_poll(&n, LW_NAV_DOWN, 6000 + LW_NAV_REPEAT_DELAY_MS + LW_NAV_REPEAT_MS) ==
	      LW_NAV_DOWN);

	/* test_keys: scripts, words, timing. */
	{
		struct lw_test_keys t;
		unsigned r;

		CHECK(lw_test_keys_parse("held-a,down,a", 0, &t) && t.held_a && t.n == 2 &&
		      t.keys[0] == LW_NAV_DOWN && t.keys[1] == LW_NAV_PICK);
		CHECK(lw_test_keys_parse("a|down,b,home", 1, &t) && !t.held_a && t.n == 3 &&
		      t.keys[1] == LW_NAV_BACK && t.keys[2] == LW_TEST_KEY_HOME);
		CHECK(lw_test_keys_pressed(&t, LW_TEST_KEYS_START + 4 * LW_TEST_KEYS_HOLD) ==
		      LW_TEST_KEY_HOME);
		CHECK(lw_test_keys_pressed(&t, LW_TEST_KEYS_START + 4 * LW_TEST_KEYS_HOLD + 1) == 0);
		CHECK(lw_test_keys_pressed(&t, LW_TEST_KEYS_START + LW_TEST_KEYS_HOLD) == 0);
		CHECK(lw_test_keys_pressed(&t, LW_TEST_KEYS_START) == LW_NAV_DOWN);
		CHECK(!lw_test_keys_parse("a|down", 2, &t));
		CHECK(lw_test_keys_valid("a") && lw_test_keys_valid("held-a,a|left,right,up,a"));
		CHECK(!lw_test_keys_valid("") && !lw_test_keys_valid("held-a") &&
		      !lw_test_keys_valid("a,") && !lw_test_keys_valid("a||a") &&
		      !lw_test_keys_valid("a,jump") && !lw_test_keys_valid("a,held-a") &&
		      !lw_test_keys_valid("a|"));
		CHECK(lw_test_keys_valid("a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a"));
		CHECK(!lw_test_keys_valid("a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a,a"));
		CHECK(lw_test_keys_parse("held-a,down,a", 0, &t));
		CHECK(lw_test_keys_buttons(&t, 0) == LW_NAV_PICK);
		CHECK(lw_test_keys_buttons(&t, LW_TEST_KEYS_START - LW_TEST_KEYS_HOLD) == 0);
		for (r = LW_TEST_KEYS_START; r < LW_TEST_KEYS_START + LW_TEST_KEYS_HOLD; r++)
			CHECK(lw_test_keys_buttons(&t, r) == LW_NAV_DOWN);
		CHECK(lw_test_keys_buttons(&t, LW_TEST_KEYS_START + LW_TEST_KEYS_HOLD) == 0);
		CHECK(lw_test_keys_buttons(&t, LW_TEST_KEYS_START + 2 * LW_TEST_KEYS_HOLD) == LW_NAV_PICK);
		CHECK(lw_test_keys_end(&t) == LW_TEST_KEYS_START + 4 * LW_TEST_KEYS_HOLD);
		CHECK(lw_test_keys_buttons(&t, lw_test_keys_end(&t)) == 0);
	}

	/* The menu: opened by HOME, still held (BACK): it must not close at once. */
	lw_menu_open(&m, "Pokemon - Gold Version (USA, Europe) (SGB Enhanced) (GB Compatible).gbc", NULL);
	CHECK(strcmp(m.game, "Pokemon - Gold Version (USA, Europe) (SGB Enhanced) (GB Compatible)") == 0);
	CHECK(m.selected == LW_MENU_RESUME);
	CHECK(lw_menu_input(&m, LW_NAV_BACK, 0) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_BACK, 16) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, 0, 33) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_UP, 50) == LW_MENU_NONE && m.selected == LW_MENU_RESUME);
	CHECK(lw_menu_input(&m, 0, 66) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_DOWN, 83) == LW_MENU_MOVED && m.selected == LW_MENU_ACHIEVEMENTS);
	CHECK(lw_menu_input(&m, 0, 100) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_DOWN, 116) == LW_MENU_MOVED && m.selected == LW_MENU_RESET);
	CHECK(lw_menu_input(&m, 0, 133) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_DOWN, 150) == LW_MENU_MOVED && m.selected == LW_MENU_QUIT);
	CHECK(lw_menu_input(&m, 0, 166) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_DOWN, 183) == LW_MENU_NONE && m.selected == LW_MENU_QUIT);
	CHECK(lw_menu_input(&m, 0, 200) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_RIGHT, 216) == LW_MENU_NONE); /* no use here */
	CHECK(lw_menu_input(&m, 0, 233) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_PICK, 250) == LW_MENU_CHOSEN && m.selected == LW_MENU_QUIT);
	CHECK(lw_menu_input(&m, 0, 266) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_BACK, 283) == LW_MENU_BACK);
	CHECK(strcmp(lw_menu_item_name(LW_MENU_QUIT), "Quit game") == 0);

	/* The screens: Resume selected; Achievements with its status; on PAL
	 * and twice the size, inside the safe area. */
	memset(&st, 0, sizeof st);
	snprintf(st.lines[0], sizeof st.lines[0], "RetroAchievements");
	snprintf(st.lines[1], sizeof st.lines[1], "LuWiiDev");
	snprintf(st.lines[2], sizeof st.lines[2], "3 of 72 unlocked");
	snprintf(st.lines[3], sizeof st.lines[3], "Casual mode");
	st.count = 4;
	lw_menu_open(&m, "Pok\xC3\xA9mon - Gold Version.gbc", &st);
	reference(argv[1], argv[2], update, "menu-640x480.ppm", &m, 640, 480, "21:58");
	safe_area(&m, 640, 480, 1);
	m.selected = LW_MENU_ACHIEVEMENTS;
	reference(argv[1], argv[2], update, "menu-achievements-640x480.ppm", &m, 640, 480, "21:58");
	safe_area(&m, 640, 480, 1);
	safe_area(&m, 640, 528, 1);
	safe_area(&m, 1280, 960, 2);
	/* As tests/dolphin.py's HOME menu run shows it (--test-menu: no clock),
	 * compared there with the Wii's framebuffer. */
	lw_menu_open(&m, "dmg-acid2.gb", NULL);
	reference(argv[1], argv[2], update, "menu-dmg-acid2-640x480.ppm", &m, 640, 480, NULL);
	m = (struct lw_menu){ 0 };
	lw_menu_open(&m, "Pok\xC3\xA9mon - Gold Version.gbc", &st);
	/* The selection is the accent pill, on its row only. */
	m.selected = LW_MENU_RESET;
	lw_menu_draw(&m, pix, 640, 640, 480, NULL);
	CHECK(pix[(80 + 2 * 44 + 20) * 640 + 40 + 125] == 0xFFE45C10u);
	CHECK(pix[(80 + 20) * 640 + 40 + 125] == 0xB8000000u);
	/* Negative control: the comparison can fail. */
	if (!update) {
		char rpath[512], cpath[512];

		snprintf(rpath, sizeof rpath, "%s/menu-640x480.ppm", argv[1]);
		snprintf(cpath, sizeof cpath, "%s/menu-changed.ppm", argv[2]);
		m.selected = LW_MENU_RESUME;
		lw_menu_draw(&m, pix, 640, 640, 480, "21:58");
		pix[640 * 200 + 300] ^= 0x00FF0000u; /* a visible change, even dimmed */
		CHECK(write_ppm(cpath, 640, 480) && !same_file(rpath, cpath));
	}

	if (failures) {
		fprintf(stderr, "test_menu: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_menu: all checks passed\n");
	return 0;
}
