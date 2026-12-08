/* The HOME menu (#79) and the Achievements screen (#80): over the paused
 * game, the prototype's layout in the Wii's look (core/ui.h).
 *
 *   lw_menu_open(&m, game_name, status)     when HOME is pressed
 *   lw_menu_open_account(&m, on, logged_in, status)   its Achievements item
 *   each refresh:
 *     switch (lw_menu_input(&m, buttons, now_ms)) ...   (core/nav.h buttons)
 *     if it changed, lw_menu_draw(&m, pixels, pitch, w, h, clock)
 *
 * Items: Resume, Save state, Load state (#103), Achievements, Reset, Quit
 * game; Settings will go before Quit game (#36). While Save state or Load
 * state is selected, the box on the right shows the current slot (the
 * prototype's, chosen 2026-12-08 from an HTML preview): "< Slot N >"
 * above it, the picture of the saved moment in it (or "Empty"), a row of
 * dots (the slots, the current one lit) and the date saved below; left and
 * right change the slot, and the legend says so. While Achievements is
 * selected, the box shows its status instead.
 *
 * The Achievements screen (#80, chosen from the Achievements item): the
 * items "Achievements: On/Off" and, while on, "Log in" or "Log out"; the
 * account's status always shows on the right, and a message below (the
 * outcome of the last choice). B or HOME goes back to the HOME menu.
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
#define LW_MENU_ITEMS_MAX 6
#define LW_MENU_SLOTS_MAX 10   /* dots that fit under the box */

enum lw_menu_item {
	LW_MENU_RESUME,
	LW_MENU_SAVE_STATE,
	LW_MENU_LOAD_STATE,
	LW_MENU_ACHIEVEMENTS,
	LW_MENU_RESET,
	LW_MENU_QUIT,
	LW_MENU_ITEMS
};

/* The Achievements screen's items. */
enum lw_menu_account_item {
	LW_ACCOUNT_TOGGLE, /* Achievements: On / Off */
	LW_ACCOUNT_LOGIN   /* Log in, or Log out when logged in (only while on) */
};

enum lw_menu_action {
	LW_MENU_NONE,   /* nothing changed */
	LW_MENU_MOVED,  /* the selection moved: draw again */
	LW_MENU_CHOSEN, /* the selected item was chosen (A) */
	LW_MENU_BACK,   /* B or HOME: resume (the HOME menu) or back to it */
	LW_MENU_SLOT    /* left or right on Save state or Load state: the slot
	                   changed (lw_menu_slot_shown, then draw again) */
};

/* The current save state slot, as the box shows it. */
struct lw_menu_slot {
	bool used;               /* a state is saved there */
	const uint32_t *picture; /* its moment, ARGB, width x height (NULL: none) */
	unsigned width, height;
	float aspect;            /* the picture's shape on screen (width / height;
	                            0: its pixels are square) */
	char date[LW_MENU_TEXT_MAX]; /* below the box, e.g. "Saved 8 Dec 2026 14:32" */
};

/* What the Achievements item shows: up to LW_MENU_STATUS_LINES lines, the
 * first as a heading. */
struct lw_menu_status {
	char lines[LW_MENU_STATUS_LINES][LW_MENU_TEXT_MAX];
	unsigned count;
};

struct lw_menu {
	struct lw_nav nav;
	unsigned selected; /* an enum lw_menu_item, or lw_menu_account_item */
	unsigned count;
	char title[LW_MENU_GAME_MAX]; /* the game's name, or "Achievements" */
	char items[LW_MENU_ITEMS_MAX][LW_MENU_TEXT_MAX];
	bool account;      /* the Achievements screen */
	struct lw_menu_status status;
	char message[LW_MENU_TEXT_MAX];
	uint32_t message_color;
	unsigned slot, slots; /* the current save state slot (from 0), how many */
	struct lw_menu_slot shown;
};

/* game: shown at the top (UTF-8; a file name's extension is dropped).
 * status may be NULL (no lines). The selection starts on Resume. */
void lw_menu_open(struct lw_menu *m, const char *game, const struct lw_menu_status *status);

/* The save state slots: count of them (up to LW_MENU_SLOTS_MAX), the
 * current one (from 0). The box shows nothing until lw_menu_slot_shown. */
void lw_menu_set_slots(struct lw_menu *m, unsigned count, unsigned current);
/* What the box shows of the current slot (copied; the picture is not: it
 * must stay valid while the menu draws it). */
void lw_menu_slot_shown(struct lw_menu *m, const struct lw_menu_slot *slot);

/* The Achievements screen. on: achievements are on (the second item shows);
 * logged_in: it reads "Log out" rather than "Log in". Starts on the first
 * item, without a message. */
void lw_menu_open_account(struct lw_menu *m, bool on, bool logged_in,
                          const struct lw_menu_status *status);
/* What changed while it shows; true if anything did (draw again). The
 * selection stays on an item that is still there. */
bool lw_menu_update_account(struct lw_menu *m, bool on, bool logged_in,
                            const struct lw_menu_status *status);
/* The message below the items (the outcome of the last choice), in color
 * (core/ui.h); "" for none. */
void lw_menu_set_message(struct lw_menu *m, const char *text, uint32_t color);

/* The HOME menu item's name, as shown. */
const char *lw_menu_item_name(enum lw_menu_item item);

enum lw_menu_action lw_menu_input(struct lw_menu *m, unsigned buttons, uint32_t now_ms);

/* The whole screen: w x h ARGB8888 values, pitch values per row. clock:
 * "HH:MM", or NULL for none. */
void lw_menu_draw(const struct lw_menu *m, uint32_t *pixels, size_t pitch, int w, int h,
                  const char *clock);

#endif
