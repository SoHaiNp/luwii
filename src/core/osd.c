/* On-screen notes: see osd.h. */
#include "core/osd.h"

#include <stdio.h>
#include <string.h>

#include "core/cheevos.h"
#include "core/font_8x16.h"

/* The prototype's measures, on a 640x480 screen. */
#define BASE_W 640
#define BASE_H 480
#define BOX_W 300
#define BOX_H 66
#define MARGIN_X 40
#define MARGIN_Y 32
#define BORDER 3
#define RADIUS 10
#define PAD_X 12
#define HEADING_Y 10
#define TEXT_Y 36
#define MIN_BOX_W 120
#define LINE_MAX_BYTES 320 /* bytes of one line of lw_osd_text (a 2560 px screen) */
#define COMPACT_H 30

/* The Castlevania palette of the prototype (NES colours). */
#define COLOR_PANEL LW_OSD_COLOR_PANEL
#define COLOR_GOLD LW_OSD_COLOR_GOLD
#define COLOR_RED LW_OSD_COLOR_RED
#define COLOR_TEXT LW_OSD_COLOR_TEXT

struct note {
	enum lw_osd_kind kind;
	bool has_heading;
	/* Latin-1 bytes, NUL-terminated. */
	char heading[LW_OSD_TEXT_MAX + 1];
	char text[LW_OSD_TEXT_MAX + 1];
	char tail[24];
};

static struct {
	/* Waiting notes, in the order they will show: unlocks first, then the
	 * rest, each in arrival order. */
	struct note queue[LW_OSD_QUEUE];
	size_t count;
	unsigned more;        /* notes dropped while the queue was full */
	struct note current;
	bool showing;
	uint32_t shown_at;
} osd;

/* The next code point of UTF-8 text; malformed bytes are taken one by one
 * as Latin-1 (so Latin-1 text works too). */
static unsigned long next_code_point(const unsigned char **s)
{
	const unsigned char *p = *s;
	unsigned long cp;
	int extra, i;

	if (p[0] < 0x80) {
		*s = p + 1;
		return p[0];
	}
	if ((p[0] & 0xE0) == 0xC0) {
		cp = p[0] & 0x1F;
		extra = 1;
	} else if ((p[0] & 0xF0) == 0xE0) {
		cp = p[0] & 0x0F;
		extra = 2;
	} else if ((p[0] & 0xF8) == 0xF0) {
		cp = p[0] & 0x07;
		extra = 3;
	} else {
		*s = p + 1;
		return p[0];
	}
	for (i = 1; i <= extra; i++) {
		if ((p[i] & 0xC0) != 0x80) {
			*s = p + 1;
			return p[0];
		}
		cp = (cp << 6) | (p[i] & 0x3F);
	}
	*s = p + 1 + extra;
	return cp;
}

/* Copies UTF-8 text as Latin-1 (what the font has), at most cap-1 bytes. */
static void to_latin1(char *out, size_t cap, const char *in, bool upper)
{
	const unsigned char *s = (const unsigned char *)(in ? in : "");
	size_t n = 0;

	while (*s && n + 1 < cap) {
		unsigned long cp = next_code_point(&s);
		const char *sub = NULL;
		char one[2] = { 0, 0 };

		switch (cp) {
		case 0x2018: case 0x2019: case 0x2032: sub = "'"; break;
		case 0x201C: case 0x201D: case 0x2033: sub = "\""; break;
		case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015: sub = "-"; break;
		case 0x2022: case 0x2027: case 0x30FB: sub = "\xB7"; break; /* bullets: middle dot */
		case 0x2026: sub = "..."; break;
		default:
			if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0) || cp > 0xFF)
				cp = '?';
			if (upper && cp >= 'a' && cp <= 'z')
				cp -= 'a' - 'A';
			if (upper && ((cp >= 0xE0 && cp <= 0xFE && cp != 0xF7)))
				cp -= 0x20;
			one[0] = (char)cp;
			sub = one;
		}
		while (*sub && n + 1 < cap)
			out[n++] = *sub++;
	}
	out[n] = '\0';
}

void lw_osd_reset(void)
{
	memset(&osd, 0, sizeof osd);
}

