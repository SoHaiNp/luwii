/* Box art: see cover.h. */
#include "core/cover.h"

#include <stdlib.h>
#include <string.h>

#define FORMAT_VERSION 1
#define FORMAT_CMPR 1

static unsigned be16(const unsigned char *p)
{
	return (unsigned)p[0] << 8 | p[1];
}

bool lw_cover_cmp_header(const void *head, size_t head_size, size_t file_size,
                         struct lw_cover_cmp *out)
{
	const unsigned char *p = head;
	unsigned w, h, tw, th;

	if (head_size < LW_COVER_HEADER || memcmp(p, "LWCV", 4) != 0 || p[4] != FORMAT_VERSION ||
	    p[5] != FORMAT_CMPR)
		return false;
	w = be16(p + 8);
	h = be16(p + 10);
	if (!w || !h || w > LW_COVER_W || h > LW_COVER_H)
		return false;
	tw = (w + 7) & ~7u;
	th = (h + 7) & ~7u;
	if (file_size != LW_COVER_HEADER + (size_t)tw * th / 2)
		return false;
	out->w = w;
	out->h = h;
	out->tex_w = tw;
	out->tex_h = th;
	out->tex_bytes = (size_t)tw * th / 2;
	return true;
}

/* The shrunk size: the largest that fits, shape kept, at least 1. */
static void fit_size(unsigned w, unsigned h, unsigned *ow, unsigned *oh)
{
	/* k = min(W / w, H / h, 1), in integers: compare W * h with H * w. */
	if (w <= LW_COVER_W && h <= LW_COVER_H) {
		*ow = w;
		*oh = h;
	} else if ((unsigned long)LW_COVER_W * h <= (unsigned long)LW_COVER_H * w) {
		*ow = LW_COVER_W;
		*oh = (unsigned)(((unsigned long)h * LW_COVER_W + w / 2) / w);
	} else {
		*oh = LW_COVER_H;
		*ow = (unsigned)(((unsigned long)w * LW_COVER_H + h / 2) / h);
	}
	if (!*ow)
		*ow = 1;
	if (!*oh)
		*oh = 1;
}

/* Output sample i of n, from a source of len: the span [i*len/n,
 * (i+1)*len/n) in 1/n units, each source sample weighted by the part of
 * it inside. Sums in 1/n of a sample: a weight is at most n. */
static void average_row(const uint32_t *src, size_t step, unsigned len, unsigned n,
                        uint32_t *acc_r, uint32_t *acc_g, uint32_t *acc_b, unsigned count)
{
	unsigned i;

	for (i = 0; i < count; i++) {
		unsigned long a = (unsigned long)i * len, b = (unsigned long)(i + 1) * len;
		unsigned long r = 0, g = 0, bl = 0, j;

		for (j = a / n; j * n < b && j < len; j++) {
			unsigned long lo = j * n > a ? j * n : a, hi = (j + 1) * n < b ? (j + 1) * n : b;
			unsigned long wgt = hi - lo;
			uint32_t px = src[j * step];

			r += ((px >> 16) & 0xFF) * wgt;
			g += ((px >> 8) & 0xFF) * wgt;
			bl += (px & 0xFF) * wgt;
		}
		/* The span holds len/n source samples: the sum over len. */
		acc_r[i] = (uint32_t)((r + len / 2) / len);
		acc_g[i] = (uint32_t)((g + len / 2) / len);
		acc_b[i] = (uint32_t)((bl + len / 2) / len);
	}
}

uint32_t *lw_cover_fit(const uint32_t *argb, unsigned w, unsigned h, unsigned *ow, unsigned *oh)
{
	unsigned nw, nh, x, y;
	uint32_t *mid, *out, *col_r, *col_g, *col_b, *row_r, *row_g, *row_b;

	fit_size(w, h, &nw, &nh);
	*ow = nw;
	*oh = nh;
	out = malloc(sizeof *out * nw * nh);
	if (!out)
		return NULL;
	if (nw == w && nh == h) {
		memcpy(out, argb, sizeof *out * w * h);
		return out;
	}
	/* Rows first (w -> nw, every source row), then columns (h -> nh). */
	mid = malloc(sizeof *mid * (size_t)nw * h);
	row_r = malloc(sizeof *row_r * nw * 3);
	col_r = malloc(sizeof *col_r * nh * 3);
	if (!mid || !row_r || !col_r) {
		free(mid);
		free(row_r);
		free(col_r);
		free(out);
		return NULL;
	}
	row_g = row_r + nw;
	row_b = row_g + nw;
	col_g = col_r + nh;
	col_b = col_g + nh;
	for (y = 0; y < h; y++) {
		average_row(argb + (size_t)y * w, 1, w, nw, row_r, row_g, row_b, nw);
		for (x = 0; x < nw; x++)
			mid[(size_t)y * nw + x] = 0xFF000000u | row_r[x] << 16 | row_g[x] << 8 | row_b[x];
	}
	for (x = 0; x < nw; x++) {
		average_row(mid + x, nw, h, nh, col_r, col_g, col_b, nh);
		for (y = 0; y < nh; y++)
			out[(size_t)y * nw + x] = 0xFF000000u | col_r[y] << 16 | col_g[y] << 8 | col_b[y];
	}
	free(mid);
	free(row_r);
	free(col_r);
	return out;
}

void lw_cover_place(unsigned cw, unsigned ch, const struct lw_cover_rect *box,
                    struct lw_cover_rect *out)
{
	long w, h;

	if (!cw || !ch || box->w <= 0 || box->h <= 0) {
		*out = *box;
		return;
	}
	/* min(box.w / cw, box.h / ch), in integers. */
	if ((long)box->w * ch <= (long)box->h * cw) {
		w = box->w;
		h = ((long)ch * box->w + cw / 2) / cw;
	} else {
		h = box->h;
		w = ((long)cw * box->h + ch / 2) / ch;
	}
	if (w < 1)
		w = 1;
	if (h < 1)
		h = 1;
	out->w = (int)w;
	out->h = (int)h;
	out->x = box->x + (box->w - out->w) / 2;
	out->y = box->y + (box->h - out->h) / 2;
}
