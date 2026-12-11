/* Unit tests for src/core/state_file.c and src/core/png.c (#103): a save
 * state's file in RetroArch's format, and the picture of its moment. Run by
 * `make test`. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "core/png.h"
#include "core/state_file.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

static uint32_t le32(const unsigned char *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* lw_state_holds: a battery save found in a state's core bytes. */
static void holds_tests(void)
{
	enum { MEM = 40000, SAVE = 8192 };
	unsigned char *mem = calloc(MEM, 1), *save = calloc(SAVE, 1), *file;
	struct lw_state_layout l;
	size_t i, at;

	for (i = 0; i < SAVE; i++)
		save[i] = (unsigned char)(i * 7 + (i >> 8));
	/* At the start, in the middle, at the very end of the core's bytes. */
	for (at = 0; at <= MEM - SAVE; at += (MEM - SAVE) / 2) {
		memset(mem, 0xA5, MEM);
		memcpy(mem + at, save, SAVE);
		CHECK(lw_state_layout(&l, MEM, 16));
		file = calloc(l.total, 1);
		lw_state_frame(file, &l);
		memcpy(file + l.mem_at, mem, MEM);
		CHECK(lw_state_holds(file, l.total, save, SAVE));
		CHECK(lw_state_holds(mem, MEM, save, SAVE)); /* the old format */
		/* One byte changed in the save: not held (the game saved since). */
		save[SAVE / 3] ^= 1;
		CHECK(!lw_state_holds(file, l.total, save, SAVE));
		save[SAVE / 3] ^= 1;
		/* Only in the ACHV block: not the core's, not held. */
		memset(file + l.mem_at, 0xA5, MEM);
		CHECK(!lw_state_holds(file, l.total, save, 16));
		memcpy(file + l.achv_at, save, 16);
		CHECK(!lw_state_holds(file, l.total, save, 16));
		free(file);
	}
	/* Cut by the end; longer than the state; an empty save; a save of
	 * zeros in a state of zeros (as a game that never saved). */
	memset(mem, 0xA5, MEM);
	memcpy(mem + MEM - SAVE + 1, save, SAVE - 1);
	CHECK(!lw_state_holds(mem, MEM, save, SAVE));
	CHECK(!lw_state_holds(save, 100, save, SAVE));
	CHECK(lw_state_holds(mem, MEM, save, 0));
	memset(mem, 0, MEM);
	memset(save, 0, SAVE);
	CHECK(lw_state_holds(mem, MEM, save, SAVE));
	/* Compressed and bad files hold nothing. */
	CHECK(!lw_state_holds("#RZIPv1#", 8, "#", 1));
	CHECK(!lw_state_holds("RASTATE\2END \0\0\0\0", 16, "E", 1));
	free(mem);
	free(save);
}

