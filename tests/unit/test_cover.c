/* Box art (#16): a .cmp file's header taken or refused, a picture shrunk
 * into the cover's size (its shape kept, colours averaged, never
 * enlarged), and a cover placed in a box. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/cover.h"

static int failures;

#define CHECK(cond)                                                      \
	do {                                                             \
		if (!(cond)) {                                           \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                      \
		}                                                        \
	} while (0)

/* A header as tools/covers.py writes it. */
static void header(unsigned char *p, unsigned w, unsigned h)
{
	memset(p, 0, LW_COVER_HEADER);
	memcpy(p, "LWCV", 4);
	p[4] = 1; /* version */
	p[5] = 1; /* CMPR */
	p[8] = (unsigned char)(w >> 8);
	p[9] = (unsigned char)w;
	p[10] = (unsigned char)(h >> 8);
	p[11] = (unsigned char)h;
}

static size_t file_size(unsigned w, unsigned h)
{
	return LW_COVER_HEADER + (size_t)((w + 7) & ~7u) * ((h + 7) & ~7u) / 2;
}

static void headers(void)
{
	unsigned char p[LW_COVER_HEADER];
	struct lw_cover_cmp c;

	header(p, 168, 240);
	CHECK(lw_cover_cmp_header(p, sizeof p, file_size(168, 240), &c));
	CHECK(c.w == 168 && c.h == 240 && c.tex_w == 168 && c.tex_h == 240 &&
	      c.tex_bytes == 168 * 240 / 2);
	/* Sides not a multiple of 8: the texture rounded up. */
	header(p, 167, 233);
	CHECK(lw_cover_cmp_header(p, sizeof p, file_size(167, 233), &c));
	CHECK(c.w == 167 && c.h == 233 && c.tex_w == 168 && c.tex_h == 240);
	header(p, 1, 1);
	CHECK(lw_cover_cmp_header(p, sizeof p, LW_COVER_HEADER + 32, &c) && c.tex_bytes == 32);
	/* Refused: a size off by one byte, cut short, too large, empty. */
	header(p, 168, 240);
	CHECK(!lw_cover_cmp_header(p, sizeof p, file_size(168, 240) - 1, &c));
	CHECK(!lw_cover_cmp_header(p, sizeof p, file_size(168, 240) + 1, &c));
	CHECK(!lw_cover_cmp_header(p, LW_COVER_HEADER - 1, file_size(168, 240), &c));
	header(p, 169, 240);
	CHECK(!lw_cover_cmp_header(p, sizeof p, file_size(169, 240), &c));
	header(p, 168, 241);
	CHECK(!lw_cover_cmp_header(p, sizeof p, file_size(168, 241), &c));
	header(p, 0, 240);
	CHECK(!lw_cover_cmp_header(p, sizeof p, file_size(0, 240), &c));
	header(p, 168, 0);
	CHECK(!lw_cover_cmp_header(p, sizeof p, file_size(168, 0), &c));
	/* Another magic, version or format. */
	header(p, 168, 240);
	p[0] = 'X';
	CHECK(!lw_cover_cmp_header(p, sizeof p, file_size(168, 240), &c));
	header(p, 168, 240);
	p[4] = 2;
	CHECK(!lw_cover_cmp_header(p, sizeof p, file_size(168, 240), &c));
	header(p, 168, 240);
	p[5] = 0;
	CHECK(!lw_cover_cmp_header(p, sizeof p, file_size(168, 240), &c));
}

static uint32_t at(const uint32_t *p, unsigned w, unsigned x, unsigned y)
{
	return p[(size_t)y * w + x];
}

