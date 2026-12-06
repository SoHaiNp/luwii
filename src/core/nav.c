/* Moving through a list with a controller: see nav.h. */
#include "core/nav.h"

#include <string.h>

void lw_nav_init(struct lw_nav *n)
{
	memset(n, 0, sizeof *n);
}

/* The first of the move buttons in mask, in a fixed order. */
static unsigned first_move(unsigned mask)
{
	static const unsigned order[] = { LW_NAV_UP, LW_NAV_DOWN, LW_NAV_LEFT, LW_NAV_RIGHT };
	size_t i;

	for (i = 0; i < sizeof order / sizeof order[0]; i++)
		if (mask & order[i])
			return order[i];
	return 0;
}

unsigned lw_nav_poll(struct lw_nav *n, unsigned buttons, uint32_t now_ms)
{
	unsigned pressed = buttons & ~n->held;

	n->held = buttons;
	if (!n->started) {
		n->started = true; /* held from before: no press */
		return 0;
	}
	if (!(buttons & n->repeat_move))
		n->repeat_move = 0;
	if (pressed & LW_NAV_PRESSES) {
		static const unsigned order[] = { LW_NAV_PICK, LW_NAV_BACK, LW_NAV_HOME, LW_NAV_PLUS,
		                                  LW_NAV_MINUS, LW_NAV_L,    LW_NAV_R,    LW_NAV_X };
		size_t i;

		for (i = 0; i < sizeof order / sizeof order[0]; i++)
			if (pressed & order[i])
				return order[i];
	}
	if (pressed & LW_NAV_MOVES) {
		n->repeat_move = first_move(pressed & LW_NAV_MOVES);
		n->repeat_at = now_ms + LW_NAV_REPEAT_DELAY_MS;
		return n->repeat_move;
	}
	if (n->repeat_move && (int32_t)(now_ms - n->repeat_at) >= 0) {
		n->repeat_at = now_ms + LW_NAV_REPEAT_MS;
		return n->repeat_move;
	}
	return 0;
}
