#include "core/crash.h"

#include "core/font_8x16.h"
#include "core/log.h"
#include "core/osd.h"

#define COLOR_DIM 0xFF7A6A5Au /* the consoles screen's, for lesser text */

/* ---- text, without stdio -------------------------------------------- */

struct out {
	char *p;
	size_t size, len;
};

static void put_n(struct out *o, const char *s, size_t max)
{
	size_t i;

	for (i = 0; i < max && s[i]; i++)
		if (o->len + 1 < o->size)
			o->p[o->len++] = s[i];
	o->p[o->len] = '\0';
}

static void put(struct out *o, const char *s)
{
	put_n(o, s ? s : "", (size_t)-1);
}

static void put_hex(struct out *o, uint64_t v, unsigned digits)
{
	static const char hex[] = "0123456789ABCDEF";
	char buf[17];
	unsigned i;

	if (digits == 0 || digits > 16)
		digits = 16;
	for (i = 0; i < digits; i++)
		buf[digits - 1 - i] = hex[(v >> (4 * i)) & 0xF];
	buf[digits] = '\0';
	put(o, buf);
}

static const char *reg_named(const struct lw_crash *c, const char *name, uint64_t *v)
{
	size_t i, k;

	for (i = 0; i < c->n_regs; i++) {
		const char *n = c->regs[i].name;

		for (k = 0; n[k] && n[k] == name[k]; k++)
			;
		if (!n[k] && !name[k]) {
			*v = c->regs[i].value;
			return n;
		}
	}
	return NULL;
}

void lw_crash_add_reg(struct lw_crash *c, const char *name, uint64_t value)
{
	if (c->n_regs < LW_CRASH_REGS_MAX) {
		c->regs[c->n_regs].name = name;
		c->regs[c->n_regs].value = value;
		c->n_regs++;
	}
}

static void field(struct out *o, const char *name, const char *value)
{
	if (!value || !value[0])
		return;
	put(o, name);
	put(o, ": ");
	put(o, value);
	put(o, "\n");
}

static void field_hex(struct out *o, const char *name, uint64_t v, unsigned digits)
{
	put(o, name);
	put(o, ": ");
	put_hex(o, v, digits);
	put(o, "\n");
}

size_t lw_crash_report(char *out, size_t size, const struct lw_crash *c)
{
	struct out o = { out, size, 0 };
	size_t i, n;

	out[0] = '\0';
	put(&o, "LuWii stopped working: a crash report (tools/symbolize.py turns its\n"
	        "addresses into functions and lines, with the .elf of this build)\n");
	field(&o, "version", c->version);
	field(&o, "build", c->build);
	field(&o, "platform", c->platform);
	field(&o, "core", c->core);
	field(&o, "what", c->what);
	field(&o, "thread", c->thread);
	if (c->has_address)
		field_hex(&o, "address", c->address, c->digits);
	field_hex(&o, "pc", c->pc, c->digits);
	if (c->has_base)
		field_hex(&o, "base", c->base, c->digits);
	put(&o, "stack:");
	for (i = 0; i < c->n_stack; i++) {
		put(&o, " ");
		put_hex(&o, c->stack[i], c->digits);
	}
	put(&o, "\nregisters:\n");
	for (i = 0; i < c->n_regs; i++) {
		size_t len = 0;

		while (c->regs[i].name[len])
			len++;
		put(&o, "  ");
		put(&o, c->regs[i].name);
		put_n(&o, "     ", len < 5 ? 5 - len : 1);
		put_hex(&o, c->regs[i].value, c->digits);
		if (i % 4 == 3 || i + 1 == c->n_regs)
			put(&o, "\n");
	}
	n = lw_log_recent_count();
	put(&o, "last log lines, oldest first:\n");
	for (i = 0; i < n; i++) {
		const char *line = lw_log_recent(i);
		size_t len = 0;

		if (!line)
			break;
		/* Read without the lock: never past the line's room. */
		while (len < LW_LOG_RECENT_WIDTH && line[len] && line[len] != '\n')
			len++;
		put(&o, "  ");
		put_n(&o, line, len);
		put(&o, "\n");
	}
	put(&o, "end of the report\n");
	return o.len;
}

/* ---- the screen ------------------------------------------------------ */

#define MARGIN_X 40 /* the CRT's safe area, as the list's */
#define TITLE_Y 32
#define RULE_Y 56
#define RULE_H 2
#define TEXT_Y 82
#define LINE_H 24
#define GAP 8
#define TECH_Y 300
#define TECH_H 18
#define FOOTER_Y 432

