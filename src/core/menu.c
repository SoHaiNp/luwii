/* The HOME menu (#79): see menu.h. */
#include "core/menu.h"

#include <stdio.h>
#include <string.h>

#include "core/font_8x16.h"
#include "core/osd.h"
#include "core/ui.h"

/* The layout on a 640x480 screen (the prototype's). */
#define MARGIN_X 40
#define TOP_Y 32
#define ITEMS_Y 80
#define ITEM_W 250
#define ITEM_H 40
#define ITEM_GAP 4
#define ITEM_PAD 16
#define BOX_W 240
#define BOX_H 210
#define BOX_Y 120
#define BOX_BORDER 3
#define BOX_RADIUS 8
#define BOX_LINE_H 24
#define HEADING_Y 96
#define MESSAGE_Y 360

static const char *const names[LW_MENU_ITEMS] = { "Resume", "Achievements", "Reset", "Quit game" };

const char *lw_menu_item_name(enum lw_menu_item item)
{
	return item < LW_MENU_ITEMS ? names[item] : "?";
}

void lw_menu_open(struct lw_menu *m, const char *game, const struct lw_menu_status *status)
{
	char *dot;
	unsigned i;

	memset(m, 0, sizeof *m);
	lw_nav_init(&m->nav);
	m->selected = LW_MENU_RESUME;
	m->count = LW_MENU_ITEMS;
	for (i = 0; i < LW_MENU_ITEMS; i++)
		snprintf(m->items[i], sizeof m->items[i], "%s", names[i]);
	snprintf(m->title, sizeof m->title, "%s", game ? game : "");
	dot = strrchr(m->title, '.');
	if (dot && dot != m->title)
		*dot = '\0';
	if (status)
		m->status = *status;
	if (m->status.count > LW_MENU_STATUS_LINES)
		m->status.count = LW_MENU_STATUS_LINES;
}

/* The Achievements screen's items for on and logged_in. */
static void account_items(struct lw_menu *m, bool on, bool logged_in)
{
	snprintf(m->items[LW_ACCOUNT_TOGGLE], sizeof m->items[0], "Achievements: %s",
	         on ? "On" : "Off");
	snprintf(m->items[LW_ACCOUNT_LOGIN], sizeof m->items[0], "%s",
	         logged_in ? "Log out" : "Log in");
	m->count = on ? 2 : 1;
	if (m->selected >= m->count)
		m->selected = m->count - 1;
}

void lw_menu_open_account(struct lw_menu *m, bool on, bool logged_in,
                          const struct lw_menu_status *status)
{
	memset(m, 0, sizeof *m);
	lw_nav_init(&m->nav);
	m->account = true;
	m->selected = LW_ACCOUNT_TOGGLE;
	snprintf(m->title, sizeof m->title, "Achievements");
	account_items(m, on, logged_in);
	if (status)
		m->status = *status;
	if (m->status.count > LW_MENU_STATUS_LINES)
		m->status.count = LW_MENU_STATUS_LINES;
}

bool lw_menu_update_account(struct lw_menu *m, bool on, bool logged_in,
                            const struct lw_menu_status *status)
{
	struct lw_menu before = *m;

	account_items(m, on, logged_in);
	if (status) {
		m->status = *status;
		if (m->status.count > LW_MENU_STATUS_LINES)
			m->status.count = LW_MENU_STATUS_LINES;
	}
	return memcmp(before.items, m->items, sizeof m->items) != 0 ||
	       before.count != m->count || before.selected != m->selected ||
	       memcmp(&before.status, &m->status, sizeof m->status) != 0;
}

void lw_menu_set_message(struct lw_menu *m, const char *text, uint32_t color)
{
	snprintf(m->message, sizeof m->message, "%s", text ? text : "");
	m->message_color = color;
}

enum lw_menu_action lw_menu_input(struct lw_menu *m, unsigned buttons, uint32_t now_ms)
{
	switch (lw_nav_poll(&m->nav, buttons, now_ms)) {
	case LW_NAV_PICK:
		return LW_MENU_CHOSEN;
	case LW_NAV_BACK:
	case LW_NAV_HOME:
		return LW_MENU_BACK;
	case LW_NAV_UP:
		if (m->selected == 0)
			return LW_MENU_NONE;
		m->selected--;
		return LW_MENU_MOVED;
	case LW_NAV_DOWN:
		if (m->selected + 1 >= m->count)
			return LW_MENU_NONE;
		m->selected++;
		return LW_MENU_MOVED;
	default:
		return LW_MENU_NONE;
	}
}

