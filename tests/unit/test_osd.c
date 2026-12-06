/* On-screen notes: the queue and its timing, the layout on several screens,
 * cutting long text, Latin-1 and UTF-8 text, and the drawn popup compared
 * with reference images (the .ppm files in tests/osd, made by this program and checked
 * by eye; regenerate with: test_osd tests/osd OUT --update).
 *
 * Usage: test_osd REFERENCE_DIR OUTPUT_DIR [--update] */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/cheevos.h"
#include "core/osd.h"

static int failures;

#define CHECK(cond)                                                      \
	do {                                                             \
		if (!(cond)) {                                           \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                      \
		}                                                        \
	} while (0)

#define GOLD 0xFFFCA044u
#define RED 0xFFA81000u
#define PANEL 0xFF1A0A06u
#define WHITE 0xFFFCFCFCu
#define MAX_W 1280
#define MAX_H 200

static uint32_t pix[MAX_W * MAX_H], other[MAX_W * MAX_H];

/* Lays out and draws the current note for a screen; false if none. */
static bool render(uint32_t *buf, int sw, int sh, struct lw_osd_box *box)
{
	if (!lw_osd_layout(sw, sh, box))
		return false;
	if (box->w > MAX_W || box->h > MAX_H)
		return false;
	lw_osd_draw(buf, (size_t)box->w, box);
	return true;
}

static int count(const uint32_t *buf, const struct lw_osd_box *box, int y0, int y1, uint32_t color)
{
	int n = 0, x, y;

	for (y = y0; y < y1; y++)
		for (x = 0; x < box->w; x++)
			n += buf[y * box->w + x] == color;
	return n;
}

/* Shows one note alone (the queue emptied first). */
static void show(enum lw_osd_kind kind, const char *heading, const char *text, const char *tail)
{
	lw_osd_reset();
	lw_osd_push(kind, heading, text, tail);
	lw_osd_update(0);
}

/* The current note looks exactly like this one shown alone, on 640x480.
 * Replaces the queue with that one note: use at the end of a sequence. */
static bool same_as(enum lw_osd_kind kind, const char *heading, const char *text, const char *tail)
{
	struct lw_osd_box a, b;

	if (!render(pix, 640, 480, &a))
		return false;
	lw_osd_reset();
	lw_osd_push(kind, heading, text, tail);
	lw_osd_update(0);
	return render(other, 640, 480, &b) && a.w == b.w && a.h == b.h &&
	       memcmp(pix, other, sizeof(uint32_t) * (size_t)(a.w * a.h)) == 0;
}

/* The drawn box as PPM, on a stand-in colour for the game picture where it
 * is transparent (the rounded corners). */
