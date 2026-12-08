/* Linux SDL2 frontend: window, audio, keyboard and game controller.
 *
 * Each frame: handle window events, run the core for one frame (it uploads
 * the picture, queues audio and reads the buttons through the callbacks),
 * draw, then wait. Waiting follows the audio device: the emulation produces
 * audio at the core's rate and waits whenever more than the target latency
 * is queued, so it runs at the speed the sound plays. A timer at 105% of the
 * core's frame rate is also a speed limit, for moments when the core makes
 * little or no sound. Without audio, the timer alone paces at 100%. No
 * vsync: the two clocks (display 60 Hz, Game Boy 59.73 Hz) would fight; an
 * occasional torn frame is the price for now.
 *
 * Keys: arrows = D-pad, X = A, Z = B, S = X, A = Y, Q = L, W = R,
 * Enter = Start, Right Shift or Backspace = Select; F11 = full screen,
 * Esc = quit. A game controller works too (first one found).
 *
 * Battery saves (core/battery.h): <game>.srm (and .rtc) next to the ROM, or
 * in --save-dir; written a few seconds after the game saves, and at exit.
 */
#include "platform/sdl2/sdl2.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/battery.h"
#include "core/cheevos.h"
#include "core/frontend.h"
#include "core/log.h"
#include "core/osd.h"
#include "core/picture.h"
#include "platform/common/cli.h"
#include "platform/common/crash_posix.h"
#include "platform/common/ra_account.h"
#include "libretro/libretro.h"

#define MOD "sdl"
#define MAX_FRAMES 10000000ul
#define MAX_SCALE 10ul
#define DEFAULT_SCALE 4ul

struct video {
	SDL_Window *window;
	SDL_Renderer *renderer;
	SDL_Texture *texture;
	enum lw_pixel_format format;
	unsigned tex_w, tex_h; /* texture size = the core's maximum geometry */
	unsigned w, h;         /* size of the last frame */
	bool bad_frame_logged;
	/* The on-screen note (core/osd.h). */
	SDL_Texture *osd;
	int osd_tex_w, osd_tex_h, osd_screen_w, osd_screen_h;
	struct lw_osd_box osd_box;
	uint32_t *osd_pixels; /* osd_tex_w x osd_tex_h, for the largest note */
	bool osd_sized, osd_ready;
};

static Uint64 t0;

static uint32_t clock_ms(void)
{
	return (uint32_t)((SDL_GetPerformanceCounter() - t0) * 1000 / SDL_GetPerformanceFrequency());
}

static void log_to_stderr(void *user, const char *line)
{
	(void)user;
	fprintf(stderr, "%s\n", line);
}

/* SDL's own messages, in the shared log format. */
static void SDLCALL sdl_log(void *user, int category, SDL_LogPriority priority,
                            const char *message)
{
	(void)user, (void)category;
	if (priority < SDL_LOG_PRIORITY_DEBUG)
		return;
	lw_log("SDL", priority == SDL_LOG_PRIORITY_DEBUG  ? 'D'
	              : priority == SDL_LOG_PRIORITY_INFO ? 'I'
	              : priority == SDL_LOG_PRIORITY_WARN ? 'W' : 'E', "%s", message);
}

static Uint32 sdl_format(enum lw_pixel_format f)
{
	switch (f) {
	case LW_PIXEL_XRGB8888:
		return SDL_PIXELFORMAT_RGB888; /* SDL2's name for XRGB8888 */
	case LW_PIXEL_RGB565:
		return SDL_PIXELFORMAT_RGB565;
	default:
		return SDL_PIXELFORMAT_RGB555; /* 0RGB1555 */
	}
}

/* lw_platform.video: copy the frame into the streaming texture. */
static void on_video(void *user, const void *pixels, unsigned width, unsigned height,
                     size_t pitch, enum lw_pixel_format format)
{
	struct video *v = user;
	SDL_Rect rect;

	if (!pixels)
		return; /* duplicate frame: the texture still holds it */
	if (format != v->format || width > v->tex_w || height > v->tex_h) {
		if (!v->bad_frame_logged)
			LW_LOGE(MOD, "frame %ux%u (format %d) does not fit the %ux%u texture (format %d)",
			        width, height, (int)format, v->tex_w, v->tex_h, (int)v->format);
		v->bad_frame_logged = true;
		return;
	}
	rect.x = rect.y = 0;
	rect.w = (int)width;
	rect.h = (int)height;
	SDL_UpdateTexture(v->texture, &rect, pixels, (int)pitch);
	v->w = width;
	v->h = height;
}

