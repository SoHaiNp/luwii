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
	lw_game_list_draw(l, pix, (size_t)w, w, h, 0);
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

/* The list's look with its layout changed from the default. */
static void set_layout(struct lw_game_list *l, enum lw_list_layout layout)
{
	struct lw_list_look look;

	lw_list_look_defaults(&look);
	look.layout = layout;
	lw_game_list_set_look(l, &look);
}

static size_t count_alpha(int w, int h, uint32_t alpha)
{
	size_t n = 0;
	int i;

	for (i = 0; i < w * h; i++)
		n += pix[i] >> 24 == alpha;
	return n;
}

static void fill_list(struct lw_game_list *l, size_t n)
{
	char name[64];
	size_t i;

	lw_game_list_init(l);
	set_layout(l, LW_LAYOUT_LIST); /* up and down a game, pages left and right */
	for (i = 0; i < n; i++) {
		snprintf(name, sizeof name, "Game %02lu.gb", (unsigned long)i);
		CHECK(lw_game_list_add(l, name));
	}
	lw_game_list_sort(l);
}

/* A made-up cover's colour at (x, y) of its picture: a stripe per game,
 * so that each cover and its edges can be told apart in the images. */
static uint32_t fake_cover(size_t game, int x, int y, int w, int h)
{
	static const uint32_t tints[] = { 0xC03030, 0x3060C0, 0x30A050, 0xC0A030, 0x8040B0 };
	uint32_t t = tints[game % 5];
	int k = (x * 2 / (w ? w : 1) + y * 3 / (h ? h : 1)) % 2;

	return 0xFF000000u | (k ? t : (t >> 1 & 0x7F7F7F));
}

/* The screen as the Wii shows it: the covers drawn first, the list's
 * pixels over them, blended by their alpha. */
static void composite(struct lw_game_list *l, int w, int h, uint32_t now)
{
	static uint32_t under[MAX_W * MAX_H];
	struct lw_list_slot slots[LW_GAME_LIST_SLOTS];
	size_t n, i;
	int x, y, k;

	for (i = 0; i < (size_t)(w * h); i++)
		under[i] = 0xFF000000u;
	n = lw_game_list_slots(l, w, h, slots, LW_GAME_LIST_SLOTS);
	for (i = 0; i < n; i++) {
		const struct lw_cover_rect *r = &slots[i].cover;

		if (lw_game_list_cover_state(l, slots[i].game) != LW_COVER_SHOWN)
			continue;
		for (y = 0; y < r->h; y++)
			for (x = 0; x < r->w; x++)
				if (r->x + x >= 0 && r->x + x < w && r->y + y >= 0 && r->y + y < h)
					under[(r->y + y) * w + r->x + x] = fake_cover(slots[i].game, x, y, r->w, r->h);
	}
	lw_game_list_draw(l, pix, (size_t)w, w, h, now);
	for (i = 0; i < (size_t)(w * h); i++) {
		uint32_t a = pix[i] >> 24, out = 0xFF000000u;

		for (k = 0; k < 24; k += 8)
			out |= ((pix[i] >> k & 0xFF) * a + (under[i] >> k & 0xFF) * (255 - a) + 127) / 255 << k;
		pix[i] = out;
	}
}

/* reference(), with the covers composited under the list. */
static void cover_reference(const char *ref, const char *out, bool update, const char *name,
                            struct lw_game_list *l, int w, int h, uint32_t now)
{
	char rpath[512], opath[512];

	snprintf(rpath, sizeof rpath, "%s/%s", ref, name);
	snprintf(opath, sizeof opath, "%s/%s", out, name);
	composite(l, w, h, now);
	CHECK(write_ppm(update ? rpath : opath, pix, w, h));
	if (!update && !same_file(rpath, opath)) {
		fprintf(stderr, "%s differs from %s (look at both; --update if the change is right)\n",
		        opath, rpath);
		failures++;
	}
}

/* NES games, some with a cover (every third without), names short and
 * long: the covers' screens. */
static void nes_list(struct lw_game_list *l, size_t n, enum lw_list_layout layout)
{
	static const char *const names[] = {
		"Contra (USA).nes",
		"Super Mario Bros. 3 (USA) (Rev 1).nes",
		"Castlevania III - Dracula's Curse (USA).zip",
		"Mega Man 2 (USA).nes",
		"The Legend of Zelda (USA) (Rev 1).nes",
		"Kirby's Adventure (USA) (Rev 1).nes",
		"Metroid (USA).nes",
		"Duck Tales (USA).nes",
		"Ninja Gaiden II - The Dark Sword of Chaos (USA).nes",
		"Punch-Out!! (USA).nes",
	};
	char name[96];
	size_t i;

	lw_game_list_init(l);
	for (i = 0; i < n; i++) {
		if (i < sizeof names / sizeof names[0])
			snprintf(name, sizeof name, "%s", names[i]);
		else
			snprintf(name, sizeof name, "Game %02lu.nes", (unsigned long)i);
		CHECK(lw_game_list_add(l, name));
	}
	lw_game_list_sort(l);
	lw_game_list_set_console(l, "NES");
	set_layout(l, layout);
	for (i = 0; i < l->count; i++)
		CHECK(lw_game_list_cover_state(l, i) == LW_COVER_UNKNOWN);
	for (i = 0; i < l->count; i++) /* most 168 x 240; one wide, one tall */
		lw_game_list_set_cover(l, i, i % 3 == 2 ? 0 : i % 7 == 4 ? 168 : 150,
		                       i % 3 == 2 ? 0 : i % 7 == 4 ? 120 : 240);
}

