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
#define HOME_MESSAGE_Y 392 /* below the slot's date */
#define DOTS_Y 346         /* the slots' dots: their centres */
#define DOT_R 4
#define DOT_STEP 16
#define DATE_Y 360
#define PICTURE_MARGIN 6   /* between the box's edge and the picture */
#define DOT_OFF 0xFF666666u

static const char *const names[LW_MENU_ITEMS] = { "Resume",       "Save state", "Load state",
	                                           "Achievements", "Reset",      "Quit game" };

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

void lw_menu_set_slots(struct lw_menu *m, unsigned count, unsigned current)
{
	m->slots = count > LW_MENU_SLOTS_MAX ? LW_MENU_SLOTS_MAX : count;
	m->slot = m->slots && current < m->slots ? current : 0;
	memset(&m->shown, 0, sizeof m->shown);
}

void lw_menu_slot_shown(struct lw_menu *m, const struct lw_menu_slot *slot)
{
	m->shown = *slot;
	m->shown.date[sizeof m->shown.date - 1] = '\0';
}

/* Save state or Load state is selected (the slot box shows). */
static bool on_slots(const struct lw_menu *m)
{
	return !m->account && m->slots &&
	       (m->selected == LW_MENU_SAVE_STATE || m->selected == LW_MENU_LOAD_STATE);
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
	unsigned move = lw_nav_poll(&m->nav, buttons, now_ms);

	switch (move) {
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
	case LW_NAV_LEFT:
	case LW_NAV_RIGHT:
		if (!on_slots(m) || m->slots < 2)
			return LW_MENU_NONE;
		/* Round, as the prototype's. */
		m->slot = (m->slot + (move == LW_NAV_RIGHT ? 1 : m->slots - 1)) % m->slots;
		return LW_MENU_SLOT;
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

/* The current save state slot (#103): "< Slot N >", the box with the
 * moment's picture in its shape (or "Empty"), the dots, the date. */
static void slot_box(const struct lw_menu *m, uint32_t *px, size_t pitch, int w, int h, int s)
{
	const struct lw_menu_slot *v = &m->shown;
	int bx = w - (MARGIN_X + BOX_W) * s, cx = bx + BOX_W * s / 2, max = BOX_W / LW_FONT_W;
	char heading[32];
	unsigned i;

	snprintf(heading, sizeof heading, "< Slot %u >", m->slot + 1);
	lw_ui_text_centred(px, pitch, w, h, cx, HEADING_Y * s, s, heading, max, LW_OSD_COLOR_TEXT);
	lw_ui_rounded(px, pitch, w, h, bx, BOX_Y * s, BOX_W * s, BOX_H * s, BOX_RADIUS * s,
	              BOX_BORDER * s, LW_UI_BOX_BG, LW_OSD_COLOR_TEXT);
	if (v->used && v->picture && v->width && v->height) {
		/* As large as fits inside the border, in the picture's shape;
		 * nearest pixel (the game's own look). */
		double aspect = v->aspect > 0 ? v->aspect : (double)v->width / v->height;
		int room_w = (BOX_W - 2 * PICTURE_MARGIN) * s, room_h = (BOX_H - 2 * PICTURE_MARGIN) * s;
		int pw = room_w, ph = (int)(room_w / aspect + 0.5), x, y, x0, y0;

		if (ph > room_h) {
			ph = room_h;
			pw = (int)(room_h * aspect + 0.5);
		}
		x0 = cx - pw / 2;
		y0 = BOX_Y * s + (BOX_H * s - ph) / 2;
		for (y = 0; y < ph; y++) {
			const uint32_t *row = v->picture + (size_t)((unsigned)y * v->height / (unsigned)ph) *
			                                       v->width;

			if (y0 + y < 0 || y0 + y >= h)
				continue;
			for (x = 0; x < pw; x++)
				if (x0 + x >= 0 && x0 + x < w)
					px[(size_t)(y0 + y) * pitch + (size_t)(x0 + x)] =
					        row[(unsigned)x * v->width / (unsigned)pw] | 0xFF000000u;
		}
	} else {
		lw_ui_text_centred(px, pitch, w, h, cx, (BOX_Y + (BOX_H - LW_FONT_H) / 2) * s, s,
		                   v->used ? "No picture" : "Empty", max, LW_UI_SOFT);
	}
	/* The dots, centred under the box. */
	for (i = 0; i < m->slots; i++) {
		int dx = cx + ((int)(2 * i) - (int)(m->slots - 1)) * DOT_STEP * s / 2;

		lw_ui_rounded(px, pitch, w, h, dx - DOT_R * s, DOTS_Y * s - DOT_R * s, 2 * DOT_R * s,
		              2 * DOT_R * s, DOT_R * s, 0, i == m->slot ? LW_UI_ACCENT : DOT_OFF,
		              i == m->slot ? LW_UI_ACCENT : DOT_OFF);
	}
	if (v->used && v->date[0])
		lw_ui_text_centred(px, pitch, w, h, cx, DATE_Y * s, s, v->date, max, LW_UI_SOFT);
}

void lw_menu_draw(const struct lw_menu *m, uint32_t *pixels, size_t pitch, int w, int h,
                  const char *clock)
{
	static const struct lw_ui_legend home_legend[] = { { { "A", NULL }, "Select" },
		                                           { { "B", "HOME" }, "Resume" },
		                                           { { "<", ">" }, "Slot" } };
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
	if (on_slots(m))
		slot_box(m, pixels, pitch, w, h, s);
	else if (m->account || m->selected == LW_MENU_ACHIEVEMENTS)
		status_box(m, pixels, pitch, w, h, s);
	if (m->message[0])
		lw_ui_text_centred(pixels, pitch, w, h, w / 2,
		                   (m->account ? MESSAGE_Y : HOME_MESSAGE_Y) * s, s, m->message,
		                   (w / s - 2 * MARGIN_X) / LW_FONT_W, m->message_color);
	if (m->account)
		lw_ui_legend(pixels, pitch, w, h, s, account_legend, 2);
	else
		lw_ui_legend(pixels, pitch, w, h, s, home_legend, on_slots(m) && m->slots > 1 ? 3 : 2);
}
