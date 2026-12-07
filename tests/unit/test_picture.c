/* Unit tests for src/core/picture.c (#106): the picture's place and width
 * for Gambatte's and FCEUmm's geometry, on the Wii's screen and a PC's.
 * Run by `make test`. */
#include <math.h>
#include <stdio.h>

#include "core/picture.h"

static int failures;

#define CHECK(cond)                                                          \
	do {                                                                 \
		if (!(cond)) {                                               \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
			        __LINE__, #cond);                            \
			failures++;                                          \
		}                                                            \
	} while (0)

#define NEAR(a, b) (fabs((a) - (b)) < 1e-4)

/* The Wii's NTSC 480i (libogc's TVNtsc480IntDf) and the cores' ratios, as
 * the cores give them. */
#define WII_PIXEL (10.0 / 11.0)
#define NES_8_7 (256 * (8.0 / 7.0) / 224)
#define NES_4_3 ((256 / (224 * (256.0 / 240.0))) * 4.0 / 3.0)
#define GB (160.0f / 144.0f) /* a float, as retro_game_geometry carries it */

static void check(const char *what, unsigned fw, unsigned fh, double aspect, unsigned sw,
                  unsigned sh, double pixel, int x, int y, int w, int h, unsigned rows,
                  unsigned whole)
{
	struct lw_picture p;

	lw_picture_place(fw, fh, aspect, sw, sh, pixel, &p);
	if (p.x != x || p.y != y || p.w != w || p.h != h || p.rows != rows || p.whole != whole) {
		fprintf(stderr,
		        "%s: got %dx%d at (%d,%d), %u rows, %u whole; want %dx%d at (%d,%d), %u, %u\n",
		        what, p.w, p.h, p.x, p.y, p.rows, p.whole, w, h, x, y, rows, whole);
		failures++;
	}
}

static void test_wii_pixel(void)
{
	/* 480i, 480p and EURGB60: 640 of 640 VI pixels, 480 of 480 lines. */
	CHECK(NEAR(lw_picture_pixel_aspect(false, 640, 640, 480, 480), 10.0 / 11.0));
	/* PAL 576i with a 480-line framebuffer (TVPal576IntDfScale): each line
	 * spans 576/480 TV lines; the pixel ends up about as wide as NTSC's. */
	CHECK(NEAR(lw_picture_pixel_aspect(true, 640, 640, 480, 576),
	           59.0 / 54.0 * 480.0 / 576.0));
	/* PAL 528 lines (TVPal528IntDf): one line per line. */
	CHECK(NEAR(lw_picture_pixel_aspect(true, 640, 640, 528, 528), 59.0 / 54.0));
	/* The 240-line modes: each framebuffer line is two TV lines. */
	CHECK(NEAR(lw_picture_pixel_aspect(false, 640, 640, 240, 480), 5.0 / 11.0));
	/* A 320-wide framebuffer stretched by the VI to 640: twice as wide. */
	CHECK(NEAR(lw_picture_pixel_aspect(false, 320, 640, 480, 480), 20.0 / 11.0));
	/* Nonsense sizes fall back to the VI's own pixel. */
	CHECK(NEAR(lw_picture_pixel_aspect(false, 0, 640, 480, 480), 10.0 / 11.0));
}

static void test_zero(void)
{
	struct lw_picture p;

	CHECK(!lw_picture_place(160, 0, GB, 640, 480, 1, &p));
	CHECK(!lw_picture_place(0, 144, GB, 640, 480, 1, &p));
	CHECK(!lw_picture_place(160, 144, GB, 640, 0, 1, &p));
	CHECK(lw_picture_place(160, 144, GB, 640, 480, 1, &p));
}

