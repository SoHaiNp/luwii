/* The game list (#78): see game_list.h. POSIX strcasecmp. */
#define _POSIX_C_SOURCE 200809L
#include "core/game_list.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "core/cover.h"
#include "core/extensions.h"
#include "core/font_8x16.h"
#include "core/osd.h"

/* The layout on a 640x480 screen; whole steps larger on a larger one.
 * The covers' layouts are the HTML preview's (#16, 2026-12-11). */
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
#define FRAME 3     /* the selected cover's gold frame, FRAME_GAP outside it */
#define FRAME_GAP 4
#define NAME_H 16   /* a line of names under covers */
/* The carousel: the middle cover, two on each side. */
#define CAR_W LW_COVER_W
#define CAR_H LW_COVER_H
#define SIDE_W 86
#define SIDE_H 122
#define SIDE_GAP 12 /* between the middle cover and the next */
#define SIDES_GAP 10 /* between two side covers */
#define CAR_NAME_GAP 12
/* The grids. */
#define GRID_GAP 16
#define GRID_TOP 72
#define GRID_NAME_ROOM 20 /* under each cover, with names under each */
/* The list with the selected game's cover. */
#define LIST_W 330
#define LIST_COVER_W 210
#define LIST_COVER_H 300
#define LIST_COVER_Y 72

/* A game's details (#16, part 2): the preview's. */
#define DET_TOP 72
#define DET_INFO_X (MARGIN_X + LW_COVER_W + 24) /* the name and the rows, right of the cover */
#define DET_NAME_LINES 3
#define DET_NAME_GAP 14 /* under the name */
#define DET_LABEL_W 80  /* a row's label, then its value */
#define DET_ROW_H 18
#define DET_ROW_GAP 6
#define DET_BUTTONS_Y 336
#define DET_BUTTON_W 128
#define DET_BUTTON_H 40
#define DET_BUTTON_GAP 16
#define DET_BUTTON_RING 4 /* the selected one's gold ring */
#define DET_BUTTON_TEXT_Y 12
#define DET_HINT_Y 392
/* Last state's question, over the details dimmed. */
#define ASK_W 528
#define ASK_Y 104
#define ASK_H 272
#define ASK_PAD 24
#define ASK_TEXT_Y 48
#define ASK_DATE_X 232
#define ASK_BUTTON_W 160
#define ASK_BUTTON_GAP 24

#define COLOR_BOX 0xFF2A1810u /* a cover's box, when there is no cover */
#define COLOR_DIM 0xFF7A6A5Au /* its edge, a dimmed name */
#define COLOR_HOLE 0x00000000u /* see-through: a cover is drawn under it */
#define COLOR_DIMMED ((uint32_t)LW_GAME_LIST_DIM_ALPHA << 24 | (LW_OSD_COLOR_PANEL & 0xFFFFFFu))
#define COLOR_OFF 0xFF5A4A3Au       /* a button that does nothing now, selected */
#define COLOR_OFF_TEXT 0xFFA89888u  /* its word */

/* The marquee: still at each end, then this many milliseconds a pixel. */
#define MARQUEE_HOLD_MS 1000
#define MARQUEE_MS_PER_PX 25 /* 40 pixels a second */

static const char title[] = "CHOOSE A GAME";
static const char footer[] = "A (2 on the Wii Remote): choose    HOME: back";
static const char footer_consoles[] = "A (2 on the Wii Remote): choose    HOME: consoles";
static const char footer_details[] = "A (2 on the Wii Remote): choose    B (1): back";
static const char *const button_words[LW_DETAILS_BUTTONS] = { "Play", "Last state", "Back" };
static const char ask_title[] = "REPLACE YOUR IN-GAME SAVE?";
static const char *const ask_lines[] = { "Your in-game save is newer than this save state.",
	                                     "Last state puts back the save of the state's moment:",
	                                     "what you saved after it is lost." };
static const char *const ask_words[2] = { "Cancel", "Replace" };
/* (On the GameCube controller, back is Start + Z held a second: input.c.) */

void lw_game_list_init(struct lw_game_list *l)
{
	memset(l, 0, sizeof *l);
	lw_list_look_defaults(&l->look);
	l->marquee_drawn = -1;
}

void lw_game_list_free(struct lw_game_list *l)
{
	size_t i;

	for (i = 0; i < l->count; i++)
		free(l->names[i]);
	free(l->names);
	free(l->covers);
	lw_game_list_init(l);
}

bool lw_game_list_is_game(const char *name, const char *extensions)
{
	return lw_extension_game_file(name, extensions);
}

bool lw_game_list_add(struct lw_game_list *l, const char *name)
{
	return lw_game_list_add_from(l, name, 0);
}

bool lw_game_list_add_from(struct lw_game_list *l, const char *name, unsigned char folder)
{
	size_t len = strlen(name);
	char *copy;

	if (l->count >= LW_GAME_LIST_MAX || len == 0 || len > LW_GAME_LIST_NAME_MAX)
		goto left_out;
	if (l->count == l->cap) {
		size_t cap = l->cap ? l->cap * 2 : 32;
		char **names = realloc(l->names, cap * sizeof *names);
		struct lw_list_cover *covers;

		if (!names)
			goto left_out;
		l->names = names;
		covers = realloc(l->covers, cap * sizeof *covers);
		if (!covers)
			goto left_out;
		l->covers = covers;
		l->cap = cap;
	}
	copy = malloc(len + 2);
	if (!copy)
		goto left_out;
	memcpy(copy, name, len + 1);
	copy[len + 1] = (char)folder;
	memset(&l->covers[l->count], 0, sizeof l->covers[0]);
	l->names[l->count++] = copy;
	return true;
left_out:
	l->left_out++;
	return false;
}

void lw_game_list_set_console_name(struct lw_game_list *l, const char *console)
{
	snprintf(l->console, sizeof l->console, "%s", console);
}

void lw_game_list_set_console(struct lw_game_list *l, const char *console)
{
	char *p;

	lw_game_list_set_console_name(l, console);
	snprintf(l->title, sizeof l->title, "%s: %s", console, title);
	for (p = l->title; *p; p++)
		*p = (char)toupper((unsigned char)*p);
}

static int compare(const char *x, const char *y)
{
	int c = strcasecmp(x, y);

	return c ? c : strcmp(x, y);
}

