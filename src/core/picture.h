/* Where the game's picture goes on the screen, and how wide (#106).
 *
 * The core says how wide its picture should look: retro_game_geometry's
 * aspect_ratio, the width of the whole frame over its height as on the
 * original console's screen. FCEUmm gives 256x224 at 8:7 pixels (1.306,
 * the NES on a TV), Gambatte 160/144 (the Game Boy's square pixels). A core
 * that gives 0 or less means square pixels (base_width / base_height, as
 * the libretro API says). The picture keeps that shape: the frontend picks
 * no other ratio of its own (the player's choices come with the settings,
 * #36).
 *
 * The screen's pixels need not be square. A PC's are; the Wii's are not:
 * its video interface sends 858 pixels a line (libogc's timings), 13.5 MHz
 * at 15.734 kHz in the interlaced modes (27 MHz at twice the line rate in
 * 480p: the same shape), while a square pixel at 480 lines needs 12.27 MHz,
 * so a Wii pixel is 10/11 as wide as it is tall on a 4:3 TV (59/54 on a
 * 576-line PAL one, before the mode's own stretching: see
 * lw_picture_pixel_aspect). The width in screen pixels is then
 *
 *     height * aspect_ratio / pixel_aspect
 *
 * The height stays a whole multiple of the frame's (every line of the game
 * the same number of screen lines: 448 for the NES's 224, as 480i shows
 * them), the largest that fits; the width follows the ratio, so it is
 * often not a whole multiple of the frame's (the NES: 2.5 Wii pixels per
 * NES pixel). If the width does not fit, it is squeezed to the screen's
 * when it is at most 10% too wide: the NES at 8:7 needs 644 of the Wii's
 * 640 (0.6% narrower than its real shape), a 4:3 picture of 448 lines
 * 657 to 704 (640 pixels at 13.5 MHz are about 90% of a 4:3 TV's line;
 * a wider framebuffer is a setting for later, #36). Wider still, the next
 * smaller height is tried; at one line per line, the width is squeezed
 * whatever it takes. Centred on black.
 *
 * Pure (no platform, no allocation); unit tested (tests/unit/test_picture.c).
 */
#ifndef LUWII_CORE_PICTURE_H
#define LUWII_CORE_PICTURE_H

#include <stdbool.h>

/* How much wider than the screen the shape may be before the height
 * shrinks: the width is squeezed to the screen's instead. */
#define LW_PICTURE_SQUEEZE_MAX 0.10

struct lw_picture {
	int x, y, w, h;   /* in screen pixels; y < 0 if the frame is taller than the screen */
	unsigned rows;    /* screen lines per line of the game */
	unsigned whole;   /* whole screen pixels per game pixel that fit in w (at least 1) */
	double shape;     /* the width drawn over the width the core's shape asks for (1: exact) */
};

/* Places a frame_w x frame_h frame (the core's frame this refresh) on a
 * screen_w x screen_h screen whose pixels are pixel_aspect as wide as they
 * are tall (1 for square; 0 or less, or NaN, is taken as 1), at the core's
 * aspect (0 or less, or NaN: square pixels). False, and nothing to draw,
 * if a size is 0. */
bool lw_picture_place(unsigned frame_w, unsigned frame_h, double aspect, unsigned screen_w,
                      unsigned screen_h, double pixel_aspect, struct lw_picture *out);

/* The width over the height of one framebuffer pixel on the TV, for a
 * Wii video mode: the VI's pixel, 858 a line (10/11 of a line's height on
 * 525-line TVs, 59/54 on 625-line ones: ITU-R BT.601), times how many VI
 * pixels one framebuffer pixel spans (vi_width / fb_width), over how many
 * TV lines one framebuffer line spans (vi_height / efb_height: 2 in the
 * 240-line modes, 576/480 in libogc's PAL 576i with a 480-line
 * framebuffer). */
double lw_picture_pixel_aspect(bool lines_625, unsigned fb_width, unsigned vi_width,
                               unsigned efb_height, unsigned vi_height);

#endif
