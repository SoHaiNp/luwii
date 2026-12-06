/* The on-screen keyboard of the RetroAchievements login (#80): a user name
 * and a password typed with the controller, in the look of the HOME menu
 * (core/ui.h), decided 2026-12-06 from an HTML preview.
 *
 *   lw_keyboard_open(&k, user)          user: a name to start with, or NULL
 *   each refresh:
 *     switch (lw_keyboard_input(&k, buttons, now_ms)) ...  (core/nav.h buttons)
 *     if it changed (or the cursor blinks), lw_keyboard_draw(...)
 *   on LW_KEYBOARD_SUBMIT: log in with k.user and k.password, showing
 *     lw_keyboard_set_busy; then lw_keyboard_wipe_password, and a message
 *   lw_keyboard_close(&k)               wipes both fields
 *
 * The screen: the two fields (User, Password: the password shows as dots
 * only), a message line, a QWERTY keyboard of 4 rows (digits, then letters
 * with - _ . @; a symbols page with the 32 ASCII symbols), a row of Shift,
 * #+= (symbols), Space, Erase and Done, and the legend. Opaque (a dark
 * panel): the game behind would only get in the way of the text.
 *
 * Moving: the D-pad over the keys, left and right wrapping around within
 * the row; up from the top row reaches the fields (the one reached is
 * where the keys type). A types the key (or, on a field, goes back to the
 * keys), B erases, + is Done (from the user name to the password; on the
 * password, submit), - or L is Shift (the next letter in capitals), R the
 * symbols page (and back), X a space, HOME cancels. + and - act when released, and only if nothing
 * else was pressed meanwhile: on the GameCube controller, + is Start and -
 * is Z, and Start + Z held is its HOME, which must not type or submit.
 *
 * The password is never drawn, logged or kept: lw_keyboard_wipe_password
 * and lw_keyboard_close clear it. Pure C, unit tested
 * (tests/unit/test_menu.c).
 */
#ifndef LUWII_CORE_KEYBOARD_H
#define LUWII_CORE_KEYBOARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/nav.h"

#define LW_KEYBOARD_USER_MAX 32     /* characters of a user name */
#define LW_KEYBOARD_PASSWORD_MAX 64 /* characters of a password */
#define LW_KEYBOARD_COLS 10
#define LW_KEYBOARD_ROWS 4          /* of characters; then the special row */
#define LW_KEYBOARD_MESSAGE_MAX 64

enum lw_keyboard_field { LW_KEYBOARD_USER, LW_KEYBOARD_PASSWORD };

/* Where the cursor is: a field, the keys, or the special row. */
enum {
	LW_KEYBOARD_ROW_USER = -2,
	LW_KEYBOARD_ROW_PASSWORD = -1,
	LW_KEYBOARD_ROW_SPECIAL = LW_KEYBOARD_ROWS
};

/* The special row's keys, each two columns wide. */
enum lw_keyboard_special {
	LW_KEYBOARD_SHIFT,
	LW_KEYBOARD_SYMBOLS,
	LW_KEYBOARD_SPACE,
	LW_KEYBOARD_ERASE,
	LW_KEYBOARD_DONE
};

enum lw_keyboard_action {
	LW_KEYBOARD_NONE,    /* nothing changed */
	LW_KEYBOARD_CHANGED, /* draw again */
	LW_KEYBOARD_SUBMIT,  /* both fields typed, Done on the password: log in */
	LW_KEYBOARD_CANCEL   /* HOME */
};

struct lw_keyboard {
	struct lw_nav nav;
	char user[LW_KEYBOARD_USER_MAX + 1];
	char password[LW_KEYBOARD_PASSWORD_MAX + 1];
	size_t user_len, password_len;
	enum lw_keyboard_field field; /* where the keys type */
	int row, col;                 /* the cursor; col 0..9 (the special row: col / 2) */
	bool shift, symbols;
	bool busy;                    /* logging in: no input */
	unsigned armed;               /* LW_NAV_PLUS or LW_NAV_MINUS pressed alone, held */
	char message[LW_KEYBOARD_MESSAGE_MAX];
	uint32_t message_color;
};

/* user: a name to start with (the last account's), or NULL. Starts on the
 * password if a name is given, else on the user name; the cursor on q. */
void lw_keyboard_open(struct lw_keyboard *k, const char *user);

enum lw_keyboard_action lw_keyboard_input(struct lw_keyboard *k, unsigned buttons,
                                          uint32_t now_ms);

/* The character under the cursor, or 0 (a field, the special row). */
char lw_keyboard_key(const struct lw_keyboard *k, int row, int col);

/* The message line ("" for none), in color (core/ui.h). */
void lw_keyboard_set_message(struct lw_keyboard *k, const char *text, uint32_t color);
/* While logging in: no input but HOME (LW_KEYBOARD_CANCEL: the caller
 * gives the login up), no cursor, and the message (e.g. "Logging in as
 * X..."). */
void lw_keyboard_set_busy(struct lw_keyboard *k, bool busy, const char *text, uint32_t color);

void lw_keyboard_wipe_password(struct lw_keyboard *k);
void lw_keyboard_close(struct lw_keyboard *k);

/* The whole screen: w x h ARGB8888, pitch values per row. clock: "HH:MM"
 * or NULL. cursor: the blinking cursor's "on" half. */
void lw_keyboard_draw(const struct lw_keyboard *k, uint32_t *pixels, size_t pitch, int w, int h,
                      const char *clock, bool cursor);

#endif
