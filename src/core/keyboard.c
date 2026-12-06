/* The on-screen keyboard of the RetroAchievements login: see keyboard.h. */
#include "core/keyboard.h"

#include <stdio.h>
#include <string.h>

#include "core/font_8x16.h"
#include "core/osd.h"
#include "core/ui.h"

/* The layout on a 640x480 screen (the preview's). */
#define MARGIN_X 40
#define TOP_Y 32
#define FIELD_Y 68
#define FIELD_STEP 38
#define FIELD_X 152
#define FIELD_W 448
#define FIELD_H 28
#define FIELD_PAD 10
#define FIELD_GREY 0xFF666666u
#define MESSAGE_Y 150
#define KEYS_X 62
#define KEYS_Y 184
#define KEY_W 48
#define KEY_GAP 4
#define KEY_H 28
#define KEY_STEP 32
#define DOT 6

/* The pages: letters (Shift: capitals) and symbols. Rows may be shorter
 * than LW_KEYBOARD_COLS. */
static const char *const lower[LW_KEYBOARD_ROWS] = { "1234567890", "qwertyuiop", "asdfghjkl-",
	                                             "zxcvbnm_.@" };
static const char *const upper[LW_KEYBOARD_ROWS] = { "1234567890", "QWERTYUIOP", "ASDFGHJKL-",
	                                             "ZXCVBNM_.@" };
static const char *const symbols[LW_KEYBOARD_ROWS] = { "!@#$%^&*()", "-_=+[]{};:",
	                                               "'\"\\|,.<>/?", "`~" };
static const char *const special[] = { "Shift", "#+=", "Space", "Erase", "Done" };

/* A wipe the compiler keeps. */
static void wipe(void *p, size_t n)
{
	volatile unsigned char *b = p;

	while (n--)
		*b++ = 0;
}

static const char *row_keys(const struct lw_keyboard *k, int row)
{
	if (row < 0 || row >= LW_KEYBOARD_ROWS)
		return "";
	return k->symbols ? symbols[row] : (k->shift ? upper[row] : lower[row]);
}

char lw_keyboard_key(const struct lw_keyboard *k, int row, int col)
{
	const char *keys = row_keys(k, row);

	return col >= 0 && (size_t)col < strlen(keys) ? keys[col] : 0;
}

void lw_keyboard_set_message(struct lw_keyboard *k, const char *text, uint32_t color)
{
	snprintf(k->message, sizeof k->message, "%s", text ? text : "");
	k->message_color = color;
}

void lw_keyboard_set_busy(struct lw_keyboard *k, bool busy, const char *text, uint32_t color)
{
	k->busy = busy;
	lw_keyboard_set_message(k, text, color);
}

void lw_keyboard_wipe_password(struct lw_keyboard *k)
{
	wipe(k->password, sizeof k->password);
	k->password_len = 0;
}

void lw_keyboard_close(struct lw_keyboard *k)
{
	lw_keyboard_wipe_password(k);
	wipe(k->user, sizeof k->user);
	k->user_len = 0;
}

void lw_keyboard_open(struct lw_keyboard *k, const char *user)
{
	memset(k, 0, sizeof *k);
	lw_nav_init(&k->nav);
	if (user && *user) {
		snprintf(k->user, sizeof k->user, "%s", user);
		k->user_len = strlen(k->user);
		k->field = LW_KEYBOARD_PASSWORD;
	}
	k->row = 1;
	k->col = 0;
}

static void type(struct lw_keyboard *k, char c)
{
	if (k->field == LW_KEYBOARD_USER) {
		if (k->user_len < LW_KEYBOARD_USER_MAX)
			k->user[k->user_len++] = c;
	} else if (k->password_len < LW_KEYBOARD_PASSWORD_MAX) {
		k->password[k->password_len++] = c;
	}
	if (k->shift && !k->symbols)
		k->shift = false; /* one capital */
	k->message[0] = '\0';
}

static void erase(struct lw_keyboard *k)
{
	if (k->field == LW_KEYBOARD_USER) {
		if (k->user_len)
			k->user[--k->user_len] = '\0';
	} else if (k->password_len) {
		k->password[--k->password_len] = '\0';
	}
	k->message[0] = '\0';
}

