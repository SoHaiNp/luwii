/* The consoles screen (#115): one card per console the program plays, side
 * by side, to pick one before its game list (core/game_list.h). The first
 * screen of LuWii when it starts without a game:
 *
 *   Homebrew Channel -> consoles -> that console's games -> the game
 *
 *   lw_console_list_init(&l)
 *   lw_console_list_add(&l, name, subtitle, extensions, folder, games) per console
 *   lw_console_list_problem(&l, i, line, line)    optional (#113)
 *   lw_console_list_select(&l, last_used)          where it starts
 *   each refresh:
 *     switch (lw_console_list_input(&l, buttons, now_ms)) ...
 *     if it changed, lw_console_list_draw(&l, pixels, pitch, w, h)
 *
 * Each card: the console's name in large letters, the line under it (the
 * consoles its games are for) and how many games it has. The selected card
 * is filled gold with dark text; the others are outlined in gold; a
 * console with no games is outlined and written in a dim colour. Left and
 * right (or up and down) move from card to card, stopping at the ends; A
 * picks the selected console. A console with no games does not open: its
 * pick puts a message under the cards saying which files to put where,
 * gone at the next move. Presses as core/nav.h (a button already held at
 * the first input does nothing until released). HOME, the way out, is the
 * platform's.
 *
 * The look is the game list's (the approved preview, #115): the same
 * palette, title, gold rule and footer, on a 640x480 screen, whole steps
 * larger on a larger one. The cards share one row; the launcher of M7
 * (#16) replaces this screen with covers.
 *
 * Pure C, no platform, nothing allocated: unit tested on Linux
 * (tests/unit/test_console_list.c).
 */
#ifndef LUWII_CORE_CONSOLE_LIST_H
#define LUWII_CORE_CONSOLE_LIST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/nav.h"

#define LW_CONSOLE_LIST_MAX 8 /* as core/cores.h's LW_CORES_MAX */
#define LW_CONSOLE_NAME_MAX 31
#define LW_CONSOLE_SUBTITLE_MAX 63
#define LW_CONSOLE_MESSAGE_MAX 127
/* Characters a message line shows whole on a 640x480 screen (inside the
 * margins): a longer one is cut there, so the lines are made to fit. */
#define LW_CONSOLE_MESSAGE_FITS 70

enum lw_console_action {
	LW_CONSOLES_NONE,    /* nothing changed */
	LW_CONSOLES_MOVED,   /* the selection moved (and any message went): draw again */
	LW_CONSOLES_NO_GAMES, /* a console with no games picked: the message says why; draw again */
	LW_CONSOLES_PICKED   /* the selected console was picked */
};

struct lw_console_card {
	char name[LW_CONSOLE_NAME_MAX + 1];         /* "Game Boy" */
	char subtitle[LW_CONSOLE_SUBTITLE_MAX + 1]; /* "Game Boy and Game Boy Color" */
	/* Its two lines when it has no games: "No Game Boy games", "Put a .gb,
	 * .gbc, .dmg or .zip file in luwii/roms/gb."; or its problem's. */
	char why[2][LW_CONSOLE_MESSAGE_MAX + 1];
	size_t games;
	bool problem; /* why shows whenever the card is selected */
};

struct lw_console_list {
	struct lw_console_card cards[LW_CONSOLE_LIST_MAX];
	size_t count;
	size_t selected;
	bool message; /* the selected card's why shows under the cards */
	struct lw_nav nav;
};

void lw_console_list_init(struct lw_console_list *l);

/* A console, after the others (in the program's order of cores). name and
 * subtitle are cut if too long; extensions as libretro's
 * valid_extensions ("gb|gbc|dmg") and folder, where its games go
 * ("luwii/roms/gb"), for the message (shorter words if it would not fit
 * LW_CONSOLE_MESSAGE_FITS). false if the list is full
 * (LW_CONSOLE_LIST_MAX). */
bool lw_console_list_add(struct lw_console_list *l, const char *name, const char *subtitle,
                         const char *extensions, const char *folder, size_t games);
/* The card at index has a problem, said in two lines (cut if too long)
 * under the cards whenever it is selected ("Cannot read usb:/roms/nes",
 * "Check roms.nes in luwii/settings.cfg."). */
void lw_console_list_problem(struct lw_console_list *l, size_t index, const char *line1,
                             const char *line2);

/* Starts on that console (the last one used) if it has games; else on the
 * first that has, else on the first. */
void lw_console_list_select(struct lw_console_list *l, size_t index);

/* How many games every console has together. */
size_t lw_console_list_games(const struct lw_console_list *l);

/* The buttons held now (core/nav.h's mask) and the time. */
enum lw_console_action lw_console_list_input(struct lw_console_list *l, unsigned buttons,
                                             uint32_t now_ms);

/* Whether a w x h screen holds the screen (640x480 and up). */
bool lw_console_list_fits(int w, int h);

/* Draws the whole screen: w x h ARGB8888 values, pitch values per row
 * (nothing if it does not fit). */
void lw_console_list_draw(const struct lw_console_list *l, uint32_t *pixels, size_t pitch, int w,
                          int h);

#endif