static bool inside(const struct lw_cover_rect *in, const struct lw_cover_rect *out)
{
	return in->x >= out->x && in->y >= out->y && in->x + in->w <= out->x + out->w &&
	       in->y + in->h <= out->y + out->h;
}

static void covers_checks(const char *ref, const char *out, bool update)
{
	struct lw_game_list l;
	struct lw_list_slot slots[LW_GAME_LIST_SLOTS];
	struct lw_list_look look;
	size_t n, i, holes;

	/* Covers: unknown until set; none (0 x 0); a sort forgets them. */
	nes_list(&l, 10, LW_LAYOUT_CAROUSEL);
	CHECK(lw_game_list_cover_state(&l, 2) == LW_COVER_NONE &&
	      lw_game_list_cover_state(&l, 0) == LW_COVER_SHOWN &&
	      lw_game_list_cover_state(&l, 99) == LW_COVER_NONE);
	lw_game_list_set_cover(&l, 99, 10, 10); /* past the end: nothing */
	lw_game_list_sort(&l);
	CHECK(lw_game_list_cover_state(&l, 0) == LW_COVER_UNKNOWN);
	lw_game_list_free(&l);

	/* The carousel: the selected cover in the middle, two on each side
	 * (fewer at the ends), left and right one game, up and down ten. */
	nes_list(&l, 30, LW_LAYOUT_CAROUSEL);
	n = lw_game_list_slots(&l, 640, 480, slots, LW_GAME_LIST_SLOTS);
	CHECK(n == 3); /* the first game: two to its right */
	CHECK(slots[n - 1].selected && slots[n - 1].game == 0 && slots[n - 1].box.w == 168 &&
	      slots[n - 1].box.h == 240 && slots[n - 1].box.x == 320 - 84 && !slots[n - 1].dimmed);
	CHECK(slots[0].game == 1 && slots[0].box.x == 320 + 84 + 12 && slots[0].box.w == 86 &&
	      slots[0].dimmed && slots[1].box.x == 320 + 84 + 12 + 86 + 10);
	l.selected = 15;
	n = lw_game_list_slots(&l, 640, 480, slots, LW_GAME_LIST_SLOTS);
	CHECK(n == 5 && slots[0].game == 13 && slots[0].box.x == 320 - 84 - 12 - 86 - 10 - 86 &&
	      slots[1].box.x == 320 - 84 - 12 - 86);
	for (i = 0; i < n; i++) { /* the side covers centred on the middle one */
		CHECK(slots[i].box.y + slots[i].box.h / 2 == slots[4].box.y + 120);
		CHECK(inside(&slots[i].cover, &slots[i].box));
	}
	CHECK(lw_game_list_input(&l, 0, 0) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_RIGHT, 16) == LW_LIST_MOVED && l.selected == 16);
	CHECK(lw_game_list_input(&l, 0, 32) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN, 48) == LW_LIST_MOVED && l.selected == 26);
	CHECK(lw_game_list_input(&l, 0, 64) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN, 80) == LW_LIST_MOVED && l.selected == 29);
	CHECK(lw_game_list_input(&l, 0, 96) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_UP, 112) == LW_LIST_MOVED && l.selected == 19);
	CHECK(lw_game_list_input(&l, 0, 128) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_LEFT, 144) == LW_LIST_MOVED && l.selected == 18);

	/* A shown cover's pixels: see-through when selected, the dim alpha
	 * when not; a game without one opaque. */
	l.selected = 4; /* covers 2..6: 2 and 5 without */
	lw_game_list_draw(&l, pix, 640, 640, 480, 0);
	n = lw_game_list_slots(&l, 640, 480, slots, LW_GAME_LIST_SLOTS);
	for (i = 0, holes = 0; i < n; i++) {
		const struct lw_cover_rect *r = &slots[i].cover;
		uint32_t mid = pix[(r->y + r->h / 2) * 640 + r->x + r->w / 2] >> 24;

		if (lw_game_list_cover_state(&l, slots[i].game) != LW_COVER_SHOWN)
			CHECK(mid == 0xFF);
		else if (slots[i].selected)
			CHECK(mid == 0 && ++holes);
		else
			CHECK(mid == LW_GAME_LIST_DIM_ALPHA);
	}
	CHECK(holes == 1);
	/* The outside of the covers opaque. */
	CHECK(pix[10 * 640 + 10] >> 24 == 0xFF && pix[470 * 640 + 630] >> 24 == 0xFF);
	cover_reference(ref, out, update, "covers-carousel-640x480.ppm", &l, 640, 480, 0);

	/* Highlight by the frame only: nothing dimmed. */
	lw_list_look_defaults(&look);
	look.dim_others = false;
	look.no_cover_name = false;
	look.names_each = false;
	lw_game_list_set_look(&l, &look);
	n = lw_game_list_slots(&l, 640, 480, slots, LW_GAME_LIST_SLOTS);
	for (i = 0; i < n; i++)
		CHECK(!slots[i].dimmed);
	lw_game_list_draw(&l, pix, 640, 640, 480, 0);
	CHECK(count_alpha(640, 480, LW_GAME_LIST_DIM_ALPHA) == 0);
	cover_reference(ref, out, update, "covers-carousel-frame-640x480.ppm", &l, 640, 480, 0);
	lw_game_list_free(&l);

	/* The grids: their cells, a row up and down, the rows scrolled. */
	nes_list(&l, 30, LW_LAYOUT_GRID4);
	n = lw_game_list_slots(&l, 640, 480, slots, LW_GAME_LIST_SLOTS);
	CHECK(n == 8 && slots[0].box.x == 40 && slots[0].box.y == 72 && slots[0].box.w == 128 &&
	      slots[1].box.x == 40 + 128 + 16 && slots[4].box.y > slots[0].box.y + slots[0].box.h);
	for (i = 0; i < n; i++)
		CHECK(inside(&slots[i].cover, &slots[i].box) && slots[i].box.y + slots[i].box.h <= 448);
	CHECK(lw_game_list_input(&l, 0, 0) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN, 16) == LW_LIST_MOVED && l.selected == 4);
	CHECK(lw_game_list_input(&l, 0, 32) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN, 48) == LW_LIST_MOVED && l.selected == 8);
	n = lw_game_list_slots(&l, 640, 480, slots, LW_GAME_LIST_SLOTS);
	CHECK(l.top == 1 && slots[0].game == 4);
	cover_reference(ref, out, update, "covers-grid4-640x480.ppm", &l, 640, 480, 0);
	lw_game_list_free(&l);

	nes_list(&l, 12, LW_LAYOUT_GRID5);
	l.selected = 11; /* the last row partly empty */
	n = lw_game_list_slots(&l, 640, 480, slots, LW_GAME_LIST_SLOTS);
	CHECK(l.top == 1 && n == 7 && slots[0].game == 5 && slots[6].game == 11);
	cover_reference(ref, out, update, "covers-grid5-640x480.ppm", &l, 640, 480, 0);
	lw_game_list_free(&l);

	nes_list(&l, 30, LW_LAYOUT_GRID6);
	lw_list_look_defaults(&look);
	look.layout = LW_LAYOUT_GRID6;
	look.names_each = false;
	lw_game_list_set_look(&l, &look);
	l.selected = 7;
	n = lw_game_list_slots(&l, 640, 480, slots, LW_GAME_LIST_SLOTS);
	CHECK(n == 18 && slots[0].box.w == 80);
	for (i = 0; i < n; i++)
		CHECK(slots[i].box.y + slots[i].box.h <= 404);
	cover_reference(ref, out, update, "covers-grid6-640x480.ppm", &l, 640, 480, 0);
	lw_game_list_free(&l);

	/* The list with the selected game's cover on its right. */
	nes_list(&l, 30, LW_LAYOUT_LIST);
	l.selected = 1;
	n = lw_game_list_slots(&l, 640, 480, slots, LW_GAME_LIST_SLOTS);
	CHECK(n == 1 && slots[0].selected && slots[0].box.x == 390 && slots[0].box.y == 72 &&
	      slots[0].box.w == 210 && slots[0].box.h == 300);
	cover_reference(ref, out, update, "covers-list-640x480.ppm", &l, 640, 480, 0);
	lw_game_list_free(&l);

	/* The marquee: a long name still for a second, then 40 px a second to
	 * its end, still again; a redraw due only when it moved. */
	nes_list(&l, 10, LW_LAYOUT_GRID4);
	CHECK(lw_game_list_select(&l, "Ninja Gaiden II - The Dark Sword of Chaos (USA).nes"));
	lw_game_list_draw(&l, pix, 640, 640, 480, 1000);
	CHECK(l.marquee_drawn == 0);
	CHECK(!lw_game_list_marquee_due(&l, 640, 480, 1999));
	CHECK(lw_game_list_marquee_due(&l, 640, 480, 2025));
	lw_game_list_draw(&l, pix, 640, 640, 480, 2025);
	CHECK(l.marquee_drawn == 1 && !lw_game_list_marquee_due(&l, 640, 480, 2049));
	lw_game_list_draw(&l, pix, 640, 640, 480, 2000 + 25 * 40);
	CHECK(l.marquee_drawn == 40);
	cover_reference(ref, out, update, "covers-marquee-640x480.ppm", &l, 640, 480, 3000);
	/* A move starts it again: down a row, to another long name, still
	 * for a second from the move. */
	CHECK(lw_game_list_input(&l, 0, 4000) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_DOWN, 4016) == LW_LIST_MOVED &&
	      strcmp(lw_game_list_selected(&l), "The Legend of Zelda (USA) (Rev 1).nes") == 0);
	lw_game_list_draw(&l, pix, 640, 640, 480, 4016);
	CHECK(l.marquee_drawn == 0 && !lw_game_list_marquee_due(&l, 640, 480, 4016 + 999) &&
	      lw_game_list_marquee_due(&l, 640, 480, 4016 + 1025));
	/* Too small a screen draws nothing: never due. */
	CHECK(!lw_game_list_marquee_due(&l, 160, 144, 9000));
	/* A short name that fits: never due. */
	CHECK(lw_game_list_select(&l, "Contra (USA).nes"));
	lw_game_list_draw(&l, pix, 640, 640, 480, 5000);
	CHECK(l.marquee_drawn == -1 && !lw_game_list_marquee_due(&l, 640, 480, 9000));
	lw_game_list_free(&l);

	/* A PAL screen and twice the size: the slots stay on the screen. */
	{
		static const int sizes[][2] = { { 640, 528 }, { 1280, 960 } };
		size_t k;
		int lay;

		for (k = 0; k < 2; k++)
			for (lay = 0; lay < LW_LAYOUT_COUNT; lay++) {
				nes_list(&l, 30, (enum lw_list_layout)lay);
				l.selected = 12;
				n = lw_game_list_slots(&l, sizes[k][0], sizes[k][1], slots, LW_GAME_LIST_SLOTS);
				CHECK(n > 0);
				for (i = 0; i < n; i++)
					CHECK(slots[i].box.x >= 0 && slots[i].box.y > 0 &&
					      slots[i].box.x + slots[i].box.w <= sizes[k][0] &&
					      slots[i].box.y + slots[i].box.h < sizes[k][1] - 32);
				lw_game_list_draw(&l, pix, (size_t)sizes[k][0], sizes[k][0], sizes[k][1], 0);
				lw_game_list_free(&l);
			}
	}
}

