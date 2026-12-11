/* Video on the Wii: the core's frame becomes a GX texture (4x4 tiles, see
 * tile.h), drawn into the GPU's framebuffer (EFB, 640x480 or so), centred on
 * black; each refresh the EFB is copied to one of two TV framebuffers (XFB),
 * which the video interface (VI) shows from the next vertical blank on.
 *
 * The picture's place and width are core/picture.h's (#106): the core's
 * aspect ratio, on the Wii's pixels (10/11 as wide as tall on a 4:3 TV), so
 * the NES's 256x224 at 8:7 becomes 640x448 and the Game Boy's 160x144
 * 528x432. The height is a whole multiple of the frame's; the width often
 * is not (2.5 Wii pixels per NES pixel, 3.3 per Game Boy pixel). Three ways
 * to fill those columns (lw_wii_video_set_scaler, --test-scaler). On a real
 * CRT over AV the three were hard to tell apart; the maintainer chose
 * nearest, as BizHawk and Mesen default to; the other two wait for the
 * settings screen (#36):
 *   - nearest (the default): one rectangle, each column the nearest game
 *     pixel's; columns of uneven width (2, 3, 2, 3... for the NES);
 *   - linear: the texture's bilinear filter across, one rectangle per game
 *     line, sampled at that line's centre so the filter never blends two
 *     lines (each line a band of whole screen lines, as with nearest);
 *   - sharp: the frame drawn first at the whole multiple that fits
 *     (nearest: 512x224 for the NES), copied from the EFB into a texture
 *     (no copy filter), then drawn as linear: only the columns where two
 *     game pixels meet are blended.
 * At the edges, the filter clamps to the texture's: exact when the frame
 * fills the texture's width (the NES's 256, the Game Boy's 160). A
 * narrower frame (a core's smaller geometry) is sampled from its first
 * column's centre to its last's instead, so that nothing beyond it bleeds
 * in (half a game pixel lost at each side).
 *
 * The copy applies the mode's vertical filter: on 480i this is the console's
 * "deflicker", which softens one-line details that would flicker on a CRT.
 * Output modes are the console's own setting (VIDEO_GetPreferredMode): 480i,
 * 480p with a component cable, PAL 576i, or EURGB60.
 *
 * On-screen notes (core/osd.h: the achievement popup, as in the prototype)
 * are drawn by core/osd into an ARGB buffer when the note changes, turned
 * into an RGBA8 texture and blended over the picture, in screen pixels (the
 * EFB's), never into the core's frame. The health overlay (core/health.h,
 * #13) is a panel drawn the same way, in the top left corner, when its text
 * changes (once a second); its buffers are made at start with the notes'
 * (the frame path never allocates), about 270 KB.
 *
 * Before a game, a whole screen (the game list, core/game_list.h) can be
 * shown the same way: drawn into an ARGB buffer the size of the EFB, made
 * an RGBA8 texture, drawn by lw_wii_video_draw while no game frame came
 * (1.4 MB on a 640x528 screen, made once and kept). The game list's covers
 * (#16, lw_wii_video_covers, textures of covers.c) are drawn first, the
 * screen over them: its alpha 0 shows a cover, its partial alpha dims one.
 */
#include "platform/wii/wii.h"

#include <errno.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>

#include <gccore.h>

#include "core/health.h"
#include "core/log.h"
#include "core/osd.h"
#include "core/picture.h"
#include "platform/wii/tile.h"

#define MOD "gx"
#define FIFO_SIZE (256 * 1024)

static GXRModeObj *rmode;
static void *xfb[2];
static unsigned current_xfb;
static void *fifo;
static bool gx_on;

static void *tex;
static size_t tex_bytes;
static unsigned tex_w, tex_h;
static enum lw_pixel_format tex_format;
static GXTexObj tex_obj;
static unsigned frame_w, frame_h;
static bool bad_frame_logged;

/* The picture's place (core/picture.h), for frame_w x frame_h at the
 * core's aspect: worked out again when either changes. */
enum scaler { SCALER_NEAREST, SCALER_LINEAR, SCALER_SHARP };
static const char *const scaler_names[] = { "nearest", "linear", "sharp" };
static enum scaler scaler;
static struct lw_picture pic;
static unsigned pic_frame_w, pic_frame_h;
static float pic_aspect;

/* The sharp scaler's texture: the frame at its whole multiple, copied
 * from the EFB (fbWidth x the core's largest height, RGBA8). */
