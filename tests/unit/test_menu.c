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

#include "core/keyboard.h"
#include "core/menu.h"
#include "core/ui.h"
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

/* pix (w x h) against the reference image name. */
static void compare(const char *ref, const char *out, bool update, const char *name, int w, int h)
{
	char rpath[512], opath[512];

	snprintf(rpath, sizeof rpath, "%s/%s", ref, name);
	snprintf(opath, sizeof opath, "%s/%s", out, name);
	CHECK(write_ppm(update ? rpath : opath, w, h));
	if (!update && !same_file(rpath, opath)) {
		fprintf(stderr, "%s differs from %s (look at both; --update if the change is right)\n",
		        opath, rpath);
		failures++;
	}
}

static void reference(const char *ref, const char *out, bool update, const char *name,
                      const struct lw_menu *m, int w, int h, const char *clock)
{
	lw_menu_draw(m, pix, (size_t)w, w, h, clock);
	compare(ref, out, update, name, w, h);
}

/* Outside the safe area (as safe_area), every pixel is color. */
static bool margins_are(int w, int h, int s, uint32_t color)
{
	int x, y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++) {
			bool inside = y >= 32 * s && y < h - 28 * s && x >= 40 * s && x < w - 40 * s;

			if (!inside && pix[(size_t)y * (size_t)w + (size_t)x] != color)
				return false;
		}
	return true;
}

static void safe_area(const struct lw_menu *m, int w, int h, int s);

static uint32_t now;

/* One press of b (then released): the action of the press, or of the
 * release (+ and - act then). */
static enum lw_keyboard_action tap(struct lw_keyboard *k, unsigned b)
{
	enum lw_keyboard_action a = lw_keyboard_input(k, b, now += 16);
	enum lw_keyboard_action r = lw_keyboard_input(k, 0, now += 16);

	return a != LW_KEYBOARD_NONE ? a : r;
}

static void taps(struct lw_keyboard *k, unsigned b, int n)
{
	while (n-- > 0)
		tap(k, b);
}

