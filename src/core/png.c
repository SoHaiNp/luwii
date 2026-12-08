/* The picture of a save state's moment (#103): see png.h. */
#include "core/png.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static const unsigned char signature[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };

static void put32(unsigned char *p, uint32_t v)
{
	p[0] = (unsigned char)(v >> 24);
	p[1] = (unsigned char)(v >> 16);
	p[2] = (unsigned char)(v >> 8);
	p[3] = (unsigned char)v;
}

static uint32_t get32(const unsigned char *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* A chunk at p: length, type, data (already at p + 8), CRC. Returns its end. */
static unsigned char *chunk(unsigned char *p, const char *type, size_t len)
{
	put32(p, (uint32_t)len);
	memcpy(p + 4, type, 4);
	put32(p + 8 + len, (uint32_t)crc32(crc32(0L, Z_NULL, 0), p + 4, (uInt)(len + 4)));
	return p + 12 + len;
}

/* One row of the frame as RGB bytes. */
static void row_rgb(unsigned char *out, const unsigned char *row, unsigned w,
                    enum lw_pixel_format format)
{
	unsigned x;

	for (x = 0; x < w; x++, out += 3) {
		unsigned r, g, b;

		if (format == LW_PIXEL_XRGB8888) {
			uint32_t p;

			memcpy(&p, row + 4 * (size_t)x, 4);
			r = (p >> 16) & 0xFF;
			g = (p >> 8) & 0xFF;
			b = p & 0xFF;
		} else {
			uint16_t p;

			memcpy(&p, row + 2 * (size_t)x, 2);
			if (format == LW_PIXEL_RGB565) {
				r = (p >> 11) & 31;
				g = (p >> 5) & 63;
				b = p & 31;
				g = (g << 2) | (g >> 4);
			} else { /* 0RGB1555 */
				r = (p >> 10) & 31;
				g = (p >> 5) & 31;
				b = p & 31;
				g = (g << 3) | (g >> 2);
			}
			r = (r << 3) | (r >> 2);
			b = (b << 3) | (b >> 2);
		}
		out[0] = (unsigned char)r;
		out[1] = (unsigned char)g;
		out[2] = (unsigned char)b;
	}
}

unsigned char *lw_png_encode_frame(const void *pixels, unsigned w, unsigned h, size_t pitch,
                                   enum lw_pixel_format format, size_t *size)
{
	size_t stride = (size_t)w * 3 + 1, raw_size, i;
	unsigned char *raw, *out, *p, *prev_rgb, *cur;
	uLongf packed;
	unsigned y;

	*size = 0;
	if (!pixels || !w || !h || w > LW_PNG_MAX_SIDE || h > LW_PNG_MAX_SIDE)
		return NULL;
	raw_size = stride * h;
	raw = malloc(raw_size + stride); /* + the previous row's RGB, for "Up" */
	if (!raw)
		return NULL;
	prev_rgb = raw + raw_size;
	memset(prev_rgb, 0, stride);
	for (y = 0; y < h; y++) {
		cur = raw + stride * y;
		cur[0] = 2; /* Up: each byte less the one above it */
		row_rgb(cur + 1, (const unsigned char *)pixels + pitch * y, w, format);
		for (i = 1; i < stride; i++) {
			unsigned char v = cur[i];

			cur[i] = (unsigned char)(v - prev_rgb[i]);
			prev_rgb[i] = v;
		}
	}
	packed = compressBound((uLong)raw_size);
	out = malloc(sizeof signature + 12 + 13 + 12 + packed + 12);
	if (!out) {
		free(raw);
		return NULL;
	}
	memcpy(out, signature, sizeof signature);
	p = out + sizeof signature;
	put32(p + 8, w);
	put32(p + 12, h);
	p[16] = 8; /* bit depth */
	p[17] = 2; /* RGB */
	p[18] = p[19] = p[20] = 0; /* deflate, adaptive filters, not interlaced */
	p = chunk(p, "IHDR", 13);
	if (compress2(p + 8, &packed, raw, (uLong)raw_size, Z_DEFAULT_COMPRESSION) != Z_OK) {
		free(raw);
		free(out);
		return NULL;
	}
	free(raw);
	p = chunk(p, "IDAT", packed);
	p = chunk(p, "IEND", 0);
	*size = (size_t)(p - out);
	return out;
}

static unsigned paeth(unsigned a, unsigned b, unsigned c)
{
	int p = (int)a + (int)b - (int)c, pa = abs(p - (int)a), pb = abs(p - (int)b),
	    pc = abs(p - (int)c);

	if (pa <= pb && pa <= pc)
		return a;
	return pb <= pc ? b : c;
}

/* Undoes each row's filter in place (bpp bytes per pixel). false: an
 * unknown filter. */
static bool unfilter(unsigned char *raw, unsigned w, unsigned h, unsigned bpp)
{
	size_t stride = (size_t)w * bpp, i;
	unsigned y;

	for (y = 0; y < h; y++) {
		unsigned char *row = raw + (stride + 1) * y, *cur = row + 1;
		const unsigned char *up = y ? cur - (stride + 1) : NULL;

		for (i = 0; i < stride; i++) {
			unsigned a = i >= bpp ? cur[i - bpp] : 0, b = up ? up[i] : 0,
			         c = up && i >= bpp ? up[i - bpp] : 0;

			switch (row[0]) {
			case 0:
				break;
			case 1:
				cur[i] = (unsigned char)(cur[i] + a);
				break;
			case 2:
				cur[i] = (unsigned char)(cur[i] + b);
				break;
			case 3:
				cur[i] = (unsigned char)(cur[i] + (a + b) / 2);
				break;
			case 4:
				cur[i] = (unsigned char)(cur[i] + paeth(a, b, c));
				break;
			default:
				return false;
			}
		}
	}
	return true;
}

uint32_t *lw_png_decode(const void *png, size_t size, unsigned *w, unsigned *h)
{
	const unsigned char *p = png, *stop = p + size;
	unsigned width = 0, height = 0, bpp = 0;
	unsigned char *raw = NULL;
	size_t raw_size = 0, i, n;
	uint32_t *out = NULL;
	z_stream z;
	bool inflating = false, done = false;

	*w = *h = 0;
	if (size < sizeof signature || memcmp(p, signature, sizeof signature) != 0)
		return NULL;
	p += sizeof signature;
	memset(&z, 0, sizeof z);
	while ((size_t)(stop - p) >= 12 && !done) {
		uint32_t len = get32(p);
		const unsigned char *type = p + 4, *data = p + 8;

		if (len > (size_t)(stop - p) - 12)
			goto fail;
		if (memcmp(type, "IHDR", 4) == 0) {
			if (len != 13 || raw)
				goto fail;
			width = get32(data);
			height = get32(data + 4);
			/* 8 bits, RGB (2) or RGBA (6), deflate, filters 0, not interlaced */
			if (!width || !height || width > LW_PNG_MAX_SIDE || height > LW_PNG_MAX_SIDE ||
			    data[8] != 8 || (data[9] != 2 && data[9] != 6) || data[10] || data[11] ||
			    data[12])
				goto fail;
			bpp = data[9] == 2 ? 3 : 4;
			raw_size = ((size_t)width * bpp + 1) * height;
			raw = malloc(raw_size);
			if (!raw || inflateInit(&z) != Z_OK)
				goto fail;
			inflating = true;
			z.next_out = raw;
			z.avail_out = (uInt)raw_size;
		} else if (memcmp(type, "IDAT", 4) == 0) {
			int ret;

			if (!inflating)
				goto fail;
			z.next_in = (Bytef *)data;
			z.avail_in = len;
			ret = inflate(&z, Z_NO_FLUSH);
			if (ret != Z_OK && ret != Z_STREAM_END && !(ret == Z_BUF_ERROR && !z.avail_out))
				goto fail;
		} else if (memcmp(type, "IEND", 4) == 0) {
			done = true;
		} else if (!(type[0] & 0x20)) {
			goto fail; /* a critical chunk not known here (PLTE...) */
		}
		p += 12 + len;
	}
	if (!inflating || z.total_out != raw_size || !unfilter(raw, width, height, bpp))
		goto fail;
	out = malloc(sizeof *out * (size_t)width * height);
	if (!out)
		goto fail;
	for (i = 0, n = 0; i < height; i++) {
		const unsigned char *row = raw + ((size_t)width * bpp + 1) * i + 1;
		unsigned x;

		for (x = 0; x < width; x++, row += bpp)
			out[n++] = 0xFF000000u | (uint32_t)row[0] << 16 | (uint32_t)row[1] << 8 | row[2];
	}
	*w = width;
	*h = height;
fail:
	if (inflating)
		inflateEnd(&z);
	free(raw);
	return out;
}
