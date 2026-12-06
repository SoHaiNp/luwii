/* The HOME menu (#79): see menu.h. */
#include "core/menu.h"

#include <stdio.h>
#include <string.h>

#include "core/font_8x16.h"
#include "core/osd.h"

/* The prototype's colours (Castlevania), ARGB. */
#define DIM 0xB8000000u    /* 72% black over the game */
#define ACCENT 0xFFE45C10u /* the selected item */
#define BLACK 0xFF000000u
#define SOFT 0xFFBCBCBCu
#define KEY 0xFF555555u   /* a button's key in the legend */
#define BOX_BG 0xFF111111u

/* The layout on a 640x480 screen (the prototype's). */
#define MARGIN_X 40
#define TOP_Y 32
#define ITEMS_Y 80
#define ITEM_W 250
#define ITEM_H 40
#define ITEM_GAP 4
#define ITEM_PAD 16
#define BOX_W 240
#define BOX_H 210
#define BOX_Y 120
#define BOX_BORDER 3
#define BOX_RADIUS 8
#define BOX_LINE_H 24
#define HEADING_Y 96
#define LEGEND_BOTTOM 28 /* the legend's band: 34 high, its keys 26, centred */
#define LEGEND_H 34
#define KEY_H 26
#define KEY_PAD 6
#define KEY_GAP 4  /* between two keys of one entry */
#define KEY_TEXT 6 /* between the keys and their words */
#define ENTRY_GAP 18

static const char *const names[LW_MENU_ITEMS] = { "Resume", "Achievements", "Reset", "Quit game" };

const char *lw_menu_item_name(enum lw_menu_item item)
{
	return item < LW_MENU_ITEMS ? names[item] : "?";
}

void lw_menu_open(struct lw_menu *m, const char *game, const struct lw_menu_status *status)
{
	char *dot;

	memset(m, 0, sizeof *m);
	lw_nav_init(&m->nav);
	m->selected = LW_MENU_RESUME;
	snprintf(m->game, sizeof m->game, "%s", game ? game : "");
	dot = strrchr(m->game, '.');
	if (dot && dot != m->game)
		*dot = '\0';
	if (status)
		m->status = *status;
	if (m->status.count > LW_MENU_STATUS_LINES)
		m->status.count = LW_MENU_STATUS_LINES;
}

enum lw_menu_action lw_menu_input(struct lw_menu *m, unsigned buttons, uint32_t now_ms)
{
	switch (lw_nav_poll(&m->nav, buttons, now_ms)) {
	case LW_NAV_PICK:
		return LW_MENU_CHOSEN;
	case LW_NAV_BACK:
		return LW_MENU_BACK;
	case LW_NAV_UP:
		if (m->selected == 0)
			return LW_MENU_NONE;
		m->selected--;
		return LW_MENU_MOVED;
	case LW_NAV_DOWN:
		if (m->selected + 1 >= LW_MENU_ITEMS)
			return LW_MENU_NONE;
		m->selected++;
		return LW_MENU_MOVED;
	default:
		return LW_MENU_NONE;
	}
}

/* Characters of UTF-8 text (as drawn: one per code point). */
static int chars(const char *s)
{
	int n = 0;

	for (; *s; s++)
		n += ((unsigned char)*s & 0xC0) != 0x80;
	return n;
}

static void fill(uint32_t *px, size_t pitch, int w, int h, int x0, int y0, int x1, int y1,
                 uint32_t color)
{
	int x, y;

	if (x0 < 0)
		x0 = 0;
	if (y0 < 0)
		y0 = 0;
	if (x1 > w)
		x1 = w;
	if (y1 > h)
		y1 = h;
	for (y = y0; y < y1; y++)
		for (x = x0; x < x1; x++)
			px[(size_t)y * pitch + (size_t)x] = color;
}

/* Inside a box of bw x bh with corners of radius r, at (x, y) in it? */
static bool inside_rounded(int x, int y, int bw, int bh, int r)
{
	int cx = x < r ? r : (x >= bw - r ? bw - r - 1 : x);
	int cy = y < r ? r : (y >= bh - r ? bh - r - 1 : y);

	return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
}

/* A rounded box at (x0, y0), bw x bh, radius r; border b in edge (b 0:
 * all inside). */
static void rounded(uint32_t *px, size_t pitch, int w, int h, int x0, int y0, int bw, int bh,
                    int r, int b, uint32_t inside, uint32_t edge)
{
	int x, y;

	for (y = 0; y < bh; y++)
		for (x = 0; x < bw; x++) {
			int sx = x0 + x, sy = y0 + y;

			if (sx < 0 || sy < 0 || sx >= w || sy >= h || !inside_rounded(x, y, bw, bh, r))
				continue;
			px[(size_t)sy * pitch + (size_t)sx] =
			        b && !(x >= b && y >= b && x < bw - b && y < bh - b &&
			               inside_rounded(x - b, y - b, bw - 2 * b, bh - 2 * b, r - b))
			                ? edge
			                : inside;
		}
}

/* A button's key: its label on a grey pill; returns its width. */
static int key(uint32_t *px, size_t pitch, int w, int h, int x, int y, int s, const char *label)
{
	int n = chars(label), kw = (n * LW_FONT_W + 2 * KEY_PAD) * s;

	if (kw < KEY_H * s)
		kw = KEY_H * s;
	rounded(px, pitch, w, h, x, y, kw, KEY_H * s, KEY_H * s / 2, 0, KEY, KEY);
	lw_osd_text(px, pitch, w, h, x + (kw - n * LW_FONT_W * s) / 2,
	            y + (KEY_H - LW_FONT_H) * s / 2, s, label, n, LW_OSD_COLOR_TEXT);
	return kw;
}

