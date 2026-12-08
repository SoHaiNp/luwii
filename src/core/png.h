/* The picture of a save state's moment (#103): the game's frame as a PNG
 * next to the state, as RetroArch keeps it (<state file>.png), and read
 * back for the HOME menu's slot box.
 *
 * Written: 8-bit RGB, not interlaced, every row with filter "Up" (the rows
 * of a game's picture repeat a lot), compressed with zlib. Read: 8-bit RGB
 * or RGBA (RetroArch's own screenshots are RGB), not interlaced, any
 * filter; anything else is refused (the box then shows no picture).
 *
 * Both allocate (the menu's time, never a frame's). Pure C with zlib, any
 * thread: unit tested (tests/unit/test_state_file.c).
 */
#ifndef LUWII_CORE_PNG_H
#define LUWII_CORE_PNG_H

#include <stddef.h>
#include <stdint.h>

#include "core/frontend.h"

#define LW_PNG_MAX_SIDE 2048 /* a larger picture is refused when read */

/* The frame (w x h, pitch bytes per row, in format) as a PNG: a malloc'd
 * buffer of *size bytes, or NULL (out of memory, or w or h 0). */
unsigned char *lw_png_encode_frame(const void *pixels, unsigned w, unsigned h, size_t pitch,
                                   enum lw_pixel_format format, size_t *size);

/* The picture of a PNG file's bytes as ARGB8888 (opaque), w x h values in
 * a row: a malloc'd buffer, or NULL if it cannot be read (see above). */
uint32_t *lw_png_decode(const void *png, size_t size, unsigned *w, unsigned *h);

#endif
