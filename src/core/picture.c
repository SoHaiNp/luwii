/* Where the game's picture goes on the screen: see picture.h. */
#include "core/picture.h"

#include <math.h>

bool lw_picture_place(unsigned frame_w, unsigned frame_h, double aspect, unsigned screen_w,
                      unsigned screen_h, double pixel_aspect, struct lw_picture *out)
{
	unsigned rows;
	long w = 0, h = 0;

	if (!frame_w || !frame_h || !screen_w || !screen_h)
		return false;
	rows = screen_h / frame_h;
	if (!(aspect > 0))
		aspect = (double)frame_w / (double)frame_h;
	if (!(pixel_aspect > 0))
		pixel_aspect = 1;
	if (rows == 0)
		rows = 1; /* taller than the screen: one line per line, cut, centred */
	for (; rows >= 1; rows--) {
		h = (long)frame_h * (long)rows;
		w = lround((double)h * aspect / pixel_aspect);
		if (w <= (long)screen_w)
			break;
		if ((double)w <= (double)screen_w * (1 + LW_PICTURE_SQUEEZE_MAX)) {
			w = (long)screen_w;
			break;
		}
		if (rows == 1) { /* too wide even at one line per line: squeezed */
			w = (long)screen_w;
			break;
		}
	}
	if (w < 1)
		w = 1;
	out->w = (int)w;
	out->h = (int)h;
	out->x = (int)(((long)screen_w - w) / 2);
	out->y = (int)(((long)screen_h - h) / 2);
	out->rows = rows;
	out->whole = (unsigned)(w / (long)frame_w);
	if (out->whole == 0)
		out->whole = 1;
	out->shape = (double)w * pixel_aspect / ((double)h * aspect);
	return true;
}

double lw_picture_pixel_aspect(bool lines_625, unsigned fb_width, unsigned vi_width,
                               unsigned efb_height, unsigned vi_height)
{
	double vi = lines_625 ? 59.0 / 54.0 : 10.0 / 11.0;

	if (!fb_width || !vi_width || !efb_height || !vi_height)
		return vi;
	return vi * ((double)vi_width / fb_width) * ((double)efb_height / vi_height);
}