static void state_tests(void)
{
	struct lw_state_layout l;
	struct lw_state_parts parts;
	unsigned char buf[256], mem[13], achv[5];
	size_t i;

	for (i = 0; i < sizeof mem; i++)
		mem[i] = (unsigned char)(0xA0 + i);
	for (i = 0; i < sizeof achv; i++)
		achv[i] = (unsigned char)(0x50 + i);

	/* The layout, as RetroArch's content_get_rastate_size: 8 + 8 + 16
	 * (13 padded) + 8 + 8 (5 padded) + 8. */
	CHECK(!lw_state_layout(&l, 0, 0)); /* no core state: no file */
	CHECK(lw_state_layout(&l, sizeof mem, sizeof achv));
	CHECK(l.mem_at == 16 && l.mem_size == 13 && l.achv_at == 40 && l.achv_size == 5 &&
	      l.total == 56);
	memset(buf, 0xEE, sizeof buf);
	lw_state_frame(buf, &l);
	memcpy(buf + l.mem_at, mem, sizeof mem);
	memcpy(buf + l.achv_at, achv, sizeof achv);
	/* Byte for byte, what RetroArch writes. */
	CHECK(memcmp(buf, "RASTATE\x01", 8) == 0);
	CHECK(memcmp(buf + 8, "MEM ", 4) == 0 && le32(buf + 12) == 13);
	CHECK(buf[29] == 0 && buf[30] == 0 && buf[31] == 0); /* padding zeroed */
	CHECK(memcmp(buf + 32, "ACHV", 4) == 0 && le32(buf + 36) == 5);
	CHECK(buf[45] == 0 && buf[47] == 0);
	CHECK(memcmp(buf + 48, "END ", 4) == 0 && le32(buf + 52) == 0);
	CHECK(buf[56] == 0xEE); /* nothing past the end */

	CHECK(lw_state_parse(buf, l.total, &parts) == LW_STATE_RASTATE);
	CHECK(parts.mem == buf + 16 && parts.mem_size == 13 && parts.achv == buf + 40 &&
	      parts.achv_size == 5);

	/* Without progress: no ACHV block. */
	CHECK(lw_state_layout(&l, 16, 0) && l.achv_size == 0 && l.total == 8 + 8 + 16 + 8);
	lw_state_frame(buf, &l);
	CHECK(memcmp(buf + 32, "END ", 4) == 0);
	CHECK(lw_state_parse(buf, l.total, &parts) == LW_STATE_RASTATE && parts.mem_size == 16 &&
	      !parts.achv && !parts.achv_size);

	/* A replay block (RetroArch's, before MEM) is skipped; a file without
	 * END (cut after its last block) still reads. */
	memcpy(buf, "RASTATE\x01", 8);
	memcpy(buf + 8, "RPLY\x03\0\0\0", 8);
	memset(buf + 16, 0x11, 8);
	memcpy(buf + 24, "MEM \x04\0\0\0", 8);
	memcpy(buf + 32, "\x01\x02\x03\x04", 4);
	CHECK(lw_state_parse(buf, 36, &parts) == LW_STATE_RASTATE && parts.mem == buf + 32 &&
	      parts.mem_size == 4 && !parts.achv);

	/* Damaged: a block longer than the file; no MEM; another version. */
	memcpy(buf + 24, "MEM \x40\0\0\0", 8);
	CHECK(lw_state_parse(buf, 36, &parts) == LW_STATE_BAD);
	memcpy(buf + 8, "END \0\0\0\0", 8);
	CHECK(lw_state_parse(buf, 16, &parts) == LW_STATE_BAD);
	buf[7] = 2;
	CHECK(lw_state_parse(buf, 16, &parts) == LW_STATE_BAD);
	CHECK(lw_state_parse(buf, 0, &parts) == LW_STATE_BAD);

	/* The old format: the core's bytes alone. */
	CHECK(lw_state_parse(mem, sizeof mem, &parts) == LW_STATE_RAW && parts.mem == mem &&
	      parts.mem_size == sizeof mem && !parts.achv);
	/* RetroArch's compressed states are told apart. */
	CHECK(lw_state_parse("#RZIPv1#", 8, &parts) == LW_STATE_COMPRESSED);
	holds_tests();
}

/* A test frame: each pixel's colour from its place. */
static void frame565(uint16_t *px, unsigned w, unsigned h, size_t pitch_px)
{
	unsigned x, y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			px[y * pitch_px + x] = (uint16_t)((x * 3 % 32) << 11 | (y * 5 % 64) << 5 |
			                                  ((x + y) % 32));
}

static uint32_t expect565(uint16_t p)
{
	unsigned r = p >> 11 & 31, g = p >> 5 & 63, b = p & 31;

	return 0xFF000000u | (uint32_t)((r << 3) | (r >> 2)) << 16 |
	       (uint32_t)((g << 2) | (g >> 4)) << 8 | ((b << 3) | (b >> 2));
}