void lw_crash_screen_init(struct lw_crash_screen *s, const struct lw_crash *c, const char *path)
{
	struct out o;
	uint64_t lr;
	size_t i;

	s->saved = LW_CRASH_SAVING;
	s->home = true;
	s->usb = false;
	o.p = s->path;
	o.size = sizeof s->path;
	o.len = 0;
	s->path[0] = '\0';
	put(&o, path);

	o.p = s->tech[0];
	o.size = sizeof s->tech[0];
	o.len = 0;
	put(&o, c->what);
	put(&o, " at ");
	put_hex(&o, c->pc, c->digits);
	if (reg_named(c, "lr", &lr)) {
		put(&o, ", LR ");
		put_hex(&o, lr, c->digits);
	}

	o.p = s->tech[1];
	o.size = sizeof s->tech[1];
	o.len = 0;
	s->tech[1][0] = '\0';
	if (c->has_address) {
		put(&o, "memory address ");
		put_hex(&o, c->address, c->digits);
	}
	if (c->thread && c->thread[0]) {
		put(&o, o.len ? ", thread: " : "thread: ");
		put(&o, c->thread);
	}

	o.p = s->tech[2];
	o.size = sizeof s->tech[2];
	o.len = 0;
	put(&o, "stack");
	for (i = 0; i < c->n_stack && o.len + 1 + c->digits <= LW_CRASH_LINE_MAX; i++) {
		put(&o, " ");
		put_hex(&o, c->stack[i], c->digits);
	}

	o.p = s->tech[3];
	o.size = sizeof s->tech[3];
	o.len = 0;
	put(&o, "LuWii ");
	put(&o, c->version);
	if (c->build && c->build[0]) {
		put(&o, ", build ");
		put(&o, c->build);
	}
	if (c->core && c->core[0]) {
		put(&o, ", core ");
		put(&o, c->core);
	}
}

/* Row ry of a glyph of s at x, in color. */
static void text_row(uint32_t *row, int x, int ry, const char *s, uint32_t color)
{
	for (; *s && x + LW_FONT_W <= LW_CRASH_SCREEN_W; s++, x += LW_FONT_W) {
		unsigned char ch = (unsigned char)*s;
		unsigned bits;
		int b;

		if (ch < 0x20 || ch > 0x7E)
			ch = '?';
		bits = lw_font_ascii[ch - 0x20][ry];
		for (b = 0; b < LW_FONT_W; b++)
			if (bits & (0x80u >> b))
				row[x + b] = color;
	}
}

/* Draws line s at text row ty if y falls in it. */
static void line_at(uint32_t *row, int y, int ty, const char *s, uint32_t color)
{
	if (y >= ty && y < ty + LW_FONT_H)
		text_row(row, MARGIN_X, y - ty, s, color);
}

void lw_crash_screen_row(const struct lw_crash_screen *s, int y, uint32_t *row)
{
	int x, ty = TEXT_Y, i;

	for (x = 0; x < LW_CRASH_SCREEN_W; x++)
		row[x] = LW_OSD_COLOR_PANEL;
	line_at(row, y, TITLE_Y, "LUWII STOPPED WORKING", LW_OSD_COLOR_GOLD);
	if (y >= RULE_Y && y < RULE_Y + RULE_H)
		for (x = MARGIN_X; x < LW_CRASH_SCREEN_W - MARGIN_X; x++)
			row[x] = LW_OSD_COLOR_GOLD;

	line_at(row, y, ty, "Something went wrong, and LuWii had to stop.", LW_OSD_COLOR_TEXT);
	ty += LINE_H + GAP;
	switch (s->saved) {
	case LW_CRASH_SAVING:
		line_at(row, y, ty, s->usb ? "Saving a report on the USB drive..."
		                           : "Saving a report on the SD card...", LW_OSD_COLOR_TEXT);
		break;
	case LW_CRASH_SAVED:
		line_at(row, y, ty, s->usb ? "A report was saved on the USB drive:"
		                           : "A report was saved on the SD card:", LW_OSD_COLOR_TEXT);
		ty += LINE_H;
		if (y >= ty && y < ty + LW_FONT_H)
			text_row(row, MARGIN_X + 2 * LW_FONT_W, y - ty, s->path, LW_OSD_COLOR_GOLD);
		ty += LINE_H + GAP;
		line_at(row, y, ty, "It says where it happened. To help fix it, attach it",
		        LW_OSD_COLOR_TEXT);
		ty += LINE_H;
		line_at(row, y, ty, "to an issue at github.com/SoHaiNp/luwii/issues.", LW_OSD_COLOR_TEXT);
		break;
	case LW_CRASH_NOT_SAVED:
		line_at(row, y, ty, s->usb ? "The report could not be saved on the USB drive."
		                           : "The report could not be saved on the SD card.",
		        LW_OSD_COLOR_TEXT);
		ty += LINE_H + GAP;
		line_at(row, y, ty, "To help fix it, take a picture of this screen and",
		        LW_OSD_COLOR_TEXT);
		ty += LINE_H;
		line_at(row, y, ty, "attach it to an issue at github.com/SoHaiNp/luwii/issues.",
		        LW_OSD_COLOR_TEXT);
		break;
	}
	for (i = 0; i < LW_CRASH_TECH_LINES; i++)
		line_at(row, y, TECH_Y + i * TECH_H, s->tech[i], COLOR_DIM);
	line_at(row, y, FOOTER_Y,
	        s->home ? "RESET (on the Wii) or HOME: back to the Homebrew Channel"
	                : "RESET (on the Wii): back to the Homebrew Channel",
	        LW_OSD_COLOR_GOLD);
}