/* The picture in window pixels (core/picture.h, #106): the core's aspect
 * on square pixels, its height a whole multiple of the frame's, centred;
 * nearest-neighbour, so the columns are of uneven width when the width is
 * not a whole multiple (the NES's 8:7). */
static void draw(struct video *v)
{
	SDL_Rect src, dst;
	struct lw_av_info av;
	struct lw_picture pic;
	int ow, oh;

	SDL_SetRenderDrawColor(v->renderer, 0, 0, 0, 255);
	SDL_RenderClear(v->renderer);
	lw_frontend_av_info(&av);
	if (v->w && v->h && SDL_GetRendererOutputSize(v->renderer, &ow, &oh) == 0 && ow > 0 &&
	    oh > 0 && lw_picture_place(v->w, v->h, av.aspect_ratio, (unsigned)ow, (unsigned)oh, 1, &pic)) {
		src.x = src.y = 0;
		src.w = (int)v->w;
		src.h = (int)v->h;
		dst.x = pic.x;
		dst.y = pic.y;
		dst.w = pic.w;
		dst.h = pic.h;
		SDL_RenderCopy(v->renderer, v->texture, &src, &dst);
	}
	if (v->osd_ready && lw_osd_showing()) {
		SDL_Rect part = { 0, 0, v->osd_box.w, v->osd_box.h };
		SDL_Rect box = { v->osd_box.x, v->osd_box.y, v->osd_box.w, v->osd_box.h };

		SDL_RenderCopy(v->renderer, v->osd, &part, &box);
	}
}

/* Reads back the whole window, black bars included (call between draw and
 * present), and writes it as a binary PPM. Lets tests check the video path
 * after the core: texture format, the picture's place and width. */
static bool screenshot(struct video *v, const char *path)
{
	int w, h;
	unsigned char *rgb;
	FILE *f;
	bool ok;

	if (SDL_GetRendererOutputSize(v->renderer, &w, &h) != 0)
		return false;
	rgb = calloc((size_t)w * (size_t)h, 3);
	if (!rgb)
		return false;
	ok = SDL_RenderReadPixels(v->renderer, NULL, SDL_PIXELFORMAT_RGB24, rgb, w * 3) == 0;
	if (!ok)
		LW_LOGE(MOD, "cannot read the window back: %s", SDL_GetError());
	f = ok ? fopen(path, "wb") : NULL;
	if (ok && !f)
		LW_LOGE(MOD, "cannot write %s: %s", path, strerror(errno));
	if (f) {
		fprintf(f, "P6\n%d %d\n255\n", w, h);
		ok = fwrite(rgb, 3, (size_t)w * (size_t)h, f) == (size_t)w * (size_t)h;
		ok = fclose(f) == 0 && ok;
	} else {
		ok = false;
	}
	free(rgb);
	if (ok)
		LW_LOGI(MOD, "window (%dx%d) saved to %s", w, h, path);
	return ok;
}

/* Messages for the player (achievements): the popup of core/osd.h, drawn
 * into its own texture and put over the window, black bars included, in
 * window pixels (not the game's). */
static void on_note(void *user, const struct lw_cheevos_message *msg)
{
	(void)user;
	lw_osd_push_cheevos(msg);
}

/* The window's size changed (or first call): the buffer and texture for
 * the largest note on it. The only allocation of the popup, outside the
 * per-frame work. */
