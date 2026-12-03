#include "core/frame_hash.h"

#include <string.h>

unsigned lw_pixel_bytes(enum lw_pixel_format format)
{
	return format == LW_PIXEL_XRGB8888 ? 4 : 2;
}

const char *lw_pixel_format_name(enum lw_pixel_format format)
{
	switch (format) {
	case LW_PIXEL_XRGB8888:
		return "xrgb8888";
	case LW_PIXEL_RGB565:
		return "rgb565";
	default:
		return "0rgb1555";
	}
}

/* One pixel as an integer, whatever the host byte order. */
static uint32_t pixel_at(const unsigned char *p, enum lw_pixel_format format)
{
	if (format == LW_PIXEL_XRGB8888) {
		uint32_t v;
		memcpy(&v, p, 4);
		return v & 0x00FFFFFFu;
	} else {
		uint16_t v;
		memcpy(&v, p, 2);
		return format == LW_PIXEL_0RGB1555 ? v & 0x7FFFu : v;
	}
}

uint64_t lw_frame_hash(const void *pixels, unsigned width, unsigned height, size_t pitch,
                       enum lw_pixel_format format)
{
	uint64_t h = 0xcbf29ce484222325ull;
	unsigned bytes = lw_pixel_bytes(format), b, x, y;

	for (y = 0; y < height; y++) {
		const unsigned char *row = (const unsigned char *)pixels + (size_t)y * pitch;
		for (x = 0; x < width; x++) {
			uint32_t p = pixel_at(row + (size_t)x * bytes, format);
			for (b = 0; b < bytes; b++) {
				h ^= (p >> (8 * b)) & 0xFF;
				h *= 0x100000001b3ull;
			}
		}
	}
	return h;
}