void lw_osd_push(enum lw_osd_kind kind, const char *heading, const char *text, const char *tail)
{
	struct note *n;
	size_t at, i;

	if (osd.count == LW_OSD_QUEUE) {
		/* Full: an unlock takes the place of the newest other note (in the
		 * log anyway); otherwise the new note is dropped. Both counted. */
		osd.more++;
		if (kind != LW_OSD_UNLOCK || osd.queue[osd.count - 1].kind == LW_OSD_UNLOCK)
			return;
		osd.count--;
	}
	/* Unlocks go after the waiting unlocks, before every other note. */
	at = osd.count;
	if (kind == LW_OSD_UNLOCK)
		for (at = 0; at < osd.count && osd.queue[at].kind == LW_OSD_UNLOCK; at++)
			;
	for (i = osd.count; i > at; i--)
		osd.queue[i] = osd.queue[i - 1];
	osd.count++;
	n = &osd.queue[at];
	memset(n, 0, sizeof *n);
	n->kind = kind;
	n->has_heading = heading != NULL;
	to_latin1(n->heading, sizeof n->heading, heading, true);
	to_latin1(n->text, sizeof n->text, text, false);
	to_latin1(n->tail, sizeof n->tail, tail, false);
}

void lw_osd_push_cheevos(const struct lw_cheevos_message *msg)
{
	char tail[24];

	switch (msg->kind) {
	case LW_CHEEVOS_NOTE_UNLOCK:
		snprintf(tail, sizeof tail, msg->points == 1 ? "(%u pt)" : "(%u pts)", msg->points);
		lw_osd_push(LW_OSD_UNLOCK, "Achievement unlocked", msg->title ? msg->title : msg->text,
		            tail);
		break;
	case LW_CHEEVOS_NOTE_PROBLEM:
		lw_osd_push(LW_OSD_PROBLEM, "RetroAchievements", msg->screen ? msg->screen : msg->text,
		            NULL);
		break;
	default:
		lw_osd_push(LW_OSD_INFO, "RetroAchievements", msg->screen ? msg->screen : msg->text, NULL);
	}
}

/* Takes the next note, if any; true if one is now showing. */
static bool next_note(void)
{
	size_t i;

	if (osd.count) {
		osd.current = osd.queue[0];
		osd.count--;
		for (i = 0; i < osd.count; i++)
			osd.queue[i] = osd.queue[i + 1];
	} else if (osd.more) {
		memset(&osd.current, 0, sizeof osd.current);
		osd.current.kind = LW_OSD_INFO;
		snprintf(osd.current.text, sizeof osd.current.text, "... and %u more", osd.more);
		osd.more = 0;
	} else {
		osd.showing = false;
		return false;
	}
	osd.showing = true;
	return true;
}

bool lw_osd_update(uint32_t now_ms)
{
	bool was_showing = osd.showing;
	uint32_t shown = now_ms - osd.shown_at;

	/* An unlock waiting cuts an information note short (after a moment,
	 * so it can be seen): the unlock is what the player plays for. */
	bool cut = osd.showing && osd.current.kind == LW_OSD_INFO && osd.count &&
	           osd.queue[0].kind == LW_OSD_UNLOCK && shown >= LW_OSD_MIN_MS;

	if (osd.showing && shown < LW_OSD_SHOW_MS && !cut)
		return false;
	if (next_note()) {
		osd.shown_at = now_ms;
		return true;
	}
	return was_showing; /* the last one went away */
}

bool lw_osd_showing(void)
{
	return osd.showing;
}

static uint32_t paused_at;

void lw_osd_pause(uint32_t now_ms)
{
	paused_at = now_ms;
}

void lw_osd_resume(uint32_t now_ms)
{
	osd.shown_at += now_ms - paused_at; /* the time paused does not count */
}

/* The scale for a screen: whole steps of 640x480, at least 1. */
static int scale_for(int screen_w, int screen_h)
{
	int s = screen_w / BASE_W < screen_h / BASE_H ? screen_w / BASE_W : screen_h / BASE_H;

	return s < 1 ? 1 : s;
}

void lw_osd_max_box(int screen_w, int screen_h, int *w, int *h)
{
	int s = scale_for(screen_w, screen_h);

	*w = BOX_W * s;
	*h = BOX_H * s;
}

bool lw_osd_layout(int screen_w, int screen_h, struct lw_osd_box *box)
{
	int s, mx, my;

	if (!osd.showing || screen_w <= 0 || screen_h <= 0)
		return false;
	s = scale_for(screen_w, screen_h);
	mx = MARGIN_X * s;
	my = MARGIN_Y * s;
	/* Small screens (a small window): margins shrink with the screen. */
	if (screen_w < BASE_W)
		mx = screen_w * MARGIN_X / BASE_W;
	if (screen_h < BASE_H)
		my = screen_h * MARGIN_Y / BASE_H;
	box->scale = s;
	box->compact = false;
	box->w = BOX_W * s;
	box->h = BOX_H * s;
	if (box->w > screen_w - 2 * mx) {
		/* Narrower than the prototype's box: one line only (the heading
		 * goes), so it covers less of the game. */
		box->w = screen_w - 2 * mx;
		box->h = COMPACT_H * s;
		box->compact = true;
	}
	if (box->w < MIN_BOX_W * s || box->h > screen_h - 2 * my)
		return false;
	box->x = mx;
	box->y = screen_h - my - box->h;
	return true;
}