static bool size_osd(struct video *v, int ow, int oh)
{
	int w, h;

	lw_osd_max_box(ow, oh, &w, &h);
	if (v->osd && v->osd_tex_w == w && v->osd_tex_h == h)
		return true;
	if (v->osd)
		SDL_DestroyTexture(v->osd);
	v->osd = NULL;
	free(v->osd_pixels);
	v->osd_pixels = malloc(sizeof *v->osd_pixels * (size_t)w * (size_t)h);
	if (v->osd_pixels)
		v->osd = SDL_CreateTexture(v->renderer, SDL_PIXELFORMAT_ARGB8888,
		                           SDL_TEXTUREACCESS_STATIC, w, h);
	if (!v->osd) {
		LW_LOGW(MOD, "no room for on-screen notes: %s", SDL_GetError());
		return false;
	}
	SDL_SetTextureBlendMode(v->osd, SDL_BLENDMODE_BLEND);
	v->osd_tex_w = w;
	v->osd_tex_h = h;
	return true;
}

/* Before draw, every frame: lays the note out and draws it again when it
 * changed or the window was resized. */
static void update_osd(struct video *v)
{
	bool changed = lw_osd_update(SDL_GetTicks());
	SDL_Rect area;
	int ow, oh;

	if (SDL_GetRendererOutputSize(v->renderer, &ow, &oh) != 0) {
		if (changed)
			v->osd_ready = false; /* never the previous note's picture */
		return;
	}
	if (ow != v->osd_screen_w || oh != v->osd_screen_h) {
		v->osd_screen_w = ow;
		v->osd_screen_h = oh;
		v->osd_sized = size_osd(v, ow, oh);
		changed = true;
	}
	if (!changed)
		return;
	v->osd_ready = false;
	if (!v->osd_sized || !lw_osd_layout(ow, oh, &v->osd_box) ||
	    v->osd_box.w > v->osd_tex_w || v->osd_box.h > v->osd_tex_h)
		return;
	lw_osd_draw(v->osd_pixels, (size_t)v->osd_box.w, &v->osd_box);
	area.x = area.y = 0;
	area.w = v->osd_box.w;
	area.h = v->osd_box.h;
	SDL_UpdateTexture(v->osd, &area, v->osd_pixels, v->osd_box.w * (int)sizeof *v->osd_pixels);
	v->osd_ready = true;
}

static bool open_video(struct video *v, const char *title, const struct lw_av_info *av,
                       unsigned long scale, bool fullscreen)
{
	Uint32 flags = SDL_WINDOW_RESIZABLE | (fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);

	v->format = lw_frontend_pixel_format();
	v->tex_w = av->max_width;
	v->tex_h = av->max_height;
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
	/* The window: the game's height times the scale, its width the
	 * picture's at that height (core/picture.h): a 3x NES window is
	 * 878x672. */
	{
		struct lw_picture pic = { 0, 0, 640, 480, 1, 1, 1 }; /* if the core gave no size */

		(void)lw_picture_place(av->base_width, av->base_height, av->aspect_ratio, 1u << 15,
		                       av->base_height * (unsigned)scale, 1, &pic);
		v->window = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
		                             pic.w, pic.h, flags);
	}
	if (!v->window) {
		LW_LOGE(MOD, "cannot open a window: %s", SDL_GetError());
		return false;
	}
	v->renderer = SDL_CreateRenderer(v->window, -1, 0);
	if (!v->renderer) {
		LW_LOGE(MOD, "cannot create a renderer: %s", SDL_GetError());
		return false;
	}
	v->texture = SDL_CreateTexture(v->renderer, sdl_format(v->format),
	                               SDL_TEXTUREACCESS_STREAMING, (int)v->tex_w, (int)v->tex_h);
	if (!v->texture) {
		LW_LOGE(MOD, "cannot create a %ux%u texture: %s", v->tex_w, v->tex_h, SDL_GetError());
		return false;
	}
	{
		SDL_RendererInfo info;

		if (SDL_GetRendererInfo(v->renderer, &info) == 0)
			LW_LOGI(MOD, "video: %s, renderer %s, window %lux scale",
			        SDL_GetCurrentVideoDriver(), info.name, scale);
	}
	return true;
}

static void close_video(struct video *v)
{
	if (v->osd)
		SDL_DestroyTexture(v->osd);
	free(v->osd_pixels);
	if (v->texture)
		SDL_DestroyTexture(v->texture);
	if (v->renderer)
		SDL_DestroyRenderer(v->renderer);
	if (v->window)
		SDL_DestroyWindow(v->window);
}

