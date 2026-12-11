/* The game list (#78, #16): a console's games, one to pick with the
 * controller, with their box art (#128, core/cover.h).
 *
 *   lw_game_list_init(&list)
 *   lw_game_list_add(&list, name) for each file (lw_game_list_is_game)
 *   lw_game_list_sort(&list)
 *   lw_game_list_set_console(&list, "Game Boy")  optional (#115)
 *   lw_game_list_set_look(&list, &look)           optional: core/list_look.h
 *   lw_game_list_select(&list, last_played)      optional: start on it
 *   each refresh:
 *     switch (lw_game_list_input(&list, buttons, now_ms)) ...
 *       LW_LIST_DETAILS: the selected game's details opened: give its
 *         saves (lw_game_list_set_saves), draw
 *       LW_LIST_PICKED / LW_LIST_CONTINUE: play it (from its newest
 *         save state)
 *     HOME in its details: lw_game_list_close_details (back to the list)
 *     if it changed, or lw_game_list_marquee_due(&list, now_ms):
 *       n = lw_game_list_slots(&list, w, h, slots, LW_GAME_LIST_SLOTS)
 *       for a slot whose game's cover is LW_COVER_UNKNOWN: look for it,
 *         lw_game_list_set_cover(&list, game, w, h) (0, 0: none), and ask
 *         the slots again (a cover's shape moves its frame)
 *       lw_game_list_draw(&list, pixels, pitch, w, h, now_ms)
 *       draw each slot's cover (LW_COVER_SHOWN) at its cover rectangle,
 *       then the pixels over them: see lw_game_list_draw
 *   lw_game_list_free(&list)
 *
 * The layouts are the maintainer's choice from an HTML preview
 * (2026-12-11): the carousel (default), grids of 4 x 2, 5 x 2 and 6 x 3,
 * and the list with the selected game's cover. Moving: left and right one
 * game, up and down ten in the carousel and a row in a grid; in the list,
 * up and down one game and left and right a page. A picks the selected
 * game; its details open (#16, part 2), as the maintainer chose from a
 * second preview (2026-12-11): its cover, its name in letters twice the
 * size, its console, file, battery save and save states, and the buttons
 * Play, Continue (from its newest save state; dimmed without one) and
 * Back. Left and right move between them, A presses one, B (and HOME,
 * through lw_game_list_close_details) goes back to the list on that game.
 * When the battery save was written after that state (more than
 * LW_GAME_LIST_NEWER_S later) and is not the one inside it, Continue
 * would put the state's older save back: the line under the buttons says
 * so, and Continue asks first
 * (Cancel selected; B, HOME and Cancel go back to the details), with the
 * two files' dates (the maintainer's choice, 2026-12-11).
 * Presses and repeats as core/nav.h: a button already held at the
 * first input (the A that started the program from the Homebrew Channel,
 * a direction) does nothing until released. Start does not pick: on the
 * GameCube controller, Start + Z is the way out. Quitting (HOME, Start +
 * Z) is the platform's.
 *
 * The screen follows the visual prototype (#16) and the notes (core/osd.h):
 * the Castlevania palette, 16 px letters on a 640x480 screen (whole steps
 * larger on a larger one), inside a CRT's safe area. Names are shown
 * without their extension (".zip" too: Game.zip shows as "Game"), cut
 * with "..." when too long; the selected game's scrolls instead (a
 * marquee: 1 s still at its start, 40 px a second to its end, 1 s still,
 * and again).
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

#include "core/cover.h"
#include "core/list_look.h"
#include "core/nav.h"

#define LW_GAME_LIST_MAX 2000 /* games kept; the rest of a bigger folder (in its order) is left out */
#define LW_GAME_LIST_NAME_MAX 255 /* bytes of a file name (FAT's long names) */
#define LW_GAME_LIST_TITLE_MAX 47
#define LW_GAME_LIST_REPEAT_DELAY_MS LW_NAV_REPEAT_DELAY_MS
#define LW_GAME_LIST_REPEAT_MS LW_NAV_REPEAT_MS
#define LW_GAME_LIST_SLOTS 18 /* covers a screen shows at most: the 6 x 3 grid */
#define LW_GAME_LIST_CONSOLE_MAX 31
#define LW_GAME_LIST_STATE_SLOTS 10 /* core/savestate.h's LW_SAVESTATE_SLOTS */
/* A battery save this many seconds after the state, or more, is newer:
 * FAT keeps a file's time in steps of 2 s, and a save made just before the
 * state may reach the card a little after it. */
#define LW_GAME_LIST_NEWER_S 5

/* Buttons: core/nav.h's (what each moves depends on the layout: see
 * above; BACK closes the details). */
enum {
	LW_LIST_UP = LW_NAV_UP,
	LW_LIST_DOWN = LW_NAV_DOWN,
	LW_LIST_LEFT = LW_NAV_LEFT,
	LW_LIST_RIGHT = LW_NAV_RIGHT,
	LW_LIST_PICK = LW_NAV_PICK,
	LW_LIST_BACK = LW_NAV_BACK
};

enum lw_list_action {
	LW_LIST_NONE,    /* nothing changed */
	LW_LIST_MOVED,   /* the selection moved: draw again */
	LW_LIST_DETAILS, /* the selected game's details opened: its saves, then draw */
	LW_LIST_PICKED,  /* Play: the selected game */
	LW_LIST_CONTINUE /* Continue: the selected game from its newest save state */
};