static const unsigned char *glyph(unsigned char c)
{
	if (c >= 0x20 && c < 0x7F)
		return lw_font_ascii[c - 0x20];
	if (c >= 0xA0)
		return lw_font_latin1[c - 0xA0];
	return lw_font_ascii['?' - 0x20];
}

static void draw_char(uint32_t *pixels, size_t pitch, const struct lw_osd_box *box, int x0, int y0,
                      unsigned char c, uint32_t color)
{
	const unsigned char *rows = glyph(c);
	int s = box->scale, r, b, i, j;

	for (r = 0; r < LW_FONT_H; r++)
		for (b = 0; b < LW_FONT_W; b++) {
			if (!(rows[r] & (0x80 >> b)))
				continue;
			for (j = 0; j < s; j++)
				for (i = 0; i < s; i++) {
					int x = x0 + b * s + i, y = y0 + r * s + j;

					if (x >= 0 && x < box->w && y >= 0 && y < box->h)
						pixels[(size_t)y * pitch + (size_t)x] = color;
				}
		}
}

/* Draws n characters of s from column *col on, and moves *col past them. */
static void put(uint32_t *pixels, size_t pitch, const struct lw_osd_box *box, int x, int y,
                int *col, const char *s, int n, uint32_t color)
{
	int i;

	for (i = 0; i < n && s[i]; i++, (*col)++)
		draw_char(pixels, pitch, box, x + *col * LW_FONT_W * box->scale, y, (unsigned char)s[i],
		          color);
}

/* Draws text at (x, y), at most max_chars characters; tail is kept whole
 * after it, and text cut with "..." to make room. */
static void draw_line(uint32_t *pixels, size_t pitch, const struct lw_osd_box *box, int x, int y,
                      const char *text, const char *tail, int max_chars, uint32_t color)
{
	int len = (int)strlen(text), tail_len = tail[0] ? (int)strlen(tail) + 1 : 0;
	int room = max_chars - tail_len, col = 0;

	if (room < 4) {
		/* Not even "x..." fits beside the tail: the tail goes. */
		tail_len = 0;
		room = max_chars;
	}
	if (room <= 0)
		return;
	if (len > room) {
		put(pixels, pitch, box, x, y, &col, text, room > 3 ? room - 3 : 0, color);
		put(pixels, pitch, box, x, y, &col, "...", room < 3 ? room : 3, color);
	} else {
		put(pixels, pitch, box, x, y, &col, text, len, color);
	}
	if (tail_len) {
		put(pixels, pitch, box, x, y, &col, " ", 1, color);
		put(pixels, pitch, box, x, y, &col, tail, tail_len - 1, color);
	}
}

size_t lw_osd_latin1(char *out, size_t cap, const char *text)
{
	if (!cap)
		return 0;
	to_latin1(out, cap, text, false);
	return strlen(out);
}

void lw_osd_text_latin1(uint32_t *pixels, size_t pitch, int w, int h, int x, int y, int scale,
                        const char *latin1, int n, uint32_t color)
{
	struct lw_osd_box screen;
	int col = 0;

	screen.x = screen.y = 0;
	screen.w = w;
	screen.h = h;
	screen.scale = scale;
	screen.compact = false;
	put(pixels, pitch, &screen, x, y, &col, latin1, n, color);
}

int lw_osd_scale(int w, int h)
{
	return scale_for(w, h);
}

void lw_osd_text(uint32_t *pixels, size_t pitch, int w, int h, int x, int y, int scale,
                 const char *text, int max_chars, uint32_t color)
{
	char latin1[LINE_MAX_BYTES + 1];
	struct lw_osd_box screen;

	screen.x = screen.y = 0;
	screen.w = w;
	screen.h = h;
	screen.scale = scale;
	screen.compact = false;
	to_latin1(latin1, sizeof latin1, text, false);
	draw_line(pixels, pitch, &screen, x, y, latin1, "", max_chars, color);
}

