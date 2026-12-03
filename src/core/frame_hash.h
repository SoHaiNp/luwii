/* A hash of one frame, the same on every machine: the headless runner prints
 * it, and so does the Wii program in its test mode (tests/dolphin.py), so a
 * frame can be compared between a PC and the Wii (big endian).
 *
 * FNV-1a 64 over the pixel values, row by row, each value fed in little
 * endian order, without the bits the format leaves unused (cores may leave
 * garbage there).
 */
#ifndef LUWII_CORE_FRAME_HASH_H
#define LUWII_CORE_FRAME_HASH_H

#include <stddef.h>
#include <stdint.h>

#include "core/frontend.h"

/* pitch: bytes from one row to the next. */
uint64_t lw_frame_hash(const void *pixels, unsigned width, unsigned height, size_t pitch,
                       enum lw_pixel_format format);

unsigned lw_pixel_bytes(enum lw_pixel_format format);
/* "xrgb8888", "rgb565" or "0rgb1555". */
const char *lw_pixel_format_name(enum lw_pixel_format format);

#endif