static void keyboard_tests(const char *ref, const char *out, bool update)
{
	static uint32_t first[640 * 480];
	struct lw_keyboard k;
	int i;

	/* Opened: the user name first, the cursor on q; a button held from
	 * before (the A that chose Log in) types nothing. */
	lw_keyboard_open(&k, NULL);
	CHECK(k.field == LW_KEYBOARD_USER && k.row == 1 && k.col == 0);
	CHECK(lw_keyboard_input(&k, LW_NAV_PICK, now += 16) == LW_KEYBOARD_NONE);
	CHECK(lw_keyboard_input(&k, 0, now += 16) == LW_KEYBOARD_NONE && k.user_len == 0);
	/* + with nothing typed: a hint, and the user name stays. */
	CHECK(tap(&k, LW_NAV_PLUS) == LW_KEYBOARD_CHANGED && k.field == LW_KEYBOARD_USER &&
	      strcmp(k.message, "Type your user name first.") == 0);
	/* "dev": d e v, by the D-pad. */
	tap(&k, LW_NAV_DOWN);
	taps(&k, LW_NAV_RIGHT, 2);
	CHECK(lw_keyboard_key(&k, k.row, k.col) == 'd' && tap(&k, LW_NAV_PICK) == LW_KEYBOARD_CHANGED);
	CHECK(!k.message[0]); /* typing clears the hint */
	tap(&k, LW_NAV_UP);
	tap(&k, LW_NAV_PICK);
	taps(&k, LW_NAV_DOWN, 2);
	tap(&k, LW_NAV_RIGHT);
	tap(&k, LW_NAV_PICK);
	CHECK(strcmp(k.user, "dev") == 0 && k.user_len == 3);
	/* + (Done): on to the password. */
	CHECK(tap(&k, LW_NAV_PLUS) == LW_KEYBOARD_CHANGED && k.field == LW_KEYBOARD_PASSWORD);
	CHECK(tap(&k, LW_NAV_PLUS) == LW_KEYBOARD_CHANGED &&
	      strcmp(k.message, "Type your password.") == 0);
	/* "P@1": - (Shift) for one capital, the symbols page, a short row. */
	CHECK(tap(&k, LW_NAV_MINUS) == LW_KEYBOARD_CHANGED && k.shift);
	taps(&k, LW_NAV_UP, 2);
	taps(&k, LW_NAV_RIGHT, 6);
	CHECK(lw_keyboard_key(&k, k.row, k.col) == 'P');
	tap(&k, LW_NAV_PICK);
	CHECK(!k.shift && k.password_len == 1);
	taps(&k, LW_NAV_DOWN, 3);
	CHECK(k.row == LW_KEYBOARD_ROW_SPECIAL && k.col / 2 == LW_KEYBOARD_DONE);
	CHECK(tap(&k, LW_NAV_DOWN) == LW_KEYBOARD_NONE);
	taps(&k, LW_NAV_LEFT, 3);
	CHECK(k.col / 2 == LW_KEYBOARD_SYMBOLS);
	tap(&k, LW_NAV_PICK);
	CHECK(k.symbols);
	tap(&k, LW_NAV_UP);
	CHECK(k.row == 3 && k.col == 1 && lw_keyboard_key(&k, 3, 1) == '~'); /* "`~": clamped */
	taps(&k, LW_NAV_UP, 3);
	CHECK(lw_keyboard_key(&k, k.row, k.col) == '@');
	tap(&k, LW_NAV_PICK);
	taps(&k, LW_NAV_DOWN, 4);
	tap(&k, LW_NAV_RIGHT);
	CHECK(k.col / 2 == LW_KEYBOARD_SYMBOLS);
	tap(&k, LW_NAV_PICK);
	CHECK(!k.symbols);
	taps(&k, LW_NAV_UP, 4);
	taps(&k, LW_NAV_LEFT, 2);
	CHECK(lw_keyboard_key(&k, k.row, k.col) == '1');
	tap(&k, LW_NAV_PICK);
	CHECK(strcmp(k.password, "P@1") == 0);
	/* B erases; the Erase key too; Space types a space. */
	CHECK(tap(&k, LW_NAV_BACK) == LW_KEYBOARD_CHANGED && strcmp(k.password, "P@") == 0);
	tap(&k, LW_NAV_PICK);
	CHECK(strcmp(k.password, "P@1") == 0);
	/* Up from the keys reaches the fields: the one reached is typed in. */
	tap(&k, LW_NAV_UP);
	CHECK(k.row == LW_KEYBOARD_ROW_PASSWORD && k.field == LW_KEYBOARD_PASSWORD);
	tap(&k, LW_NAV_UP);
	CHECK(k.row == LW_KEYBOARD_ROW_USER && k.field == LW_KEYBOARD_USER);
	CHECK(tap(&k, LW_NAV_UP) == LW_KEYBOARD_NONE && tap(&k, LW_NAV_LEFT) == LW_KEYBOARD_NONE);
	tap(&k, LW_NAV_PICK); /* back to the keys */
	CHECK(k.row == 0 && k.field == LW_KEYBOARD_USER);
	tap(&k, LW_NAV_BACK);
	CHECK(strcmp(k.user, "de") == 0 && strcmp(k.password, "P@1") == 0);
	tap(&k, LW_NAV_UP);
	tap(&k, LW_NAV_DOWN); /* the password field: Done there submits */
	CHECK(k.field == LW_KEYBOARD_PASSWORD);
	/* Start + Z (the GameCube's HOME): + and - together do nothing; + with
	 * A pressed while held neither. */
	CHECK(lw_keyboard_input(&k, LW_NAV_PLUS, now += 16) == LW_KEYBOARD_NONE);
	CHECK(lw_keyboard_input(&k, LW_NAV_PLUS | LW_NAV_MINUS, now += 16) == LW_KEYBOARD_NONE);
	CHECK(lw_keyboard_input(&k, 0, now += 16) == LW_KEYBOARD_NONE && !k.shift);
	CHECK(lw_keyboard_input(&k, LW_NAV_PLUS, now += 16) == LW_KEYBOARD_NONE);
	CHECK(lw_keyboard_input(&k, LW_NAV_PLUS | LW_NAV_PICK, now += 16) == LW_KEYBOARD_CHANGED);
	CHECK(lw_keyboard_input(&k, 0, now += 16) == LW_KEYBOARD_NONE);
	CHECK(strcmp(k.password, "P@11") == 0); /* the A typed; the + did nothing */
	tap(&k, LW_NAV_BACK);
	CHECK(tap(&k, LW_NAV_PLUS) == LW_KEYBOARD_SUBMIT);
	/* Busy (logging in): nothing moves or types. */
	lw_keyboard_set_busy(&k, true, "Logging in as de...", LW_UI_TEXT);
	CHECK(tap(&k, LW_NAV_PICK) == LW_KEYBOARD_NONE && tap(&k, LW_NAV_PLUS) == LW_KEYBOARD_NONE &&
	      strcmp(k.password, "P@1") == 0);
	/* but HOME: the login given up. */
	CHECK(tap(&k, LW_NAV_HOME) == LW_KEYBOARD_CANCEL);
	lw_keyboard_set_busy(&k, false, "Wrong user name or password.", LW_UI_ACCENT);
	lw_keyboard_wipe_password(&k);
	CHECK(k.password_len == 0 && !k.password[0]);
	CHECK(tap(&k, LW_NAV_HOME) == LW_KEYBOARD_CANCEL);
	lw_keyboard_close(&k);
	CHECK(!k.user[0] && !k.user_len);
	/* The special row reached from an odd column: Shift; left stays there
	 * (it went to column -2, off the keys, where A submitted). */
	lw_keyboard_open(&k, NULL);
	lw_keyboard_input(&k, 0, now += 16);
	tap(&k, LW_NAV_UP);
	tap(&k, LW_NAV_RIGHT);
	taps(&k, LW_NAV_DOWN, 4);
	CHECK(k.row == LW_KEYBOARD_ROW_SPECIAL && k.col / 2 == LW_KEYBOARD_SHIFT);
	/* Left from the first key wraps to the last (Done), never off the
	 * keys; right from the last back to the first. */
	CHECK(tap(&k, LW_NAV_LEFT) == LW_KEYBOARD_CHANGED && k.col / 2 == LW_KEYBOARD_DONE);
	CHECK(tap(&k, LW_NAV_RIGHT) == LW_KEYBOARD_CHANGED && k.col == 0);
	CHECK(tap(&k, LW_NAV_PICK) == LW_KEYBOARD_CHANGED && k.shift);
	tap(&k, LW_NAV_UP);
	CHECK(k.row == 3 && k.col >= 0 && k.col <= 1);
	/* A row of keys wraps too, in its own row: z <-> @. */
	CHECK(tap(&k, LW_NAV_LEFT) == LW_KEYBOARD_CHANGED && k.row == 3 && k.col == 9);
	CHECK(lw_keyboard_key(&k, 3, 9) == '@');
	CHECK(tap(&k, LW_NAV_RIGHT) == LW_KEYBOARD_CHANGED && k.row == 3 && k.col == 0);
	/* The shortcuts: L Shift (on and off), R the symbols page (the cursor
	 * kept on a key of the shorter row), X a space; anywhere. */
	k.shift = false;
	CHECK(tap(&k, LW_NAV_L) == LW_KEYBOARD_CHANGED && k.shift);
	CHECK(tap(&k, LW_NAV_L) == LW_KEYBOARD_CHANGED && !k.shift);
	tap(&k, LW_NAV_LEFT); /* @, column 9 */
	CHECK(tap(&k, LW_NAV_R) == LW_KEYBOARD_CHANGED && k.symbols && k.col == 1 &&
	      lw_keyboard_key(&k, 3, k.col) == '~');
	CHECK(tap(&k, LW_NAV_R) == LW_KEYBOARD_CHANGED && !k.symbols);
	CHECK(tap(&k, LW_NAV_X) == LW_KEYBOARD_CHANGED && strcmp(k.user, " ") == 0);
	taps(&k, LW_NAV_UP, 5); /* the user field */
	CHECK(k.row == LW_KEYBOARD_ROW_USER && tap(&k, LW_NAV_X) == LW_KEYBOARD_CHANGED &&
	      strcmp(k.user, "  ") == 0 && k.row == 0);
	lw_keyboard_close(&k);
	/* Limits: 32 characters of a name. */
	lw_keyboard_open(&k, NULL);
	lw_keyboard_input(&k, 0, now += 16);
	for (i = 0; i < 40; i++)
		tap(&k, LW_NAV_PICK);
	CHECK(k.user_len == LW_KEYBOARD_USER_MAX && strlen(k.user) == LW_KEYBOARD_USER_MAX);
	/* Opened with the last account's name: on the password. */
	lw_keyboard_open(&k, "LuWiiDev");
	CHECK(k.field == LW_KEYBOARD_PASSWORD && strcmp(k.user, "LuWiiDev") == 0);

	/* The screens. As tests/dolphin.py's login run first shows it (no
	 * account yet, --test-menu: no clock, a steady cursor), compared there
	 * with the Wii's framebuffer. */
	lw_keyboard_open(&k, "");
	CHECK(k.field == LW_KEYBOARD_USER);
	lw_keyboard_draw(&k, pix, 640, 640, 480, NULL, true);
	compare(ref, out, update, "keyboard-empty-640x480.ppm", 640, 480);
	lw_keyboard_open(&k, "LuWiiDev");
	memcpy(k.password, "hunter22", 8);
	k.password_len = 8;
	k.row = 2;
	k.col = 4;
	lw_keyboard_draw(&k, pix, 640, 640, 480, "21:58", true);
	compare(ref, out, update, "keyboard-640x480.ppm", 640, 480);
	CHECK(margins_are(640, 480, 1, LW_UI_PANEL));
	/* The password is never drawn: another of the same length, the same
	 * picture. */
	memcpy(first, pix, sizeof first);
	memcpy(k.password, "zzzzzzzz", 8);
	lw_keyboard_draw(&k, pix, 640, 640, 480, "21:58", true);
	CHECK(memcmp(first, pix, sizeof first) == 0);
	k.symbols = true;
	k.row = LW_KEYBOARD_ROW_SPECIAL;
	k.col = 2 * LW_KEYBOARD_DONE;
	lw_keyboard_set_message(&k, "Wrong user name or password.", LW_UI_ACCENT);
	lw_keyboard_draw(&k, pix, 640, 640, 480, NULL, false);
	compare(ref, out, update, "keyboard-symbols-640x480.ppm", 640, 480);
	lw_keyboard_draw(&k, pix, 640, 640, 528, NULL, false);
	CHECK(margins_are(640, 528, 1, LW_UI_PANEL));
	lw_keyboard_draw(&k, pix, 1280, 1280, 960, "21:58", true);
	CHECK(margins_are(1280, 960, 2, LW_UI_PANEL));
	lw_keyboard_close(&k);
}