static void fit(void)
{
	uint32_t *src, *out;
	unsigned w, h, x, y;

	/* A picture that fits: copied as it is. */
	src = malloc(sizeof *src * 100 * 50);
	for (y = 0; y < 50; y++)
		for (x = 0; x < 100; x++)
			src[y * 100 + x] = 0xFF000000u | x << 16 | y << 8 | 7;
	out = lw_cover_fit(src, 100, 50, &w, &h);
	CHECK(out && w == 100 && h == 50 && memcmp(out, src, sizeof *src * 100 * 50) == 0);
	free(out);
	free(src);

	/* Twice the size: each output pixel the average of 2 x 2. Columns of
	 * 0 and 200 average to 100; rows of 10 and 30 in green to 20. */
	src = malloc(sizeof *src * 336 * 480);
	for (y = 0; y < 480; y++)
		for (x = 0; x < 336; x++)
			src[y * 336 + x] = 0xFF000000u | (x % 2 ? 200u : 0u) << 16 | (y % 2 ? 30u : 10u) << 8;
	out = lw_cover_fit(src, 336, 480, &w, &h);
	CHECK(out && w == 168 && h == 240);
	CHECK(out && at(out, w, 0, 0) == 0xFF641400u && at(out, w, 167, 239) == 0xFF641400u);
	free(out);
	free(src);

	/* Wide: the width fills, the shape kept (1000 x 500 -> 168 x 84). A
	 * left half black and a right half white stay so, the middle grey. */
	src = malloc(sizeof *src * 1000 * 500);
	for (y = 0; y < 500; y++)
		for (x = 0; x < 1000; x++)
			src[y * 1000 + x] = x < 500 ? 0xFF000000u : 0xFFFFFFFFu;
	out = lw_cover_fit(src, 1000, 500, &w, &h);
	CHECK(out && w == 168 && h == 84);
	CHECK(out && at(out, w, 0, 0) == 0xFF000000u && at(out, w, 167, 83) == 0xFFFFFFFFu);
	CHECK(out && at(out, w, 83, 40) == 0xFF000000u && at(out, w, 84, 40) == 0xFFFFFFFFu);
	free(out);
	free(src);

	/* Tall and thin: the height fills (10 x 2400 -> 1 x 240, at least 1). */
	src = malloc(sizeof *src * 10 * 2400);
	for (x = 0; x < 10 * 2400; x++)
		src[x] = 0xFF808080u;
	out = lw_cover_fit(src, 10, 2400, &w, &h);
	CHECK(out && w == 1 && h == 240 && at(out, w, 0, 120) == 0xFF808080u);
	free(out);
	free(src);

	/* Not a whole step: 3 -> 2 across, a sample split between two. */
	src = malloc(sizeof *src * 252 * 240);
	for (y = 0; y < 240; y++)
		for (x = 0; x < 252; x++)
			src[y * 252 + x] = x % 3 == 1 ? 0xFF00FF00u : 0xFF000000u;
	out = lw_cover_fit(src, 252, 240, &w, &h);
	CHECK(out && w == 168 && h == 160);
	/* Each output: 1 black + half the green of 3/2 samples: 255 / 3. */
	CHECK(out && at(out, w, 0, 0) == 0xFF005500u && at(out, w, 1, 0) == 0xFF005500u);
	free(out);
	free(src);
}

static void place(void)
{
	struct lw_cover_rect box = { 40, 72, 210, 300 }, r;

	/* A cover of the box's shape fills it; larger than itself (scaled). */
	lw_cover_place(168, 240, &box, &r);
	CHECK(r.x == 40 && r.y == 72 && r.w == 210 && r.h == 300);
	/* Wide: as wide as the box, centred up and down. */
	lw_cover_place(168, 120, &box, &r);
	CHECK(r.w == 210 && r.h == 150 && r.x == 40 && r.y == 72 + 75);
	/* Narrow: as tall, centred across. */
	lw_cover_place(100, 300, &box, &r);
	CHECK(r.h == 300 && r.w == 100 && r.x == 40 + 55 && r.y == 72);
	/* Nothing to place: the box. */
	lw_cover_place(0, 0, &box, &r);
	CHECK(r.x == box.x && r.y == box.y && r.w == box.w && r.h == box.h);
	/* Very thin: at least a pixel. */
	lw_cover_place(1, 10000, &box, &r);
	CHECK(r.w == 1 && r.h == 300);
}

int main(void)
{
	headers();
	fit();
	place();
	if (failures) {
		fprintf(stderr, "test_cover: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_cover: all checks passed\n");
	return 0;
}