static bool write_ppm(const char *path, const uint32_t *buf, const struct lw_osd_box *box)
{
	FILE *f = fopen(path, "wb");
	int i, n = box->w * box->h;

	if (!f)
		return false;
	fprintf(f, "P6\n%d %d\n255\n", box->w, box->h);
	for (i = 0; i < n; i++) {
		uint32_t c = buf[i] ? buf[i] : 0xFF203040u;

		fputc((int)(c >> 16 & 0xFF), f);
		fputc((int)(c >> 8 & 0xFF), f);
		fputc((int)(c & 0xFF), f);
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

/* Renders the current note on a sw x sh screen, writes it to OUT/name and
 * compares it with REF/name (or copies it there with --update). */
static void reference(const char *ref, const char *out, bool update, const char *name, int sw,
                      int sh)
{
	char rpath[512], opath[512];
	struct lw_osd_box box;

	snprintf(rpath, sizeof rpath, "%s/%s", ref, name);
	snprintf(opath, sizeof opath, "%s/%s", out, name);
	CHECK(render(pix, sw, sh, &box));
	CHECK(write_ppm(update ? rpath : opath, pix, &box));
	if (!update && !same_file(rpath, opath)) {
		fprintf(stderr, "%s differs from %s (look at both; --update if the change is right)\n",
		        opath, rpath);
		failures++;
	}
}

int main(int argc, char **argv)
{
	struct lw_osd_box box, b2;
	bool update = argc > 3 && strcmp(argv[3], "--update") == 0;
	int i;

	if (argc < 3) {
		fprintf(stderr, "usage: test_osd REFERENCE_DIR OUTPUT_DIR [--update]\n");
		return 2;
	}

	/* The queue: in order, LW_OSD_SHOW_MS each, then nothing; across the
	 * clock's wrap (the first note's end falls after it). */
	{
		const uint32_t t0 = 0xFFFFFFFFu - 100;
		const char *order[] = { "one", "two", "three" };

		for (i = 0; i < 3; i++) {
			lw_osd_reset();
			lw_osd_push(LW_OSD_INFO, NULL, "one", NULL);
			lw_osd_push(LW_OSD_INFO, NULL, "two", NULL);
			lw_osd_push(LW_OSD_INFO, NULL, "three", NULL);
			CHECK(lw_osd_update(t0));
			if (i >= 1)
				CHECK(!lw_osd_update(t0 + LW_OSD_SHOW_MS - 1) && lw_osd_update(t0 + LW_OSD_SHOW_MS));
			if (i >= 2)
				CHECK(!lw_osd_update(t0 + 2 * LW_OSD_SHOW_MS - 1) &&
				      lw_osd_update(t0 + 2 * LW_OSD_SHOW_MS));
			CHECK(lw_osd_showing() && same_as(LW_OSD_INFO, NULL, order[i], NULL));
		}
		lw_osd_reset();
		lw_osd_push(LW_OSD_INFO, NULL, "one", NULL);
		CHECK(lw_osd_update(t0) && lw_osd_showing());
		CHECK(!lw_osd_update(t0 + LW_OSD_SHOW_MS - 1) && lw_osd_showing());
		CHECK(lw_osd_update(t0 + LW_OSD_SHOW_MS) && !lw_osd_showing());
		CHECK(!lw_osd_update(t0 + 2 * LW_OSD_SHOW_MS) && !lw_osd_showing());
		CHECK(!lw_osd_layout(640, 480, &box)); /* nothing to lay out */
		/* Paused 20 s under a menu, 1 s after it showed: 3 s are left
		 * after the resume. */
		lw_osd_push(LW_OSD_INFO, NULL, "paused", NULL);
		CHECK(lw_osd_update(t0) && lw_osd_showing());
		lw_osd_pause(t0 + 1000);
		lw_osd_resume(t0 + 21000);
		CHECK(!lw_osd_update(t0 + 21000 + LW_OSD_SHOW_MS - 1000 - 1) && lw_osd_showing());
		CHECK(lw_osd_update(t0 + 21000 + LW_OSD_SHOW_MS - 1000) && !lw_osd_showing());
	}

	/* Unlocks first: ahead of waiting notes, and cutting an information
	 * note short after LW_OSD_MIN_MS (not a problem note). */
	lw_osd_reset();
	lw_osd_push(LW_OSD_INFO, NULL, "info", NULL);
	CHECK(lw_osd_update(0));
	lw_osd_push(LW_OSD_PROBLEM, NULL, "problem", NULL);
	lw_osd_push(LW_OSD_UNLOCK, NULL, "u1", NULL);
	lw_osd_push(LW_OSD_UNLOCK, NULL, "u2", NULL);
	CHECK(!lw_osd_update(LW_OSD_MIN_MS - 1));
	CHECK(lw_osd_update(LW_OSD_MIN_MS) && same_as(LW_OSD_UNLOCK, NULL, "u1", NULL));
	lw_osd_reset();
	lw_osd_push(LW_OSD_INFO, NULL, "info", NULL);
	lw_osd_update(0);
	lw_osd_push(LW_OSD_PROBLEM, NULL, "problem", NULL);
	lw_osd_push(LW_OSD_UNLOCK, NULL, "u1", NULL);
	lw_osd_push(LW_OSD_UNLOCK, NULL, "u2", NULL);
	lw_osd_update(LW_OSD_MIN_MS);
	CHECK(lw_osd_update(LW_OSD_MIN_MS + LW_OSD_SHOW_MS) && same_as(LW_OSD_UNLOCK, NULL, "u2", NULL));
	lw_osd_reset();
	lw_osd_push(LW_OSD_INFO, NULL, "info", NULL);
	lw_osd_update(0);
	lw_osd_push(LW_OSD_PROBLEM, NULL, "problem", NULL);
	lw_osd_push(LW_OSD_UNLOCK, NULL, "u1", NULL);
	lw_osd_update(LW_OSD_MIN_MS);
	CHECK(lw_osd_update(LW_OSD_MIN_MS + LW_OSD_SHOW_MS) &&
	      same_as(LW_OSD_PROBLEM, NULL, "problem", NULL));
	lw_osd_reset();
	lw_osd_push(LW_OSD_PROBLEM, NULL, "problem", NULL);
	lw_osd_update(0);
	lw_osd_push(LW_OSD_UNLOCK, NULL, "u1", NULL);
	CHECK(!lw_osd_update(LW_OSD_SHOW_MS - 1)); /* a problem is not cut */
	CHECK(lw_osd_update(LW_OSD_SHOW_MS) && same_as(LW_OSD_UNLOCK, NULL, "u1", NULL));

	/* A full queue: the rest summed up in one last note. */
	lw_osd_reset();
	for (i = 0; i < LW_OSD_QUEUE + 3; i++)
		lw_osd_push(LW_OSD_UNLOCK, "Achievement unlocked", "x", NULL);
	for (i = 0; i < LW_OSD_QUEUE + 1; i++) {
		CHECK(lw_osd_update((uint32_t)i * LW_OSD_SHOW_MS));
		CHECK(lw_osd_showing());
	}
	CHECK(same_as(LW_OSD_INFO, NULL, "... and 3 more", NULL));
	/* Full of other notes: an unlock takes the newest one's place. */
	lw_osd_reset();
	for (i = 0; i < LW_OSD_QUEUE; i++)
		lw_osd_push(LW_OSD_PROBLEM, NULL, i == LW_OSD_QUEUE - 1 ? "newest" : "old", NULL);
	lw_osd_push(LW_OSD_UNLOCK, NULL, "unlock", NULL);
	CHECK(lw_osd_update(0) && same_as(LW_OSD_UNLOCK, NULL, "unlock", NULL));
	lw_osd_reset();
	for (i = 0; i < LW_OSD_QUEUE; i++)
		lw_osd_push(LW_OSD_PROBLEM, NULL, i == LW_OSD_QUEUE - 1 ? "newest" : "old", NULL);
	lw_osd_push(LW_OSD_UNLOCK, NULL, "unlock", NULL);
	for (i = 0; i < LW_OSD_QUEUE; i++)
		lw_osd_update((uint32_t)i * LW_OSD_SHOW_MS);
	CHECK(same_as(LW_OSD_PROBLEM, NULL, "old", NULL)); /* the 8th: an old one, not "newest" */
	lw_osd_reset();
	for (i = 0; i < LW_OSD_QUEUE; i++)
		lw_osd_push(LW_OSD_PROBLEM, NULL, "old", NULL);
	lw_osd_push(LW_OSD_UNLOCK, NULL, "unlock", NULL);
	for (i = 0; i <= LW_OSD_QUEUE; i++)
		lw_osd_update((uint32_t)i * LW_OSD_SHOW_MS);
	CHECK(same_as(LW_OSD_INFO, NULL, "... and 1 more", NULL));

	/* Layout, as in the prototype on 640x480: 300x66, 40 from the left,
	 * 32 from the bottom. */
	show(LW_OSD_UNLOCK, "Achievement unlocked", "Flaming Crackles", "(2 pts)");
	CHECK(lw_osd_layout(640, 480, &box));
	CHECK(box.x == 40 && box.y == 480 - 32 - 66 && box.w == 300 && box.h == 66 && box.scale == 1);
	CHECK(lw_osd_layout(640, 576, &box)); /* the SDL2 window, Game Boy at 4x */
	CHECK(box.x == 40 && box.y == 576 - 32 - 66 && box.scale == 1);
	CHECK(lw_osd_layout(1280, 960, &box));
	CHECK(box.x == 80 && box.y == 960 - 64 - 132 && box.w == 600 && box.h == 132 && box.scale == 2);
	CHECK(lw_osd_layout(1920, 1080, &box) && box.scale == 2); /* 16:9: by the height */
	CHECK(lw_osd_layout(160, 144, &box)); /* the smallest window: one line */
	CHECK(box.x == 10 && box.w == 140 && box.h == 30 && box.y == 144 - 9 - 30 && box.compact);
	CHECK(lw_osd_layout(320, 288, &box) && box.compact && box.w == 280);
	CHECK(lw_osd_layout(640, 480, &box) && !box.compact);
	{
		int mw, mh;

		lw_osd_max_box(640, 480, &mw, &mh);
		CHECK(mw == 300 && mh == 66);
		lw_osd_max_box(1280, 960, &mw, &mh);
		CHECK(mw == 600 && mh == 132);
		lw_osd_max_box(160, 144, &mw, &mh);
		CHECK(mw == 300 && mh == 66); /* never smaller than what layout gives */
	}
	CHECK(!lw_osd_layout(100, 90, &box)); /* too small: not shown */
	CHECK(!lw_osd_layout(640, 70, &box)); /* too short */

	/* The drawing: transparent corners, a gold border, the panel, a gold
	 * heading and white text; red border for a problem. */
	CHECK(render(pix, 640, 480, &box));
	CHECK(pix[0] == 0 && pix[box.w - 1] == 0 && pix[(box.h - 1) * box.w] == 0);
	CHECK(pix[box.w / 2] == GOLD && pix[(box.h - 1) * box.w + box.w / 2] == GOLD);
	CHECK(pix[box.h / 2 * box.w + 1] == GOLD);
	CHECK(pix[4 * box.w + box.w / 2] == PANEL);
	CHECK(count(pix, &box, 10, 26, GOLD) > 100);  /* the heading */
	CHECK(count(pix, &box, 10, 26, WHITE) == 0);
	CHECK(count(pix, &box, 36, 52, WHITE) > 100); /* the text */
	show(LW_OSD_PROBLEM, NULL, "Offline", NULL);
	CHECK(render(pix, 640, 480, &box));
	CHECK(pix[box.w / 2] == RED && count(pix, &box, 0, box.h, GOLD) == 0);

	/* Long text is cut with "...", the tail kept: the same pixels as the
	 * cut text given whole. 300 px: (300 - 24) / 8 = 34 characters. */
	show(LW_OSD_UNLOCK, "Achievement unlocked",
	     "Defeat Soleiyu-Demon and clear the second stage", "(10 pts)");
	CHECK(render(pix, 640, 480, &box));
	show(LW_OSD_UNLOCK, "Achievement unlocked", "Defeat Soleiyu-Demon and...", "(10 pts)");
	CHECK(render(other, 640, 480, &b2));
	CHECK(memcmp(pix, other, sizeof(uint32_t) * (size_t)(box.w * box.h)) == 0);
	show(LW_OSD_UNLOCK, "Achievement unlocked", "Defeat Soleiyu-Demon and.", "(10 pts)");
	CHECK(render(other, 640, 480, &b2));
	CHECK(memcmp(pix, other, sizeof(uint32_t) * (size_t)(box.w * box.h)) != 0); /* control */
	/* Too narrow for the tail beside "x...": the tail goes. 152 px wide:
	 * 13 characters; "(100 pts)" would leave 3. */
	show(LW_OSD_UNLOCK, NULL, "Defeat Soleiyu-Demon", "(100 pts)");
	CHECK(render(pix, 152, 144, &box) && box.w == 134);
	show(LW_OSD_UNLOCK, NULL, "Defeat Sol...", NULL);
	CHECK(render(other, 152, 144, &b2));
	CHECK(memcmp(pix, other, sizeof(uint32_t) * (size_t)(box.w * box.h)) == 0);

	/* UTF-8 and Latin-1 give the same letters; typographic marks become
	 * their plain forms; the heading goes to capitals, accents too. */
	show(LW_OSD_INFO, "Conquista", "A\xC3\xA7\xC3\xA3o\xE2\x80\x99s \xE2\x80\x9Cok\xE2\x80\x9D", NULL);
	CHECK(render(pix, 640, 480, &box));
	show(LW_OSD_INFO, "CONQUISTA", "A\xE7\xE3o's \"ok\"", NULL);
	CHECK(render(other, 640, 480, &b2));
	CHECK(memcmp(pix, other, sizeof(uint32_t) * (size_t)(box.w * box.h)) == 0);
	show(LW_OSD_INFO, "a\xC3\xA7\xC3\xA3o", "x", NULL);
	CHECK(render(pix, 640, 480, &box));
	show(LW_OSD_INFO, "A\xC7\xC3O", "x", NULL);
	CHECK(render(other, 640, 480, &b2));
	CHECK(memcmp(pix, other, sizeof(uint32_t) * (size_t)(box.w * box.h)) == 0);
	/* Malformed UTF-8 (a sequence cut short, a stray continuation byte):
	 * the bytes are taken as Latin-1. */
	show(LW_OSD_INFO, NULL, "a\xE2\x80", NULL);
	CHECK(render(pix, 640, 480, &box));
	show(LW_OSD_INFO, NULL, "a\xC3\xA2?", NULL);
	CHECK(render(other, 640, 480, &b2));
	CHECK(memcmp(pix, other, sizeof(uint32_t) * (size_t)(box.w * box.h)) == 0);
	show(LW_OSD_INFO, NULL, "\xBFx", NULL);
	CHECK(render(pix, 640, 480, &box));
	show(LW_OSD_INFO, NULL, "\xC2\xBFx", NULL);
	CHECK(render(other, 640, 480, &b2));
	CHECK(memcmp(pix, other, sizeof(uint32_t) * (size_t)(box.w * box.h)) == 0);
	show(LW_OSD_INFO, NULL, "\xE6\x97\xA5\x01", NULL); /* CJK, a control: '?' */
	CHECK(render(pix, 640, 480, &box));
	show(LW_OSD_INFO, NULL, "??", NULL);
	CHECK(render(other, 640, 480, &b2));
	CHECK(memcmp(pix, other, sizeof(uint32_t) * (size_t)(box.w * box.h)) == 0);

	/* Messages from the achievements: an unlock as title and points, the
	 * rest by their short form (the text itself when there is none). */
	{
		struct lw_cheevos_message msg;

		memset(&msg, 0, sizeof msg);
		msg.kind = LW_CHEEVOS_NOTE_UNLOCK;
		msg.text = "Unlocked: Flaming Crackles (2 points)";
		msg.title = "Flaming Crackles";
		msg.points = 2;
		lw_osd_reset();
		lw_osd_push_cheevos(&msg);
		lw_osd_update(0);
		CHECK(render(pix, 640, 480, &box));
		show(LW_OSD_UNLOCK, "Achievement unlocked", "Flaming Crackles", "(2 pts)");
		CHECK(render(other, 640, 480, &b2));
		CHECK(memcmp(pix, other, sizeof(uint32_t) * (size_t)(box.w * box.h)) == 0);

		memset(&msg, 0, sizeof msg);
		msg.kind = LW_CHEEVOS_NOTE_PROBLEM;
		msg.text = "This game has no achievements (not recognised)";
		msg.screen = "No achievements for this game";
		lw_osd_reset();
		lw_osd_push_cheevos(&msg);
		lw_osd_update(0);
		CHECK(render(pix, 640, 480, &box));
		show(LW_OSD_PROBLEM, "RetroAchievements", "No achievements for this game", NULL);
		CHECK(render(other, 640, 480, &b2));
		CHECK(memcmp(pix, other, sizeof(uint32_t) * (size_t)(box.w * box.h)) == 0);

		msg.kind = LW_CHEEVOS_NOTE_INFO;
		msg.text = "Back online";
		msg.screen = NULL;
		lw_osd_reset();
		lw_osd_push_cheevos(&msg);
		lw_osd_update(0);
		CHECK(render(pix, 640, 480, &box));
		show(LW_OSD_INFO, "RetroAchievements", "Back online", NULL);
		CHECK(render(other, 640, 480, &b2));
		CHECK(memcmp(pix, other, sizeof(uint32_t) * (size_t)(box.w * box.h)) == 0);
	}

	/* The reference comparison can fail: one byte changed. */
	{
		char a[512], b[512];
		FILE *f;

		snprintf(a, sizeof a, "%s/control-a.ppm", argv[2]);
		snprintf(b, sizeof b, "%s/control-b.ppm", argv[2]);
		show(LW_OSD_INFO, NULL, "control", NULL);
		CHECK(render(pix, 640, 480, &box) && write_ppm(a, pix, &box));
		pix[box.w * box.h / 2] ^= 1;
		CHECK(write_ppm(b, pix, &box));
		CHECK(same_file(a, a) && !same_file(a, b));
		f = fopen(b, "ab"); /* and a longer file */
		CHECK(f && fputc(0, f) == 0 && fclose(f) == 0);
		CHECK(!same_file(a, b));
	}

	/* The panel (the health overlay): top left, the notes' margins; 30
	 * characters a line, 16 px a line, the notes' padding; a line too long
	 * is cut at the box (no "..."); a gold border, white text. */
	{
		const char *lines[] = { "FPS 59.9   missed 0", "core   2.1 ms  max  2.4",
			                "a line much longer than thirty characters" };
		const char *cut[] = { "FPS 59.9   missed 0", "core   2.1 ms  max  2.4",
			              "a line much longer than thirty" };

		CHECK(lw_osd_panel_layout(640, 480, 30, 7, &box));
		CHECK(box.x == 40 && box.y == 32 && box.w == 264 && box.h == 128 && box.scale == 1);
		CHECK(lw_osd_panel_layout(1280, 960, 30, 7, &box) && box.x == 80 && box.w == 528);
		CHECK(!lw_osd_panel_layout(640, 100, 30, 7, &box)); /* too short */
		CHECK(!lw_osd_panel_layout(640, 480, 0, 7, &box));
		CHECK(lw_osd_panel_layout(640, 480, 30, 3, &box));
		lw_osd_draw_panel(pix, (size_t)box.w, &box, lines, 3);
		CHECK(pix[0] == 0 && pix[box.w / 2] == GOLD && pix[4 * box.w + box.w / 2] == PANEL);
		CHECK(count(pix, &box, 8, 24, WHITE) > 50 && count(pix, &box, 40, 56, WHITE) > 50);
		CHECK(count(pix, &box, 0, box.h, GOLD) > 0);
		lw_osd_draw_panel(other, (size_t)box.w, &box, cut, 3);
		CHECK(memcmp(pix, other, sizeof(uint32_t) * (size_t)(box.w * box.h)) == 0);
		cut[2] = "a line much longer than thirt";
		lw_osd_draw_panel(other, (size_t)box.w, &box, cut, 3);
		CHECK(memcmp(pix, other, sizeof(uint32_t) * (size_t)(box.w * box.h)) != 0); /* control */
	}
	/* The panel's box (drawn faster: the rounding only in the corners) is
	 * the notes' box pixel for pixel, at several sizes and scales. */
	{
		static const int sizes[][2] = { { 32, 32 }, { 120, 30 }, { 264, 128 }, { 300, 66 },
			                        { 401, 200 } };
		size_t k;
		int sc;

		lw_osd_reset(); /* no note: lw_osd_draw gives the bare box */
		for (sc = 1; sc <= 3; sc++)
			for (k = 0; k < sizeof sizes / sizeof sizes[0]; k++) {
				struct lw_osd_box b = { 0, 0, sizes[k][0] * sc, sizes[k][1] * sc, sc, false };

				if (b.w > MAX_W || b.h > MAX_H)
					continue;
				lw_osd_draw_panel(pix, (size_t)b.w, &b, NULL, 0);
				lw_osd_draw(other, (size_t)b.w, &b);
				CHECK(memcmp(pix, other, sizeof(uint32_t) * (size_t)(b.w * b.h)) == 0);
			}
	}

	/* Reference images, checked by eye when made. */
	show(LW_OSD_UNLOCK, "Achievement unlocked", "Christener of Creatures", "(2 pts)");
	reference(argv[1], argv[2], update, "unlock-640x480.ppm", 640, 480);
	reference(argv[1], argv[2], update, "unlock-1280x960.ppm", 1280, 960);
	show(LW_OSD_PROBLEM, "RetroAchievements", "Offline: achievements sent later", NULL);
	reference(argv[1], argv[2], update, "problem-640x480.ppm", 640, 480);
	show(LW_OSD_INFO, "RetroAchievements", "Logged in as LuWiiDev", NULL);
	reference(argv[1], argv[2], update, "info-160x144.ppm", 160, 144);
	/* What the SDL2 program shows in tests/cheevos_live.py (640x576). */
	show(LW_OSD_UNLOCK, "Achievement unlocked", "Test unlock", "(5 pts)");
	reference(argv[1], argv[2], update, "unlock-test-640x576.ppm", 640, 576);
	/* And the Wii program in tests/dolphin.py (its 640x480 framebuffer). */
	reference(argv[1], argv[2], update, "unlock-test-640x480.ppm", 640, 480);
	/* The health overlay as the Wii shows it (core/health.h's example). */
	{
		const char *lines[] = { "FPS 59.9   missed 0",          "core   2.1 ms  max  2.4",
			                "video  0.6 ms  max  0.8",      "pass   3.0 ms  max  3.5",
			                "free MEM1 19312 MEM2 55001 KB", "heap 1234 KB used",
			                "net idle   pad 12 ms" };
		char ref[512], out[512];

		CHECK(lw_osd_panel_layout(640, 480, 30, 7, &box));
		lw_osd_draw_panel(pix, (size_t)box.w, &box, lines, 7);
		snprintf(ref, sizeof ref, "%s/health-640x480.ppm", argv[1]);
		snprintf(out, sizeof out, "%s/health-640x480.ppm", argv[2]);
		CHECK(write_ppm(out, pix, &box));
		if (update)
			CHECK(write_ppm(ref, pix, &box));
		else if (!same_file(ref, out)) {
			fprintf(stderr, "test_osd: %s differs from %s\n", out, ref);
			failures++;
		}
	}

	if (failures) {
		fprintf(stderr, "test_osd: %d check(s) failed\n", failures);
		return 1;
	}
	printf("test_osd: all checks passed\n");
	return 0;
}
