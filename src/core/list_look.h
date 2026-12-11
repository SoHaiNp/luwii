/* How the game list shows its games (#16): the options the maintainer
 * chose to keep for the player (2026-12-11), from luwii/settings.cfg until
 * the settings screen (#129):
 *
 *   list.layout=carousel|grid4|grid5|grid6|list
 *   list.names=each|selected      a name under each cover, or the selected one's only
 *   list.no_cover=name|console    a game without a cover: a box with its name, or the console's
 *   list.highlight=dim|frame      the selected cover's gold frame, the others dimmed or not
 *
 * The defaults are the first of each. Pure C, no allocation.
 */
#ifndef LUWII_CORE_LIST_LOOK_H
#define LUWII_CORE_LIST_LOOK_H

#include <stdbool.h>
#include <stddef.h>

enum lw_list_layout {
	LW_LAYOUT_CAROUSEL, /* one large cover in the middle, two smaller on each side */
	LW_LAYOUT_GRID4,    /* 4 x 2 covers */
	LW_LAYOUT_GRID5,    /* 5 x 2 */
	LW_LAYOUT_GRID6,    /* 6 x 3 */
	LW_LAYOUT_LIST,     /* the names, and the selected game's cover on the right */
	LW_LAYOUT_COUNT
};

struct lw_list_look {
	enum lw_list_layout layout;
	bool names_each;    /* a name under each cover (else the selected one's only) */
	bool no_cover_name; /* a game without a cover: its name in the box (else the console's) */
	bool dim_others;    /* the covers not selected dimmed */
};

void lw_list_look_defaults(struct lw_list_look *look);

/* The settings' words: "carousel", "each", "name", "dim" and the others. */
const char *lw_list_layout_name(enum lw_list_layout layout);
/* A list.* line's key and value (both NUL-free spans): true if it was one
 * of them with a known value, set in look. */
bool lw_list_look_set(struct lw_list_look *look, const char *key, size_t key_len,
                      const char *value, size_t value_len);

#endif