/* Inside the box with rounded corners of radius r (in pixels)? */
static bool inside_rounded(int x, int y, int w, int h, int r)
{
	int cx, cy, dx, dy;

	if (r <= 0)
		return true;
	cx = x < r ? r : (x >= w - r ? w - r - 1 : x);
	cy = y < r ? r : (y >= h - r ? h - r - 1 : y);
	dx = x - cx;
	dy = y - cy;
	return dx * dx + dy * dy <= r * r;
}

void lw_osd_draw(uint32_t *pixels, size_t pitch, const struct lw_osd_box *box)
{
	const struct note *n = &osd.current;
	int s = box->scale, x, y;
	int bw = BORDER * s, r = RADIUS * s;
	uint32_t edge = n->kind == LW_OSD_PROBLEM ? COLOR_RED : COLOR_GOLD;
	int max_chars = (box->w - 2 * PAD_X * s) / (LW_FONT_W * s);

	for (y = 0; y < box->h; y++)
		for (x = 0; x < box->w; x++) {
			uint32_t c = 0;

			if (inside_rounded(x, y, box->w, box->h, r))
				c = inside_rounded(x - bw, y - bw, box->w - 2 * bw, box->h - 2 * bw, r - bw) &&
				            x >= bw && y >= bw && x < box->w - bw && y < box->h - bw
				        ? COLOR_PANEL
				        : edge;
			pixels[(size_t)y * pitch + (size_t)x] = c;
		}
	if (!osd.showing)
		return;
	if (n->has_heading && !box->compact) {
		draw_line(pixels, pitch, box, PAD_X * s, HEADING_Y * s, n->heading, "", max_chars,
		          COLOR_GOLD);
		draw_line(pixels, pitch, box, PAD_X * s, TEXT_Y * s, n->text, n->tail, max_chars,
		          COLOR_TEXT);
	} else {
		draw_line(pixels, pitch, box, PAD_X * s, (box->h - LW_FONT_H * s) / 2, n->text, n->tail,
		          max_chars, COLOR_TEXT);
	}
}

/* The panel (see osd.h): the notes' padding, the border in gold. */
#define PANEL_PAD_Y 8

bool lw_osd_panel_layout(int screen_w, int screen_h, unsigned cols, unsigned n,
                         struct lw_osd_box *box)
{
	int s, mx, my;

	if (screen_w <= 0 || screen_h <= 0 || !cols || !n)
		return false;
	s = scale_for(screen_w, screen_h);
	mx = screen_w < BASE_W ? screen_w * MARGIN_X / BASE_W : MARGIN_X * s;
	my = screen_h < BASE_H ? screen_h * MARGIN_Y / BASE_H : MARGIN_Y * s;
	box->scale = s;
	box->compact = false;
	box->w = ((int)cols * LW_FONT_W + 2 * PAD_X) * s;
	box->h = ((int)n * LW_FONT_H + 2 * PANEL_PAD_Y) * s;
	if (box->w > screen_w - 2 * mx || box->h > screen_h - 2 * my)
		return false;
	box->x = mx;
	box->y = my;
	return true;
}

void lw_osd_draw_panel(uint32_t *pixels, size_t pitch, const struct lw_osd_box *box,
                       const char *const *lines, unsigned n)
{
	int s = box->scale, x, y, bw = BORDER * s, r = RADIUS * s;
	int max_chars = (box->w - 2 * PAD_X * s) / (LW_FONT_W * s);
	unsigned i;

	/* As lw_osd_draw's box, but the rounding is worked out only in the
	 * corners (on the Wii this panel is drawn every second). */
	for (y = 0; y < box->h; y++) {
		uint32_t *row = pixels + (size_t)y * pitch;
		bool edge_row = y < r || y >= box->h - r;

		for (x = 0; x < box->w; x++) {
			uint32_t c;

			if (edge_row && (x < r || x >= box->w - r)) {
				c = 0;
				if (inside_rounded(x, y, box->w, box->h, r))
					c = inside_rounded(x - bw, y - bw, box->w - 2 * bw, box->h - 2 * bw,
					                   r - bw) &&
					            x >= bw && y >= bw && x < box->w - bw && y < box->h - bw
					        ? COLOR_PANEL
					        : COLOR_GOLD;
			} else {
				c = x < bw || y < bw || x >= box->w - bw || y >= box->h - bw ? COLOR_GOLD
				                                                              : COLOR_PANEL;
			}
			row[x] = c;
		}
	}
	for (i = 0; i < n; i++) {
		int col = 0;

		put(pixels, pitch, box, PAD_X * s, (PANEL_PAD_Y + (int)i * LW_FONT_H) * s, &col,
		    lines[i], max_chars, COLOR_TEXT);
	}
}
