/* The consoles screen (#115): see console_list.h. */
#include "core/console_list.h"

#include <stdio.h>
#include <string.h>

#include "core/extensions.h"
#include "core/font_8x16.h"
#include "core/osd.h"

/* The layout on a 640x480 screen (the approved preview); whole steps
 * larger on a larger one. Title, rule and footer as the game list's. */
#define SCREEN_W 640
#define SCREEN_H 480
#define MARGIN_X 40
#define MARGIN_Y 32
#define TITLE_Y MARGIN_Y
#define RULE_Y 56
#define RULE_H 2
#define CARD_Y 110
#define CARD_H 220
#define CARD_W_MAX 264 /* two cards and their gap fill the 560 px between the margins */
#define CARD_GAP 32
#define CARD_BORDER 2  /* two lines: a 480i CRT shows both fields */
#define CARD_PAD_X 8
#define NAME_Y 60      /* in the card, the name's top (letters twice as large) */
#define NAME_SCALE 2
#define SUBTITLE_Y 116
#define COUNT_Y 160
#define MESSAGE_Y 360  /* under the cards, two lines */
#define MESSAGE_H 24

/* A console with no games: its outline and words (the preview's). */
#define COLOR_DIM 0xFF7A6A5Au

static const char title[] = "CHOOSE A CONSOLE";
static const char footer[] = "A (2 on the Wii Remote): choose    HOME: quit";

void lw_console_list_init(struct lw_console_list *l)
{
	memset(l, 0, sizeof *l);
	lw_nav_init(&l->nav);
}

bool lw_console_list_add(struct lw_console_list *l, const char *name, const char *subtitle,
                         const char *extensions, const char *folder, size_t games)
{
	struct lw_console_card *c;
	char kinds[LW_CONSOLE_MESSAGE_MAX + 1];

	if (l->count >= LW_CONSOLE_LIST_MAX)
		return false;
	c = &l->cards[l->count++];
	memset(c, 0, sizeof *c);
	snprintf(c->name, sizeof c->name, "%s", name);
	snprintf(c->subtitle, sizeof c->subtitle, "%s", subtitle);
	c->games = games;
	snprintf(c->why[0], sizeof c->why[0], "No %.*s games", LW_CONSOLE_NAME_MAX, name);
	/* ".gb, .gbc, .dmg or .zip"; too many to name, or a folder too long
	 * for the line: never one cut in the middle. */
	if (lw_extensions_describe(extensions, kinds, sizeof kinds) &&
	    snprintf(c->why[1], sizeof c->why[1], "Put a %s file in %s.", kinds, folder) <=
	        LW_CONSOLE_MESSAGE_FITS)
		return true;
	if (snprintf(c->why[1], sizeof c->why[1], "Put its games in %s.", folder) <=
	    LW_CONSOLE_MESSAGE_FITS)
		return true;
	snprintf(c->why[1], sizeof c->why[1], "Put its games in its folder (luwii/settings.cfg).");
	return true;
}

void lw_console_list_problem(struct lw_console_list *l, size_t index, const char *line1,
                             const char *line2)
{
	struct lw_console_card *c;

	if (index >= l->count)
		return;
	c = &l->cards[index];
	snprintf(c->why[0], sizeof c->why[0], "%s", line1);
	snprintf(c->why[1], sizeof c->why[1], "%s", line2);
	c->problem = true;
}

void lw_console_list_select(struct lw_console_list *l, size_t index)
{
	size_t i;

	l->message = false;
	if (index < l->count && l->cards[index].games) {
		l->selected = index;
		return;
	}
	for (i = 0; i < l->count; i++) {
		if (l->cards[i].games) {
			l->selected = i;
			return;
		}
	}
	l->selected = 0;
}

size_t lw_console_list_games(const struct lw_console_list *l)
{
	size_t i, n = 0;

	for (i = 0; i < l->count; i++)
		n += l->cards[i].games;
	return n;
}

enum lw_console_action lw_console_list_input(struct lw_console_list *l, unsigned buttons,
                                             uint32_t now_ms)
{
	unsigned ev = lw_nav_poll(&l->nav, buttons, now_ms);
	size_t old = l->selected;

	if (!l->count || !ev)
		return LW_CONSOLES_NONE;
	if (ev == LW_NAV_PICK) {
		if (l->cards[l->selected].games)
			return LW_CONSOLES_PICKED;
		l->message = true;
		return LW_CONSOLES_NO_GAMES;
	}
	if (ev & LW_NAV_PRESSES)
		return LW_CONSOLES_NONE;
	if ((ev == LW_NAV_LEFT || ev == LW_NAV_UP) && l->selected > 0)
		l->selected--;
	else if ((ev == LW_NAV_RIGHT || ev == LW_NAV_DOWN) && l->selected + 1 < l->count)
		l->selected++;
	if (l->selected == old)
		return LW_CONSOLES_NONE;
	l->message = false;
	return LW_CONSOLES_MOVED;
}