/* A game's saves, as the platform found them (for its details). */
struct lw_list_saves {
	bool battery;
	unsigned states;          /* bit k: slot k + 1 (of LW_GAME_LIST_STATE_SLOTS) */
	unsigned newest;          /* the newest state's slot (from 0): Continue's */
	long long battery_time;   /* the files' times (seconds, the console's clock; */
	long long state_time;     /* 0: unknown): the battery save's, the newest state's */
	bool held;                /* the battery save is inside that state, byte for
	                             byte (core/state_file.h): nothing to lose */
};

/* The details' buttons, left to right. */
enum lw_details_button {
	LW_DETAILS_PLAY,
	LW_DETAILS_CONTINUE,
	LW_DETAILS_BACK,
	LW_DETAILS_BUTTONS
};

enum lw_cover_state {
	LW_COVER_UNKNOWN, /* not looked for yet */
	LW_COVER_NONE,    /* the game has none (or it could not be read) */
	LW_COVER_SHOWN    /* the platform has it: its size known */
};

struct lw_list_cover {
	uint16_t w, h;
	unsigned char state; /* enum lw_cover_state */
};

/* A game the screen shows with a cover (or the box in its place). */
struct lw_list_slot {
	size_t game;
	struct lw_cover_rect box;   /* the room for its cover */
	struct lw_cover_rect cover; /* where its cover goes (LW_COVER_SHOWN), or its box's */
	bool selected;
	bool dimmed;                /* drawn dimmed: the pixels over it are half see-through */
};

struct lw_game_list {
	char **names;  /* file names, as added; after each one's NUL, its folder (a byte) */
	struct lw_list_cover *covers; /* one per name, after the sort */
	size_t count, cap;
	size_t left_out; /* names not kept (LW_GAME_LIST_MAX, too long, no memory) */
	size_t selected;
	size_t top;    /* the first name (list) or row (grid) shown */
	size_t rows;   /* names a page of the list holds: set by lw_game_list_slots */
	char title[LW_GAME_LIST_TITLE_MAX + 1]; /* "" until lw_game_list_set_console */
	char console[LW_GAME_LIST_CONSOLE_MAX + 1]; /* for a box without a cover: set_console(_name) */
	struct lw_list_look look;
	struct lw_nav nav;
	uint32_t marquee_t0; /* when the selection last moved (or the first draw) */
	bool marquee_started;
	int marquee_drawn;   /* the selected name's offset last drawn (-1: it fits) */
	/* The selected game's details (#16, part 2): open, the button on,
	 * its saves as lw_game_list_set_saves gave them; Continue's question
	 * open, and its button (0 Cancel, 1 Continue). */
	bool details;
	unsigned button;
	struct lw_list_saves saves;
	bool asking;
	unsigned ask_button;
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
/* The console's name only, for a game's box without a cover
 * (list.no_cover=console): what a program with one console sets. */
void lw_game_list_set_console_name(struct lw_game_list *l, const char *console);

/* How the games are shown (core/list_look.h); the defaults until then. */
void lw_game_list_set_look(struct lw_game_list *l, const struct lw_list_look *look);

/* A game's cover: its picture's size (both 0: it has none). */
void lw_game_list_set_cover(struct lw_game_list *l, size_t game, unsigned w, unsigned h);
enum lw_cover_state lw_game_list_cover_state(const struct lw_game_list *l, size_t game);

/* The selected game's saves, for its details (after LW_LIST_DETAILS):
 * copied (slots past LW_GAME_LIST_STATE_SLOTS dropped). */
void lw_game_list_set_saves(struct lw_game_list *l, const struct lw_list_saves *saves);
/* Whether the battery save is newer than the state Continue loads (more
 * than LW_GAME_LIST_NEWER_S later) and not held in it: Continue then asks
 * first. (A state loaded writes its save over the battery save, newer
 * then but the same: no question for it.) */
bool lw_game_list_save_newer(const struct lw_game_list *l);
/* Closes Continue's question, else the details (HOME there): one step
 * back. false if neither was open (HOME is then the platform's way out). */
bool lw_game_list_close_details(struct lw_game_list *l);

/* Selects the game of that file name, if there is one. */
bool lw_game_list_select(struct lw_game_list *l, const char *name);

/* The selected file name (NULL for an empty list). */
const char *lw_game_list_selected(const struct lw_game_list *l);
/* The folder the selected name was added from (0 for an empty list). */
unsigned lw_game_list_selected_folder(const struct lw_game_list *l);

/* The buttons held now (LW_LIST_* mask) and the time. */
enum lw_list_action lw_game_list_input(struct lw_game_list *l, unsigned buttons, uint32_t now_ms);

/* How many names a page of the list shows on a screen of w x h pixels (0:
 * too small for any layout). */
size_t lw_game_list_rows(int w, int h);

/* The games the screen shows with a cover, at most max (LW_GAME_LIST_SLOTS
 * is enough), in out: their number. Scrolls so that the selection is
 * shown. In the details, the selected game alone. */
size_t lw_game_list_slots(struct lw_game_list *l, int w, int h, struct lw_list_slot *out,
                          size_t max);

/* Draws the whole screen: w x h ARGB8888 values, pitch values per row, at
 * now_ms (the marquee). A shown cover's rectangle is left see-through
 * (alpha 0), or the panel's colour at alpha LW_GAME_LIST_DIM_ALPHA when
 * it is dimmed: the platform draws the covers first and these pixels over
 * them, blended by their alpha. Everything else is opaque. */
#define LW_GAME_LIST_DIM_ALPHA 140 /* 0.55: the preview's */
void lw_game_list_draw(struct lw_game_list *l, uint32_t *pixels, size_t pitch, int w, int h,
                       uint32_t now_ms);

/* Whether the selected name's marquee has moved since it was last drawn:
 * time to draw again (never in the details: the name is wrapped). */
bool lw_game_list_marquee_due(struct lw_game_list *l, int w, int h, uint32_t now_ms);

#endif
