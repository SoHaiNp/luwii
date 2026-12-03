#include "platform/wii/tile.h"

#include <string.h>

void lw_tile_size(unsigned width, unsigned height, enum lw_pixel_format format,
                  unsigned *tex_w, unsigned *tex_h, size_t *bytes)
{
	*tex_w = (width + 3) & ~3u;
	*tex_h = (height + 3) & ~3u;
	*bytes = (size_t)*tex_w * *tex_h * (format == LW_PIXEL_XRGB8888 ? 4 : 2);
}

/* Where texel (x, y) goes, counted in texels from the start, for a texture
 * tex_w wide: blocks of 16 texels, row of blocks by row of blocks. */
static size_t texel_index(unsigned x, unsigned y, unsigned tex_w)
{
	size_t block = (size_t)(y / 4) * (tex_w / 4) + x / 4;
	return block * 16 + (y % 4) * 4 + x % 4;
}

void lw_tile_frame(void *dst, unsigned tex_w, const void *src, unsigned width,
                   unsigned height, size_t pitch, enum lw_pixel_format format)
{
	unsigned x, y;

	if (format == LW_PIXEL_XRGB8888) {
		unsigned char *out = dst;

		for (y = 0; y < height; y++) {
			const unsigned char *row = (const unsigned char *)src + (size_t)y * pitch;
			for (x = 0; x < width; x++) {
				size_t i = texel_index(x, y, tex_w);
				unsigned char *block = out + (i / 16) * 64;
				unsigned t = (unsigned)(i % 16);
				uint32_t p;

				memcpy(&p, row + (size_t)x * 4, 4);
				block[t * 2] = 0xFF;                      /* A */
				block[t * 2 + 1] = (unsigned char)(p >> 16); /* R */
				block[32 + t * 2] = (unsigned char)(p >> 8); /* G */
				block[32 + t * 2 + 1] = (unsigned char)p;    /* B */
			}
		}
		return;
	}
	for (y = 0; y < height; y++) {
		const unsigned char *row = (const unsigned char *)src + (size_t)y * pitch;
		uint16_t *out = dst;

		for (x = 0; x < width; x++) {
			uint16_t p;

			memcpy(&p, row + (size_t)x * 2, 2);
			if (format == LW_PIXEL_0RGB1555)
				p |= 0x8000; /* RGB5A3: top bit set = opaque, 5 bits each */
			out[texel_index(x, y, tex_w)] = p;
		}
	}
}