/* Timer pacing. *next is when the next frame may start.
 * catch_up = true (the timer is the clock): if a frame was late, the next
 * ones start back to back until the average rate is restored; more than a
 * quarter of a second behind (window dragged, machine stalled), start over
 * from now instead.
 * catch_up = false (the timer is only a speed limit, while audio paces):
 * frames start at least 1/fps apart, and a slow frame earns no credit. */
static void wait_timer(double fps, bool catch_up, Uint64 *next)
{
	Uint64 freq = SDL_GetPerformanceFrequency();
	Uint64 now = SDL_GetPerformanceCounter();

	if (*next == 0 || (!catch_up && now > *next) || now > *next + freq / 4)
		*next = now;
	while ((now = SDL_GetPerformanceCounter()) < *next) {
		Uint64 ms = (*next - now) * 1000 / freq;
		if (ms > 1)
			SDL_Delay((Uint32)(ms - 1));
	}
	*next += (Uint64)(freq / fps);
}

static const char *base_name(const char *path)
{
	const char *slash = strrchr(path, '/');

	return slash ? slash + 1 : path;
}

static void usage(FILE *out)
{
	fprintf(out,
	        "usage: luwii-sdl2 [options] <rom>\n"
	        "  --scale N           window height in multiples of the game's (1-10, default 4)\n"
	        "  --fullscreen        start in full screen (F11 toggles)\n"
	        "  --option KEY=VAL    set a core option (repeatable; unknown keys or values fail)\n"
	        "  --system-dir DIR    directory for BIOS files (default: none)\n"
	        "  --save-dir DIR      directory for battery saves (default: the ROM's)\n"
	        "  --no-audio          no sound; pace frames by timer\n"
	        "  --audio-latency MS  audio queue target, 16-250 (default 64)\n"
	        "  --no-achievements   RetroAchievements off (on when an account is stored)\n"
	        LW_RA_CLI_HELP
	        LW_CLI_LOG_HELP
	        "for tests:\n"
	        "  --frames N          quit after N frames\n"
	        "  --fast              do not wait between frames\n"
	        "  --screenshot FILE   save what the window shows after the last frame (PPM)\n"
	        "keys: arrows, X = A, Z = B, S = X, A = Y, Q = L, W = R, Enter = Start,\n"
	        "      Right Shift or Backspace = Select, F11 = full screen, Esc = quit\n");
}

