/* Wii backend (libogc): shared declarations between its files. */
#ifndef LUWII_PLATFORM_WII_H
#define LUWII_PLATFORM_WII_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/frontend.h"
#include "core/pace.h"

/* ---- video.c ---------------------------------------------------------- */

/* The video interface (VI) in the console's preferred mode (480i, 480p or
 * PAL, as set in the Wii's settings) and two framebuffers, black. First
 * thing at boot, so that an error can be shown on screen (lw_wii_video_text). */
bool lw_wii_video_init(void);
/* The display's refresh rate: 50 Hz (PAL) or 59.94 Hz (all the others). */
double lw_wii_video_refresh_hz(void);
/* "640x480 interlaced, NTSC" and the like, for the log. */
const char *lw_wii_video_mode_name(void);
/* The GPU (GX) and the texture for the core's largest frame. */
bool lw_wii_video_start(const struct lw_av_info *av, enum lw_pixel_format format);
/* lw_platform.video: converts the frame into the texture (4x4 tiles). */
void lw_wii_video_frame(void *user, const void *pixels, unsigned width, unsigned height,
                        size_t pitch, enum lw_pixel_format format);
/* Draws the last frame (whole multiples of its size, centred, black bars)
 * into the GPU's framebuffer and waits for the GPU. */
void lw_wii_video_draw(void);
/* Writes what lw_wii_video_draw left in the GPU's framebuffer (EFB) as a
 * PPM (for tests); call between draw and show. */
bool lw_wii_video_screenshot(const char *path);
/* After lw_wii_video_show: what the TV got (the XFB, back to RGB). */
bool lw_wii_video_screenshot_tv(const char *path);
/* Copies the picture to the TV's framebuffer and waits for the next
 * vertical blank. Returns how many blanks passed since the last call (1
 * when on time). */
unsigned lw_wii_video_show(void);
/* The scale the picture was drawn at (0 before the first frame). */
unsigned lw_wii_video_scale(void);
/* Stops GX drawing and shows text on the screen (libogc's console), for an
 * error the player must see. printf then writes there. */
void lw_wii_video_text(void);

/* ---- audio.c ---------------------------------------------------------- */

/* The DSP mixer (AESND) with one stereo voice fed from a ring buffer. Plays
 * once the buffer holds its target (about 60 ms). */
bool lw_wii_audio_open(double core_rate);
/* lw_platform.audio. */
size_t lw_wii_audio_push(void *user, const int16_t *frames, size_t count);
/* Once per refresh: starts playback when the buffer is full enough, and sets
 * the playback rate (core/pace.h). */
void lw_wii_audio_update(const struct lw_pace *pace);
/* Logs the statistics (played, dropped and missing audio) and stops; a
 * second call does nothing. */
void lw_wii_audio_close(void);

/* ---- input.c ---------------------------------------------------------- */

void lw_wii_input_init(void);
/* lw_platform.input_poll and input_state: player 1 is the first Wii Remote
 * (held sideways), its Classic Controller and the first GameCube
 * controller, all at once. */
void lw_wii_input_poll(void *user);
int16_t lw_wii_input_state(void *user, unsigned port, unsigned device, unsigned index,
                           unsigned id);
/* HOME on the Wii Remote or the Classic, or Start + Z held for a second on
 * the GameCube controller (seen by the last poll). */
bool lw_wii_input_quit(void);

#endif
