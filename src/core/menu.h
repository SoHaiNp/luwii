/* The HOME menu (#79): over the paused game, the prototype's layout in the
 * Wii's look (decided 2026-12-06 from an HTML preview: the bitmap font of
 * core/osd.h, the Castlevania palette, grey button keys).
 *
 *   lw_menu_open(&m, game_name, status)     when HOME is pressed
 *   each refresh:
 *     switch (lw_menu_input(&m, buttons, now_ms)) ...   (core/nav.h buttons)
 *     if it changed, lw_menu_draw(&m, pixels, pitch, w, h, clock)
 *
 * Items (v0.1): Resume, Achievements, Reset, Quit game. While Achievements
 * is selected, its status shows on the right, where the prototype shows a
 * save state's slot. Later items go in the prototype's places: Save state
 * and Load state after Resume (v0.2, casual only: a load state must be
 * refused in hardcore), Settings before Quit game (#36).
 *
 * Drawn whole into an ARGB buffer the size of the screen: the game behind
 * it is dimmed by the buffer's alpha (the prototype's 72% black), the rest
 * opaque. Layout on a 640x480 screen, whole steps larger on a larger one,
 * inside a CRT's safe area. Pure C, unit tested (tests/unit/test_menu.c).
 */
#ifndef LUWII_CORE_MENU_H
#define LUWII_CORE_MENU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/nav.h"

#define LW_MENU_GAME_MAX 256    /* bytes of the game's name (a file name) */
#define LW_MENU_TEXT_MAX 64     /* bytes of each status line */
#define LW_MENU_STATUS_LINES 4

enum lw_menu_item {
	LW_MENU_RESUME,
	LW_MENU_ACHIEVEMENTS,
	LW_MENU_RESET,
	LW_MENU_QUIT,
	LW_MENU_ITEMS
};

enum lw_menu_action {
	LW_MENU_NONE,   /* nothing changed */
	LW_MENU_MOVED,  /* the selection moved: draw again */
	LW_MENU_CHOSEN, /* the selected item was chosen (A) */
	LW_MENU_BACK    /* B or HOME: resume */
};

/* What the Achievements item shows: up to LW_MENU_STATUS_LINES lines, the
 * first as a heading. */
struct lw_menu_status {
	char lines[LW_MENU_STATUS_LINES][LW_MENU_TEXT_MAX];
	unsigned count;
};

struct lw_menu {
	struct lw_nav nav;
	enum lw_menu_item selected;
	char game[LW_MENU_GAME_MAX];
	struct lw_menu_status status;
};

/* game: shown at the top (UTF-8; a file name's extension is dropped).
 * status may be NULL (no lines). The selection starts on Resume. */
void lw_menu_open(struct lw_menu *m, const char *game, const struct lw_menu_status *status);

/* The item's name, as shown. */
const char *lw_menu_item_name(enum lw_menu_item item);

enum lw_menu_action lw_menu_input(struct lw_menu *m, unsigned buttons, uint32_t now_ms);

/* The whole screen: w x h ARGB8888 values, pitch values per row. clock:
 * "HH:MM", or NULL for none. */
void lw_menu_draw(const struct lw_menu *m, uint32_t *pixels, size_t pitch, int w, int h,
                  const char *clock);

#endif