static int key_width(const char *label, int s)
{
	int kw = (chars(label) * LW_FONT_W + 2 * KEY_PAD) * s;

	return kw < KEY_H * s ? KEY_H * s : kw;
}

/* The legend: [A] Select   [B] [HOME] Resume, centred in the bottom band. */
static void legend(uint32_t *px, size_t pitch, int w, int h, int s)
{
	static const char *const keys[][2] = { { "A", NULL }, { "B", "HOME" } };
	static const char *const words[] = { "Select", "Resume" };
	int total = 0, x, y = h - (LEGEND_BOTTOM + LEGEND_H) * s + (LEGEND_H - KEY_H) * s / 2;
	size_t i, k;

	for (i = 0; i < 2; i++) {
		for (k = 0; k < 2 && keys[i][k]; k++)
			total += key_width(keys[i][k], s) + (k ? KEY_GAP * s : 0);
		total += KEY_TEXT * s + chars(words[i]) * LW_FONT_W * s + (i ? ENTRY_GAP * s : 0);
	}
	x = (w - total) / 2;
	for (i = 0; i < 2; i++) {
		if (i)
			x += ENTRY_GAP * s;
		for (k = 0; k < 2 && keys[i][k]; k++) {
			if (k)
				x += KEY_GAP * s;
			x += key(px, pitch, w, h, x, y, s, keys[i][k]);
		}
		x += KEY_TEXT * s;
		lw_osd_text(px, pitch, w, h, x, y + (KEY_H - LW_FONT_H) * s / 2, s, words[i],
		            chars(words[i]), LW_OSD_COLOR_TEXT);
		x += chars(words[i]) * LW_FONT_W * s;
	}
}

/* The Achievements item's status, where the prototype shows a slot. */
static void status_box(const struct lw_menu *m, uint32_t *px, size_t pitch, int w, int h, int s)
{
	int bx = w - (MARGIN_X + BOX_W) * s, max = (BOX_W - 2 * ITEM_PAD) / LW_FONT_W, n, y;
	unsigned i;

	if (!m->status.count)
		return;
	n = chars(m->status.lines[0]);
	if (n > BOX_W / LW_FONT_W)
		n = BOX_W / LW_FONT_W;
	lw_osd_text(px, pitch, w, h, bx + (BOX_W - n * LW_FONT_W) * s / 2, HEADING_Y * s, s,
	            m->status.lines[0], BOX_W / LW_FONT_W, LW_OSD_COLOR_TEXT);
	rounded(px, pitch, w, h, bx, BOX_Y * s, BOX_W * s, BOX_H * s, BOX_RADIUS * s, BOX_BORDER * s,
	        BOX_BG, LW_OSD_COLOR_TEXT);
	/* The other lines, centred in the box. */
	y = BOX_Y + (BOX_H - (int)(m->status.count - 1) * BOX_LINE_H) / 2 + (BOX_LINE_H - LW_FONT_H) / 2;
	for (i = 1; i < m->status.count; i++, y += BOX_LINE_H) {
		n = chars(m->status.lines[i]);
		if (n > max)
			n = max;
		lw_osd_text(px, pitch, w, h, bx + (BOX_W - n * LW_FONT_W) * s / 2, y * s, s,
		            m->status.lines[i], max, i == 1 ? LW_OSD_COLOR_TEXT : SOFT);
	}
}

void lw_menu_draw(const struct lw_menu *m, uint32_t *pixels, size_t pitch, int w, int h,
                  const char *clock)
{
	int s = lw_osd_scale(w, h), cw = LW_FONT_W * s, room;
	int clock_n = clock ? chars(clock) : 0;
	unsigned i;

	fill(pixels, pitch, w, h, 0, 0, w, h, DIM);
	/* The game's name and the clock. */
	room = (w - 2 * MARGIN_X * s - (clock_n ? (clock_n + 2) * cw : 0)) / cw;
	lw_osd_text(pixels, pitch, w, h, MARGIN_X * s, TOP_Y * s, s, m->game, room,
	            LW_OSD_COLOR_TEXT);
	if (clock_n)
		lw_osd_text(pixels, pitch, w, h, w - MARGIN_X * s - clock_n * cw, TOP_Y * s, s, clock,
		            clock_n, LW_OSD_COLOR_TEXT);
	/* The items. */
	for (i = 0; i < LW_MENU_ITEMS; i++) {
		int y = (ITEMS_Y + (int)i * (ITEM_H + ITEM_GAP)) * s;
		bool sel = i == (unsigned)m->selected;

		if (sel)
			rounded(pixels, pitch, w, h, MARGIN_X * s, y, ITEM_W * s, ITEM_H * s,
			        ITEM_H * s / 2, 0, ACCENT, ACCENT);
		lw_osd_text(pixels, pitch, w, h, (MARGIN_X + ITEM_PAD) * s,
		            y + (ITEM_H - LW_FONT_H) * s / 2, s, names[i],
		            (ITEM_W - 2 * ITEM_PAD) / LW_FONT_W, sel ? BLACK : LW_OSD_COLOR_TEXT);
	}
	if (m->selected == LW_MENU_ACHIEVEMENTS)
		status_box(m, pixels, pitch, w, h, s);
	legend(pixels, pitch, w, h, s);
}
