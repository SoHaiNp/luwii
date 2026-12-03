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
 * (inside a CRT's safe area), the Castlevania palette, 16 px letters with
 * no thin lines. Larger screens scale it by whole steps (1280x960: twice);
 * narrower ones narrow the box and cut the text with "...". The position
 * is fixed (bottom left) until settings exist (#36).
 *
 * One note at a time, LW_OSD_SHOW_MS each, in order. At most LW_OSD_QUEUE
 * wait; more are counted and summed up in a last note ("... and N more").
 * Nothing allocates, and drawing happens only when the note changes.
 * Main thread only.
 */
#ifndef LUWII_CORE_OSD_H
#define LUWII_CORE_OSD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LW_OSD_QUEUE 8
#define LW_OSD_SHOW_MS 4000
#define LW_OSD_TEXT_MAX 96 /* characters kept per line */

enum lw_osd_kind {
	LW_OSD_UNLOCK,  /* gold border */
	LW_OSD_INFO,    /* gold border */
	LW_OSD_PROBLEM  /* red border */
};

/* A box on the screen, in pixels of the screen given to lw_osd_layout. */
struct lw_osd_box {
	int x, y, w, h;
	int scale; /* 1 on 640x480; letters are 8*scale x 16*scale */
};

/* Forgets every note. */
void lw_osd_reset(void);

/* heading: the small upper line, in capitals (NULL: none, the text is
 * centred). text: the main line, cut with "..." if too long. tail: kept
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

/* Where the current note goes on a screen of screen_w x screen_h pixels.
 * false if no note is showing or the screen is too small for one. */
bool lw_osd_layout(int screen_w, int screen_h, struct lw_osd_box *box);

/* Draws the current note into pixels: box->w x box->h ARGB8888 values,
 * pitch values per row. Pixels outside the rounded box are 0 (fully
 * transparent). */
void lw_osd_draw(uint32_t *pixels, size_t pitch, const struct lw_osd_box *box);

#endif
