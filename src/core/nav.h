/* Moving through a list with a controller: which button press, or held
 * move's repeat, happened at this poll. Shared by the game list
 * (core/game_list.h) and the HOME menu (core/menu.h).
 *
 * Only a press counts: a button already held at the first poll (the A that
 * started the program, the HOME that opened the menu) does nothing until
 * released. A move held repeats after LW_NAV_REPEAT_DELAY_MS, every
 * LW_NAV_REPEAT_MS: the last one pressed. Pure C, main thread.
 */
#ifndef LUWII_CORE_NAV_H
#define LUWII_CORE_NAV_H

#include <stdbool.h>
#include <stdint.h>

#define LW_NAV_REPEAT_DELAY_MS 400
#define LW_NAV_REPEAT_MS 80

/* Buttons, as a mask (the platform maps its controllers to them). */
enum {
	LW_NAV_UP = 1u << 0,
	LW_NAV_DOWN = 1u << 1,
	LW_NAV_LEFT = 1u << 2,
	LW_NAV_RIGHT = 1u << 3,
	LW_NAV_PICK = 1u << 4,  /* A */
	LW_NAV_BACK = 1u << 5,  /* B */
	LW_NAV_HOME = 1u << 6,  /* HOME (a menu takes it as B) */
	LW_NAV_PLUS = 1u << 7,  /* + (Start) */
	LW_NAV_MINUS = 1u << 9, /* - (Select) */
	/* The keyboard's shortcuts (#80); the Wii Remote held sideways gives
	 * its A as X and its B as R. */
	LW_NAV_L = 1u << 10,
	LW_NAV_R = 1u << 11,
	LW_NAV_X = 1u << 12
};
#define LW_NAV_PRESSES                                                                    \
	(LW_NAV_PICK | LW_NAV_BACK | LW_NAV_HOME | LW_NAV_PLUS | LW_NAV_MINUS | LW_NAV_L | \
	 LW_NAV_R | LW_NAV_X)
#define LW_NAV_MOVES (LW_NAV_UP | LW_NAV_DOWN | LW_NAV_LEFT | LW_NAV_RIGHT)

struct lw_nav {
	unsigned held;        /* the buttons of the last poll */
	bool started;         /* a poll was seen (the buttons held from before) */
	unsigned repeat_move; /* the move held down, repeating */
	uint32_t repeat_at;
};

void lw_nav_init(struct lw_nav *n);

/* The buttons held now and the time (any start, wraps fine). Returns one
 * button: PICK, BACK, HOME, PLUS, MINUS, L, R or X if newly pressed (in
 * that order),
 * else a move newly pressed or repeating (up, down, left, right first),
 * else 0. */
unsigned lw_nav_poll(struct lw_nav *n, unsigned buttons, uint32_t now_ms);

#endif