/* A game's saves for its details; times in seconds (0: unknown). */
static void set_saves(struct lw_game_list *l, bool battery, unsigned states, unsigned newest,
                      long long battery_time, long long state_time)
{
	struct lw_list_saves v = { battery, states, newest, battery_time, state_time, false };

	lw_game_list_set_saves(l, &v);
}

/* A press of one button at t, after a release at t - 16. */
static enum lw_list_action press(struct lw_game_list *l, unsigned button, uint32_t t)
{
	CHECK(lw_game_list_input(l, 0, t - 16) == LW_LIST_NONE);
	return lw_game_list_input(l, button, t);
}

/* A game's details (#16, part 2). */
static void details_checks(const char *ref, const char *out, bool update)
{
	struct lw_game_list l;
	struct lw_list_slot slots[LW_GAME_LIST_SLOTS];
	size_t n, i, k;
	int lay;

	/* A opens the selected game's details, nothing picked yet; its saves
	 * as the platform finds them; the cover alone, 1:1 at the left, never
	 * framed nor dimmed; no marquee. */
	nes_list(&l, 10, LW_LAYOUT_CAROUSEL);
	CHECK(lw_game_list_select(&l, "Kirby's Adventure (USA) (Rev 1).nes") && l.selected == 3);
	CHECK(lw_game_list_input(&l, 0, 1000) == LW_LIST_NONE);
	CHECK(press(&l, LW_LIST_PICK, 1016) == LW_LIST_DETAILS && l.details &&
	      l.button == LW_DETAILS_PLAY && !l.saves.battery && !l.saves.states);
	set_saves(&l, true, 1u << 0 | 1u << 2 | 1u << 4, 2, 0, 0);
	n = lw_game_list_slots(&l, 640, 480, slots, LW_GAME_LIST_SLOTS);
	CHECK(n == 1 && slots[0].game == 3 && !slots[0].selected && !slots[0].dimmed &&
	      slots[0].box.x == 40 && slots[0].box.y == 72 && slots[0].box.w == LW_COVER_W &&
	      slots[0].box.h == LW_COVER_H);
	lw_game_list_set_cover(&l, 3, LW_COVER_W, LW_COVER_H);
	n = lw_game_list_slots(&l, 640, 480, slots, LW_GAME_LIST_SLOTS);
	CHECK(n == 1 && slots[0].cover.x == 40 && slots[0].cover.y == 72 &&
	      slots[0].cover.w == LW_COVER_W && slots[0].cover.h == LW_COVER_H);
	lw_game_list_draw(&l, pix, 640, 640, 480, 0);
	CHECK(count_alpha(640, 480, 0) == (size_t)LW_COVER_W * LW_COVER_H &&
	      count_alpha(640, 480, 0xFF) == 640 * 480 - (size_t)LW_COVER_W * LW_COVER_H);
	CHECK(!lw_game_list_marquee_due(&l, 640, 480, 99999));
	cover_reference(ref, out, update, "details-640x480.ppm", &l, 640, 480, 0);
	/* Right to Last state (on: there are states), to Back, no further; up
	 * and down do nothing; left back to Last state, which answers with the
	 * newest slot (the list's selection kept). */
	CHECK(press(&l, LW_LIST_RIGHT, 1048) == LW_LIST_MOVED && l.button == LW_DETAILS_CONTINUE);
	cover_reference(ref, out, update, "details-continue-640x480.ppm", &l, 640, 480, 0);
	CHECK(press(&l, LW_LIST_RIGHT, 1080) == LW_LIST_MOVED && l.button == LW_DETAILS_BACK);
	CHECK(press(&l, LW_LIST_RIGHT, 1112) == LW_LIST_NONE && l.button == LW_DETAILS_BACK);
	CHECK(press(&l, LW_LIST_DOWN, 1144) == LW_LIST_NONE && l.selected == 3);
	CHECK(press(&l, LW_LIST_UP, 1176) == LW_LIST_NONE && l.selected == 3);
	CHECK(press(&l, LW_LIST_LEFT, 1208) == LW_LIST_MOVED && l.button == LW_DETAILS_CONTINUE);
	CHECK(press(&l, LW_LIST_PICK, 1240) == LW_LIST_CONTINUE && l.saves.newest == 2 && l.details &&
	      l.selected == 3);
	/* Without a state, Last state does nothing (dimmed, its hint says why);
	 * Play picks. */
	set_saves(&l, false, 0, 0, 0, 0);
	CHECK(press(&l, LW_LIST_PICK, 1272) == LW_LIST_NONE && l.details);
	cover_reference(ref, out, update, "details-no-state-640x480.ppm", &l, 640, 480, 0);
	CHECK(press(&l, LW_LIST_LEFT, 1304) == LW_LIST_MOVED && l.button == LW_DETAILS_PLAY);
	CHECK(press(&l, LW_LIST_LEFT, 1336) == LW_LIST_NONE && l.button == LW_DETAILS_PLAY);
	CHECK(press(&l, LW_LIST_PICK, 1368) == LW_LIST_PICKED && l.details);
	/* B: back to the list on that game, its marquee from the start; in
	 * the list B does nothing. */
	CHECK(press(&l, LW_LIST_BACK, 1400) == LW_LIST_MOVED && !l.details && l.selected == 3 &&
	      !l.marquee_started);
	CHECK(!lw_game_list_close_details(&l));
	CHECK(press(&l, LW_LIST_BACK, 1432) == LW_LIST_NONE);
	n = lw_game_list_slots(&l, 640, 480, slots, LW_GAME_LIST_SLOTS);
	CHECK(n == 5); /* the carousel again */
	/* The Back button: the same; opening again starts on Play, with no
	 * saves until the platform gives them (the last game's forgotten). */
	set_saves(&l, true, 5, 2, 0, 0);
	CHECK(press(&l, LW_LIST_PICK, 1464) == LW_LIST_DETAILS && l.button == LW_DETAILS_PLAY &&
	      !l.saves.battery && !l.saves.states);
	CHECK(press(&l, LW_LIST_RIGHT, 1496) == LW_LIST_MOVED);
	CHECK(press(&l, LW_LIST_RIGHT, 1528) == LW_LIST_MOVED && l.button == LW_DETAILS_BACK);
	CHECK(press(&l, LW_LIST_PICK, 1560) == LW_LIST_MOVED && !l.details);
	/* A move held when the details open does not run on in them, nor
	 * one held in them into the list. */
	CHECK(press(&l, LW_LIST_RIGHT, 1592) == LW_LIST_MOVED && l.selected == 4);
	CHECK(lw_game_list_input(&l, LW_LIST_RIGHT | LW_LIST_PICK, 1608) == LW_LIST_DETAILS);
	CHECK(lw_game_list_input(&l, LW_LIST_RIGHT, 1608 + 2 * LW_GAME_LIST_REPEAT_DELAY_MS) ==
	              LW_LIST_NONE &&
	      l.button == LW_DETAILS_PLAY);
	CHECK(press(&l, LW_LIST_RIGHT, 2500) == LW_LIST_MOVED && l.button == LW_DETAILS_CONTINUE);
	CHECK(lw_game_list_input(&l, LW_LIST_RIGHT | LW_LIST_BACK, 2516) == LW_LIST_MOVED &&
	      !l.details);
	CHECK(lw_game_list_input(&l, LW_LIST_RIGHT, 2516 + 2 * LW_GAME_LIST_REPEAT_DELAY_MS) ==
	              LW_LIST_NONE &&
	      l.selected == 4);
	CHECK(lw_game_list_input(&l, 0, 3500) == LW_LIST_NONE);
	CHECK(lw_game_list_select(&l, "Kirby's Adventure (USA) (Rev 1).nes"));
	/* HOME (the platform's): closes them. */
	CHECK(press(&l, LW_LIST_PICK, 3600) == LW_LIST_DETAILS);
	CHECK(lw_game_list_close_details(&l) && !l.details);
	/* Last state's question: only when the battery save is after the state
	 * (a second is enough) and not inside it. The question's dates:
	 * 1797450000 is 16 Dec 2026, 19:40 and 1797275000 14 Dec 2026, 19:03
	 * (the console's clock, kept as UTC). */
	CHECK(press(&l, LW_LIST_PICK, 3632) == LW_LIST_DETAILS);
	set_saves(&l, true, 1u << 4, 4, 1797284400LL, 1797284400LL);
	CHECK(!lw_game_list_save_newer(&l)); /* the same time */
	set_saves(&l, true, 1u << 4, 4, 1797284400LL + 1, 1797284400LL);
	CHECK(lw_game_list_save_newer(&l));
	set_saves(&l, false, 1u << 4, 4, 1797284400LL + 100, 1797284400LL);
	CHECK(!lw_game_list_save_newer(&l)); /* no battery save */
	set_saves(&l, true, 1u << 4, 4, 1797284400LL + 100, 0);
	CHECK(!lw_game_list_save_newer(&l)); /* a time unknown */
	{
		/* Newer, but the save inside the state (one loaded since wrote
		 * it): nothing to lose, no question. */
		struct lw_list_saves v = { true, 1u << 4, 4, 1797450000LL, 1797275000LL, true };

		lw_game_list_set_saves(&l, &v);
		CHECK(!lw_game_list_save_newer(&l));
	}
	set_saves(&l, true, 1u << 0 | 1u << 2 | 1u << 4, 4, 1797450000LL, 1797275000LL);
	CHECK(lw_game_list_save_newer(&l));
	CHECK(press(&l, LW_LIST_RIGHT, 3664) == LW_LIST_MOVED && l.button == LW_DETAILS_CONTINUE);
	cover_reference(ref, out, update, "details-newer-640x480.ppm", &l, 640, 480, 0);
	/* A asks, Cancel selected: A on it, B and HOME go back to the
	 * details, on Last state; right and A continue. */
	CHECK(press(&l, LW_LIST_PICK, 3696) == LW_LIST_MOVED && l.asking && l.ask_button == 0);
	lw_game_list_draw(&l, pix, 640, 640, 480, 0);
	/* The cover dimmed (none see-through), but where the question's box
	 * (56..584 x 104..376) covers it. */
	CHECK(count_alpha(640, 480, 0) == 0 &&
	      count_alpha(640, 480, LW_GAME_LIST_DIM_ALPHA) ==
	              (size_t)LW_COVER_W * LW_COVER_H - (size_t)(208 - 56) * (312 - 104));
	cover_reference(ref, out, update, "details-ask-640x480.ppm", &l, 640, 480, 0);
	CHECK(press(&l, LW_LIST_LEFT, 3728) == LW_LIST_NONE && l.ask_button == 0);
	CHECK(press(&l, LW_LIST_UP, 3760) == LW_LIST_NONE && l.asking);
	CHECK(press(&l, LW_LIST_PICK, 3792) == LW_LIST_MOVED && !l.asking && l.details &&
	      l.button == LW_DETAILS_CONTINUE);
	CHECK(press(&l, LW_LIST_PICK, 3824) == LW_LIST_MOVED && l.asking);
	CHECK(press(&l, LW_LIST_BACK, 3856) == LW_LIST_MOVED && !l.asking && l.details);
	CHECK(press(&l, LW_LIST_PICK, 3888) == LW_LIST_MOVED && l.asking);
	CHECK(lw_game_list_close_details(&l) && !l.asking && l.details); /* HOME: one step */
	CHECK(press(&l, LW_LIST_PICK, 3920) == LW_LIST_MOVED && l.asking && l.ask_button == 0);
	CHECK(press(&l, LW_LIST_RIGHT, 3952) == LW_LIST_MOVED && l.ask_button == 1);
	CHECK(press(&l, LW_LIST_RIGHT, 3984) == LW_LIST_NONE && l.ask_button == 1);
	cover_reference(ref, out, update, "details-ask-continue-640x480.ppm", &l, 640, 480, 0);
	CHECK(press(&l, LW_LIST_PICK, 4016) == LW_LIST_CONTINUE && l.saves.newest == 4 && !l.asking);
	/* Opened again: not asking, the saves forgotten. */
	CHECK(press(&l, LW_LIST_BACK, 4048) == LW_LIST_MOVED && !l.details);
	CHECK(press(&l, LW_LIST_PICK, 4080) == LW_LIST_DETAILS && !l.asking && !l.saves.states &&
	      !l.saves.battery_time);
	/* Without the question (the save older), Last state goes at once. */
	set_saves(&l, true, 1u << 4, 4, 1797275000LL, 1797450000LL);
	CHECK(press(&l, LW_LIST_RIGHT, 4112) == LW_LIST_MOVED);
	CHECK(press(&l, LW_LIST_PICK, 4144) == LW_LIST_CONTINUE && !l.asking);
	/* The question on PAL and twice the size: its box's gold corners and
	 * Cancel's gold (selected) inside the screen, the rest dimmed. */
	{
		static const int qs[][3] = { { 640, 528, 1 }, { 1280, 960, 2 } };

		for (k = 0; k < 2; k++) {
			int w = qs[k][0], h = qs[k][1], s = qs[k][2];
			int bx = w / 2 - 264 * s, by = 104 * s, bw = 528 * s, bh = 272 * s;
			int cx = w / 2 - 12 * s - 80 * s, cy = by + bh - 64 * s + 20 * s;

			l.asking = true;
			l.ask_button = 0;
			lw_game_list_draw(&l, pix, (size_t)w, w, h, 0);
			CHECK(bx >= 0 && by + bh <= h);
			CHECK(pix[(size_t)by * (size_t)w + (size_t)bx] == LW_OSD_COLOR_GOLD);
			CHECK(pix[(size_t)(by + bh - 1) * (size_t)w + (size_t)(bx + bw - 1)] ==
			      LW_OSD_COLOR_GOLD);
			CHECK(pix[(size_t)cy * (size_t)w + (size_t)(cx - 70 * s)] == LW_OSD_COLOR_GOLD);
			CHECK(pix[(size_t)(by - 1) * (size_t)w + (size_t)bx] != LW_OSD_COLOR_GOLD);
			CHECK(count_alpha(w, h, 0) == 0);
		}
		l.asking = false;
	}
	/* The saves given are kept within the ten slots. */
	set_saves(&l, false, 0xFFFFFu, 12, 0, 0);
	CHECK(l.saves.states == 0x3FFu && l.saves.newest == 0);
	lw_game_list_free(&l);
	CHECK(!l.details);

	/* A game without a cover (its name in the box), a name too long for
	 * three lines (the third cut), a file name in two lines, all ten
	 * slots, Back selected. */
	lw_game_list_init(&l);
	CHECK(lw_game_list_add(&l, "Akumajou Dracula II - Noroi no Fuuin - The Accursed Seal of "
	                           "the Count (Japan) (Translated En) (v1.1).fds"));
	lw_game_list_sort(&l);
	lw_game_list_set_console(&l, "NES");
	lw_game_list_set_cover(&l, 0, 0, 0);
	CHECK(lw_game_list_input(&l, 0, 0) == LW_LIST_NONE);
	CHECK(press(&l, LW_LIST_PICK, 32) == LW_LIST_DETAILS);
	set_saves(&l, false, 0x3FFu, 9, 0, 0);
	CHECK(press(&l, LW_LIST_RIGHT, 64) == LW_LIST_MOVED);
	CHECK(press(&l, LW_LIST_RIGHT, 96) == LW_LIST_MOVED && l.button == LW_DETAILS_BACK);
	lw_game_list_draw(&l, pix, 640, 640, 480, 0);
	CHECK(count_alpha(640, 480, 0xFF) == 640 * 480);
	cover_reference(ref, out, update, "details-long-640x480.ppm", &l, 640, 480, 0);
	lw_game_list_free(&l);

	/* A PAL screen and twice the size, each layout: the cover and the
	 * buttons on the screen, above the footer. */
	{
		static const int sizes[][2] = { { 640, 480 }, { 640, 528 }, { 1280, 960 } };

		for (k = 0; k < 3; k++)
			for (lay = 0; lay < LW_LAYOUT_COUNT; lay++) {
				int w = sizes[k][0], h = sizes[k][1], s = h >= 960 ? 2 : 1, gold = 0;

				nes_list(&l, 30, (enum lw_list_layout)lay);
				l.selected = 12;
				CHECK(lw_game_list_input(&l, 0, 0) == LW_LIST_NONE);
				CHECK(press(&l, LW_LIST_PICK, 32) == LW_LIST_DETAILS);
				set_saves(&l, true, 1, 0, 0, 0);
				n = lw_game_list_slots(&l, w, h, slots, LW_GAME_LIST_SLOTS);
				CHECK(n == 1 && slots[0].box.x == 40 * s && slots[0].box.y == 72 * s &&
				      slots[0].box.h == LW_COVER_H * s);
				lw_game_list_draw(&l, pix, (size_t)w, w, h, 0);
				/* The selected Play button's gold, under the cover. */
				for (i = 0; i < (size_t)w; i++)
					gold += pix[(size_t)(340 * s) * (size_t)w + i] == LW_OSD_COLOR_GOLD;
				CHECK(gold >= 136 * s);
				lw_game_list_free(&l);
			}
	}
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

	/* The pick (the game's details opening): not while the button that
	 * started the program is still held (seen at the first input); once
	 * released, a press opens them, and holding it does nothing more. */
	fill_list(&l, 3);
	CHECK(lw_game_list_input(&l, LW_LIST_PICK, 0) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_PICK, 16) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, 0, 33) == LW_LIST_NONE);
	CHECK(lw_game_list_input(&l, LW_LIST_PICK, 50) == LW_LIST_DETAILS);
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
	lw_game_list_draw(&l, pix, 640, 640, 480, 0);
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
	lw_game_list_draw(&l, pix, 640, 640, 480, 0);
	CHECK(l.top == 26);
	l.selected = 30;
	lw_game_list_draw(&l, pix, 640, 640, 480, 0);
	CHECK(l.top == 26);
	l.selected = 5;
	lw_game_list_draw(&l, pix, 640, 640, 480, 0);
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
	lw_game_list_draw(&l, pix, 640, 640, 480, 0);
	lw_game_list_free(&l);

	/* The console's name in the title (#115): upper case, cut to fit. */
	lw_game_list_init(&l);
	CHECK(l.title[0] == '\0');
	lw_game_list_set_console(&l, "Game Boy");
	CHECK(strcmp(l.title, "GAME BOY: CHOOSE A GAME") == 0);
	lw_game_list_set_console(&l, "A console with a name far too long for the title");
	CHECK(strlen(l.title) == LW_GAME_LIST_TITLE_MAX);
	lw_game_list_free(&l);
	CHECK(l.title[0] == '\0' && l.console[0] == '\0');
	/* A program with one console: its name for the boxes, not the title. */
	lw_game_list_set_console_name(&l, "Game Boy");
	CHECK(strcmp(l.console, "Game Boy") == 0 && l.title[0] == '\0');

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
	/* The carousel (the default): no cover on the card, so every pixel
	 * opaque; the selected box's gold frame. */
	CHECK(l.look.layout == LW_LAYOUT_CAROUSEL);
	CHECK(count_alpha(640, 480, 0xFF) == 640 * 480);
	CHECK(count_color(640, 480, 0, 480, LW_OSD_COLOR_GOLD) > 4 * 3 * 240);
	lw_game_list_free(&l);

	covers_checks(argv[1], argv[2], update);
	details_checks(argv[1], argv[2], update);

	/* The Dolphin case "covers": the three games, cgb-acid2.gbc with a
	 * full-size .cmp cover, counter.gb with a 120 x 200 .png, dmg-acid2.gb
	 * without one. What the GPU draws under the screen (any pixel not
	 * opaque) is left the stand-in colour that tests/dolphin.py skips. */
	lw_game_list_init(&l);
	for (i = 0; i < sizeof dolphin_names / sizeof dolphin_names[0]; i++)
		CHECK(lw_game_list_add(&l, dolphin_names[i]));
	lw_game_list_sort(&l);
	lw_game_list_set_console(&l, "Game Boy");
	lw_game_list_set_cover(&l, 0, 168, 240);
	lw_game_list_set_cover(&l, 1, 120, 200);
	lw_game_list_set_cover(&l, 2, 0, 0);
	{
		struct lw_list_slot slots[LW_GAME_LIST_SLOTS];
		size_t n = lw_game_list_slots(&l, 640, 480, slots, LW_GAME_LIST_SLOTS);

		/* Where tests/dolphin.py looks for each cover. */
		CHECK(n == 3 && slots[2].selected && slots[2].cover.x == 236 && slots[2].cover.y == 108 &&
		      slots[2].cover.w == 168 && slots[2].cover.h == 240);
		CHECK(slots[0].game == 1 && slots[0].cover.x == 422 && slots[0].cover.y == 167 &&
		      slots[0].cover.w == 73 && slots[0].cover.h == 122 && slots[0].dimmed);
	}
	lw_game_list_draw(&l, pix, 640, 640, 480, 0);
	for (i = 0; i < 640 * 480; i++)
		if (pix[i] >> 24 != 0xFF)
			pix[i] = 0xFF203040u; /* cheevos_live.popup_matches's stand-in */
	{
		char rpath[512], opath[512];

		snprintf(rpath, sizeof rpath, "%s/covers-dolphin-640x480.ppm", argv[1]);
		snprintf(opath, sizeof opath, "%s/covers-dolphin-640x480.ppm", argv[2]);
		CHECK(write_ppm(update ? rpath : opath, pix, 640, 480));
		if (!update && !same_file(rpath, opath)) {
			fprintf(stderr, "%s differs from %s (look at both; --update if the change is right)\n",
			        opath, rpath);
			failures++;
		}
	}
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