static enum lw_keyboard_action done(struct lw_keyboard *k)
{
	if (!k->user_len) {
		k->field = LW_KEYBOARD_USER;
		lw_keyboard_set_message(k, "Type your user name first.", LW_UI_GOLD);
		return LW_KEYBOARD_CHANGED;
	}
	if (k->field == LW_KEYBOARD_USER) {
		k->field = LW_KEYBOARD_PASSWORD;
		k->message[0] = '\0';
		return LW_KEYBOARD_CHANGED;
	}
	if (!k->password_len) {
		lw_keyboard_set_message(k, "Type your password.", LW_UI_GOLD);
		return LW_KEYBOARD_CHANGED;
	}
	k->message[0] = '\0';
	return LW_KEYBOARD_SUBMIT;
}

static void toggle_shift(struct lw_keyboard *k)
{
	k->shift = !k->shift;
	k->symbols = false;
}

/* The last column of a row of keys (0 for an empty one). */
static int last_col(const struct lw_keyboard *k, int row)
{
	size_t n = strlen(row_keys(k, row));

	return n ? (int)n - 1 : 0;
}

static void toggle_symbols(struct lw_keyboard *k)
{
	k->symbols = !k->symbols;
	k->shift = false;
	if (k->row >= 0 && k->row < LW_KEYBOARD_ROWS && k->col > last_col(k, k->row))
		k->col = last_col(k, k->row); /* a shorter row of the other page */
}

static enum lw_keyboard_action press_a(struct lw_keyboard *k)
{
	char c;

	if (k->row < 0) { /* a field: back to the keys */
		k->row = 0;
		return LW_KEYBOARD_CHANGED;
	}
	if (k->row < LW_KEYBOARD_ROWS) {
		c = lw_keyboard_key(k, k->row, k->col);
		if (c)
			type(k, c);
		return LW_KEYBOARD_CHANGED;
	}
	switch (k->col / 2) {
	case LW_KEYBOARD_SHIFT:
		toggle_shift(k);
		break;
	case LW_KEYBOARD_SYMBOLS:
		toggle_symbols(k);
		break;
	case LW_KEYBOARD_SPACE:
		type(k, ' ');
		break;
	case LW_KEYBOARD_ERASE:
		erase(k);
		break;
	default:
		return done(k);
	}
	return LW_KEYBOARD_CHANGED;
}


static enum lw_keyboard_action move(struct lw_keyboard *k, unsigned ev)
{
	switch (ev) {
	case LW_NAV_UP:
		if (k->row == LW_KEYBOARD_ROW_USER)
			return LW_KEYBOARD_NONE;
		k->row--;
		break;
	case LW_NAV_DOWN:
		if (k->row == LW_KEYBOARD_ROW_SPECIAL)
			return LW_KEYBOARD_NONE;
		k->row++;
		break;
	/* Left and right wrap around within the row, as most on-screen
	 * keyboards do (Luiz, 07-12-2026). */
	case LW_NAV_LEFT:
		if (k->row < 0)
			return LW_KEYBOARD_NONE;
		if (k->row == LW_KEYBOARD_ROW_SPECIAL)
			k->col = k->col / 2 <= 0 ? 2 * LW_KEYBOARD_DONE : (k->col / 2 - 1) * 2;
		else
			k->col = k->col <= 0 ? last_col(k, k->row) : k->col - 1;
		break;
	case LW_NAV_RIGHT:
		if (k->row < 0)
			return LW_KEYBOARD_NONE;
		if (k->row == LW_KEYBOARD_ROW_SPECIAL)
			k->col = k->col / 2 >= LW_KEYBOARD_DONE ? 0 : (k->col / 2 + 1) * 2;
		else
			k->col = k->col >= last_col(k, k->row) ? 0 : k->col + 1;
		break;
	default:
		return LW_KEYBOARD_NONE;
	}
	if (k->row < 0)
		k->field = k->row == LW_KEYBOARD_ROW_USER ? LW_KEYBOARD_USER : LW_KEYBOARD_PASSWORD;
	else if (k->row < LW_KEYBOARD_ROWS && k->col > last_col(k, k->row))
		k->col = last_col(k, k->row);
	return LW_KEYBOARD_CHANGED;
}