/* The Achievements screen (#80). */
static void account_tests(const char *ref, const char *out, bool update)
{
	struct lw_menu m;
	struct lw_menu_status st;

	memset(&st, 0, sizeof st);
	snprintf(st.lines[0], sizeof st.lines[0], "Account");
	snprintf(st.lines[1], sizeof st.lines[1], "Not logged in");
	snprintf(st.lines[2], sizeof st.lines[2], "Log in to earn");
	snprintf(st.lines[3], sizeof st.lines[3], "achievements.");
	st.count = 4;
	lw_menu_open_account(&m, true, false, &st);
	/* As tests/dolphin.py's login run first shows it (platform/wii/home.c's
	 * lines for no account yet; no clock). */
	reference(ref, out, update, "account-dmg-acid2-640x480.ppm", &m, 640, 480, NULL);
	/* The stored login got no answer and is tried again (#92), as
	 * tests/dolphin.py's net-retry run shows it. */
	{
		struct lw_menu r;
		struct lw_menu_status rs = st;

		snprintf(rs.lines[1], sizeof rs.lines[1], "Login failed:");
		snprintf(rs.lines[2], sizeof rs.lines[2], "trying again");
		rs.count = 3;
		lw_menu_open_account(&r, true, false, &rs);
		reference(ref, out, update, "account-retrying-dmg-acid2-640x480.ppm", &r, 640, 480, NULL);
	}
	CHECK(m.count == 2 && strcmp(m.items[0], "Achievements: On") == 0 &&
	      strcmp(m.items[1], "Log in") == 0 && m.selected == LW_ACCOUNT_TOGGLE);
	CHECK(lw_menu_input(&m, LW_NAV_PICK, now += 16) == LW_MENU_NONE); /* held from before */
	CHECK(lw_menu_input(&m, 0, now += 16) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_DOWN, now += 16) == LW_MENU_MOVED &&
	      m.selected == LW_ACCOUNT_LOGIN);
	CHECK(lw_menu_input(&m, 0, now += 16) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_DOWN, now += 16) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, 0, now += 16) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_HOME, now += 16) == LW_MENU_BACK);
	reference(ref, out, update, "account-640x480.ppm", &m, 640, 480, "21:58");
	safe_area(&m, 640, 480, 1);
	/* Logged in, with the outcome of the login below. */
	snprintf(st.lines[1], sizeof st.lines[1], "LuWiiDev");
	snprintf(st.lines[2], sizeof st.lines[2], "121 points");
	snprintf(st.lines[3], sizeof st.lines[3], "0 of 72 unlocked");
	CHECK(lw_menu_update_account(&m, true, true, &st) && strcmp(m.items[1], "Log out") == 0 &&
	      m.selected == LW_ACCOUNT_LOGIN);
	CHECK(!lw_menu_update_account(&m, true, true, &st));
	lw_menu_set_message(&m, "Logged in as LuWiiDev.", LW_UI_GOLD);
	reference(ref, out, update, "account-logged-in-640x480.ppm", &m, 640, 480, "21:58");
	safe_area(&m, 640, 480, 1);
	safe_area(&m, 1280, 960, 2);
	/* Off: one item, the selection kept on it. */
	CHECK(lw_menu_update_account(&m, false, true, &st) && m.count == 1 &&
	      m.selected == LW_ACCOUNT_TOGGLE && strcmp(m.items[0], "Achievements: Off") == 0);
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

