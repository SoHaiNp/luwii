/* Drawing for the full-screen menus on the Wii (#79, #80): the HOME menu
 * (core/menu.h), the Achievements screen and the on-screen keyboard
 * (core/keyboard.h). The look decided 2026-12-06 from HTML previews: the
 * bitmap font of core/osd.h, the prototype's Castlevania palette, rounded
 * "pills" for the selection and grey button keys in the legend.
 *
 * Everything draws into an ARGB8888 buffer (pixels, pitch values per row,
 * w x h), clipped to it. Sizes are given for a 640x480 screen and scaled by
 * s (lw_osd_scale) by the caller unless said otherwise. Pure C.
 */
#ifndef LUWII_CORE_UI_H
#define LUWII_CORE_UI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The prototype's colours, ARGB. */
#define LW_UI_DIM 0xB8000000u    /* 72% black over the game */
#define LW_UI_PANEL 0xFF1A0A06u  /* an opaque screen's background */
#define LW_UI_ACCENT 0xFFE45C10u /* the selection; an error */
#define LW_UI_GOLD 0xFFFCA044u   /* a notice; a key that is on */
#define LW_UI_BLACK 0xFF000000u
#define LW_UI_TEXT 0xFFFCFCFCu
#define LW_UI_SOFT 0xFFBCBCBCu
#define LW_UI_KEY 0xFF555555u    /* a button's key in the legend; a keyboard key */
#define LW_UI_BOX_BG 0xFF111111u

/* The legend's band at the bottom (640x480 units). */
#define LW_UI_LEGEND_BOTTOM 28
#define LW_UI_LEGEND_H 34
#define LW_UI_KEY_H 26

/* Characters of UTF-8 text (as drawn: one per code point). */
int lw_ui_chars(const char *s);

/* [x0, x1) x [y0, y1) filled with color (screen pixels). */
void lw_ui_fill(uint32_t *px, size_t pitch, int w, int h, int x0, int y0, int x1, int y1,
                uint32_t color);

/* A rounded box at (x0, y0), bw x bh, corners of radius r, a border b wide
 * in edge (b 0: all inside). Screen pixels. */
void lw_ui_rounded(uint32_t *px, size_t pitch, int w, int h, int x0, int y0, int bw, int bh,
                   int r, int b, uint32_t inside, uint32_t edge);

/* A button's key: label on a grey pill at (x, y), screen pixels; returns
 * its width. lw_ui_key_width: the same width, without drawing. */
int lw_ui_key(uint32_t *px, size_t pitch, int w, int h, int x, int y, int s, const char *label);
int lw_ui_key_width(const char *label, int s);

/* text centred on cx (screen pixels), at most max characters. */
void lw_ui_text_centred(uint32_t *px, size_t pitch, int w, int h, int cx, int y, int s,
                        const char *text, int max, uint32_t color);

/* One entry of the legend: up to two keys, then a word ("[B] [HOME] Back"). */
struct lw_ui_legend {
	const char *keys[2]; /* the second may be NULL */
	const char *word;
};

/* The entries in a row, centred in the bottom band. */
void lw_ui_legend(uint32_t *px, size_t pitch, int w, int h, int s,
                  const struct lw_ui_legend *entries, size_t n);
/* The same, row bands up from the bottom one (0: the bottom band). */
void lw_ui_legend_row(uint32_t *px, size_t pitch, int w, int h, int s,
                      const struct lw_ui_legend *entries, size_t n, int row);

#endif