enum lw_keyboard_action lw_keyboard_input(struct lw_keyboard *k, unsigned buttons,
                                          uint32_t now_ms)
{
	unsigned before = k->nav.held, ev = lw_nav_poll(&k->nav, buttons, now_ms);
	unsigned released;

	if (k->busy) /* only HOME: give the login up */
		return ev == LW_NAV_HOME ? LW_KEYBOARD_CANCEL : LW_KEYBOARD_NONE;
	/* + and -: on release, if nothing else was pressed while held. */
	if (ev == LW_NAV_PLUS || ev == LW_NAV_MINUS) {
		k->armed = buttons & ~ev & (LW_NAV_PRESSES | LW_NAV_MOVES) ? 0 : ev;
		return LW_KEYBOARD_NONE;
	}
	if (ev)
		k->armed = 0;
	released = k->armed & before & ~buttons;
	if (released) {
		k->armed = 0;
		if (buttons & (LW_NAV_PRESSES | LW_NAV_MOVES))
			return LW_KEYBOARD_NONE; /* another button came with the release */
		if (released == LW_NAV_PLUS)
			return done(k);
		toggle_shift(k);
		return LW_KEYBOARD_CHANGED;
	}
	switch (ev) {
	case LW_NAV_PICK:
		return press_a(k);
	case LW_NAV_BACK:
		erase(k);
		return LW_KEYBOARD_CHANGED;
	case LW_NAV_HOME:
		return LW_KEYBOARD_CANCEL;
	case LW_NAV_L: /* shortcuts: wherever the cursor is */
		toggle_shift(k);
		return LW_KEYBOARD_CHANGED;
	case LW_NAV_R:
		toggle_symbols(k);
		return LW_KEYBOARD_CHANGED;
	case LW_NAV_X:
		if (k->row < 0)
			k->row = 0; /* as A on a field: the keys type */
		type(k, ' ');
		return LW_KEYBOARD_CHANGED;
	default:
		return move(k, ev);
	}
}

/* ---- drawing ------------------------------------------------------------ */

static void field(const struct lw_keyboard *k, uint32_t *px, size_t pitch, int w, int h, int s,
                  int i)
{
	static const char *const labels[] = { "User", "Password" };
	int y = (FIELD_Y + i * FIELD_STEP) * s, tx = (FIELD_X + FIELD_PAD) * s;
	int ty = y + (FIELD_H - LW_FONT_H) * s / 2, room = (FIELD_W - 2 * FIELD_PAD) / LW_FONT_W - 1;
	bool active = (int)k->field == i, at = k->row == LW_KEYBOARD_ROW_USER + i;
	int border = at ? 3 : 2, n, d;
	uint32_t edge = at ? LW_UI_ACCENT : (active ? LW_UI_TEXT : FIELD_GREY);

	lw_osd_text(px, pitch, w, h, MARGIN_X * s, ty, s, labels[i], 16,
	            active ? LW_UI_TEXT : LW_UI_SOFT);
	lw_ui_fill(px, pitch, w, h, FIELD_X * s, y, (FIELD_X + FIELD_W) * s, y + FIELD_H * s,
	           LW_UI_BLACK);
	lw_ui_fill(px, pitch, w, h, FIELD_X * s, y, (FIELD_X + FIELD_W) * s, y + border * s, edge);
	lw_ui_fill(px, pitch, w, h, FIELD_X * s, y + (FIELD_H - border) * s, (FIELD_X + FIELD_W) * s,
	           y + FIELD_H * s, edge);
	lw_ui_fill(px, pitch, w, h, FIELD_X * s, y, (FIELD_X + border) * s, y + FIELD_H * s, edge);
	lw_ui_fill(px, pitch, w, h, (FIELD_X + FIELD_W - border) * s, y, (FIELD_X + FIELD_W) * s,
	           y + FIELD_H * s, edge);
	if (i == LW_KEYBOARD_USER) {
		/* The end of a long name, which is where the typing is. */
		const char *text = k->user + (k->user_len > (size_t)room ? k->user_len - room : 0);

		lw_osd_text(px, pitch, w, h, tx, ty, s, text, room, LW_UI_TEXT);
	} else {
		n = k->password_len > (size_t)room ? room : (int)k->password_len;
		for (d = 0; d < n; d++)
			lw_ui_rounded(px, pitch, w, h, tx + (d * LW_FONT_W + 1) * s,
			              y + (FIELD_H - DOT) * s / 2, DOT * s, DOT * s, DOT * s / 2, 0,
			              LW_UI_TEXT, LW_UI_TEXT);
	}
}

