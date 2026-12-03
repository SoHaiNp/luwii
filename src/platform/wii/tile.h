/* The Wii's GPU (GX) reads textures in tiles, not rows: the picture is cut
 * into 4x4 blocks, stored one after another (left to right, then the next
 * row of blocks), each block's 16 texels row by row. This converts a core's
 * frame (rows, any pitch) into that layout, in the GX format that holds its
 * pixels without loss:
 *
 *   core format   GX format     per block
 *   RGB565        GX_TF_RGB565  16 x 16 bits, as is
 *   0RGB1555      GX_TF_RGB5A3  16 x 16 bits, top bit set (= opaque RGB555)
 *   XRGB8888      GX_TF_RGBA8   64 bytes: 16 (A, R) pairs, then 16 (G, B)
 *
 * The texture's size is the frame's, rounded up to whole blocks
 * (lw_tile_size); the texels past the frame are left as they are (the
 * texture coordinates never reach them).
 *
 * Pure C, no libogc: unit tested on Linux (tests/unit/test_tile.c). The
 * 16-bit values are written in the machine's byte order, which on the Wii
 * is the GPU's (big endian).
 */
#ifndef LUWII_PLATFORM_WII_TILE_H
#define LUWII_PLATFORM_WII_TILE_H

#include <stddef.h>
#include <stdint.h>

#include "core/frontend.h"

/* Texture dimensions for a frame (multiples of 4) and its size in bytes. */
void lw_tile_size(unsigned width, unsigned height, enum lw_pixel_format format,
                  unsigned *tex_w, unsigned *tex_h, size_t *bytes);

/* dst holds lw_tile_size's bytes for a texture at least tex_w x tex_h (the
 * values from lw_tile_size for the largest frame; a smaller frame uses the
 * top-left corner). src: width x height pixels, pitch bytes per row. */
void lw_tile_frame(void *dst, unsigned tex_w, const void *src, unsigned width,
                   unsigned height, size_t pitch, enum lw_pixel_format format);

/* ARGB8888 with its alpha kept (the on-screen notes of core/osd.h) into
 * GX_TF_RGBA8 blocks, as lw_tile_frame does for XRGB8888. pitch counts
 * pixels, not bytes. */
void lw_tile_argb(void *dst, unsigned tex_w, const uint32_t *src, unsigned width,
                  unsigned height, size_t pitch);

#endif
