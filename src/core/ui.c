/* Drawing for the full-screen menus: see ui.h. */
#include "core/ui.h"

#include "core/font_8x16.h"
#include "core/osd.h"

#define KEY_PAD 6
#define KEY_GAP 4  /* between two keys of one entry */
#define KEY_TEXT 6 /* between the keys and their word */
#define ENTRY_GAP 18

int lw_ui_chars(const char *s)
{
	int n = 0;

	for (; *s; s++)
		n += ((unsigned char)*s & 0xC0) != 0x80;
	return n;
}

void lw_ui_fill(uint32_t *px, size_t pitch, int w, int h, int x0, int y0, int x1, int y1,
                uint32_t color)
{
	int x, y;

	if (x0 < 0)
		x0 = 0;
	if (y0 < 0)
		y0 = 0;
	if (x1 > w)
		x1 = w;
	if (y1 > h)
		y1 = h;
	for (y = y0; y < y1; y++)
		for (x = x0; x < x1; x++)
			px[(size_t)y * pitch + (size_t)x] = color;
}

/* Inside a box of bw x bh with corners of radius r, at (x, y) in it? */
static bool inside_rounded(int x, int y, int bw, int bh, int r)
{
	int cx = x < r ? r : (x >= bw - r ? bw - r - 1 : x);
	int cy = y < r ? r : (y >= bh - r ? bh - r - 1 : y);

	return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
}

void lw_ui_rounded(uint32_t *px, size_t pitch, int w, int h, int x0, int y0, int bw, int bh,
                   int r, int b, uint32_t inside, uint32_t edge)
{
	int x, y;

	for (y = 0; y < bh; y++)
		for (x = 0; x < bw; x++) {
			int sx = x0 + x, sy = y0 + y;

			if (sx < 0 || sy < 0 || sx >= w || sy >= h || !inside_rounded(x, y, bw, bh, r))
				continue;
			px[(size_t)sy * pitch + (size_t)sx] =
			        b && !(x >= b && y >= b && x < bw - b && y < bh - b &&
			               inside_rounded(x - b, y - b, bw - 2 * b, bh - 2 * b, r - b))
			                ? edge
			                : inside;
		}
}

int lw_ui_key_width(const char *label, int s)
{
	int kw = (lw_ui_chars(label) * LW_FONT_W + 2 * KEY_PAD) * s;

	return kw < LW_UI_KEY_H * s ? LW_UI_KEY_H * s : kw;
}

int lw_ui_key(uint32_t *px, size_t pitch, int w, int h, int x, int y, int s, const char *label)
{
	int n = lw_ui_chars(label), kw = lw_ui_key_width(label, s);

	lw_ui_rounded(px, pitch, w, h, x, y, kw, LW_UI_KEY_H * s, LW_UI_KEY_H * s / 2, 0, LW_UI_KEY,
	              LW_UI_KEY);
	lw_osd_text(px, pitch, w, h, x + (kw - n * LW_FONT_W * s) / 2,
	            y + (LW_UI_KEY_H - LW_FONT_H) * s / 2, s, label, n, LW_OSD_COLOR_TEXT);
	return kw;
}

void lw_ui_text_centred(uint32_t *px, size_t pitch, int w, int h, int cx, int y, int s,
                        const char *text, int max, uint32_t color)
{
	int n = lw_ui_chars(text);

	if (n > max)
		n = max;
	lw_osd_text(px, pitch, w, h, cx - n * LW_FONT_W * s / 2, y, s, text, max, color);
}

void lw_ui_legend(uint32_t *px, size_t pitch, int w, int h, int s,
                  const struct lw_ui_legend *entries, size_t n)
{
	lw_ui_legend_row(px, pitch, w, h, s, entries, n, 0);
}

void lw_ui_legend_row(uint32_t *px, size_t pitch, int w, int h, int s,
                      const struct lw_ui_legend *entries, size_t n, int row)
{
	int total = 0, x;
	int y = h - (LW_UI_LEGEND_BOTTOM + (row + 1) * LW_UI_LEGEND_H) * s +
	        (LW_UI_LEGEND_H - LW_UI_KEY_H) * s / 2;
	size_t i, k;

	for (i = 0; i < n; i++) {
		for (k = 0; k < 2 && entries[i].keys[k]; k++)
			total += lw_ui_key_width(entries[i].keys[k], s) + (k ? KEY_GAP * s : 0);
		total += KEY_TEXT * s + lw_ui_chars(entries[i].word) * LW_FONT_W * s +
		         (i ? ENTRY_GAP * s : 0);
	}
	x = (w - total) / 2;
	for (i = 0; i < n; i++) {
		if (i)
			x += ENTRY_GAP * s;
		for (k = 0; k < 2 && entries[i].keys[k]; k++) {
			if (k)
				x += KEY_GAP * s;
			x += lw_ui_key(px, pitch, w, h, x, y, s, entries[i].keys[k]);
		}
		x += KEY_TEXT * s;
		lw_osd_text(px, pitch, w, h, x, y + (LW_UI_KEY_H - LW_FONT_H) * s / 2, s,
		            entries[i].word, lw_ui_chars(entries[i].word), LW_OSD_COLOR_TEXT);
		x += lw_ui_chars(entries[i].word) * LW_FONT_W * s;
	}
}