/* The account's status: beside the HOME menu's Achievements item (where
 * the prototype shows a slot), or always on the Achievements screen. */
static void status_box(const struct lw_menu *m, uint32_t *px, size_t pitch, int w, int h, int s)
{
	int bx = w - (MARGIN_X + BOX_W) * s, max = (BOX_W - 2 * ITEM_PAD) / LW_FONT_W, n, y;
	unsigned i;

	if (!m->status.count)
		return;
	n = lw_ui_chars(m->status.lines[0]);
	if (n > BOX_W / LW_FONT_W)
		n = BOX_W / LW_FONT_W;
	lw_osd_text(px, pitch, w, h, bx + (BOX_W - n * LW_FONT_W) * s / 2, HEADING_Y * s, s,
	            m->status.lines[0], BOX_W / LW_FONT_W, LW_OSD_COLOR_TEXT);
	lw_ui_rounded(px, pitch, w, h, bx, BOX_Y * s, BOX_W * s, BOX_H * s, BOX_RADIUS * s,
	              BOX_BORDER * s, LW_UI_BOX_BG, LW_OSD_COLOR_TEXT);
	/* The other lines, centred in the box. */
	y = BOX_Y + (BOX_H - (int)(m->status.count - 1) * BOX_LINE_H) / 2 + (BOX_LINE_H - LW_FONT_H) / 2;
	for (i = 1; i < m->status.count; i++, y += BOX_LINE_H) {
		n = lw_ui_chars(m->status.lines[i]);
		if (n > max)
			n = max;
		lw_osd_text(px, pitch, w, h, bx + (BOX_W - n * LW_FONT_W) * s / 2, y * s, s,
		            m->status.lines[i], max, i == 1 ? LW_OSD_COLOR_TEXT : LW_UI_SOFT);
	}
}

void lw_menu_draw(const struct lw_menu *m, uint32_t *pixels, size_t pitch, int w, int h,
                  const char *clock)
{
	static const struct lw_ui_legend home_legend[] = { { { "A", NULL }, "Select" },
		                                           { { "B", "HOME" }, "Resume" } };
	static const struct lw_ui_legend account_legend[] = { { { "A", NULL }, "Select" },
		                                              { { "B", "HOME" }, "Back" } };
	int s = lw_osd_scale(w, h), cw = LW_FONT_W * s, room;
	int clock_n = clock ? lw_ui_chars(clock) : 0;
	unsigned i;

	lw_ui_fill(pixels, pitch, w, h, 0, 0, w, h, LW_UI_DIM);
	/* The game's name (or the screen's) and the clock. */
	room = (w - 2 * MARGIN_X * s - (clock_n ? (clock_n + 2) * cw : 0)) / cw;
	lw_osd_text(pixels, pitch, w, h, MARGIN_X * s, TOP_Y * s, s, m->title, room,
	            LW_OSD_COLOR_TEXT);
	if (clock_n)
		lw_osd_text(pixels, pitch, w, h, w - MARGIN_X * s - clock_n * cw, TOP_Y * s, s, clock,
		            clock_n, LW_OSD_COLOR_TEXT);
	/* The items. */
	for (i = 0; i < m->count && i < LW_MENU_ITEMS_MAX; i++) {
		int y = (ITEMS_Y + (int)i * (ITEM_H + ITEM_GAP)) * s;
		bool sel = i == m->selected;

		if (sel)
			lw_ui_rounded(pixels, pitch, w, h, MARGIN_X * s, y, ITEM_W * s, ITEM_H * s,
			              ITEM_H * s / 2, 0, LW_UI_ACCENT, LW_UI_ACCENT);
		lw_osd_text(pixels, pitch, w, h, (MARGIN_X + ITEM_PAD) * s,
		            y + (ITEM_H - LW_FONT_H) * s / 2, s, m->items[i],
		            (ITEM_W - 2 * ITEM_PAD) / LW_FONT_W, sel ? LW_UI_BLACK : LW_OSD_COLOR_TEXT);
	}
	if (m->account || m->selected == LW_MENU_ACHIEVEMENTS)
		status_box(m, pixels, pitch, w, h, s);
	if (m->message[0])
		lw_ui_text_centred(pixels, pitch, w, h, w / 2, MESSAGE_Y * s, s, m->message,
		                   (w / s - 2 * MARGIN_X) / LW_FONT_W, m->message_color);
	lw_ui_legend(pixels, pitch, w, h, s, m->account ? account_legend : home_legend, 2);
}
