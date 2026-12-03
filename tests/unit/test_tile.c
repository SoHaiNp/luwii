/* Unit tests for src/platform/wii/tile.c (pure C, so they run on Linux).
 * Run by `make test`. The expected positions are worked out by hand from
 * the GX layout (4x4 blocks, row of blocks by row of blocks), not from the
 * code's own formula. */
#include <stdio.h>
#include <string.h>

#include "platform/wii/tile.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

#define W 6
#define H 5
#define PITCH16 16 /* 8 pixels: wider than the frame */
#define PITCH32 32

static void test_size(void)
{
	unsigned tw, th;
	size_t bytes;

	lw_tile_size(160, 144, LW_PIXEL_RGB565, &tw, &th, &bytes);
	CHECK(tw == 160 && th == 144 && bytes == 160 * 144 * 2);
	lw_tile_size(W, H, LW_PIXEL_RGB565, &tw, &th, &bytes);
	CHECK(tw == 8 && th == 8 && bytes == 128);
	lw_tile_size(W, H, LW_PIXEL_XRGB8888, &tw, &th, &bytes);
	CHECK(tw == 8 && th == 8 && bytes == 256);
	lw_tile_size(1, 1, LW_PIXEL_0RGB1555, &tw, &th, &bytes);
	CHECK(tw == 4 && th == 4 && bytes == 32);
}

/* A 6x5 frame (8x8 texture, 2x2 blocks), pixel (x, y) = 0x100 * y + x. */
static void test_16bit(enum lw_pixel_format format)
{
	uint16_t src[H][PITCH16 / 2], tex[64];
	unsigned x, y;
	uint16_t top = format == LW_PIXEL_0RGB1555 ? 0x8000 : 0;
	int padding_kept = 1;

	for (y = 0; y < H; y++)
		for (x = 0; x < PITCH16 / 2; x++)
			src[y][x] = (uint16_t)(x < W ? 0x100 * y + x : 0x7777);
	for (x = 0; x < 64; x++)
		tex[x] = 0x5A5A;
	lw_tile_frame(tex, 8, src, W, H, PITCH16, format);

	CHECK(tex[0] == (top | 0x000));  /* (0,0): block 0, texel 0 */
	CHECK(tex[3] == (top | 0x003));  /* (3,0): block 0, texel 3 */
	CHECK(tex[4] == (top | 0x100));  /* (0,1): block 0, second row */
	CHECK(tex[15] == (top | 0x303)); /* (3,3): block 0, last texel */
	CHECK(tex[16] == (top | 0x004)); /* (4,0): block 1 (to the right) */
	CHECK(tex[17] == (top | 0x005)); /* (5,0) */
	CHECK(tex[32] == (top | 0x400)); /* (0,4): block 2 (next row) */
	CHECK(tex[49] == (top | 0x405)); /* (5,4): block 3, texel 1 */
	/* Outside the frame: (6,0) is texel 18, (0,5) texel 36: untouched. */
	CHECK(tex[18] == 0x5A5A && tex[36] == 0x5A5A);
	/* Nothing past the frame's width was read (0x7777 never appears), and
	 * every texel outside the 6x5 frame kept its old value. */
	for (y = 0; y < 8; y++)
		for (x = 0; x < 8; x++) {
			size_t i = (size_t)(y / 4 * 2 + x / 4) * 16 + y % 4 * 4 + x % 4;
			if (x >= W || y >= H)
				padding_kept &= tex[i] == 0x5A5A;
			else
				padding_kept &= tex[i] == (uint16_t)(top | (0x100 * y + x));
		}
	CHECK(padding_kept);
}

static void test_32bit(void)
{
	uint32_t src[H][PITCH32 / 4];
	unsigned char tex[256];
	unsigned x, y;

	for (y = 0; y < H; y++)
		for (x = 0; x < PITCH32 / 4; x++)
			/* garbage in the unused top byte must not reach alpha */
			src[y][x] = 0xEE000000u | (0x10u * y << 16) | (0x20u + x) << 8 | (0x30u + x + y);
	memset(tex, 0x5A, sizeof tex);
	lw_tile_frame(tex, 8, src, W, H, PITCH32, LW_PIXEL_XRGB8888);

	/* (0,0): block 0, texel 0: A R at bytes 0-1, G B at 32-33. */
	CHECK(tex[0] == 0xFF && tex[1] == 0x00 && tex[32] == 0x20 && tex[33] == 0x30);
	/* (1,1): texel 5: A R at 10-11, G B at 42-43. */
	CHECK(tex[10] == 0xFF && tex[11] == 0x10 && tex[42] == 0x21 && tex[43] == 0x32);
	/* (4,0): block 1 starts at byte 64. */
	CHECK(tex[64] == 0xFF && tex[65] == 0x00 && tex[96] == 0x24 && tex[97] == 0x34);
	/* (5,4): block 3 (byte 192), texel 1. */
	CHECK(tex[194] == 0xFF && tex[195] == 0x40 && tex[226] == 0x25 && tex[227] == 0x39);
	/* (6,0): block 1, texel 2: untouched. */
	CHECK(tex[68] == 0x5A && tex[100] == 0x5A);
}

/* The notes' pixels: alpha kept (opaque, transparent, in between). */
static void test_argb(void)
{
	uint32_t src[H][PITCH32 / 4];
	unsigned char tex[256];
	unsigned x, y;

	for (y = 0; y < H; y++)
		for (x = 0; x < PITCH32 / 4; x++)
			src[y][x] = (0x11u * (x + y)) << 24 | (0x10u * y << 16) | (0x20u + x) << 8 |
			            (0x30u + x + y);
	memset(tex, 0x5A, sizeof tex);
	lw_tile_argb(tex, 8, &src[0][0], W, H, PITCH32 / 4);

	/* (0,0): alpha 0 (transparent) kept, not forced opaque. */
	CHECK(tex[0] == 0x00 && tex[1] == 0x00 && tex[32] == 0x20 && tex[33] == 0x30);
	/* (1,1): texel 5, alpha 0x22. */
	CHECK(tex[10] == 0x22 && tex[11] == 0x10 && tex[42] == 0x21 && tex[43] == 0x32);
	/* (5,4): block 3, texel 1, alpha 0x99. */
	CHECK(tex[194] == 0x99 && tex[195] == 0x40 && tex[226] == 0x25 && tex[227] == 0x39);
	/* Past the width: untouched. */
	CHECK(tex[68] == 0x5A && tex[100] == 0x5A);
}

int main(void)
{
	test_size();
	test_16bit(LW_PIXEL_RGB565);
	test_16bit(LW_PIXEL_0RGB1555);
	test_32bit();
	test_argb();
	if (failures) {
		printf("FAIL tile: %d checks failed\n", failures);
		return 1;
	}
	printf("PASS tile\n");
	return 0;
}