/* A chunk at p, its data already at p + 8 (len bytes); returns its end. */
static unsigned char *chunk(unsigned char *p, const char *type, uint32_t len)
{
	uint32_t c;

	p[0] = (unsigned char)(len >> 24), p[1] = (unsigned char)(len >> 16);
	p[2] = (unsigned char)(len >> 8), p[3] = (unsigned char)len;
	memcpy(p + 4, type, 4);
	c = (uint32_t)crc32(0, p + 4, len + 4);
	p[8 + len] = (unsigned char)(c >> 24), p[9 + len] = (unsigned char)(c >> 16);
	p[10 + len] = (unsigned char)(c >> 8), p[11 + len] = (unsigned char)c;
	return p + 12 + len;
}

/* A PNG of our own making, with any filter, for the reader. */
static unsigned char *hand_png(const unsigned char *raw, size_t raw_size, unsigned w,
                               unsigned h, unsigned color, size_t *size)
{
	uLongf packed = compressBound((uLong)raw_size);
	unsigned char *out = malloc(8 + 25 + 15 + packed + 12), *p = out;

	memcpy(p, "\x89PNG\r\n\x1a\n", 8);
	p += 8;
	memset(p + 8, 0, 13);
	p[8] = (unsigned char)(w >> 24), p[9] = (unsigned char)(w >> 16);
	p[10] = (unsigned char)(w >> 8), p[11] = (unsigned char)w;
	p[12] = (unsigned char)(h >> 24), p[13] = (unsigned char)(h >> 16);
	p[14] = (unsigned char)(h >> 8), p[15] = (unsigned char)h;
	p[16] = 8;
	p[17] = (unsigned char)color;
	p = chunk(p, "IHDR", 13);
	compress2(p + 8, &packed, raw, (uLong)raw_size, 9);
	p = chunk(p, "IDAT", (uint32_t)packed);
	memcpy(p + 8, "a\0b", 3);
	p = chunk(p, "tEXt", 3); /* an ancillary chunk: skipped */
	p = chunk(p, "IEND", 0);
	*size = (size_t)(p - out);
	return out;
}

