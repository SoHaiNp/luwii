/* The game list (#78): see game_list.h. POSIX strcasecmp. */
#define _POSIX_C_SOURCE 200809L
#include "core/game_list.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "core/font_8x16.h"
#include "core/osd.h"

/* The layout on a 640x480 screen; whole steps larger on a larger one. */
#define MARGIN_X 40 /* the CRT's safe area, as the notes' */
#define MARGIN_Y 32
#define TITLE_Y MARGIN_Y
#define RULE_Y 56   /* the gold line under the title */
#define RULE_H 2    /* two lines: a 480i CRT shows both fields */
#define ROWS_Y 66
#define ROW_H 24
#define ROW_PAD_X 8 /* text inside a row */
#define ROW_TEXT_Y 4
#define FOOTER_GAP 10

static const char title[] = "CHOOSE A GAME";
static const char footer[] = "A (2 on the Wii Remote): play    HOME: back";
/* (On the GameCube controller, back is Start + Z held a second: input.c.) */

void lw_game_list_init(struct lw_game_list *l)
{
	memset(l, 0, sizeof *l);
}

void lw_game_list_free(struct lw_game_list *l)
{
	size_t i;

	for (i = 0; i < l->count; i++)
		free(l->names[i]);
	free(l->names);
	lw_game_list_init(l);
}

bool lw_game_list_is_game(const char *name)
{
	const char *dot = strrchr(name, '.');

	return name[0] != '.' && dot &&
	       (strcasecmp(dot, ".gb") == 0 || strcasecmp(dot, ".gbc") == 0 ||
	        strcasecmp(dot, ".dmg") == 0);
}

bool lw_game_list_add(struct lw_game_list *l, const char *name)
{
	size_t len = strlen(name);
	char *copy;

	if (l->count >= LW_GAME_LIST_MAX || len == 0 || len > LW_GAME_LIST_NAME_MAX)
		goto left_out;
	if (l->count == l->cap) {
		size_t cap = l->cap ? l->cap * 2 : 32;
		char **names = realloc(l->names, cap * sizeof *names);

		if (!names)
			goto left_out;
		l->names = names;
		l->cap = cap;
	}
	copy = malloc(len + 1);
	if (!copy)
		goto left_out;
	memcpy(copy, name, len + 1);
	l->names[l->count++] = copy;
	return true;
left_out:
	l->left_out++;
	return false;
}

static int by_name(const void *a, const void *b)
{
	const char *x = *(const char *const *)a, *y = *(const char *const *)b;
	int c = strcasecmp(x, y);

	return c ? c : strcmp(x, y);
}

void lw_game_list_sort(struct lw_game_list *l)
{
	if (l->count > 1)
		qsort(l->names, l->count, sizeof *l->names, by_name);
	l->selected = l->top = 0;
}

bool lw_game_list_select(struct lw_game_list *l, const char *name)
{
	size_t i;

	for (i = 0; name && i < l->count; i++) {
		if (strcmp(l->names[i], name) == 0) {
			l->selected = i;
			return true;
		}
	}
	return false;
}

const char *lw_game_list_selected(const struct lw_game_list *l)
{
	return l->count ? l->names[l->selected] : NULL;
}

/* The first of the move buttons in mask, in a fixed order. */
static unsigned first_move(unsigned mask)
{
	static const unsigned order[] = { LW_LIST_UP, LW_LIST_DOWN, LW_LIST_LEFT, LW_LIST_RIGHT };
	size_t i;

	for (i = 0; i < sizeof order / sizeof order[0]; i++)
		if (mask & order[i])
			return order[i];
	return 0;
}

static bool step(struct lw_game_list *l, unsigned move)
{
	size_t page = l->rows ? l->rows : 1, last = l->count - 1, old = l->selected;

	switch (move) {
	case LW_LIST_UP:
		if (l->selected > 0)
			l->selected--;
		break;
	case LW_LIST_DOWN:
		if (l->selected < last)
			l->selected++;
		break;
	case LW_LIST_LEFT:
		l->selected = l->selected > page ? l->selected - page : 0;
		break;
	case LW_LIST_RIGHT:
		l->selected = last - l->selected > page ? l->selected + page : last;
		break;
	}
	return l->selected != old;
}

enum lw_list_action lw_game_list_input(struct lw_game_list *l, unsigned buttons, uint32_t now_ms)
{
	const unsigned moves = LW_LIST_UP | LW_LIST_DOWN | LW_LIST_LEFT | LW_LIST_RIGHT;
	unsigned pressed = buttons & ~l->held, move = 0;

