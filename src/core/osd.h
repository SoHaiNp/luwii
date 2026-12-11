/* On-screen notes: the achievement popup and short messages for the player
 * (the login result, "offline", an unknown game), drawn over the picture,
 * never into the core's frame.
 *
 * Shared by every platform. This module keeps the notes, lays the current
 * one out and draws it into a small ARGB8888 buffer; the platform puts that
 * buffer on screen (SDL2: a texture; the Wii: a GX texture, later).
 *
 *   lw_osd_push(...)              a note to show (copied)
 *   every frame:
 *     if (lw_osd_update(now_ms))  the note changed: lay out and draw again
 *       lw_osd_layout(screen_w, screen_h, &box) and lw_osd_draw(...)
 *     if (lw_osd_showing())       put the drawn box on screen
 *
 * The look follows the visual prototype (issue #16), designed on a 640x480
 * screen: a 300x66 box, 40 px from the left and 32 px from the bottom
 * (inside a CRT's safe area), the Castlevania palette, 16 px letters
 * (Spleen 8x16: vertical strokes 2 px wide; horizontal ones are 1 line
 * tall, which a 480i CRT shows in one field only: the Wii's deflicker
 * filter is expected to soften that, to be checked on the real console).
 * Larger screens scale it by whole steps (1280x960: twice); on narrower
 * ones the box narrows to one line and the text is cut with "...". The
 * position is fixed (bottom left) until settings exist (#36).
 *
 * One note at a time, LW_OSD_SHOW_MS each. Unlocks come first: they wait
 * ahead of other notes, and cut an information note short once it has
 * been seen for LW_OSD_MIN_MS. At most LW_OSD_QUEUE wait; when full, an
 * unlock replaces the newest other note, anything else is dropped, and a
 * last note sums them up ("... and N more"). Nothing allocates (the buffer
 * is the caller's: lw_osd_max_box gives its size for a screen), and
 * drawing happens only when the note changes. Main thread only.
 */
#ifndef LUWII_CORE_OSD_H
#define LUWII_CORE_OSD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LW_OSD_QUEUE 8
/* The palette (ARGB8888), for other screens in the same look (the game
 * list, core/game_list.h). */
#define LW_OSD_COLOR_PANEL 0xFF1A0A06u
#define LW_OSD_COLOR_GOLD 0xFFFCA044u
#define LW_OSD_COLOR_RED 0xFFA81000u
#define LW_OSD_COLOR_TEXT 0xFFFCFCFCu
#define LW_OSD_SHOW_MS 4000
#define LW_OSD_MIN_MS 1000
#define LW_OSD_TEXT_MAX 96 /* characters kept per line */

enum lw_osd_kind {
	LW_OSD_UNLOCK,  /* gold border */
	LW_OSD_INFO,    /* gold border */
	LW_OSD_PROBLEM  /* red border */
};

/* A box on the screen, in pixels of the screen given to lw_osd_layout. */
struct lw_osd_box {
	int x, y, w, h;
	int scale;    /* 1 on 640x480; letters are 8*scale x 16*scale */
	bool compact; /* one line, no heading (a narrow screen) */
};

/* Forgets every note. */
void lw_osd_reset(void);

/* heading: the small upper line, in capitals (NULL: none, and the text is
 * centred vertically). text: the main line, cut with "..." if too long. tail: kept
 * whole after the text, e.g. "(5 pts)" (NULL: none). UTF-8; characters
 * outside Latin-1 become close equivalents or '?'. */
void lw_osd_push(enum lw_osd_kind kind, const char *heading, const char *text, const char *tail);

struct lw_cheevos_message;

/* A message from the achievements (cheevos.h), as the player sees it: an
 * unlock as "ACHIEVEMENT UNLOCKED" over "<title> (<n> pts)"; anything else
 * under "RETROACHIEVEMENTS", with a red border for a problem. */
void lw_osd_push_cheevos(const struct lw_cheevos_message *msg);

/* Moves the clock to now_ms (any start, wraps fine). true if the note on
 * screen changed (one appeared, the next replaced it, or the last went
 * away): lay out and draw again. */
bool lw_osd_update(uint32_t now_ms);

/* A note is on screen. */
bool lw_osd_showing(void);

/* While a full-screen menu covers the game (the Wii's HOME menu): the note
 * on screen keeps the time it has left, and shows again, for that time,
 * after lw_osd_resume. No lw_osd_update between the two. */
void lw_osd_pause(uint32_t now_ms);
void lw_osd_resume(uint32_t now_ms);

/* Where the current note goes on a screen of screen_w x screen_h pixels.
 * false if no note is showing or the screen is too small for one. */
bool lw_osd_layout(int screen_w, int screen_h, struct lw_osd_box *box);

/* The largest box lw_osd_layout can give on a screen of this size: what
 * to allocate once (and again when the screen size changes). */
void lw_osd_max_box(int screen_w, int screen_h, int *w, int *h);

/* Draws the current note into pixels: box->w x box->h ARGB8888 values,
 * pitch values per row. Pixels outside the rounded box are 0 (fully
 * transparent). */
void lw_osd_draw(uint32_t *pixels, size_t pitch, const struct lw_osd_box *box);

/* A panel of text lines in the top left corner, in the notes' look: the
 * health overlay (core/health.h). Its box for n lines of at most cols
 * characters on this screen (the notes' scale and margins); false if it
 * does not fit. */
bool lw_osd_panel_layout(int screen_w, int screen_h, unsigned cols, unsigned n,
                         struct lw_osd_box *box);
/* Draws the panel: box->w x box->h ARGB8888 values, pitch values per row;
 * lines longer than the box are cut. */
void lw_osd_draw_panel(uint32_t *pixels, size_t pitch, const struct lw_osd_box *box,
                       const char *const *lines, unsigned n);

/* For other screens in the same look: the scale of a w x h screen (1 on
 * 640x480, whole steps larger), and one line of UTF-8 text at (x, y) in
 * the font at that scale, at most max_chars characters (cut with "..."),
 * into w x h ARGB8888 values, pitch values per row (clipped to them). */
int lw_osd_scale(int w, int h);
void lw_osd_text(uint32_t *pixels, size_t pitch, int w, int h, int x, int y, int scale,
                 const char *text, int max_chars, uint32_t color);

/* text (UTF-8, or Latin-1 bytes) as the Latin-1 bytes the font draws, one
 * per character (typographic quotes and dashes made plain, anything else
 * '?'), NUL-terminated in out: its length. */
size_t lw_osd_latin1(char *out, size_t cap, const char *text);
/* lw_osd_text for such bytes, drawn as they are: n characters. */
void lw_osd_text_latin1(uint32_t *pixels, size_t pitch, int w, int h, int x, int y, int scale,
                        const char *latin1, int n, uint32_t color);

#endif