static void key_pill(uint32_t *px, size_t pitch, int w, int h, int s, int x, int y, int kw,
                     const char *label, bool selected, bool lit)
{
	uint32_t bg = selected ? LW_UI_ACCENT : (lit ? LW_UI_GOLD : LW_UI_KEY);

	lw_ui_rounded(px, pitch, w, h, x * s, y * s, kw * s, KEY_H * s, KEY_H * s / 2, 0, bg, bg);
	lw_ui_text_centred(px, pitch, w, h, (x * 2 + kw) * s / 2, (y + (KEY_H - LW_FONT_H) / 2) * s, s,
	                   label, 8, selected || lit ? LW_UI_BLACK : LW_UI_TEXT);
}

void lw_keyboard_draw(const struct lw_keyboard *k, uint32_t *pixels, size_t pitch, int w, int h,
                      const char *clock, bool cursor)
{
	static const struct lw_ui_legend legend[] = {
		{ { "A", NULL }, "Type" }, { { "B", NULL }, "Erase" }, { { "+", NULL }, "Done" },
		{ { "HOME", NULL }, "Cancel" },
	};
	/* The shortcuts, in the Classic Controller's names (the sideways Wii
	 * Remote: B is R, A is X). */
	static const struct lw_ui_legend shortcuts[] = {
		{ { "-", "L" }, "Shift" }, { { "R", NULL }, "Symbols" }, { { "X", NULL }, "Space" },
	};
	int s = lw_osd_scale(w, h), cw = LW_FONT_W * s, clock_n = clock ? lw_ui_chars(clock) : 0;
	int r, c, i;

	lw_ui_fill(pixels, pitch, w, h, 0, 0, w, h, LW_UI_PANEL);
	lw_osd_text(pixels, pitch, w, h, MARGIN_X * s, TOP_Y * s, s, "Log in to RetroAchievements",
	            40, LW_UI_TEXT);
	if (clock_n)
		lw_osd_text(pixels, pitch, w, h, w - MARGIN_X * s - clock_n * cw, TOP_Y * s, s, clock,
		            clock_n, LW_UI_TEXT);
	for (i = 0; i < 2; i++)
		field(k, pixels, pitch, w, h, s, i);
	if (cursor && !k->busy) { /* after the text, or after the dots */
		int room = (FIELD_W - 2 * FIELD_PAD) / LW_FONT_W - 1;
		size_t len = k->field == LW_KEYBOARD_USER ? k->user_len : k->password_len;
		int n = len > (size_t)room ? room : (int)len;
		int y = (FIELD_Y + (int)k->field * FIELD_STEP) * s + (FIELD_H - LW_FONT_H) * s / 2;

		lw_osd_text(pixels, pitch, w, h, (FIELD_X + FIELD_PAD + n * LW_FONT_W) * s, y, s, "_",
		            1, LW_UI_TEXT);
	}
	if (k->message[0])
		lw_ui_text_centred(pixels, pitch, w, h, w / 2, MESSAGE_Y * s, s, k->message,
		                   (w / s - 2 * MARGIN_X) / LW_FONT_W, k->message_color);
	for (r = 0; r < LW_KEYBOARD_ROWS; r++) {
		const char *keys = row_keys(k, r);

		for (c = 0; keys[c]; c++) {
			char label[2] = { keys[c], '\0' };

			key_pill(pixels, pitch, w, h, s, KEYS_X + c * (KEY_W + KEY_GAP),
			         KEYS_Y + r * KEY_STEP, KEY_W, label,
			         !k->busy && k->row == r && k->col == c, false);
		}
	}
	for (i = 0; i <= LW_KEYBOARD_DONE; i++) {
		bool lit = (i == LW_KEYBOARD_SHIFT && k->shift) || (i == LW_KEYBOARD_SYMBOLS && k->symbols);

		key_pill(pixels, pitch, w, h, s, KEYS_X + i * 2 * (KEY_W + KEY_GAP),
		         KEYS_Y + LW_KEYBOARD_ROWS * KEY_STEP, 2 * KEY_W + KEY_GAP,
		         i == LW_KEYBOARD_SYMBOLS && k->symbols ? "abc" : special[i],
		         !k->busy && k->row == LW_KEYBOARD_ROW_SPECIAL && k->col / 2 == i, lit);
	}
	lw_ui_legend_row(pixels, pitch, w, h, s, shortcuts, sizeof shortcuts / sizeof shortcuts[0], 1);
	lw_ui_legend(pixels, pitch, w, h, s, legend, sizeof legend / sizeof legend[0]);
}
