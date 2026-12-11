/* Box art (#16, #128): the files tools/covers.py puts on the card, read
 * for the game list.
 *
 *   luwii/covers/<CORE_SYSTEM>/<ROM name without its extension>.png  the
 *       player's own, shown first: 8-bit RGB or RGBA (core/png.h), shrunk
 *       here into LW_COVER_W x LW_COVER_H if larger
 *   luwii/covers/<CORE_SYSTEM>/<ROM name without its extension>.cmp  made
 *       by the tool: a 32-byte header, then a GX_TF_CMPR texture, drawn as
 *       it is (docs/covers.md has the format)
 *
 * Pure C, no I/O: unit tested (tests/unit/test_cover.c). The Wii reads the
 * files and makes the textures (platform/wii/covers.c).
 */
#ifndef LUWII_CORE_COVER_H
#define LUWII_CORE_COVER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LW_COVER_W 168 /* the carousel's middle cover: every cover fits in it */
#define LW_COVER_H 240
#define LW_COVER_HEADER 32
#define LW_COVER_DIR "covers"

/* A .cmp file's picture: its size and its texture's (both rounded up to
 * 8: CMPR's tiles), from its first bytes. false if they are not a cover
 * of format version 1, CMPR, at most LW_COVER_W x LW_COVER_H, with
 * exactly the texture's bytes after the header (file_size). */
struct lw_cover_cmp {
	unsigned w, h;       /* the picture */
	unsigned tex_w, tex_h; /* its texture: w and h rounded up to 8 */
	size_t tex_bytes;    /* tex_w * tex_h / 2, from byte LW_COVER_HEADER */
};
bool lw_cover_cmp_header(const void *head, size_t head_size, size_t file_size,
                         struct lw_cover_cmp *out);

/* A picture (w x h ARGB8888, opaque) shrunk into LW_COVER_W x LW_COVER_H
 * by area averaging, its shape kept, never enlarged: a malloc'd buffer of
 * *ow x *oh, or NULL (out of memory). A picture that fits is copied. */
uint32_t *lw_cover_fit(const uint32_t *argb, unsigned w, unsigned h, unsigned *ow, unsigned *oh);

/* Where a cover of cw x ch goes in a box: as large as the box allows, its
 * shape kept, centred (x, y, w, h). A cover may be drawn larger than it
 * is (the GPU scales it). */
struct lw_cover_rect {
	int x, y, w, h;
};
void lw_cover_place(unsigned cw, unsigned ch, const struct lw_cover_rect *box,
                    struct lw_cover_rect *out);

#endif
