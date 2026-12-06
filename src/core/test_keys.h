/* Scripted button presses for tests (--test-list, --test-menu): words
 * separated by commas, e.g. "held-a,down,down,a", pressed in turn as
 * core/nav.h buttons. A value may hold several scripts separated by '|',
 * one for each time the screen shows (the game list after a "Quit game":
 * "a|down,a").
 *
 * Words: up, down, left, right, a (PICK), b (BACK), plus, minus, l, r, x and home
 * (LW_TEST_KEY_HOME: the platform presses its HOME button, as a player
 * would: in a menu that is BACK, in the game list the way out). A first
 * "held-a" holds A from the first refresh (as the A that started the
 * program from the Homebrew Channel), released before the first key, so
 * that the first key is a new press; "held-a" alone is refused (it could
 * never pick).
 *
 * Timing, in refreshes of the screen from when it shows: nothing until
 * LW_TEST_KEYS_START, then each key held LW_TEST_KEYS_HOLD refreshes and
 * released as long. Pure C, unit tested (tests/unit/test_menu.c).
 */
#ifndef LUWII_CORE_TEST_KEYS_H
#define LUWII_CORE_TEST_KEYS_H

#include <stdbool.h>
#include <stddef.h>

#define LW_TEST_KEYS_MAX 128
#define LW_TEST_KEYS_START 20
#define LW_TEST_KEYS_HOLD 4
#define LW_TEST_KEY_HOME (1u << 15) /* beside core/nav.h's buttons */

struct lw_test_keys {
	unsigned keys[LW_TEST_KEYS_MAX];
	size_t n;
	bool held_a;
};

/* The which-th script (from 0) of spec. false if it has none, or if that
 * script has an unknown word or too many. */
bool lw_test_keys_parse(const char *spec, unsigned which, struct lw_test_keys *out);

/* Every script of spec parses (at least one). */
bool lw_test_keys_valid(const char *spec);

/* The buttons held at this refresh (0 before, between and after the keys). */
unsigned lw_test_keys_buttons(const struct lw_test_keys *t, unsigned refresh);
/* The key first pressed at this refresh, or 0 (for a HOME the platform
 * presses for LW_TEST_KEYS_HOLD polls). */
unsigned lw_test_keys_pressed(const struct lw_test_keys *t, unsigned refresh);

/* The refresh at which every key has been pressed and released. */
unsigned lw_test_keys_end(const struct lw_test_keys *t);

#endif