static void png_tests(void)
{
	enum { W = 37, H = 23, PITCH = 40 };
	static uint16_t px[PITCH * H];
	static uint32_t px32[W * H];
	unsigned char *png, raw[(W * 4 + 1) * H];
	uint32_t *back;
	unsigned w, h, x, y, filter;
	size_t size, i;
	bool same = true;

	/* RGB565 (Gambatte's) with a pitch wider than the frame. */
	frame565(px, W, H, PITCH);
	png = lw_png_encode_frame(px, W, H, PITCH * 2, LW_PIXEL_RGB565, &size);
	CHECK(png && size > 8 && memcmp(png, "\x89PNG\r\n\x1a\n", 8) == 0);
	back = png ? lw_png_decode(png, size, &w, &h) : NULL;
	CHECK(back && w == W && h == H);
	for (y = 0; back && y < H; y++)
		for (x = 0; x < W; x++)
			same = same && back[y * W + x] == expect565(px[y * PITCH + x]);
	CHECK(same);
	/* Damaged: cut short, a changed byte of the picture data. */
	CHECK(!lw_png_decode(png, size - 20, &w, &h) && w == 0 && h == 0);
	if (png) {
		png[size - 20] ^= 0xFF;
		CHECK(!lw_png_decode(png, size, &w, &h));
	}
	free(back);
	free(png);

	/* XRGB8888 and 0RGB1555. */
	for (i = 0; i < W * H; i++)
		px32[i] = 0x00FFFFFFu & (uint32_t)(i * 2654435761u);
	png = lw_png_encode_frame(px32, W, H, W * 4, LW_PIXEL_XRGB8888, &size);
	back = png ? lw_png_decode(png, size, &w, &h) : NULL;
	same = back != NULL;
	for (i = 0; back && i < W * H; i++)
		same = same && back[i] == (0xFF000000u | px32[i]);
	CHECK(same);
	free(back);
	free(png);
	px[0] = 0x7C00; /* red in 0RGB1555 */
	px[1] = 0x03E0; /* green */
	px[2] = 0x001F; /* blue */
	png = lw_png_encode_frame(px, 3, 1, 6, LW_PIXEL_0RGB1555, &size);
	back = png ? lw_png_decode(png, size, &w, &h) : NULL;
	CHECK(back && back[0] == 0xFFFF0000u && back[1] == 0xFF00FF00u && back[2] == 0xFF0000FFu);
	free(back);
	free(png);
	CHECK(!lw_png_encode_frame(NULL, 3, 1, 6, LW_PIXEL_RGB565, &size) && size == 0);
	CHECK(!lw_png_encode_frame(px, 0, 1, 6, LW_PIXEL_RGB565, &size));

	/* Each of PNG's filters, in RGB and RGBA (as other programs write
	 * them, RetroArch's screenshots among them): raw bytes chosen so that
	 * the filtered value is the pixel's place. */
	for (filter = 0; filter <= 4; filter++) {
		unsigned color, bpp;

		for (color = 2, bpp = 3; color <= 6; color += 4, bpp = 4) {
			size_t stride = (size_t)W * bpp;

			/* Unfiltered bytes first, then filtered by hand. */
			static unsigned char plain[W * 4 * H];

			for (y = 0; y < H; y++)
				for (i = 0; i < stride; i++)
					plain[y * stride + i] = (unsigned char)(y * 7 + i * 13);
			for (y = 0; y < H; y++) {
				raw[y * (stride + 1)] = (unsigned char)filter;
				for (i = 0; i < stride; i++) {
					unsigned a = i >= bpp ? plain[y * stride + i - bpp] : 0;
					unsigned b = y ? plain[(y - 1) * stride + i] : 0;
					unsigned c = y && i >= bpp ? plain[(y - 1) * stride + i - bpp] : 0;
					unsigned pred = 0;

					if (filter == 1)
						pred = a;
					else if (filter == 2)
						pred = b;
					else if (filter == 3)
						pred = (a + b) / 2;
					else if (filter == 4) {
						int p = (int)a + (int)b - (int)c, pa = abs(p - (int)a),
						    pb = abs(p - (int)b), pc = abs(p - (int)c);
						pred = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
					}
					raw[y * (stride + 1) + 1 + i] =
					        (unsigned char)(plain[y * stride + i] - pred);
				}
			}
			png = hand_png(raw, (stride + 1) * H, W, H, color, &size);
			back = lw_png_decode(png, size, &w, &h);
			same = back && w == W && h == H;
			for (y = 0; same && y < H; y++)
				for (x = 0; x < W; x++) {
					const unsigned char *q = plain + y * stride + (size_t)x * bpp;

					same = same && back[y * W + x] == (0xFF000000u | (uint32_t)q[0] << 16 |
					                                   (uint32_t)q[1] << 8 | q[2]);
				}
			if (!same)
				fprintf(stderr, "filter %u, colour type %u\n", filter, color);
			CHECK(same);
			free(back);
			free(png);
		}
	}
	/* Refused: a palette picture (colour type 3), an unknown filter. */
	memset(raw, 0, sizeof raw);
	png = hand_png(raw, (W + 1) * H, W, H, 3, &size);
	CHECK(!lw_png_decode(png, size, &w, &h));
	free(png);
	raw[0] = 5;
	png = hand_png(raw, (W * 3 + 1) * H, W, H, 2, &size);
	CHECK(!lw_png_decode(png, size, &w, &h));
	free(png);
	CHECK(!lw_png_decode("not a png", 9, &w, &h));
}

int main(void)
{
	state_tests();
	png_tests();
	if (failures) {
		fprintf(stderr, "test_state_file: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_state_file: all checks passed\n");
	return 0;
}
