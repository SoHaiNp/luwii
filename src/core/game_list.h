/* The game list (#78): the games in a folder, one to pick with the
 * controller, when the program starts without a game. Kept simple on
 * purpose: the launcher (#16) replaces it as the main way in, and this list
 * stays as the fallback.
 *
 *   lw_game_list_init(&list)
 *   lw_game_list_add(&list, name) for each file (lw_game_list_is_game)
 *   lw_game_list_sort(&list)
 *   lw_game_list_set_console(&list, "Game Boy")  optional (#115)
 *   lw_game_list_select(&list, last_played)      optional: start on it
 *   each refresh:
 *     switch (lw_game_list_input(&list, buttons, now_ms)) ...
 *     if it changed, lw_game_list_draw(&list, pixels, pitch, w, h)
 *   lw_game_list_free(&list)
 *
 * Moving: up and down one game, left and right one page; A picks the
 * selected game. Presses and repeats as core/nav.h: a button already held
 * at the first input (the A that started the program from the Homebrew
 * Channel, a direction) does nothing until released.
 * Start does not pick: on the GameCube controller, Start + Z is the way
 * out. Quitting (HOME, Start + Z) is the platform's.
 *
 * The screen follows the visual prototype (#16) and the notes (core/osd.h):
 * the Castlevania palette, 16 px letters on a 640x480 screen (whole steps
 * larger on a larger one), inside a CRT's safe area. Names are shown
 * without their extension (".zip" too: Game.zip shows as "Game"), cut
 * with "..." when too long.
 *
 * Pure C, no platform: unit tested on Linux (tests/unit/test_game_list.c).
 * Allocates when adding names (not in the frame path: the game has not
 * started).
 */
#ifndef LUWII_CORE_GAME_LIST_H
#define LUWII_CORE_GAME_LIST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/nav.h"

#define LW_GAME_LIST_MAX 2000 /* games kept; the rest of a bigger folder (in its order) is left out */
#define LW_GAME_LIST_NAME_MAX 255 /* bytes of a file name (FAT's long names) */
#define LW_GAME_LIST_TITLE_MAX 47
#define LW_GAME_LIST_REPEAT_DELAY_MS LW_NAV_REPEAT_DELAY_MS
#define LW_GAME_LIST_REPEAT_MS LW_NAV_REPEAT_MS

/* Buttons: core/nav.h's (left and right: a page; BACK does nothing). */
enum {
	LW_LIST_UP = LW_NAV_UP,
	LW_LIST_DOWN = LW_NAV_DOWN,
	LW_LIST_LEFT = LW_NAV_LEFT,
	LW_LIST_RIGHT = LW_NAV_RIGHT,
	LW_LIST_PICK = LW_NAV_PICK
};

enum lw_list_action {
	LW_LIST_NONE,    /* nothing changed */
	LW_LIST_MOVED,   /* the selection moved: draw again */
	LW_LIST_PICKED   /* the selected game was picked */
};

struct lw_game_list {
	char **names;  /* file names, as added; after each one's NUL, its folder (a byte) */
	size_t count, cap;
	size_t left_out; /* names not kept (LW_GAME_LIST_MAX, too long, no memory) */
	size_t selected;
	size_t top;    /* the first name shown */
	size_t rows;   /* names a screen shows: set by lw_game_list_draw */
	char title[LW_GAME_LIST_TITLE_MAX + 1]; /* "" until lw_game_list_set_console */
	struct lw_nav nav;
};

void lw_game_list_init(struct lw_game_list *l);
void lw_game_list_free(struct lw_game_list *l);

/* By its name, whether a file may be a game: one with an extension the
 * core takes (extensions, as libretro's valid_extensions: "gb|gbc|dmg") or .zip, case
 * ignored, not hidden (a name starting with '.', as macOS's "._" files;
 * core/extensions.h). The Wii's list goes further (#114): it leaves out a
 * zip that holds no game for the core, such as another console's, from
 * what core/zip_index.h kept or the zip's directory (platform/wii/list.c,
 * platform/common/cli.h's lw_cli_zip_listed). */
bool lw_game_list_is_game(const char *name, const char *extensions);

/* false if it was left out (counted in left_out). */
bool lw_game_list_add(struct lw_game_list *l, const char *name);
/* The same, with the folder it is in (#113: the caller's number, 0 for
 * lw_game_list_add), given back by lw_game_list_selected_folder. */
bool lw_game_list_add_from(struct lw_game_list *l, const char *name, unsigned char folder);
/* Whether the first n names, sorted by lw_game_list_sort, hold this one,
 * case ignored (FAT's names are: Zelda.nes and ZELDA.NES are one file): a
 * binary search, for a second folder's names added after them (#113). */
bool lw_game_list_contains(const struct lw_game_list *l, size_t n, const char *name);

/* By name, case ignored (ties in byte order); the selection goes back to
 * the first. */
void lw_game_list_sort(struct lw_game_list *l);

/* The console whose games these are, from the consoles screen (#115): the
 * title names it ("GAME BOY: CHOOSE A GAME", cut if too long) and the
 * footer says HOME goes back to the consoles. Without it, "CHOOSE A GAME"
 * and "HOME: back" (a program with one console has no consoles screen). */
void lw_game_list_set_console(struct lw_game_list *l, const char *console);

/* Selects the game of that file name, if there is one. */
bool lw_game_list_select(struct lw_game_list *l, const char *name);

/* The selected file name (NULL for an empty list). */
const char *lw_game_list_selected(const struct lw_game_list *l);
/* The folder the selected name was added from (0 for an empty list). */
unsigned lw_game_list_selected_folder(const struct lw_game_list *l);

/* The buttons held now (LW_LIST_* mask) and the time. */
enum lw_list_action lw_game_list_input(struct lw_game_list *l, unsigned buttons, uint32_t now_ms);

/* How many names a screen of w x h pixels shows (0: too small). */
size_t lw_game_list_rows(int w, int h);

/* Draws the whole screen: w x h ARGB8888 values, pitch values per row.
 * Scrolls so that the selection is shown. */
void lw_game_list_draw(struct lw_game_list *l, uint32_t *pixels, size_t pitch, int w, int h);

#endif