static void *sharp_tex;
static size_t sharp_bytes;
static unsigned sharp_tex_h;
static GXTexObj sharp_obj;
static volatile u32 retraces; /* counted by the VI interrupt */
static u32 last_retrace;

/* The note: drawn by core/osd into osd_pixels (the largest box), tiled
 * into osd_tex. */
static uint32_t *osd_pixels;
static void *osd_tex;
static size_t osd_bytes;
static unsigned osd_tex_w, osd_tex_h;
static int osd_max_w, osd_max_h; /* osd_pixels' size */
static GXTexObj osd_obj;
static struct lw_osd_box osd_box;
static bool osd_ready, osd_failed;

/* The health panel: the same, for its largest box. */
static uint32_t *panel_pixels;
static void *panel_tex;
static size_t panel_bytes;
static unsigned panel_tex_w, panel_tex_h;
static GXTexObj panel_obj;
static struct lw_osd_box panel_box;
static bool panel_ready, panel_failed;

/* A whole screen before the game (lw_wii_video_screen). */
static void *screen_tex;
static size_t screen_bytes;
static unsigned screen_tex_w, screen_tex_h;
static GXTexObj screen_obj;
static struct lw_osd_box screen_box;
static bool screen_ready;
/* The game list's covers, drawn under the screen (lw_wii_video_covers). */
static struct lw_wii_video_cover covers[LW_WII_VIDEO_COVERS];
static size_t n_covers;

static void on_retrace(u32 count)
{
	retraces = count;
}

static bool is_pal50(void)
{
	unsigned standard = rmode->viTVMode >> 2;

	return standard == VI_PAL || standard == VI_DEBUG_PAL;
}

/* One EFB pixel's width over its height on the TV, for this mode. */
static double pixel_aspect(void)
{
	return lw_picture_pixel_aspect(is_pal50(), rmode->fbWidth, rmode->viWidth,
	                               rmode->efbHeight, rmode->viHeight);
}

bool lw_wii_video_set_scaler(const char *name)
{
	unsigned i;

	for (i = 0; i < sizeof scaler_names / sizeof scaler_names[0]; i++)
		if (strcmp(name, scaler_names[i]) == 0) {
			scaler = (enum scaler)i;
			return true;
		}
	return false;
}

bool lw_wii_video_init(void)
{
	VIDEO_Init();
	rmode = VIDEO_GetPreferredMode(NULL);
	if (!rmode)
		return false;
	xfb[0] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
	xfb[1] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
	VIDEO_Configure(rmode);
	VIDEO_SetPostRetraceCallback(on_retrace);
	VIDEO_ClearFrameBuffer(rmode, xfb[0], COLOR_BLACK);
	VIDEO_ClearFrameBuffer(rmode, xfb[1], COLOR_BLACK);
	VIDEO_SetNextFramebuffer(xfb[0]);
	current_xfb = 1; /* the first copy goes to the one not on screen */
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();
	if (rmode->viTVMode & VI_NON_INTERLACE)
		VIDEO_WaitVSync();
	return true;
}

struct _gx_rmodeobj *lw_wii_video_mode(void)
{
	return rmode;
}

void *lw_wii_video_xfb(void)
{
	return rmode ? xfb[0] : NULL;
}

double lw_wii_video_refresh_hz(void)
{
	return is_pal50() ? 50.0 : 60.0 / 1.001;
}

const char *lw_wii_video_mode_name(void)
{
	static char name[64];
	static const char *const standards[] = { "NTSC", "PAL", "PAL-M", "debug", "debug PAL",
		                                     "EURGB60" };
	unsigned standard = rmode->viTVMode >> 2;
	unsigned scan = rmode->viTVMode & 3;

	snprintf(name, sizeof name, "%ux%u %s, %s", (unsigned)rmode->fbWidth,
	         (unsigned)rmode->efbHeight,
	         scan == VI_PROGRESSIVE ? "progressive" : scan == VI_NON_INTERLACE ? "240p-style" : "interlaced",
	         standard < sizeof standards / sizeof standards[0] ? standards[standard] : "unknown");
	return name;
}

static u8 gx_format(enum lw_pixel_format format)
{
	switch (format) {
	case LW_PIXEL_XRGB8888:
		return GX_TF_RGBA8;
	case LW_PIXEL_RGB565:
		return GX_TF_RGB565;
	default:
		return GX_TF_RGB5A3; /* 0RGB1555, top bit set by tile.c */
	}
}

/* The panel's buffers, once, for its largest box on this screen (at
 * start: the frame path never allocates). */