int main(int argc, char **argv)
{
	static struct lw_cli_options options;
	struct lw_frontend_config config;
	struct lw_platform platform;
	struct lw_core_info info;
	struct lw_av_info av;
	struct video video;
	unsigned long scale = DEFAULT_SCALE, max_frames = 0, latency = LW_AUDIO_LATENCY_DEFAULT_MS;
	unsigned long frame = 0;
	bool fullscreen = false, use_audio = true, fast = false, running = true, audio_ok;
	const char *rom = NULL, *shot = NULL, *log_spec = NULL, *ra_login = NULL;
	bool core_debug = false;
	struct lw_ra_options ra;
	static struct lw_battery battery;
	static char rom_dir[LW_SAVE_PATH_MAX];
	const char *save_dir = NULL;
	char title[256];
	struct lw_cli_rom game = { NULL, 0, "", NULL };
	char load_error[160];
	Uint64 next_frame = 0, start;
	int status = 1;
	int a;

	SDL_SetMainReady();
	t0 = SDL_GetPerformanceCounter();
	lw_log_init(clock_ms, log_to_stderr, NULL);
	lw_crash_posix_install();
	memset(&config, 0, sizeof config);
	memset(&video, 0, sizeof video);
	memset(&ra, 0, sizeof ra);
	ra.enabled = true;

	for (a = 1; a < argc; a++) {
		const char *arg = argv[a];
		const char *val = a + 1 < argc ? argv[a + 1] : NULL;
		bool takes_value = true;

		if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
			usage(stdout);
			return 0;
		} else if (strcmp(arg, "--fullscreen") == 0) {
			fullscreen = true, takes_value = false;
		} else if (strcmp(arg, "--no-audio") == 0) {
			use_audio = false, takes_value = false;
		} else if (strcmp(arg, "--fast") == 0) {
			fast = true, takes_value = false;
		} else if (strcmp(arg, "--core-debug") == 0) {
			core_debug = true, takes_value = false;
		} else if (strcmp(arg, "--no-achievements") == 0) {
			ra.enabled = false, takes_value = false;
		} else if (arg[0] != '-') {
			if (rom) {
				usage(stderr);
				return 2;
			}
			rom = arg, takes_value = false;
		}
		if (!takes_value)
			continue;
		if (!val) {
			fprintf(stderr, "%s needs a value\n", arg);
			return 2;
		}
		a++;
		if (strcmp(arg, "--scale") == 0) {
			if (!lw_cli_parse_count(val, MAX_SCALE, &scale) || scale == 0) {
				fprintf(stderr, "bad --scale (1-%lu): %s\n", MAX_SCALE, val);
				return 2;
			}
		} else if (strcmp(arg, "--audio-latency") == 0) {
			if (!lw_cli_parse_count(val, LW_AUDIO_LATENCY_MAX_MS, &latency) || latency < 16) {
				fprintf(stderr, "bad --audio-latency (16-%d): %s\n", LW_AUDIO_LATENCY_MAX_MS, val);
				return 2;
			}
		} else if (strcmp(arg, "--frames") == 0) {
			if (!lw_cli_parse_count(val, MAX_FRAMES, &max_frames) || max_frames == 0) {
				fprintf(stderr, "bad --frames: %s\n", val);
				return 2;
			}
		} else if (strcmp(arg, "--option") == 0) {
			if (!lw_cli_add_option(&options, val))
				return 2;
		} else if (strcmp(arg, "--log-level") == 0) {
			log_spec = val;
		} else if (strcmp(arg, "--ra-login") == 0) {
			ra_login = val;
		} else if (strcmp(arg, "--ra-account") == 0) {
			ra.account = val;
		} else if (strcmp(arg, "--ra-host") == 0) {
			ra.host = val;
		} else if (strcmp(arg, "--system-dir") == 0) {
			config.system_dir = val;
		} else if (strcmp(arg, "--save-dir") == 0) {
			save_dir = val;
		} else if (strcmp(arg, "--screenshot") == 0) {
			shot = val;
		} else {
			fprintf(stderr, "unknown option %s\n", arg);
			usage(stderr);
			return 2;
		}
	}
	if (!rom && !ra_login) {
		usage(stderr);
		return 2;
	}
	if (!lw_cli_set_log_levels(log_spec, core_debug))
		return 2;
	if (ra_login) {
		/* No window: the core is only asked its name, for the User-Agent. */
		memset(&platform, 0, sizeof platform);
		if (!lw_frontend_init(&platform, &config))
			return 1;
		status = lw_ra_login_command(ra_login, &ra, "Linux");
		lw_frontend_deinit();
		return status;
	}
	if (shot && !max_frames) {
		fprintf(stderr, "--screenshot needs --frames\n");
		return 2;
	}
	config.options = options.settings;
	config.option_count = options.count;

	SDL_LogSetOutputFunction(sdl_log, NULL);
	/* SDL filters its own messages first (most categories: errors only). */
	if (lw_log_enabled("SDL", 'D'))
		SDL_LogSetAllPriority(SDL_LOG_PRIORITY_DEBUG);
	/* Controller buttons by position, not by printed label (see input.c). */
	SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
	/* Only video is required; audio (in lw_sdl_audio_open) and controllers
	 * start separately, so that their failure is not fatal. */
	if (SDL_Init(SDL_INIT_VIDEO) != 0) {
		LW_LOGE(MOD, "SDL_Init failed: %s", SDL_GetError());
		return 1;
	}
	if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0)
		LW_LOGW(MOD, "no game controller support (%s); keyboard only", SDL_GetError());

	memset(&platform, 0, sizeof platform);
	platform.user = &video;
	platform.video = on_video;
	platform.audio = lw_sdl_audio_push;
	platform.input_poll = lw_sdl_input_poll;
	platform.input_state = lw_sdl_input_state;
	if (!lw_frontend_init(&platform, &config))
		goto out_sdl;
	/* Any core's game: it goes to the core that takes it (#115). */
	if (!lw_cli_read_rom(rom, lw_frontend_extensions(), &game, load_error, sizeof load_error) ||
	    !lw_frontend_load(rom, game.archive_file, game.data, game.size))
		goto out;
	{
		size_t ram_size, clock_size;
		void *ram = lw_frontend_memory(RETRO_MEMORY_SAVE_RAM, &ram_size);
		void *rtc = lw_frontend_memory(RETRO_MEMORY_RTC, &clock_size);

		if (!save_dir) {
			if (lw_cli_rom_dir(rom, rom_dir, sizeof rom_dir)) {
				save_dir = rom_dir;
			} else if (ram_size || clock_size) {
				/* The game runs; only its save is not kept. */
				LW_LOGW(MOD, "the ROM's folder is too long a path for battery saves (choose "
				             "another with --save-dir): %s",
				        rom);
				lw_osd_push(LW_OSD_PROBLEM, "BATTERY SAVE", "Path too long: not saving", NULL);
			}
		}

		if (!lw_battery_open(&battery, NULL, save_dir, rom, ram, ram_size, rtc, clock_size,
		                     clock_ms()))
			goto out;
	}
	ra.note = on_note;
	if (ra.enabled && lw_ra_start(&ra, "Linux"))
		lw_cheevos_load_game(game.hash_path, game.data, game.size);

	lw_frontend_av_info(&av);
	lw_frontend_core_info(&info);
	lw_crash_posix_set_core(info.id);
	snprintf(title, sizeof title, "LuWii - %s (%s)", base_name(rom), info.name);
	if (!open_video(&video, title, &av, scale, fullscreen))
		goto out;
	audio_ok = use_audio && lw_sdl_audio_open(av.sample_rate, (unsigned)latency);

	start = SDL_GetPerformanceCounter();
	while (running) {
		SDL_Event e;

		while (SDL_PollEvent(&e)) {
			if (e.type == SDL_QUIT) {
				running = false;
			} else if (e.type == SDL_KEYDOWN && !e.key.repeat) {
				if (e.key.keysym.scancode == SDL_SCANCODE_ESCAPE) {
					running = false;
				} else if (e.key.keysym.scancode == SDL_SCANCODE_F11) {
					fullscreen = !fullscreen;
					SDL_SetWindowFullscreen(video.window,
					                        fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
				}
			} else {
				lw_sdl_input_event(&e);
			}
		}
		if (!running)
			break;

		lw_frontend_run_frame();
		lw_cheevos_do_frame();
		lw_battery_tick(&battery, clock_ms());
		frame++;
		update_osd(&video);
		draw(&video);
		if (max_frames && frame == max_frames) {
			if (shot && !screenshot(&video, shot))
				goto out;
			running = false;
		}
		SDL_RenderPresent(video.renderer);
		lw_cheevos_poll(); /* between frames: answers from the server */

		if (fast)
			continue;
		if (audio_ok && !lw_sdl_audio_wait())
			audio_ok = lw_sdl_audio_active(); /* false once audio gave up */
		wait_timer(audio_ok ? av.fps * 1.05 : av.fps, !audio_ok, &next_frame);
	}
	{
		double secs = (double)(SDL_GetPerformanceCounter() - start) / SDL_GetPerformanceFrequency();

		LW_LOGI(MOD, "%lu frames in %.2f s (%.2f fps; the core asks for %.2f)", frame, secs,
		        secs > 0 ? frame / secs : 0.0, av.fps);
	}
	status = 0;
out:
	lw_battery_flush(&battery, clock_ms()); /* written at once: the PC's io */
	lw_battery_close(&battery);
	lw_ra_stop(5000); /* an unlock just earned still gets sent */
	lw_sdl_audio_close();
	lw_sdl_input_close();
	close_video(&video);
	lw_frontend_deinit();
	free(game.data);
out_sdl:
	SDL_Quit();
	return status;
}