static int by_name(const void *a, const void *b)
{
	return compare(*(const char *const *)a, *(const char *const *)b);
}

bool lw_game_list_contains(const struct lw_game_list *l, size_t n, const char *name)
{
	size_t lo = 0, hi = n < l->count ? n : l->count;

	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2;
		/* Case ignored, the sort's first key: on FAT, Zelda.nes and
		 * ZELDA.NES are one name. */
		int c = strcasecmp(name, l->names[mid]);

		if (c == 0)
			return true;
		if (c < 0)
			hi = mid;
		else
			lo = mid + 1;
	}
	return false;
}

void lw_game_list_sort(struct lw_game_list *l)
{
	if (l->count > 1)
		qsort(l->names, l->count, sizeof *l->names, by_name);
	if (l->count)
		memset(l->covers, 0, l->count * sizeof l->covers[0]); /* looked for after the sort */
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

unsigned lw_game_list_selected_folder(const struct lw_game_list *l)
{
	const char *name = lw_game_list_selected(l);

	return name ? (unsigned char)name[strlen(name) + 1] : 0;
}

void lw_game_list_set_look(struct lw_game_list *l, const struct lw_list_look *look)
{
	l->look = *look;
	if (l->look.layout >= LW_LAYOUT_COUNT)
		l->look.layout = LW_LAYOUT_CAROUSEL;
	l->top = 0;
}

void lw_game_list_set_cover(struct lw_game_list *l, size_t game, unsigned w, unsigned h)
{
	if (game >= l->count)
		return;
	l->covers[game].w = (uint16_t)(w > 0xFFFF ? 0xFFFF : w);
	l->covers[game].h = (uint16_t)(h > 0xFFFF ? 0xFFFF : h);
	l->covers[game].state = (unsigned char)(w && h ? LW_COVER_SHOWN : LW_COVER_NONE);
}

enum lw_cover_state lw_game_list_cover_state(const struct lw_game_list *l, size_t game)
{
	return game < l->count ? (enum lw_cover_state)l->covers[game].state : LW_COVER_NONE;
}

static unsigned grid_cols(enum lw_list_layout layout)
{
	return layout == LW_LAYOUT_GRID4 ? 4 : layout == LW_LAYOUT_GRID5 ? 5 : 6;
}

static unsigned grid_rows(enum lw_list_layout layout)
{
	return layout == LW_LAYOUT_GRID6 ? 3 : 2;
}

/* Moves by delta games, within the list. */
static void move_by(struct lw_game_list *l, long delta)
{
	long to = (long)l->selected + delta;

	if (to < 0)
		to = 0;
	if (to > (long)l->count - 1)
		to = (long)l->count - 1;
	l->selected = (size_t)to;
}

static bool step(struct lw_game_list *l, unsigned move)
{
	size_t old = l->selected;
	long page = l->rows ? (long)l->rows : 1, across = 1, down = 10;

	switch (l->look.layout) {
	case LW_LAYOUT_LIST: /* up and down a game, left and right a page */
		across = page;
		down = 1;
		break;
	case LW_LAYOUT_CAROUSEL:
		break;
	default:
		down = grid_cols(l->look.layout);
		break;
	}
	switch (move) {
	case LW_LIST_UP:
		move_by(l, -down);
		break;
	case LW_LIST_DOWN:
		move_by(l, down);
		break;
	case LW_LIST_LEFT:
		move_by(l, -across);
		break;
	case LW_LIST_RIGHT:
		move_by(l, across);
		break;
	}
	return l->selected != old;
}

void lw_game_list_set_saves(struct lw_game_list *l, const struct lw_list_saves *saves)
{
	l->saves = *saves;
	l->saves.states &= (1u << LW_GAME_LIST_STATE_SLOTS) - 1;
	if (l->saves.newest >= LW_GAME_LIST_STATE_SLOTS)
		l->saves.newest = 0;
}

bool lw_game_list_save_newer(const struct lw_game_list *l)
{
	const struct lw_list_saves *v = &l->saves;

	return v->battery && v->states && !v->held && v->battery_time > 0 && v->state_time > 0 &&
	       v->battery_time > v->state_time;
}

bool lw_game_list_close_details(struct lw_game_list *l)
{
	if (l->asking) {
		l->asking = false; /* back to the details */
		return true;
	}
	if (!l->details)
		return false;
	l->details = false;
	l->nav.repeat_move = 0; /* a move held in the details does not run on in the list */
	l->marquee_started = false; /* the name starts still again, at the next draw */
	return true;
}

/* Last state's question: Cancel or Replace. */
static enum lw_list_action ask_input(struct lw_game_list *l, unsigned ev)
{
	switch (ev) {
	case LW_LIST_LEFT:
	case LW_LIST_RIGHT: {
		unsigned to = ev == LW_LIST_LEFT ? 0 : 1;

		if (l->ask_button == to)
			return LW_LIST_NONE;
		l->ask_button = to;
		return LW_LIST_MOVED;
	}
	case LW_LIST_PICK:
		l->asking = false;
		return l->ask_button ? LW_LIST_CONTINUE : LW_LIST_MOVED;
	case LW_LIST_BACK:
		l->asking = false;
		return LW_LIST_MOVED;
	}
	return LW_LIST_NONE;
}

/* A button in the details: one of the three moved to or pressed. */
static enum lw_list_action details_input(struct lw_game_list *l, unsigned ev)
{
	if (l->asking)
		return ask_input(l, ev);
	switch (ev) {
	case LW_LIST_LEFT:
		if (!l->button)
			return LW_LIST_NONE;
		l->button--;
		return LW_LIST_MOVED;
	case LW_LIST_RIGHT:
		if (l->button + 1 >= LW_DETAILS_BUTTONS)
			return LW_LIST_NONE;
		l->button++;
		return LW_LIST_MOVED;
	case LW_LIST_PICK:
		if (l->button == LW_DETAILS_PLAY)
			return LW_LIST_PICKED;
		if (l->button == LW_DETAILS_CONTINUE) {
			if (!l->saves.states)
				return LW_LIST_NONE;
			if (!lw_game_list_save_newer(l))
				return LW_LIST_CONTINUE;
			l->asking = true;
			l->ask_button = 0; /* Cancel */
			return LW_LIST_MOVED;
		}
		lw_game_list_close_details(l); /* Back */
		return LW_LIST_MOVED;
	case LW_LIST_BACK:
		lw_game_list_close_details(l);
		return LW_LIST_MOVED;
	}
	return LW_LIST_NONE;
}

enum lw_list_action lw_game_list_input(struct lw_game_list *l, unsigned buttons, uint32_t now_ms)
{
	unsigned ev = lw_nav_poll(&l->nav, buttons, now_ms);

	if (!l->count || !ev)
		return LW_LIST_NONE;
	if (l->details)
		return details_input(l, ev);
	if (ev & LW_NAV_PRESSES && ev != LW_NAV_PICK)
		return LW_LIST_NONE;
	if (ev == LW_NAV_PICK) {
		l->details = true;
		l->button = LW_DETAILS_PLAY;
		l->nav.repeat_move = 0; /* a move held in the list does not run on in the details */
		l->asking = false;
		memset(&l->saves, 0, sizeof l->saves);
		return LW_LIST_DETAILS;
	}
	if (!step(l, ev))
		return LW_LIST_NONE;
	l->marquee_t0 = now_ms; /* the new name starts still */
	l->marquee_started = true;
	return LW_LIST_MOVED;
}

/* Where the footer's text starts, and how many rows fit above it. */
static int footer_y(int h, int s)
{
	return h - (MARGIN_Y + LW_FONT_H) * s;
}

size_t lw_game_list_rows(int w, int h)
{
	int s = lw_osd_scale(w, h), room = footer_y(h, s) - FOOTER_GAP * s - ROWS_Y * s;

	/* The carousel's five covers and the list's cover beside its names;
	 * the details' hint above the footer. */
	if (w < 2 * MARGIN_X * s + (CAR_W + 2 * (SIDE_GAP + SIDES_GAP) + 4 * SIDE_W) * s ||
	    footer_y(h, s) - (RULE_Y + RULE_H) * s < (CAR_H + NAME_H + CAR_NAME_GAP + 2 * FRAME_GAP) * s ||
	    footer_y(h, s) - FOOTER_GAP * s < (DET_HINT_Y + LW_FONT_H) * s ||
	    room < ROW_H * s)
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

/* A rectangle's edge, t pixels thick, inside it. */
static void edge(uint32_t *pixels, size_t pitch, int w, int h, const struct lw_cover_rect *r, int t,
                 uint32_t color)
{
	fill(pixels, pitch, w, h, r->x, r->y, r->x + r->w, r->y + t, color);
	fill(pixels, pitch, w, h, r->x, r->y + r->h - t, r->x + r->w, r->y + r->h, color);
	fill(pixels, pitch, w, h, r->x, r->y, r->x + t, r->y + r->h, color);
	fill(pixels, pitch, w, h, r->x + r->w - t, r->y, r->x + r->w, r->y + r->h, color);
}

/* The pixels of a rectangle dimmed as the covers: 0.55 of the panel's
 * colour over them (the box of a game without a cover, drawn here). */
static void dim(uint32_t *pixels, size_t pitch, int w, int h, const struct lw_cover_rect *r)
{
	const uint32_t a = LW_GAME_LIST_DIM_ALPHA, p = LW_OSD_COLOR_PANEL;
	int x, y;

	for (y = r->y < 0 ? 0 : r->y; y < r->y + r->h && y < h; y++)
		for (x = r->x < 0 ? 0 : r->x; x < r->x + r->w && x < w; x++) {
			uint32_t c = pixels[(size_t)y * pitch + (size_t)x], out = 0xFF000000u;
			int k;

			for (k = 0; k < 24; k += 8) {
				uint32_t v = ((c >> k & 0xFF) * (255 - a) + (p >> k & 0xFF) * a + 127) / 255;

				out |= v << k;
			}
			pixels[(size_t)y * pitch + (size_t)x] = out;
		}
}

/* ---- names ---------------------------------------------------------------- */

/* A game's name as the screen shows it: without its extension, in the
 * font's Latin-1. Its length. */
static size_t shown_name(const char *file, char *out, size_t cap)
{
	char stem[LW_GAME_LIST_NAME_MAX + 1], *dot;

	snprintf(stem, sizeof stem, "%s", file);
	dot = strrchr(stem, '.');
	if (dot && dot != stem)
		*dot = '\0';
	return lw_osd_latin1(out, cap, stem);
}

/* text cut to max characters, "..." at its end when cut. */
static size_t cut(const char *text, size_t n, size_t max, char *out)
{
	if (n <= max) {
		memcpy(out, text, n);
		out[n] = '\0';
		return n;
	}
	if (max < 3) {
		memcpy(out, "...", max);
		out[max] = '\0';
		return max;
	}
	memcpy(out, text, max - 3);
	memcpy(out + max - 3, "...", 4);
	return max;
}

#define WRAP_LINES 8

/* text in lines of at most max characters, broken at spaces (a word too
 * long cut with "..."), at most WRAP_LINES of them: their number. */
static size_t wrap(const char *text, size_t max, char out[WRAP_LINES][LW_GAME_LIST_NAME_MAX + 4])
{
	char line[LW_GAME_LIST_NAME_MAX + 1];
	size_t n = 0, len = 0;
	const char *p = text;

	if (!max)
		return 0;
	while (*p) {
		size_t wl;

		while (*p == ' ')
			p++;
		if (!*p)
			break;
		wl = strcspn(p, " ");
		if (len && len + 1 + wl > max) {
			if (n == WRAP_LINES)
				return n;
			cut(line, len, max, out[n++]);
			len = 0;
		}
		if (len)
			line[len++] = ' ';
		if (len + wl > LW_GAME_LIST_NAME_MAX)
			wl = LW_GAME_LIST_NAME_MAX - len;
		memcpy(line + len, p, wl);
		len += wl;
		p += strcspn(p, " ");
	}
	if (len && n < WRAP_LINES)
		cut(line, len, max, out[n++]);
	return n;
}

static void text_at(uint32_t *pixels, size_t pitch, int w, int h, int x, int y, int s,
                    const char *latin1, uint32_t color)
{
	lw_osd_text_latin1(pixels, pitch, w, h, x, y, s, latin1, (int)strlen(latin1), color);
}

static void centered(uint32_t *pixels, size_t pitch, int w, int h, int cx, int y, int s,
                     const char *latin1, uint32_t color)
{
	int n = (int)strlen(latin1);

	text_at(pixels, pitch, w, h, cx - n * LW_FONT_W * s / 2, y, s, latin1, color);
}

/* The marquee's offset, in 1x pixels, of a name n characters long in room
 * 1x pixels, at t ms after the selection moved: -1 if it fits. */
static int marquee_offset(size_t n, int room, uint32_t t)
{
	int over = (int)n * LW_FONT_W - room;
	uint32_t run, cycle;

	if (over <= 0)
		return -1;
	run = (uint32_t)over * MARQUEE_MS_PER_PX;
	cycle = 2 * MARQUEE_HOLD_MS + run;
	t %= cycle;
	if (t < MARQUEE_HOLD_MS)
		return 0;
	if (t < MARQUEE_HOLD_MS + run)
		return (int)((t - MARQUEE_HOLD_MS) / MARQUEE_MS_PER_PX);
	return over;
}

/* The selected name in room pixels from x0 (centred, or from the left):
 * whole if it fits, else at the marquee's place, cut at room's edges. The
 * offset drawn (-1: it fits). */
static int selected_name(struct lw_game_list *l, uint32_t *pixels, size_t pitch, int w, int h,
                         int s, int x0, int y, int room, bool center, uint32_t color, uint32_t now)
{
	char name[LW_GAME_LIST_NAME_MAX + 4];
	size_t n = shown_name(l->names[l->selected], name, sizeof name);
	int off = marquee_offset(n, room / s, now - l->marquee_t0);

	if (off < 0) {
		if (center)
			centered(pixels, pitch, w, h, x0 + room / 2, y, s, name, color);
		else
			text_at(pixels, pitch, w, h, x0, y, s, name, color);
		return -1;
	}
	if (x0 < 0 || x0 + room > w)
		return off;
	/* Drawn into the room alone: the letters outside it are cut. */
	lw_osd_text_latin1(pixels + x0, pitch, room, h, -off * s, y, s, name, (int)n, color);
	return off;
}

/* ---- the layouts -------------------------------------------------------- */

/* Where a slot's cover goes: its picture's shape in the box, or the box of
 * a game without one (as tall as the box, the shape of a cover). */
static void place(const struct lw_game_list *l, struct lw_list_slot *slot)
{
	const struct lw_list_cover *c = &l->covers[slot->game];

	if (c->state == LW_COVER_SHOWN) {
		lw_cover_place(c->w, c->h, &slot->box, &slot->cover);
	} else {
		int cw = slot->box.h * 7 / 10;

		if (cw > slot->box.w)
			cw = slot->box.w;
		slot->cover.x = slot->box.x + (slot->box.w - cw) / 2;
		slot->cover.y = slot->box.y;
		slot->cover.w = cw;
		slot->cover.h = slot->box.h;
	}
}

static void add_slot(struct lw_game_list *l, struct lw_list_slot *out, size_t *n, size_t max,
                     size_t game, int x, int y, int bw, int bh)
{
	struct lw_list_slot *slot;

	if (*n >= max || game >= l->count)
		return;
	slot = &out[(*n)++];
	slot->game = game;
	slot->box.x = x;
	slot->box.y = y;
	slot->box.w = bw;
	slot->box.h = bh;
	slot->selected = game == l->selected;
	slot->dimmed = !slot->selected && l->look.dim_others;
	place(l, slot);
}

/* The carousel's top: the middle cover and its name centred between the
 * rule and the footer. */
static int carousel_top(int h, int s)
{
	int block = (CAR_H + NAME_H + CAR_NAME_GAP) * s;

	return ((RULE_Y + RULE_H + 2) * s + footer_y(h, s) - 8 * s - block) / 2;
}

/* A grid's cell size and its rows' place. */
struct grid {
	unsigned cols, rows;
	int gap, top, bottom, bw, bh, name_room;
};

static void grid_of(const struct lw_game_list *l, int w, int h, int s, struct grid *g)
{
	bool under = l->look.names_each;
	int avail, by_width;

	g->cols = grid_cols(l->look.layout);
	g->rows = grid_rows(l->look.layout);
	g->gap = GRID_GAP * s;
	g->top = GRID_TOP * s;
	g->name_room = under ? GRID_NAME_ROOM * s : 0;
	/* With names under each cover, they end above the footer; else the
	 * selected game's name has a line of its own under the grid. */
	g->bottom = footer_y(h, s) - (under ? 12 : 44) * s;
	g->bw = (w - 2 * MARGIN_X * s - ((int)g->cols - 1) * g->gap) / (int)g->cols;
	by_width = (g->bw * 143 + 50) / 100; /* a box's shape: 1.43 times as tall as wide */
	avail = (g->bottom - g->top - ((int)g->rows - 1) * g->gap - (int)g->rows * g->name_room) /
	        (int)g->rows;
	g->bh = by_width < avail ? by_width : avail;
}

size_t lw_game_list_slots(struct lw_game_list *l, int w, int h, struct lw_list_slot *out,
                          size_t max)
{
	int s = lw_osd_scale(w, h);
	size_t n = 0;

	l->rows = lw_game_list_rows(w, h);
	if (!l->rows || !l->count)
		return 0;
	if (l->details) {
		add_slot(l, out, &n, max, l->selected, MARGIN_X * s, DET_TOP * s, LW_COVER_W * s,
		         LW_COVER_H * s);
		if (n)
			out[0].selected = out[0].dimmed = false; /* no frame, never dimmed */
		return n;
	}
	switch (l->look.layout) {
	case LW_LAYOUT_CAROUSEL: {
		int top = carousel_top(h, s), cy = top + CAR_H * s / 2, cx = w / 2;
		int near = cx - (CAR_W / 2 + SIDE_GAP + SIDE_W) * s;
		int far = near - (SIDES_GAP + SIDE_W) * s;
		int right = cx + (CAR_W / 2 + SIDE_GAP) * s;
		int xs[4] = { far, near, right, right + (SIDE_W + SIDES_GAP) * s };
		long d[4] = { -2, -1, 1, 2 };
		int i;

		for (i = 0; i < 4; i++) {
			long k = (long)l->selected + d[i];

			if (k >= 0 && k < (long)l->count)
				add_slot(l, out, &n, max, (size_t)k, xs[i], cy - SIDE_H * s / 2, SIDE_W * s,
				         SIDE_H * s);
		}
		add_slot(l, out, &n, max, l->selected, cx - CAR_W * s / 2, top, CAR_W * s, CAR_H * s);
		break;
	}
	case LW_LAYOUT_LIST:
		/* The selection in view, as the list of names scrolls. */
		if (l->selected < l->top)
			l->top = l->selected;
		if (l->selected >= l->top + l->rows)
			l->top = l->selected - l->rows + 1;
		if (l->count >= l->rows && l->top > l->count - l->rows)
			l->top = l->count - l->rows;
		add_slot(l, out, &n, max, l->selected, w - (MARGIN_X + LIST_COVER_W) * s,
		         LIST_COVER_Y * s, LIST_COVER_W * s, LIST_COVER_H * s);
		break;
	default: {
		struct grid g;
		size_t row, r, c;

		grid_of(l, w, h, s, &g);
		row = l->selected / g.cols;
		if (row < l->top)
			l->top = row;
		if (row >= l->top + g.rows)
			l->top = row - g.rows + 1;
		for (r = 0; r < g.rows; r++)
			for (c = 0; c < g.cols; c++)
				add_slot(l, out, &n, max, (l->top + r) * g.cols + c,
				         MARGIN_X * s + (int)c * (g.bw + g.gap),
				         g.top + (int)r * (g.bh + g.gap + g.name_room), g.bw, g.bh);
		break;
	}
	}
	return n;
}

/* ---- drawing -------------------------------------------------------------- */

/* A slot: its cover's hole (the platform draws the cover under it), or
 * the box of a game without one; the selected one's frame. */
static void draw_slot(struct lw_game_list *l, uint32_t *pixels, size_t pitch, int w, int h, int s,
                      const struct lw_list_slot *slot)
{
	const struct lw_cover_rect *r = &slot->cover;

	if (l->covers[slot->game].state == LW_COVER_SHOWN) {
		fill(pixels, pitch, w, h, r->x, r->y, r->x + r->w, r->y + r->h,
		     slot->dimmed ? COLOR_DIMMED : COLOR_HOLE);
	} else {
		fill(pixels, pitch, w, h, r->x, r->y, r->x + r->w, r->y + r->h, COLOR_BOX);
		edge(pixels, pitch, w, h, r, s, COLOR_DIM);
		/* The game's name, or the console's (twice the size where it
		 * fits on one line), in lines broken at spaces. */
		char name[LW_GAME_LIST_NAME_MAX + 4], lines[WRAP_LINES][LW_GAME_LIST_NAME_MAX + 4];
		uint32_t color = LW_OSD_COLOR_TEXT;
		size_t len, max, fit, n, i;
		int k = s;

		if (l->look.no_cover_name) {
			len = shown_name(l->names[slot->game], name, sizeof name);
		} else {
			len = lw_osd_latin1(name, sizeof name, l->console);
			color = COLOR_DIM;
			if (r->w >= (int)len * LW_FONT_W * 2 * s + 8 * s)
				k = 2 * s;
		}
		max = (size_t)((r->w - 8 * s) / (LW_FONT_W * k));
		if (max < 3)
			max = 3;
		n = len ? wrap(name, max, lines) : 0;
		fit = (size_t)((r->h - 8 * s) / ((LW_FONT_H + 2) * k));
		if (n > fit)
			n = fit;
		for (i = 0; i < n; i++)
			centered(pixels, pitch, w, h, r->x + r->w / 2,
			         r->y + r->h / 2 - (int)n * (LW_FONT_H + 2) * k / 2 +
			                 (int)i * (LW_FONT_H + 2) * k,
			         k, lines[i], color);
		if (slot->dimmed)
			dim(pixels, pitch, w, h, r);
	}
	if (slot->selected) {
		struct lw_cover_rect f = { r->x - FRAME_GAP * s, r->y - FRAME_GAP * s,
			                       r->w + 2 * FRAME_GAP * s, r->h + 2 * FRAME_GAP * s };

		edge(pixels, pitch, w, h, &f, FRAME * s, LW_OSD_COLOR_GOLD);
	}
}

/* Up to keep lines of max characters of a text (keep < WRAP_LINES); a
 * longer one ends in "..." (the carousel's side covers, the details). */
static size_t some_lines(const char *text, size_t max, size_t keep,
                         char (*out)[LW_GAME_LIST_NAME_MAX + 4])
{
	char lines[WRAP_LINES][LW_GAME_LIST_NAME_MAX + 4], rest[2 * LW_GAME_LIST_NAME_MAX + 8];
	size_t n = wrap(text, max, lines), i;

	if (n <= keep) {
		for (i = 0; i < n; i++)
			memcpy(out[i], lines[i], strlen(lines[i]) + 1);
		return n;
	}
	for (i = 0; i + 1 < keep; i++)
		memcpy(out[i], lines[i], strlen(lines[i]) + 1);
	snprintf(rest, sizeof rest, "%s %s", lines[keep - 1], lines[keep]);
	cut(rest, max + 1, max, out[keep - 1]); /* always cut: more follows */
	return keep;
}

static size_t two_lines(const char *name, size_t max, char out[2][LW_GAME_LIST_NAME_MAX + 4])
{
	return some_lines(name, max, 2, out);
}

/* How wide the selected name's room is in this layout (pixels), where it
 * starts, whether it is centred: the marquee's measure. */
static int name_room(const struct lw_game_list *l, int w, int h, int s, const struct lw_list_slot *sel,
                     int *x0, int *y, bool *center, uint32_t *color)
{
	int room;

	*center = true;
	*color = LW_OSD_COLOR_GOLD;
	switch (l->look.layout) {
	case LW_LAYOUT_CAROUSEL:
		*x0 = MARGIN_X * s;
		*y = carousel_top(h, s) + (CAR_H + CAR_NAME_GAP) * s;
		return w - 2 * MARGIN_X * s;
	case LW_LAYOUT_LIST:
		*x0 = (MARGIN_X + ROW_PAD_X) * s;
		*y = (ROWS_Y + (int)(l->selected - l->top) * ROW_H + ROW_TEXT_Y) * s;
		*center = false;
		*color = LW_OSD_COLOR_PANEL;
		return (LIST_W - 2 * ROW_PAD_X) / LW_FONT_W * LW_FONT_W * s;
	default: {
		struct grid g;

		grid_of(l, w, h, s, &g);
		if (!l->look.names_each) {
			*x0 = MARGIN_X * s;
			*y = footer_y(h, s) - 34 * s;
			*color = LW_OSD_COLOR_TEXT;
			return w - 2 * MARGIN_X * s;
		}
		room = (g.bw + g.gap - 4 * s) / (LW_FONT_W * s) * LW_FONT_W * s;
		*x0 = sel ? sel->box.x + g.bw / 2 - room / 2 : 0;
		*y = sel ? sel->box.y + g.bh + 4 * s : 0;
		return room;
	}
	}
}

static void draw_names(struct lw_game_list *l, uint32_t *pixels, size_t pitch, int w, int h, int s,
                       const struct lw_list_slot *slots, size_t n)
{
	char name[LW_GAME_LIST_NAME_MAX + 4], shown[LW_GAME_LIST_NAME_MAX + 4];
	uint32_t other = l->look.dim_others ? COLOR_DIM : LW_OSD_COLOR_TEXT;
	size_t i;

	switch (l->look.layout) {
	case LW_LAYOUT_CAROUSEL:
		if (!l->look.names_each)
			return;
		for (i = 0; i < n; i++) {
			char lines[2][LW_GAME_LIST_NAME_MAX + 4];
			size_t k, m;

			if (slots[i].selected)
				continue;
			shown_name(l->names[slots[i].game], name, sizeof name);
			m = two_lines(name, (SIDE_W + 8) / LW_FONT_W, lines);
			for (k = 0; k < m; k++)
				centered(pixels, pitch, w, h, slots[i].box.x + slots[i].box.w / 2,
				         slots[i].box.y + slots[i].box.h + 8 * s + (int)k * NAME_H * s, s,
				         lines[k], other);
		}
		return;
	case LW_LAYOUT_LIST: {
		size_t k, max = (size_t)((LIST_W - 2 * ROW_PAD_X) / LW_FONT_W);

		for (k = l->top; k < l->count && k < l->top + l->rows; k++) {
			int y = (ROWS_Y + (int)(k - l->top) * ROW_H) * s;

			if (k == l->selected) {
				fill(pixels, pitch, w, h, MARGIN_X * s, y, (MARGIN_X + LIST_W) * s, y + ROW_H * s,
				     LW_OSD_COLOR_GOLD);
				continue; /* its name: selected_name */
			}
			cut(name, shown_name(l->names[k], name, sizeof name), max, shown);
			text_at(pixels, pitch, w, h, (MARGIN_X + ROW_PAD_X) * s, y + ROW_TEXT_Y * s, s, shown,
			        LW_OSD_COLOR_TEXT);
		}
		return;
	}
	default: {
		struct grid g;

		if (!l->look.names_each)
			return;
		grid_of(l, w, h, s, &g);
		for (i = 0; i < n; i++) {
			size_t max = (size_t)((g.bw + g.gap - 4 * s) / (LW_FONT_W * s));

			if (slots[i].selected)
				continue;
			cut(name, shown_name(l->names[slots[i].game], name, sizeof name), max, shown);
			centered(pixels, pitch, w, h, slots[i].box.x + g.bw / 2,
			         slots[i].box.y + g.bh + 4 * s, s, shown, other);
		}
		return;
	}
	}
}

/* "none", "slot 3", "slots 1, 2, 5", "all 10 slots". */
static void states_words(unsigned states, char *out, size_t size)
{
	unsigned k, n = 0;
	size_t len;
	bool first = true;

	for (k = 0; k < LW_GAME_LIST_STATE_SLOTS; k++)
		n += states >> k & 1;
	if (!n) {
		snprintf(out, size, "none");
		return;
	}
	if (n == LW_GAME_LIST_STATE_SLOTS) {
		snprintf(out, size, "all %u slots", n);
		return;
	}
	len = (size_t)snprintf(out, size, "%s", n == 1 ? "slot" : "slots");
	for (k = 0; k < LW_GAME_LIST_STATE_SLOTS && len < size; k++)
		if (states >> k & 1) {
			len += (size_t)snprintf(out + len, size - len, "%s%u", first ? " " : ", ", k + 1);
			first = false;
		}
}

/* A row of the details: its label, then its value (Latin-1) in up to two
 * lines. Where the next row starts. */
static int detail_row(uint32_t *pixels, size_t pitch, int w, int h, int s, int x, int y,
                      int room, const char *label, const char *value)
{
	char lines[WRAP_LINES][LW_GAME_LIST_NAME_MAX + 4];
	size_t n = some_lines(value, (size_t)((room - DET_LABEL_W * s) / (LW_FONT_W * s)), 2, lines), i;

	text_at(pixels, pitch, w, h, x, y, s, label, COLOR_DIM);
	for (i = 0; i < n; i++)
		text_at(pixels, pitch, w, h, x + DET_LABEL_W * s, y + (int)i * DET_ROW_H * s, s, lines[i],
		        LW_OSD_COLOR_TEXT);
	return y + (int)(n ? n : 1) * DET_ROW_H * s + DET_ROW_GAP * s;
}

/* The selected game's details: its cover (or box) left, its name and
 * rows right, the buttons under them, what the selected one does. */
static void draw_details(struct lw_game_list *l, uint32_t *pixels, size_t pitch, int w, int h,
                         int s, const struct lw_list_slot *slots, size_t n)
{
	char name[LW_GAME_LIST_NAME_MAX + 4], value[LW_GAME_LIST_NAME_MAX + 4];
	char lines[WRAP_LINES][LW_GAME_LIST_NAME_MAX + 4], hint[96], shown[96];
	int x = DET_INFO_X * s, room = w - MARGIN_X * s - x, y = DET_TOP * s, k = 2 * s;
	int max_chars = (w - 2 * MARGIN_X * s) / (LW_FONT_W * s);
	size_t m, i;
	unsigned b;

	if (n)
		draw_slot(l, pixels, pitch, w, h, s, &slots[0]);
	/* The name, twice the size. */
	shown_name(l->names[l->selected], name, sizeof name);
	m = some_lines(name, (size_t)(room / (LW_FONT_W * k)), DET_NAME_LINES, lines);
	for (i = 0; i < m; i++)
		text_at(pixels, pitch, w, h, x, y + (int)i * (LW_FONT_H + 2) * k, k, lines[i],
		        LW_OSD_COLOR_GOLD);
	y += (int)m * (LW_FONT_H + 2) * k + DET_NAME_GAP * s;
	lw_osd_latin1(value, sizeof value, l->console);
	y = detail_row(pixels, pitch, w, h, s, x, y, room, "Console", value);
	lw_osd_latin1(value, sizeof value, l->names[l->selected]);
	y = detail_row(pixels, pitch, w, h, s, x, y, room, "File", value);
	y = detail_row(pixels, pitch, w, h, s, x, y, room, "Save", l->saves.battery ? "yes" : "none");
	states_words(l->saves.states, value, sizeof value);
	detail_row(pixels, pitch, w, h, s, x, y, room, "States", value);

	for (b = 0; b < LW_DETAILS_BUTTONS; b++) {
		struct lw_cover_rect r = { (MARGIN_X + (int)b * (DET_BUTTON_W + DET_BUTTON_GAP)) * s,
			                       DET_BUTTONS_Y * s, DET_BUTTON_W * s, DET_BUTTON_H * s };
		bool on = b != LW_DETAILS_CONTINUE || l->saves.states, sel = b == l->button;
		uint32_t color;

		if (sel) {
			fill(pixels, pitch, w, h, r.x - DET_BUTTON_RING * s, r.y - DET_BUTTON_RING * s,
			     r.x + r.w + DET_BUTTON_RING * s, r.y + r.h + DET_BUTTON_RING * s,
			     LW_OSD_COLOR_GOLD);
			fill(pixels, pitch, w, h, r.x, r.y, r.x + r.w, r.y + r.h,
			     on ? LW_OSD_COLOR_GOLD : COLOR_OFF);
			color = on ? LW_OSD_COLOR_PANEL : COLOR_OFF_TEXT;
		} else {
			fill(pixels, pitch, w, h, r.x, r.y, r.x + r.w, r.y + r.h, COLOR_BOX);
			edge(pixels, pitch, w, h, &r, s, COLOR_DIM);
			color = on ? LW_OSD_COLOR_TEXT : COLOR_DIM;
		}
		centered(pixels, pitch, w, h, r.x + r.w / 2, r.y + DET_BUTTON_TEXT_Y * s, s,
		         button_words[b], color);
	}
	switch (l->button) {
	case LW_DETAILS_PLAY:
		snprintf(hint, sizeof hint, "%s",
		         l->saves.battery ? "Starts the game from its battery save." : "Starts the game.");
		break;
	case LW_DETAILS_CONTINUE:
		if (l->saves.states && lw_game_list_save_newer(l))
			snprintf(hint, sizeof hint,
			         "Slot %u. Your in-game save is newer: it would be replaced.",
			         l->saves.newest + 1);
		else if (l->saves.states)
			snprintf(hint, sizeof hint, "Starts the game from its newest save state (slot %u).",
			         l->saves.newest + 1);
		else
			snprintf(hint, sizeof hint, "No save state yet: save one from the HOME menu.");
		break;
	default:
		snprintf(hint, sizeof hint, "Back to the games.");
		break;
	}
	cut(hint, strlen(hint), (size_t)max_chars < sizeof shown - 1 ? (size_t)max_chars : sizeof shown - 1,
	    shown);
	text_at(pixels, pitch, w, h, MARGIN_X * s, DET_HINT_Y * s, s, shown, COLOR_DIM);
}

/* "10 Dec 2026, 21:40" (the HOME menu's slots' order): a file's time as the console's clock wrote it (a Wii
 * has no time zone: its local time is kept as if it were UTC). */
static void when_words(long long t, char *out, size_t size)
{
	static const char months[12][4] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
		                                "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	time_t tt = (time_t)t;
	struct tm tm;

	if (t <= 0 || !gmtime_r(&tt, &tm) || tm.tm_mon < 0 || tm.tm_mon > 11) {
		snprintf(out, size, "unknown");
		return;
	}
	snprintf(out, size, "%d %s %d, %02d:%02d", tm.tm_mday, months[tm.tm_mon], tm.tm_year + 1900,
	         tm.tm_hour, tm.tm_min);
}

/* Last state's question over the details, dimmed as the HOME menu dims the
 * game (the cover too: its see-through pixels become the dimmed ones). */
static void draw_question(struct lw_game_list *l, uint32_t *pixels, size_t pitch, int w, int h,
                          int s)
{
	const uint32_t a = LW_GAME_LIST_DIM_ALPHA, p = LW_OSD_COLOR_PANEL;
	struct lw_cover_rect box = { w / 2 - ASK_W * s / 2, ASK_Y * s, ASK_W * s, ASK_H * s };
	char label[32], when[32];
	int x, y, ty;
	unsigned b;
	size_t i;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++) {
			uint32_t *px = &pixels[(size_t)y * pitch + (size_t)x], c = *px, out = 0xFF000000u;
			int k;

			if (c >> 24 != 0xFF) {
				*px = COLOR_DIMMED;
				continue;
			}
			for (k = 0; k < 24; k += 8)
				out |= ((c >> k & 0xFF) * (255 - a) + (p >> k & 0xFF) * a + 127) / 255 << k;
			*px = out;
		}
	fill(pixels, pitch, w, h, box.x, box.y, box.x + box.w, box.y + box.h, LW_OSD_COLOR_PANEL);
	edge(pixels, pitch, w, h, &box, RULE_H * s, LW_OSD_COLOR_GOLD);
	centered(pixels, pitch, w, h, w / 2, box.y + 16 * s, s, ask_title, LW_OSD_COLOR_GOLD);
	ty = box.y + ASK_TEXT_Y * s;
	for (i = 0; i < sizeof ask_lines / sizeof ask_lines[0]; i++, ty += DET_ROW_H * s)
		text_at(pixels, pitch, w, h, box.x + ASK_PAD * s, ty, s, ask_lines[i], LW_OSD_COLOR_TEXT);
	ty += 10 * s;
	when_words(l->saves.battery_time, when, sizeof when);
	text_at(pixels, pitch, w, h, box.x + ASK_PAD * s, ty, s, "In-game save", COLOR_DIM);
	text_at(pixels, pitch, w, h, box.x + ASK_DATE_X * s, ty, s, when, LW_OSD_COLOR_TEXT);
	ty += DET_ROW_H * s;
	snprintf(label, sizeof label, "Save state, slot %u", l->saves.newest + 1);
	when_words(l->saves.state_time, when, sizeof when);
	text_at(pixels, pitch, w, h, box.x + ASK_PAD * s, ty, s, label, COLOR_DIM);
	text_at(pixels, pitch, w, h, box.x + ASK_DATE_X * s, ty, s, when, LW_OSD_COLOR_TEXT);
	for (b = 0; b < 2; b++) {
		struct lw_cover_rect r = { w / 2 + (b ? ASK_BUTTON_GAP / 2 : -ASK_BUTTON_GAP / 2 - ASK_BUTTON_W) * s,
			                       box.y + box.h - 64 * s, ASK_BUTTON_W * s, DET_BUTTON_H * s };
		bool sel = b == l->ask_button;

		if (sel) {
			fill(pixels, pitch, w, h, r.x - DET_BUTTON_RING * s, r.y - DET_BUTTON_RING * s,
			     r.x + r.w + DET_BUTTON_RING * s, r.y + r.h + DET_BUTTON_RING * s,
			     LW_OSD_COLOR_GOLD);
			fill(pixels, pitch, w, h, r.x, r.y, r.x + r.w, r.y + r.h, LW_OSD_COLOR_GOLD);
		} else {
			fill(pixels, pitch, w, h, r.x, r.y, r.x + r.w, r.y + r.h, COLOR_BOX);
			edge(pixels, pitch, w, h, &r, s, COLOR_DIM);
		}
		centered(pixels, pitch, w, h, r.x + r.w / 2, r.y + DET_BUTTON_TEXT_Y * s, s, ask_words[b],
		         sel ? LW_OSD_COLOR_PANEL : LW_OSD_COLOR_TEXT);
	}
}

void lw_game_list_draw(struct lw_game_list *l, uint32_t *pixels, size_t pitch, int w, int h,
                       uint32_t now_ms)
{
	int s = lw_osd_scale(w, h), cw = LW_FONT_W * s, max_chars = (w - 2 * MARGIN_X * s) / cw;
	struct lw_list_slot slots[LW_GAME_LIST_SLOTS];
	const struct lw_list_slot *sel = NULL;
	char count[32];
	size_t i, n;
	int x0, y, room;
	bool center;
	uint32_t color;

	fill(pixels, pitch, w, h, 0, 0, w, h, LW_OSD_COLOR_PANEL);
	l->marquee_drawn = -1;
	if (!l->marquee_started) {
		l->marquee_t0 = now_ms;
		l->marquee_started = true;
	}
	n = lw_game_list_slots(l, w, h, slots, LW_GAME_LIST_SLOTS);
	if (!l->rows)
		return;

	if (l->details && l->console[0]) {
		/* The details: the console's name alone. */
		char upper[LW_GAME_LIST_CONSOLE_MAX + 1], *p;

		snprintf(upper, sizeof upper, "%s", l->console);
		for (p = upper; *p; p++)
			*p = (char)toupper((unsigned char)*p);
		lw_osd_text(pixels, pitch, w, h, MARGIN_X * s, TITLE_Y * s, s, upper, max_chars,
		            LW_OSD_COLOR_GOLD);
	} else {
		lw_osd_text(pixels, pitch, w, h, MARGIN_X * s, TITLE_Y * s, s,
		            l->title[0] ? l->title : title, max_chars, LW_OSD_COLOR_GOLD);
	}
	if (l->count) {
		int len = snprintf(count, sizeof count, "%lu / %lu", (unsigned long)(l->selected + 1),
		                   (unsigned long)l->count);

		lw_osd_text(pixels, pitch, w, h, w - MARGIN_X * s - len * cw, TITLE_Y * s, s, count, len,
		            LW_OSD_COLOR_GOLD);
	}
	fill(pixels, pitch, w, h, MARGIN_X * s, RULE_Y * s, w - MARGIN_X * s, (RULE_Y + RULE_H) * s,
	     LW_OSD_COLOR_GOLD);

	if (!l->count) {
		lw_osd_text(pixels, pitch, w, h, (MARGIN_X + ROW_PAD_X) * s, (ROWS_Y + ROW_TEXT_Y) * s,
		            s, "No games", max_chars, LW_OSD_COLOR_TEXT);
	} else if (l->details) {
		draw_details(l, pixels, pitch, w, h, s, slots, n);
		lw_osd_text(pixels, pitch, w, h, MARGIN_X * s, footer_y(h, s), s, footer_details,
		            max_chars, LW_OSD_COLOR_GOLD);
		if (l->asking)
			draw_question(l, pixels, pitch, w, h, s);
		return;
	} else {
		draw_names(l, pixels, pitch, w, h, s, slots, n);
		for (i = 0; i < n; i++) {
			draw_slot(l, pixels, pitch, w, h, s, &slots[i]);
			if (slots[i].selected)
				sel = &slots[i];
		}
		room = name_room(l, w, h, s, sel, &x0, &y, &center, &color);
		l->marquee_drawn = selected_name(l, pixels, pitch, w, h, s, x0, y, room, center, color,
		                                 now_ms);
	}
	lw_osd_text(pixels, pitch, w, h, MARGIN_X * s, footer_y(h, s), s,
	            l->title[0] ? footer_consoles : footer, max_chars, LW_OSD_COLOR_GOLD);
}

bool lw_game_list_marquee_due(struct lw_game_list *l, int w, int h, uint32_t now_ms)
{
	struct lw_list_slot slots[LW_GAME_LIST_SLOTS];
	const struct lw_list_slot *sel = NULL;
	char name[LW_GAME_LIST_NAME_MAX + 4];
	int s = lw_osd_scale(w, h), x0, y, room;
	size_t i, n;
	bool center;
	uint32_t color;

	if (!l->count || l->details || !l->marquee_started || !lw_game_list_rows(w, h))
		return false;
	n = lw_game_list_slots(l, w, h, slots, LW_GAME_LIST_SLOTS);
	for (i = 0; i < n; i++)
		if (slots[i].selected)
			sel = &slots[i];
	room = name_room(l, w, h, s, sel, &x0, &y, &center, &color);
	return marquee_offset(shown_name(l->names[l->selected], name, sizeof name), room / s,
	                      now_ms - l->marquee_t0) != l->marquee_drawn;
}