/* The save state slots (#103): left and right on Save state and Load
 * state, round; the box with a picture in its shape, or "Empty". */
static void slot_tests(const char *refs, const char *out, bool update)
{
	static uint32_t picture[160 * 144];
	struct lw_menu m;
	struct lw_menu_slot v;
	uint32_t t = 0;
	unsigned x, y;

	lw_menu_open(&m, "Pok\xC3\xA9mon - Gold Version.gbc", NULL);
	lw_menu_set_slots(&m, 10, 9);
	CHECK(m.slots == 10 && m.slot == 9);
	lw_menu_set_slots(&m, 10, 12); /* out of range: the first */
	CHECK(m.slot == 0);
	lw_menu_set_slots(&m, 12, 0); /* more than fit: as many as fit */
	CHECK(m.slots == LW_MENU_SLOTS_MAX);
	lw_menu_set_slots(&m, 10, 0);
	CHECK(lw_menu_input(&m, 0, t += 16) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_LEFT, t += 16) == LW_MENU_NONE); /* on Resume: nothing */
	CHECK(lw_menu_input(&m, 0, t += 16) == LW_MENU_NONE && m.slot == 0);
	CHECK(lw_menu_input(&m, LW_NAV_DOWN, t += 16) == LW_MENU_MOVED);
	CHECK(lw_menu_input(&m, 0, t += 16) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_LEFT, t += 16) == LW_MENU_SLOT && m.slot == 9); /* round */
	CHECK(lw_menu_input(&m, 0, t += 16) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_RIGHT, t += 16) == LW_MENU_SLOT && m.slot == 0);
	CHECK(lw_menu_input(&m, 0, t += 16) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_RIGHT, t += 16) == LW_MENU_SLOT && m.slot == 1);
	/* Held: repeats, as up and down do. */
	CHECK(lw_menu_input(&m, LW_NAV_RIGHT, t += LW_NAV_REPEAT_DELAY_MS) == LW_MENU_SLOT &&
	      m.slot == 2);
	CHECK(lw_menu_input(&m, 0, t += 16) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_DOWN, t += 16) == LW_MENU_MOVED &&
	      m.selected == LW_MENU_LOAD_STATE);
	CHECK(lw_menu_input(&m, 0, t += 16) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_RIGHT, t += 16) == LW_MENU_SLOT && m.slot == 3);
	CHECK(lw_menu_input(&m, 0, t += 16) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_DOWN, t += 16) == LW_MENU_MOVED);
	CHECK(lw_menu_input(&m, 0, t += 16) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_RIGHT, t += 16) == LW_MENU_NONE && m.slot == 3);
	CHECK(lw_menu_input(&m, 0, t += 16) == LW_MENU_NONE);

	/* A picture of its own: a frame with a border and a diagonal, so a
	 * wrong scale or shape shows in the reference. */
	for (y = 0; y < 144; y++)
		for (x = 0; x < 160; x++)
			picture[y * 160 + x] = x == 0 || y == 0 || x == 159 || y == 143 ? 0xFFFCFCFCu
			                     : x == y                                   ? 0xFFE45C10u
			                     : ((x / 16 + y / 16) & 1)                  ? 0xFF306230u
			                                                                : 0xFF8BAC0Fu;
	memset(&v, 0, sizeof v);
	v.used = true;
	v.picture = picture;
	v.width = 160;
	v.height = 144;
	v.aspect = 10.0f / 9.0f; /* the Game Boy's shape on screen */
	snprintf(v.date, sizeof v.date, "Saved 8 Dec 2026 14:32");
	lw_menu_set_slots(&m, 10, 2);
	m.selected = LW_MENU_SAVE_STATE;
	lw_menu_slot_shown(&m, &v);
	lw_menu_set_message(&m, "Saved to slot 3", LW_UI_GOLD);
	reference(refs, out, update, "menu-slot-640x480.ppm", &m, 640, 480, "21:58");
	safe_area(&m, 640, 480, 1);
	safe_area(&m, 640, 528, 1);
	safe_area(&m, 1280, 960, 2);
	/* The picture's shape: 10:9 in the box, as tall as fits (198 rows),
	 * 220 wide, centred on the box (360 + 120 = 480). */
	lw_menu_set_message(&m, "", 0);
	lw_menu_draw(&m, pix, 640, 640, 480, NULL);
	CHECK(pix[(120 + 6) * 640 + 480 - 110] == 0xFFFCFCFCu);    /* its top-left corner */
	CHECK(pix[(120 + 6) * 640 + 480 + 109] == 0xFFFCFCFCu);    /* its top-right corner */
	CHECK(pix[(120 + 6) * 640 + 480 - 111] == LW_UI_BOX_BG); /* just outside it */
	CHECK(pix[(120 + 6 + 198) * 640 + 480] == LW_UI_BOX_BG);  /* just below it */
	/* The dots: the third lit. */
	CHECK(pix[346 * 640 + 480 + (2 * 2 - 9) * 8] == LW_UI_ACCENT);
	CHECK(pix[346 * 640 + 480 + (2 * 3 - 9) * 8] == 0xFF666666u);
	/* An empty slot. */
	memset(&v, 0, sizeof v);
	lw_menu_set_slots(&m, 10, 9);
	m.selected = LW_MENU_LOAD_STATE;
	lw_menu_slot_shown(&m, &v);
	lw_menu_set_message(&m, "Slot 10 is empty", LW_UI_ACCENT);
	reference(refs, out, update, "menu-slot-empty-640x480.ppm", &m, 640, 480, NULL);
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
		{ /* LW_TEST_KEYS_MAX keys, then one more */
			static char many[LW_TEST_KEYS_MAX * 2 + 2];
			size_t i;

			many[0] = '\0';
			for (i = 0; i < LW_TEST_KEYS_MAX; i++)
				strcat(many, i ? ",a" : "a");
			CHECK(lw_test_keys_valid(many));
			strcat(many, ",a");
			CHECK(!lw_test_keys_valid(many));
		}
		CHECK(lw_test_keys_parse("plus,minus,home", 0, &t) && t.n == 3 &&
		      t.keys[0] == LW_NAV_PLUS && t.keys[1] == LW_NAV_MINUS &&
		      t.keys[2] == LW_TEST_KEY_HOME);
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
	CHECK(strcmp(m.title, "Pokemon - Gold Version (USA, Europe) (SGB Enhanced) (GB Compatible)") == 0);
	CHECK(m.selected == LW_MENU_RESUME);
	CHECK(lw_menu_input(&m, LW_NAV_BACK, 0) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_BACK, 16) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, 0, 33) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_UP, 50) == LW_MENU_NONE && m.selected == LW_MENU_RESUME);
	CHECK(lw_menu_input(&m, 0, 66) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_DOWN, 83) == LW_MENU_MOVED && m.selected == LW_MENU_SAVE_STATE);
	CHECK(lw_menu_input(&m, 0, 85) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_RIGHT, 87) == LW_MENU_NONE); /* no slots set: nothing */
	CHECK(lw_menu_input(&m, 0, 89) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_DOWN, 91) == LW_MENU_MOVED && m.selected == LW_MENU_LOAD_STATE);
	CHECK(lw_menu_input(&m, 0, 93) == LW_MENU_NONE);
	CHECK(lw_menu_input(&m, LW_NAV_DOWN, 95) == LW_MENU_MOVED && m.selected == LW_MENU_ACHIEVEMENTS);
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
	CHECK(pix[(80 + 4 * 44 + 20) * 640 + 40 + 125] == 0xFFE45C10u);
	CHECK(pix[(80 + 20) * 640 + 40 + 125] == 0xB8000000u);
	slot_tests(argv[1], argv[2], update);
	keyboard_tests(argv[1], argv[2], update);
	account_tests(argv[1], argv[2], update);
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