static bool panel_alloc(void)
{
	struct lw_osd_box max;

	if (panel_tex)
		return true;
	if (panel_failed || !lw_osd_panel_layout(rmode->fbWidth, rmode->efbHeight,
	                                         LW_HEALTH_COLS, LW_HEALTH_LINES, &max))
		return false;
	lw_tile_size((unsigned)max.w, (unsigned)max.h, LW_PIXEL_XRGB8888, &panel_tex_w, &panel_tex_h,
	             &panel_bytes);
	panel_pixels = malloc(sizeof *panel_pixels * (size_t)max.w * (size_t)max.h);
	panel_tex = memalign(32, panel_bytes);
	if (!panel_pixels || !panel_tex) {
		LW_LOGW(MOD, "no memory for the health overlay (%lu bytes): it will not show",
		        (unsigned long)panel_bytes);
		free(panel_pixels);
		free(panel_tex);
		panel_pixels = NULL;
		panel_tex = NULL;
		panel_failed = true;
		return false;
	}
	memset(panel_tex, 0, panel_bytes);
	GX_InitTexObj(&panel_obj, panel_tex, (u16)panel_tex_w, (u16)panel_tex_h, GX_TF_RGBA8,
	              GX_CLAMP, GX_CLAMP, GX_FALSE);
	GX_InitTexObjLOD(&panel_obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
	return true;
}

/* The whole-screen texture (the game list, the HOME menu), once: before
 * the first game at the latest, so that opening the menu never allocates. */
static bool screen_alloc(void)
{
	if (screen_tex)
		return true;
	lw_tile_size(rmode->fbWidth, rmode->efbHeight, LW_PIXEL_XRGB8888, &screen_tex_w,
	             &screen_tex_h, &screen_bytes);
	screen_tex = memalign(32, screen_bytes);
	if (!screen_tex) {
		LW_LOGE(MOD, "out of memory for a screen (%lu bytes)", (unsigned long)screen_bytes);
		return false;
	}
	GX_InitTexObj(&screen_obj, screen_tex, (u16)screen_tex_w, (u16)screen_tex_h, GX_TF_RGBA8,
	              GX_CLAMP, GX_CLAMP, GX_FALSE);
	GX_InitTexObjLOD(&screen_obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
	screen_box.x = screen_box.y = 0;
	screen_box.w = rmode->fbWidth;
	screen_box.h = rmode->efbHeight;
	screen_box.scale = 1;
	screen_box.compact = false;
	return true;
}

/* The GPU, once (for the game list or the game, whichever comes first):
 * its command queue, the framebuffer and its copy to the TV, and one
 * textured rectangle in screen pixels. */
static bool gx_start(void)
{
	Mtx44 projection;
	Mtx identity;
	f32 yscale;
	u32 xfb_height;

	if (gx_on)
		return true;
	fifo = memalign(32, FIFO_SIZE);
	if (!fifo) {
		LW_LOGE(MOD, "out of memory for the GPU queue");
		return false;
	}
	memset(fifo, 0, FIFO_SIZE);
	GX_Init(fifo, FIFO_SIZE);
	gx_on = true;

	/* Framebuffer, copy to the TV framebuffer, and the copy's filters. */
	GX_SetCopyClear((GXColor){ 0, 0, 0, 0xFF }, GX_MAX_Z24);
	GX_SetViewport(0, 0, rmode->fbWidth, rmode->efbHeight, 0, 1);
	yscale = GX_GetYScaleFactor(rmode->efbHeight, rmode->xfbHeight);
	xfb_height = GX_SetDispCopyYScale(yscale);
	GX_SetScissor(0, 0, rmode->fbWidth, rmode->efbHeight);
	GX_SetDispCopySrc(0, 0, rmode->fbWidth, rmode->efbHeight);
	GX_SetDispCopyDst(rmode->fbWidth, xfb_height);
	GX_SetCopyFilter(rmode->aa, rmode->sample_pattern, GX_TRUE, rmode->vfilter);
	GX_SetFieldMode(rmode->field_rendering,
	                rmode->viHeight == 2 * rmode->xfbHeight ? GX_ENABLE : GX_DISABLE);
	GX_SetPixelFmt(rmode->aa ? GX_PF_RGB565_Z16 : GX_PF_RGB8_Z24, GX_ZC_LINEAR);
	GX_SetDispCopyGamma(GX_GM_1_0);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
	GX_SetColorUpdate(GX_TRUE);
	GX_SetAlphaUpdate(GX_FALSE);
	GX_SetClipMode(GX_CLIP_DISABLE);

	/* One textured rectangle in screen pixels: positions as 16-bit
	 * integers, texture coordinates as floats, the texel's colour as is. */
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XY, GX_S16, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
	GX_SetNumChans(0);
	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
	GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
	guOrtho(projection, 0, rmode->efbHeight, 0, rmode->fbWidth, 0, 1);
	GX_LoadProjectionMtx(projection, GX_ORTHOGRAPHIC);
	guMtxIdentity(identity);
	GX_LoadPosMtxImm(identity, GX_PNMTX0);
	GX_SetCurrentMtx(GX_PNMTX0);
	return true;
}

bool lw_wii_video_start(const struct lw_av_info *av, enum lw_pixel_format format)
{
	lw_tile_size(av->max_width, av->max_height, format, &tex_w, &tex_h, &tex_bytes);
	if (tex_w > 1024 || tex_h > 1024) {
		LW_LOGE(MOD, "frames up to %ux%u do not fit a GX texture (1024x1024 at most)",
		        av->max_width, av->max_height);
		return false;
	}
	tex = memalign(32, tex_bytes);
	if (!tex) {
		LW_LOGE(MOD, "out of memory for the texture (%lu bytes)", (unsigned long)tex_bytes);
		return false;
	}
	memset(tex, 0, tex_bytes);
	DCFlushRange(tex, tex_bytes);
	tex_format = format;
	if (!gx_start())
		return false;
	GX_InitTexObj(&tex_obj, tex, (u16)tex_w, (u16)tex_h, gx_format(format), GX_CLAMP,
	              GX_CLAMP, GX_FALSE);
	/* Linear only for the linear scaler: sharp's first pass is nearest. */
	if (scaler == SCALER_LINEAR)
		GX_InitTexObjLOD(&tex_obj, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE,
		                 GX_ANISO_1);
	else
		GX_InitTexObjLOD(&tex_obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE,
		                 GX_ANISO_1);
	if (scaler == SCALER_SHARP) {
		unsigned w;

		/* Even sizes for the EFB copy; the GPU writes it, the CPU never:
		 * flushed once so that no dirty cache line lands on it later. */
		lw_tile_size(rmode->fbWidth, (av->max_height + 1) & ~1u, LW_PIXEL_XRGB8888, &w,
		             &sharp_tex_h, &sharp_bytes);
		sharp_tex = memalign(32, sharp_bytes);
		if (!sharp_tex) {
			LW_LOGE(MOD, "out of memory for the sharp scaler (%lu bytes)",
			        (unsigned long)sharp_bytes);
			return false;
		}
		memset(sharp_tex, 0, sharp_bytes);
		DCFlushRange(sharp_tex, sharp_bytes);
	}

	/* The notes' buffer and texture, once, for the largest note on this
	 * screen. Without them the game still runs, without notes. */
	if (!osd_tex && !osd_failed) {
		int w, h;

		lw_osd_max_box(rmode->fbWidth, rmode->efbHeight, &w, &h);
		lw_tile_size((unsigned)w, (unsigned)h, LW_PIXEL_XRGB8888, &osd_tex_w, &osd_tex_h,
		             &osd_bytes);
		osd_pixels = malloc(sizeof *osd_pixels * (size_t)w * (size_t)h);
		osd_tex = memalign(32, osd_bytes);
		if (osd_pixels && osd_tex) {
			osd_max_w = w;
			osd_max_h = h;
			memset(osd_tex, 0, osd_bytes);
			DCFlushRange(osd_tex, osd_bytes);
			GX_InitTexObj(&osd_obj, osd_tex, (u16)osd_tex_w, (u16)osd_tex_h, GX_TF_RGBA8,
			              GX_CLAMP, GX_CLAMP, GX_FALSE);
			GX_InitTexObjLOD(&osd_obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE,
			                 GX_ANISO_1);
		} else {
			LW_LOGW(MOD, "no memory for on-screen notes (%lu bytes): none will show",
			        (unsigned long)osd_bytes);
			free(osd_pixels);
			free(osd_tex);
			osd_pixels = NULL;
			osd_tex = NULL;
			osd_failed = true;
		}
	}

	panel_alloc(); /* without it the game runs, without the overlay */
	if (!screen_alloc())
		LW_LOGW(MOD, "the HOME menu will not show (no memory for its screen)");

	GX_CopyDisp(xfb[current_xfb], GX_TRUE);
	GX_DrawDone();
	last_retrace = retraces;
	LW_LOGI(MOD, "video: %s, %.2f Hz; texture %ux%u", lw_wii_video_mode_name(),
	        lw_wii_video_refresh_hz(), tex_w, tex_h);
	return true;
}

void lw_wii_video_frame(void *user, const void *pixels, unsigned width, unsigned height,
                        size_t pitch, enum lw_pixel_format format)
{
	(void)user;
	if (!pixels)
		return; /* duplicate frame: the texture still holds it */
	if (format != tex_format || width > tex_w || height > tex_h || !width || !height) {
		if (!bad_frame_logged)
			LW_LOGE(MOD, "frame %ux%u (format %d) does not fit the %ux%u texture (format %d)",
			        width, height, (int)format, tex_w, tex_h, (int)tex_format);
		bad_frame_logged = true;
		return;
	}
	/* The GPU finished with the texture: lw_wii_video_draw waits for it. */
	lw_tile_frame(tex, tex_w, pixels, width, height, pitch, format);
	DCFlushRange(tex, tex_bytes);
	frame_w = width;
	frame_h = height;
}

bool lw_wii_video_osd(uint32_t now_ms)
{
	if (!lw_osd_update(now_ms) || !osd_tex)
		return false;
	osd_ready = false; /* never the previous note's picture */
	if (!lw_osd_layout(rmode->fbWidth, rmode->efbHeight, &osd_box) ||
	    osd_box.w > osd_max_w || osd_box.h > osd_max_h)
		return false;
	/* The GPU is done with the texture: lw_wii_video_draw waited for it. */
	lw_osd_draw(osd_pixels, (size_t)osd_box.w, &osd_box);
	lw_tile_argb(osd_tex, osd_tex_w, osd_pixels, (unsigned)osd_box.w, (unsigned)osd_box.h,
	             (size_t)osd_box.w);
	DCFlushRange(osd_tex, osd_bytes);
	osd_ready = true;
	return true;
}

/* A note, the panel or the menu over the picture: its texels' alpha
 * blends it with what is under it (0 or 255, but the menu's dimming). */
static void draw_box(GXTexObj *obj, const struct lw_osd_box *box, unsigned tw, unsigned th)
{
	s16 x0 = (s16)box->x, y0 = (s16)box->y;
	s16 x1 = (s16)(box->x + box->w), y1 = (s16)(box->y + box->h);
	f32 u = (f32)box->w / (f32)tw, v = (f32)box->h / (f32)th;

	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_LoadTexObj(obj, GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
	GX_Position2s16(x0, y0);
	GX_TexCoord2f32(0, 0);
	GX_Position2s16(x1, y0);
	GX_TexCoord2f32(u, 0);
	GX_Position2s16(x1, y1);
	GX_TexCoord2f32(u, v);
	GX_Position2s16(x0, y1);
	GX_TexCoord2f32(0, v);
	GX_End();
	GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
}

/* One rectangle of the texture per game line, each sampled at its line's
 * centre: a filtered texture blends across, never between two lines. The
 * columns: the whole texture when src_w fills it (the filter clamps at its
 * edges), else the first texel's centre to the last's. */
static void draw_lines(GXTexObj *obj, unsigned src_w, unsigned src_h, unsigned tw, unsigned th,
                       s16 x0, s16 y0, s16 x1, unsigned rows)
{
	f32 u0 = 0, u1 = 1;
	unsigned r;

	if (src_w < tw) {
		u0 = 0.5f / (f32)tw;
		u1 = ((f32)src_w - 0.5f) / (f32)tw;
	}

	GX_LoadTexObj(obj, GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT0, (u16)(4 * src_h));
	for (r = 0; r < src_h; r++) {
		s16 top = (s16)(y0 + (int)(r * rows)), bottom = (s16)(top + (int)rows);
		f32 v = ((f32)r + 0.5f) / (f32)th;

		GX_Position2s16(x0, top);
		GX_TexCoord2f32(u0, v);
		GX_Position2s16(x1, top);
		GX_TexCoord2f32(u1, v);
		GX_Position2s16(x1, bottom);
		GX_TexCoord2f32(u1, v);
		GX_Position2s16(x0, bottom);
		GX_TexCoord2f32(u0, v);
	}
	GX_End();
}

/* One rectangle, the whole frame (nearest). */
static void draw_quad(GXTexObj *obj, s16 x0, s16 y0, s16 x1, s16 y1, f32 u, f32 v)
{
	GX_LoadTexObj(obj, GX_TEXMAP0);
	GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
	GX_Position2s16(x0, y0);
	GX_TexCoord2f32(0, 0);
	GX_Position2s16(x1, y0);
	GX_TexCoord2f32(u, 0);
	GX_Position2s16(x1, y1);
	GX_TexCoord2f32(u, v);
	GX_Position2s16(x0, y1);
	GX_TexCoord2f32(0, v);
	GX_End();
}

/* The picture's place, again when the frame's size or the core's aspect
 * changed (RETRO_ENVIRONMENT_SET_GEOMETRY, a core option): one log line
 * each time. */
static void place_picture(void)
{
	struct lw_av_info av;

	lw_frontend_av_info(&av);
	if (!(av.aspect_ratio > 0))
		av.aspect_ratio = 0; /* none, or NaN (which never compares equal) */
	if (frame_w == pic_frame_w && frame_h == pic_frame_h && av.aspect_ratio == pic_aspect)
		return;
	pic_frame_w = frame_w;
	pic_frame_h = frame_h;
	pic_aspect = av.aspect_ratio;
	(void)lw_picture_place(frame_w, frame_h, av.aspect_ratio, rmode->fbWidth, rmode->efbHeight,
	                 pixel_aspect(), &pic);
	LW_LOGI(MOD, "picture: %ux%u at aspect %.4f -> %dx%d at (%d,%d) on %ux%u (pixel %.4f), "
	             "%u lines per line, %.1f%% of its width, %s",
	        frame_w, frame_h, (double)av.aspect_ratio, pic.w, pic.h, pic.x, pic.y,
	        (unsigned)rmode->fbWidth, (unsigned)rmode->efbHeight, pixel_aspect(), pic.rows,
	        pic.shape * 100, scaler_names[scaler]);
}

/* The sharp scaler's first pass: the frame at its whole multiple across
 * and one line per line, nearest, at the EFB's top left; copied into
 * sharp_tex without the copy's filter (the deflicker would blend its
 * lines), the EFB there cleared again by the copy. */
static bool draw_sharp_first(unsigned *w, unsigned *h)
{
	unsigned cw = frame_w * pic.whole, ch = frame_h;
	unsigned tw, th;
	size_t bytes;

	cw = (cw + 1) & ~1u;
	ch = (ch + 1) & ~1u;
	lw_tile_size(cw, ch, LW_PIXEL_XRGB8888, &tw, &th, &bytes);
	if (!sharp_tex || cw > rmode->fbWidth || ch > rmode->efbHeight || bytes > sharp_bytes)
		return false;
	draw_quad(&tex_obj, 0, 0, (s16)(frame_w * pic.whole), (s16)frame_h,
	          (f32)frame_w / (f32)tex_w, (f32)frame_h / (f32)tex_h);
	GX_SetCopyFilter(GX_FALSE, NULL, GX_FALSE, NULL);
	GX_SetTexCopySrc(0, 0, (u16)cw, (u16)ch);
	GX_SetTexCopyDst((u16)cw, (u16)ch, GX_TF_RGBA8, GX_FALSE);
	GX_CopyTex(sharp_tex, GX_TRUE);
	GX_PixModeSync();
	GX_SetCopyFilter(rmode->aa, rmode->sample_pattern, GX_TRUE, rmode->vfilter);
	GX_InitTexObj(&sharp_obj, sharp_tex, (u16)cw, (u16)ch, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP,
	              GX_FALSE);
	GX_InitTexObjLOD(&sharp_obj, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE,
	                 GX_ANISO_1);
	GX_InvalidateTexAll();
	*w = cw;
	*h = ch;
	return true;
}

void lw_wii_video_draw(void)
{
	s16 x0, y0, x1, y1;
	unsigned sw, sh;

	if (!frame_w) {
		size_t i;

		GX_InvalidateTexAll();
		/* The covers first, as they are; the screen over them, its alpha
		 * 0 where a cover shows, half where one is dimmed. */
		for (i = 0; screen_ready && i < n_covers; i++) {
			const struct lw_wii_video_cover *c = &covers[i];
			/* At its own size, each texel a pixel (filtering would
			 * blend in a little of the next); scaled, filtered. */
			u8 filter = (unsigned)c->w == c->pic_w && (unsigned)c->h == c->pic_h ? GX_NEAR
			                                                                     : GX_LINEAR;

			GX_InitTexObjFilterMode(c->obj, filter, filter);
			draw_quad(c->obj, (s16)c->x, (s16)c->y, (s16)(c->x + c->w), (s16)(c->y + c->h),
			          (f32)c->pic_w / (f32)c->tex_w, (f32)c->pic_h / (f32)c->tex_h);
		}
		if (screen_ready)
			draw_box(&screen_obj, &screen_box, screen_tex_w, screen_tex_h);
		if (osd_ready && lw_osd_showing())
			draw_box(&osd_obj, &osd_box, osd_tex_w, osd_tex_h);
		if (panel_ready)
			draw_box(&panel_obj, &panel_box, panel_tex_w, panel_tex_h);
		GX_DrawDone();
		return;
	}
	place_picture();
	x0 = (s16)pic.x;
	y0 = (s16)pic.y;
	x1 = (s16)(pic.x + pic.w);
	y1 = (s16)(pic.y + pic.h);

	GX_InvalidateTexAll();
	if (scaler == SCALER_LINEAR)
		draw_lines(&tex_obj, frame_w, frame_h, tex_w, tex_h, x0, y0, x1, pic.rows);
	else if (scaler == SCALER_SHARP && draw_sharp_first(&sw, &sh))
		draw_lines(&sharp_obj, frame_w * pic.whole, frame_h, sw, sh, x0, y0, x1, pic.rows);
	else
		draw_quad(&tex_obj, x0, y0, x1, y1, (f32)frame_w / (f32)tex_w,
		          (f32)frame_h / (f32)tex_h);
	if (screen_ready) /* the HOME menu, its alpha dimming the game */
		draw_box(&screen_obj, &screen_box, screen_tex_w, screen_tex_h);
	else if (osd_ready && lw_osd_showing()) /* not over the menu: it waits (lw_osd_pause) */
		draw_box(&osd_obj, &osd_box, osd_tex_w, osd_tex_h);
	if (panel_ready)
		draw_box(&panel_obj, &panel_box, panel_tex_w, panel_tex_h);
	GX_DrawDone();
}

bool lw_wii_video_panel(const char *const *lines, unsigned n)
{
	panel_ready = false;
	if (!n || n > LW_HEALTH_LINES || !gx_on || !panel_tex ||
	    !lw_osd_panel_layout(rmode->fbWidth, rmode->efbHeight, LW_HEALTH_COLS, n, &panel_box))
		return false;
	/* The GPU is done with the texture: lw_wii_video_draw waited for it. */
	lw_osd_draw_panel(panel_pixels, (size_t)panel_box.w, &panel_box, lines, n);
	lw_tile_argb(panel_tex, panel_tex_w, panel_pixels, (unsigned)panel_box.w,
	             (unsigned)panel_box.h, (size_t)panel_box.w);
	DCFlushRange(panel_tex, panel_bytes);
	panel_ready = true;
	return true;
}

void lw_wii_video_size(int *w, int *h)
{
	*w = rmode ? rmode->fbWidth : 0;
	*h = rmode ? rmode->efbHeight : 0;
}

bool lw_wii_video_screen(const uint32_t *pixels)
{
	if (!rmode || !gx_start() || !screen_alloc())
		return false;
	/* The GPU is done with the texture: lw_wii_video_draw waited for it. */
	lw_tile_argb(screen_tex, screen_tex_w, pixels, rmode->fbWidth, rmode->efbHeight,
	             rmode->fbWidth);
	DCFlushRange(screen_tex, screen_bytes);
	screen_ready = true;
	return true;
}

void lw_wii_video_screen_end(void)
{
	screen_ready = false; /* the texture stays, for the next screen */
	n_covers = 0;
}

void lw_wii_video_covers(const struct lw_wii_video_cover *list, size_t n)
{
	if (n > LW_WII_VIDEO_COVERS)
		n = LW_WII_VIDEO_COVERS;
	if (n)
		memcpy(covers, list, n * sizeof covers[0]);
	n_covers = n;
}

void lw_wii_video_panel_hide(void)
{
	panel_ready = false;
}

void lw_wii_video_end_game(void)
{
	GX_DrawDone(); /* the GPU is done with the texture */
	free(tex);
	tex = NULL;
	tex_bytes = 0;
	tex_w = tex_h = 0;
	frame_w = frame_h = 0;
	pic_frame_w = pic_frame_h = 0;
	free(sharp_tex);
	sharp_tex = NULL;
	sharp_bytes = 0;
	bad_frame_logged = false;
	osd_ready = false;
	panel_ready = false;
}

bool lw_wii_video_screenshot(const char *path)
{
	unsigned w = rmode->fbWidth, h = rmode->efbHeight, x, y;
	unsigned char *row = malloc((size_t)w * 3);
	FILE *f = row ? fopen(path, "wb") : NULL;
	bool ok = f != NULL;

	if (!f) {
		LW_LOGE(MOD, "cannot write %s: %s", path, row ? strerror(errno) : "out of memory");
		free(row);
		return false;
	}
	fprintf(f, "P6\n%u %u\n255\n", w, h);
	for (y = 0; y < h && ok; y++) {
		for (x = 0; x < w; x++) {
			GXColor c;

			GX_PeekARGB((u16)x, (u16)y, &c);
			row[x * 3] = c.r;
			row[x * 3 + 1] = c.g;
			row[x * 3 + 2] = c.b;
		}
		ok = fwrite(row, 3, w, f) == w;
	}
	ok = fclose(f) == 0 && ok;
	free(row);
	if (ok)
		LW_LOGI(MOD, "framebuffer (%ux%u) saved to %s", w, h, path);
	else
		LW_LOGE(MOD, "error writing %s", path);
	return ok;
}

/* What the TV gets: the XFB, YUV 4:2:2 (Y1 Cb Y2 Cr for each pair of
 * pixels), turned back into RGB. */
bool lw_wii_video_screenshot_tv(const char *path)
{
	const unsigned char *yuv = xfb[current_xfb ^ 1]; /* the one just shown */
	unsigned w = rmode->fbWidth, h = rmode->xfbHeight, x, y;
	unsigned char *row = malloc((size_t)w * 3);
	FILE *f = row ? fopen(path, "wb") : NULL;
	bool ok = f != NULL;

	if (!f) {
		LW_LOGE(MOD, "cannot write %s: %s", path, row ? strerror(errno) : "out of memory");
		free(row);
		return false;
	}
	fprintf(f, "P6\n%u %u\n255\n", w, h);
	for (y = 0; y < h && ok; y++) {
		for (x = 0; x + 1 < w; x += 2) {
			const unsigned char *q = yuv + ((size_t)y * w + x) * 2;
			int cb = q[1] - 128, cr = q[3] - 128, k, i;

			/* BT.601, studio range, as the GPU's copy writes it. */
			for (k = 0; k < 2; k++) {
				int luma = q[k * 2] - 16, c[3];

				c[0] = (298 * luma + 409 * cr + 128) >> 8;
				c[1] = (298 * luma - 100 * cb - 208 * cr + 128) >> 8;
				c[2] = (298 * luma + 516 * cb + 128) >> 8;
				for (i = 0; i < 3; i++)
					row[(x + k) * 3 + i] = (unsigned char)(c[i] < 0 ? 0 : c[i] > 255 ? 255 : c[i]);
			}
		}
		ok = fwrite(row, 3, w, f) == w;
	}
	ok = fclose(f) == 0 && ok;
	free(row);
	if (ok)
		LW_LOGI(MOD, "TV picture (%ux%u) saved to %s", w, h, path);
	else
		LW_LOGE(MOD, "error writing %s", path);
	return ok;
}

void lw_wii_video_copy(void)
{
	GX_CopyDisp(xfb[current_xfb], GX_TRUE); /* and clears the EFB to black */
	GX_DrawDone();
	VIDEO_SetNextFramebuffer(xfb[current_xfb]);
	VIDEO_Flush();
	current_xfb ^= 1; /* the one just filled is on screen from the next blank */
}

unsigned lw_wii_video_wait(void)
{
	u32 now;
	unsigned passed;

	VIDEO_WaitVSync();
	now = retraces;
	passed = now - last_retrace;
	last_retrace = now;
	return passed;
}

unsigned lw_wii_video_show(void)
{
	lw_wii_video_copy();
	return lw_wii_video_wait();
}

void lw_wii_video_text(void)
{
	void *fb = xfb[current_xfb ^ 1]; /* the one on screen */

	/* No GX_AbortFrame: GX would have to start again (gx_start), with a
	 * second GX_Init and a second command queue, when the list comes back
	 * after the error. The GPU is idle here (each copy waits with
	 * GX_DrawDone), and the next copy goes to the other framebuffer. */
	VIDEO_ClearFrameBuffer(rmode, fb, COLOR_BLACK);
	console_init(fb, 40, 40, rmode->fbWidth, rmode->xfbHeight, rmode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_SetNextFramebuffer(fb);
	VIDEO_Flush();
	VIDEO_WaitVSync();
}