bool lw_console_list_fits(int w, int h)
{
	return w >= SCREEN_W && h >= SCREEN_H;
}

static void fill(uint32_t *pixels, size_t pitch, int w, int h, int x0, int y0, int x1, int y1,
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
			pixels[(size_t)y * pitch + (size_t)x] = color;
}

/* One line centred on cx, at most max_chars letters of k pixels' scale. */
static void centred(uint32_t *pixels, size_t pitch, int w, int h, int cx, int y, int k,
                    const char *text, int max_chars, uint32_t color)
{
	int n = (int)strlen(text);

	if (n > max_chars)
		n = max_chars;
	lw_osd_text(pixels, pitch, w, h, cx - n * LW_FONT_W * k / 2, y, k, text, max_chars, color);
}

void lw_console_list_draw(const struct lw_console_list *l, uint32_t *pixels, size_t pitch, int w,
                          int h)
{
	int s = lw_osd_scale(w, h), cw = LW_FONT_W * s;
	int inner = w - 2 * MARGIN_X * s, n = l->count ? (int)l->count : 1;
	int card_w = (inner - (n - 1) * CARD_GAP * s) / n, row_w, x0, i;
	char count[32];

	if (!lw_console_list_fits(w, h))
		return;
	if (card_w > CARD_W_MAX * s)
		card_w = CARD_W_MAX * s;
	row_w = n * card_w + (n - 1) * CARD_GAP * s;
	x0 = MARGIN_X * s + (inner - row_w) / 2;

	fill(pixels, pitch, w, h, 0, 0, w, h, LW_OSD_COLOR_PANEL);
	lw_osd_text(pixels, pitch, w, h, MARGIN_X * s, TITLE_Y * s, s, title, inner / cw,
	            LW_OSD_COLOR_GOLD);
	fill(pixels, pitch, w, h, MARGIN_X * s, RULE_Y * s, w - MARGIN_X * s, (RULE_Y + RULE_H) * s,
	     LW_OSD_COLOR_GOLD);

	for (i = 0; i < (int)l->count; i++) {
		const struct lw_console_card *c = &l->cards[i];
		bool sel = (size_t)i == l->selected;
		int x = x0 + i * (card_w + CARD_GAP * s), y = CARD_Y * s, b = CARD_BORDER * s;
		int cx = x + card_w / 2, text_w = card_w - 2 * CARD_PAD_X * s;
		uint32_t outline = c->games ? LW_OSD_COLOR_GOLD : COLOR_DIM;
		uint32_t words = sel ? LW_OSD_COLOR_PANEL : c->games ? LW_OSD_COLOR_TEXT : COLOR_DIM;
		uint32_t number = sel ? LW_OSD_COLOR_PANEL : c->games ? LW_OSD_COLOR_GOLD : COLOR_DIM;

		if (sel) {
			fill(pixels, pitch, w, h, x, y, x + card_w, y + CARD_H * s, LW_OSD_COLOR_GOLD);
		} else {
			fill(pixels, pitch, w, h, x, y, x + card_w, y + b, outline);
			fill(pixels, pitch, w, h, x, y + CARD_H * s - b, x + card_w, y + CARD_H * s,
			     outline);
			fill(pixels, pitch, w, h, x, y, x + b, y + CARD_H * s, outline);
			fill(pixels, pitch, w, h, x + card_w - b, y, x + card_w, y + CARD_H * s, outline);
		}
		centred(pixels, pitch, w, h, cx, y + NAME_Y * s, NAME_SCALE * s, c->name,
		        text_w / (cw * NAME_SCALE), words);
		centred(pixels, pitch, w, h, cx, y + SUBTITLE_Y * s, s, c->subtitle, text_w / cw, words);
		if (c->games)
			snprintf(count, sizeof count, "%lu game%s", (unsigned long)c->games,
			         c->games == 1 ? "" : "s");
		else
			snprintf(count, sizeof count, "no games");
		centred(pixels, pitch, w, h, cx, y + COUNT_Y * s, s, count, text_w / cw, number);
	}
	if (l->selected < l->count && (l->message || l->cards[l->selected].problem)) {
		for (i = 0; i < 2; i++)
			centred(pixels, pitch, w, h, w / 2, (MESSAGE_Y + i * MESSAGE_H) * s, s,
			        l->cards[l->selected].why[i], inner / cw, LW_OSD_COLOR_TEXT);
	}
	lw_osd_text(pixels, pitch, w, h, MARGIN_X * s, h - (MARGIN_Y + LW_FONT_H) * s, s, footer,
	            inner / cw, LW_OSD_COLOR_GOLD);
}