static void test_wii(void)
{
	struct lw_picture p;

	/* The Game Boy: 3 lines per line (432 of 480), and 528 wide, not
	 * 480: 432 * 10/9 * 11/10, its square pixels on the TV. */
	check("GB on the Wii", 160, 144, GB, 640, 480, WII_PIXEL, 56, 24, 528, 432, 3, 3);
	/* The NES at 8:7: 448 lines, and 644 wide at its shape: cut to 640
	 * (0.6% narrower), 2.5 Wii pixels per NES pixel. */
	check("NES 8:7 on the Wii", 256, 224, NES_8_7, 640, 480, WII_PIXEL, 0, 16, 640, 448, 2, 2);
	lw_picture_place(256, 224, NES_8_7, 640, 480, WII_PIXEL, &p);
	CHECK(p.shape > 0.994 && p.shape < 0.995);
	/* Its whole 240 lines (the core's overscan shown): 2 lines per line
	 * fit 480 exactly. */
	check("NES 240 lines", 256, 240, 256 * (8.0 / 7.0) / 240, 640, 480, WII_PIXEL, 0, 0, 640,
	      480, 2, 2);
	/* FCEUmm's "4:3" (not LuWii's choice): 704 wide at 448 lines, 10% too
	 * wide, squeezed to 640 rather than halved; a 320x224 core at 4:3
	 * (657) the same. */
	check("NES 4:3", 256, 224, NES_4_3, 640, 480, WII_PIXEL, 0, 16, 640, 448, 2, 2);
	check("320x224 at 4:3", 320, 224, 4.0 / 3.0, 640, 480, WII_PIXEL, 0, 16, 640, 448, 2, 2);
	/* Twice as wide as tall: 986 at 448 lines is too much to squeeze, so
	 * one line per line, at its shape. */
	check("2:1", 256, 224, 2.0, 640, 480, WII_PIXEL, 73, 128, 493, 224, 1, 1);
	/* No ratio from the core: square pixels, on the TV too. */
	check("NES no ratio", 256, 224, 0, 640, 480, WII_PIXEL, 38, 16, 563, 448, 2, 2);
	/* The PAL 576i mode: 480 framebuffer lines, its own pixel. */
	lw_picture_place(160, 144, GB, 640, 480, lw_picture_pixel_aspect(true, 640, 640, 480, 576),
	                 &p);
	CHECK(p.h == 432 && p.w == 527 && p.x == 56);
}

static void test_square(void)
{
	/* A PC window: square pixels. The Game Boy as before #106, whole
	 * multiples (acid2.py's 3x window and 1024x768 full screen). */
	check("GB 3x window", 160, 144, GB, 480, 432, 1, 0, 0, 480, 432, 3, 3);
	check("GB full screen", 160, 144, GB, 1024, 768, 1, 112, 24, 800, 720, 5, 5);
	/* The NES: its height a whole multiple, its width 8/7 wider. */
	check("NES 3x window", 256, 224, NES_8_7, 878, 672, 1, 0, 0, 878, 672, 3, 3);
	check("NES full screen", 256, 224, NES_8_7, 1024, 768, 1, 73, 48, 878, 672, 3, 3);
	/* A window too narrow for the shape at 3 lines (878, more than 10% over
	 * 780): 2 lines per line. */
	check("NES narrow window", 256, 224, NES_8_7, 780, 672, 1, 97, 112, 585, 448, 2, 2);
	/* A frame larger than the screen: one line per line (cut at the top
	 * and bottom, centred), the width squeezed to the screen's. */
	check("too large", 320, 240, 0, 160, 144, 1, 0, -48, 160, 240, 1, 1);
	/* A negative ratio, or NaN, is no ratio. */
	check("negative ratio", 160, 144, -1, 480, 432, 1, 0, 0, 480, 432, 3, 3);
	check("NaN ratio", 160, 144, NAN, 480, 432, 1, 0, 0, 480, 432, 3, 3);
}

/* Negative control: the comparison check() makes must fail for the Game
 * Boy's old width on the Wii (480 at (80,24)), or it proves nothing. */
static void test_negative(void)
{
	struct lw_picture p;

	lw_picture_place(160, 144, GB, 640, 480, WII_PIXEL, &p);
	if (p.x == 80 && p.w == 480) {
		fprintf(stderr, "negative control: the Game Boy's old 480 width came out on the Wii\n");
		failures++;
	}
}

int main(void)
{
	test_wii_pixel();
	test_zero();
	test_wii();
	test_square();
	test_negative();
	if (failures) {
		fprintf(stderr, "test_picture: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_picture: all passed\n");
	return 0;
}