	l->held = buttons;
	if (!l->started) {
		l->started = true; /* held from before: no press */
		return LW_LIST_NONE;
	}
	if (!(buttons & l->repeat_move))
		l->repeat_move = 0;
	if (!l->count)
		return LW_LIST_NONE;
	if (pressed & LW_LIST_PICK)
		return LW_LIST_PICKED;
	if (pressed & moves) {
		move = l->repeat_move = first_move(pressed & moves);
		l->repeat_at = now_ms + LW_GAME_LIST_REPEAT_DELAY_MS;
	} else if (l->repeat_move && (int32_t)(now_ms - l->repeat_at) >= 0) {
		move = l->repeat_move;
		l->repeat_at = now_ms + LW_GAME_LIST_REPEAT_MS;
	}
	return move && step(l, move) ? LW_LIST_MOVED : LW_LIST_NONE;
}

/* Where the footer's text starts, and how many rows fit above it. */
static int footer_y(int h, int s)
{
	return h - (MARGIN_Y + LW_FONT_H) * s;
}

size_t lw_game_list_rows(int w, int h)
{
	int s = lw_osd_scale(w, h), room = footer_y(h, s) - FOOTER_GAP * s - ROWS_Y * s;

	if (w < 2 * (MARGIN_X + ROW_PAD_X) * s + 4 * LW_FONT_W * s || room < ROW_H * s)
		return 0;
	return (size_t)(room / (ROW_H * s));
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

void lw_game_list_draw(struct lw_game_list *l, uint32_t *pixels, size_t pitch, int w, int h)
{
	int s = lw_osd_scale(w, h), cw = LW_FONT_W * s;
	int text_w = w - 2 * (MARGIN_X + ROW_PAD_X) * s, max_chars = text_w / cw;
	char count[32], name[LW_GAME_LIST_NAME_MAX + 1];
	size_t i, rows = lw_game_list_rows(w, h);
	int n;

	fill(pixels, pitch, w, h, 0, 0, w, h, LW_OSD_COLOR_PANEL);
	l->rows = rows;
	if (!rows)
		return;
	/* The selection in view. */
	if (l->selected < l->top)
		l->top = l->selected;
	if (l->selected >= l->top + rows)
		l->top = l->selected - rows + 1;
	if (l->count >= rows && l->top > l->count - rows)
		l->top = l->count - rows;

	lw_osd_text(pixels, pitch, w, h, MARGIN_X * s, TITLE_Y * s, s, title, max_chars,
	            LW_OSD_COLOR_GOLD);
	if (l->count) {
		n = snprintf(count, sizeof count, "%lu / %lu", (unsigned long)(l->selected + 1),
		             (unsigned long)l->count);
		lw_osd_text(pixels, pitch, w, h, w - MARGIN_X * s - n * cw, TITLE_Y * s, s, count, n,
		            LW_OSD_COLOR_GOLD);
	}
	fill(pixels, pitch, w, h, MARGIN_X * s, RULE_Y * s, w - MARGIN_X * s, (RULE_Y + RULE_H) * s,
	     LW_OSD_COLOR_GOLD);

	for (i = 0; i < rows && l->top + i < l->count; i++) {
		size_t k = l->top + i;
		int y = (ROWS_Y + (int)i * ROW_H) * s;
		char *dot;
		bool sel = k == l->selected;

		/* The name without its extension. */
		snprintf(name, sizeof name, "%s", l->names[k]);
		dot = strrchr(name, '.');
		if (dot && dot != name)
			*dot = '\0';
		if (sel)
			fill(pixels, pitch, w, h, MARGIN_X * s, y, w - MARGIN_X * s, y + ROW_H * s,
			     LW_OSD_COLOR_GOLD);
		lw_osd_text(pixels, pitch, w, h, (MARGIN_X + ROW_PAD_X) * s, y + ROW_TEXT_Y * s, s,
		            name, max_chars, sel ? LW_OSD_COLOR_PANEL : LW_OSD_COLOR_TEXT);
	}
	if (!l->count)
		lw_osd_text(pixels, pitch, w, h, (MARGIN_X + ROW_PAD_X) * s, (ROWS_Y + ROW_TEXT_Y) * s,
		            s, "No games", max_chars, LW_OSD_COLOR_TEXT);
	lw_osd_text(pixels, pitch, w, h, MARGIN_X * s, footer_y(h, s), s, footer,
	            (w - 2 * MARGIN_X * s) / cw, LW_OSD_COLOR_GOLD);
}
