/* Headless runner: no window, no audio device, no input.
 *
 * Runs a ROM for N frames through the frontend and the statically linked
 * core, prints a hash of the framebuffer, and can dump the last frame as a
 * PPM image. Used by the automated tests (tests/acid2.py) and for comparing
 * a frame between machines (the hash does not depend on byte order).
 *
 * With --save-dir, the game's battery save is loaded and written as by the
 * other programs (core/battery.h): at exit, and while running once the
 * game stops changing it for a while (a run is usually shorter than that).
 *
 * stdout: one line per hashed frame, "frame <n> <hash> <w>x<h> <format>".
 * stderr: log lines.
 */
#define _POSIX_C_SOURCE 200112L

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "core/battery.h"
#include "core/cheevos.h"
#include "core/frame_hash.h"
#include "core/savestate.h"
#include "core/frontend.h"
#include "core/log.h"
#include "platform/common/cli.h"
#include "platform/common/crash_posix.h"
#include "platform/common/ra_account.h"
#include "libretro/libretro.h"

#define MOD "run"
#define MAX_FRAMES 10000000ul /* about 46 hours of emulated time at 60 fps */
#define MAX_SLOW_SET_MS 60000ul
#define MAX_RETRY_MS 600000ul
/* --test-ra-steps: how long a step waits for its condition. */
#define STEP_WAIT_MS 20000u

struct frame {
	unsigned char *pixels; /* tightly packed copy of the last frame */
	size_t capacity;
	unsigned width, height;
	enum lw_pixel_format format;
	unsigned long video_calls, dupes;
	unsigned long audio_frames;
	int too_big; /* the core sent a frame larger than its declared max */
};

static struct timespec t0;

static uint32_t clock_ms(void)
{
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint32_t)((now.tv_sec - t0.tv_sec) * 1000 + (now.tv_nsec - t0.tv_nsec) / 1000000);
}

static void log_to_stderr(void *user, const char *line)
{
	(void)user;
	fprintf(stderr, "%s\n", line);
}

static void on_video(void *user, const void *pixels, unsigned width, unsigned height,
                     size_t pitch, enum lw_pixel_format format)
{
	struct frame *fr = user;
	size_t row = (size_t)width * lw_pixel_bytes(format);
	unsigned y;

	fr->video_calls++;
	if (!pixels) {
		fr->dupes++;
		return;
	}
	if (row * height > fr->capacity) {
		fr->too_big = 1;
		return;
	}
	for (y = 0; y < height; y++)
		memcpy(fr->pixels + y * row, (const unsigned char *)pixels + y * pitch, row);
	fr->width = width;
	fr->height = height;
	fr->format = format;
}

static size_t on_audio(void *user, const int16_t *frames, size_t count)
{
	(void)frames;
	((struct frame *)user)->audio_frames += count;
	return count;
}

static int16_t on_input_state(void *user, unsigned port, unsigned device,
                              unsigned index, unsigned id)
{
	(void)user, (void)port, (void)device, (void)index, (void)id;
	return 0;
}

static void to_rgb888(const struct frame *fr, uint32_t p, unsigned char rgb[3])
{
	unsigned r, g, b;

	switch (fr->format) {
	case LW_PIXEL_XRGB8888:
		rgb[0] = (p >> 16) & 0xFF;
		rgb[1] = (p >> 8) & 0xFF;
		rgb[2] = p & 0xFF;
		return;
	case LW_PIXEL_RGB565:
		r = (p >> 11) & 0x1F;
		g = (p >> 5) & 0x3F;
		b = p & 0x1F;
		rgb[0] = (unsigned char)((r << 3) | (r >> 2));
		rgb[1] = (unsigned char)((g << 2) | (g >> 4));
		rgb[2] = (unsigned char)((b << 3) | (b >> 2));
		return;
	default: /* 0RGB1555 */
		r = (p >> 10) & 0x1F;
		g = (p >> 5) & 0x1F;
		b = p & 0x1F;
		rgb[0] = (unsigned char)((r << 3) | (r >> 2));
		rgb[1] = (unsigned char)((g << 3) | (g >> 2));
		rgb[2] = (unsigned char)((b << 3) | (b >> 2));
		return;
	}
}

/* Binary PPM (P6), 8 bits per channel, each channel expanded from the
 * core's format by bit replication (5-bit c -> c << 3 | c >> 2). */
static int dump_ppm(const struct frame *fr, const char *path)
{
	FILE *f = fopen(path, "wb");
	size_t n = (size_t)fr->width * fr->height, i;
	int ok;

	if (!f) {
		LW_LOGE(MOD, "cannot write %s: %s", path, strerror(errno));
		return 0;
	}
	fprintf(f, "P6\n%u %u\n255\n", fr->width, fr->height);
	for (i = 0; i < n; i++) {
		unsigned char rgb[3];
		uint32_t p;

		if (fr->format == LW_PIXEL_XRGB8888) {
			memcpy(&p, fr->pixels + i * 4, 4);
		} else {
			uint16_t v;
			memcpy(&v, fr->pixels + i * 2, 2);
			p = v;
		}
		to_rgb888(fr, p, rgb);
		fwrite(rgb, 1, 3, f);
	}
	ok = !ferror(f);
	if (fclose(f) != 0)
		ok = 0;
	if (!ok)
		LW_LOGE(MOD, "error writing %s", path);
	return ok;
}

static void step_sleep(unsigned ms)
{
	struct timespec ts = { (time_t)(ms / 1000), (long)(ms % 1000) * 1000000L };

	while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
		;
}

static bool login_retry_waiting(void)
{
	struct lw_cheevos_summary s;

	lw_cheevos_summary(&s);
	return s.login_retrying && !s.logging_in;
}

static bool login_retry_in_flight(void)
{
	struct lw_cheevos_summary s;

	lw_cheevos_summary(&s);
	return s.login_retrying && s.logging_in;
}

static bool set_retry_waiting(void)
{
	struct lw_cheevos_summary s;

	lw_cheevos_summary(&s);
	return s.logged_in && lw_cheevos_retrying();
}

/* Polls (as between frames) until cond, at most STEP_WAIT_MS. */
static bool step_wait(bool (*cond)(void))
{
	uint32_t start = clock_ms();

	for (;;) {
		lw_cheevos_poll();
		lw_cheevos_idle();
		if (cond())
			return true;
		if (clock_ms() - start >= STEP_WAIT_MS)
			return false;
		step_sleep(10);
	}
}

/* --test-ra-steps (#92): the achievements driven as the Wii's HOME menu
 * would, before the first frame, each step logged. false: a step's
 * condition never came (logged). */
static bool run_ra_steps(const char *steps, const char *rom, const void *data, size_t size)
{
	char list[512], *step, *save = NULL;

	snprintf(list, sizeof list, "%s", steps);
	for (step = strtok_r(list, ",", &save); step; step = strtok_r(NULL, ",", &save)) {
		bool ok = true;

		LW_LOGI(MOD, "--test-ra-steps: %s", step);
		if (strcmp(step, "retrying") == 0) {
			ok = step_wait(login_retry_waiting);
		} else if (strcmp(step, "inflight") == 0) {
			ok = step_wait(login_retry_in_flight);
		} else if (strcmp(step, "setretry") == 0) {
			ok = step_wait(set_retry_waiting);
		} else if (strcmp(step, "off") == 0 || strcmp(step, "on") == 0) {
			lw_cheevos_set_enabled(step[1] == 'n');
		} else if (strcmp(step, "hold") == 0 || strcmp(step, "release") == 0) {
			lw_cheevos_hold_retries(step[0] == 'h');
		} else if (strncmp(step, "password=", 9) == 0) {
			char password[256];
			size_t n;

			if (!fgets(password, sizeof password, stdin)) {
				LW_LOGE(MOD, "--test-ra-steps: no password on stdin");
				return false;
			}
			n = strcspn(password, "\r\n");
			password[n] = '\0';
			LW_LOGI(MOD, "--test-ra-steps: the password login %s",
			        lw_cheevos_login_password(step + 9, password) ? "sent" : "refused");
			memset(password, 0, sizeof password);
		} else if (strcmp(step, "unload") == 0) {
			lw_cheevos_unload_game();
		} else if (strcmp(step, "load") == 0) {
			lw_cheevos_load_game(rom, data, size);
		} else if (strncmp(step, "sleep=", 6) == 0) {
			unsigned long ms = strtoul(step + 6, NULL, 10);
			uint32_t start = clock_ms();

			while (clock_ms() - start < ms) {
				lw_cheevos_poll();
				lw_cheevos_idle();
				step_sleep(10);
			}
		} else if (strcmp(step, "ready") == 0) {
			lw_ra_wait_retries(STEP_WAIT_MS);
		} else {
			LW_LOGE(MOD, "--test-ra-steps: unknown step %s", step);
			return false;
		}
		if (!ok) {
			LW_LOGE(MOD, "--test-ra-steps: %s did not come in %u ms", step, STEP_WAIT_MS);
			return false;
		}
	}
	return true;
}

static void usage(FILE *out)
{
	fprintf(out,
	        "usage: luwii-headless [options] <rom>\n"
	        "  --frames N          frames to run (default 300, at most 10000000)\n"
	        "  --hash-every N      also print the hash every N frames (default: only the last)\n"
	        "  --option KEY=VAL    set a core option (repeatable; unknown keys or values fail)\n"
	        "  --dump FILE.ppm     write the last frame as a PPM image\n"
	        "  --system-dir DIR    directory for BIOS files (default: none)\n"
	        "  --save-dir DIR      load and write battery saves there (default: none)\n"
	        "  --state-dir DIR     save states' folder, for --test-state (default: none)\n"
	        "  --test-state S,L    with --state-dir: Save state into slot 1 after frame S\n"
	        "                      and Load state from it after frame L (0: none), as the\n"
	        "                      HOME menu's (#103)\n"
	        "  --achievements      RetroAchievements on (casual; waits for login and the\n"
	        "                      game's set before the first frame)\n"
	        "  --test-slow-set MS  with --achievements: building the game's set takes MS\n"
	        "                      ms longer, and the first frame does not wait for it\n"
	        "  --test-reset-frame N  the console's Reset (as the HOME menu's) after frame N\n"
	        "  --test-crash N      write to address 0 after frame N: the crash report's\n"
	        "                      test (#39; tests/crash.py)\n"
	        "  --test-no-game-info-ext  answer neither SET_CONTENT_INFO_OVERRIDE nor\n"
	        "                      GET_GAME_INFO_EXT (as before #107: a core that takes\n"
	        "                      its games in memory only that way gets a path)\n"
	        "  --test-retry-ms MS  with --achievements: a login or game's set that got no\n"
	        "                      answer is tried again after MS ms (not 60 or 15 s),\n"
	        "                      and the first frame waits through the retries\n"
	        "  --test-ra-steps S   with --achievements: before the first frame, steps\n"
	        "                      in turn (retrying, inflight, setretry, off, on, hold,\n"
	        "                      release, password=USER (read from stdin), unload,\n"
	        "                      load, sleep=MS, ready)\n"
	        LW_RA_CLI_HELP
	        LW_CLI_LOG_HELP);
}

int main(int argc, char **argv)
{
	static struct lw_cli_options options;
	struct lw_frontend_config config;
	struct lw_platform platform;
	struct lw_av_info av;
	struct frame fr;
	unsigned long frames = 300, hash_every = 0, slow_set_ms = 0, reset_frame = 0, retry_ms = 0, i;
	unsigned long state_save = 0, state_load = 0, crash_frame = 0;
	const char *state_dir = NULL;
	const char *rom = NULL, *dump = NULL, *log_spec = NULL, *ra_login = NULL, *ra_steps = NULL;
	bool core_debug = false;
	struct lw_ra_options ra;
	static struct lw_battery battery;
	const char *save_dir = NULL;
	struct lw_cli_rom game = { NULL, 0, "", NULL };
	char load_error[160];
	int status = 1;
	int a;

	clock_gettime(CLOCK_MONOTONIC, &t0);
	lw_log_init(clock_ms, log_to_stderr, NULL);
	lw_crash_posix_install();

	memset(&config, 0, sizeof config);
	memset(&fr, 0, sizeof fr);
	memset(&ra, 0, sizeof ra);
	for (a = 1; a < argc; a++) {
		const char *arg = argv[a];
		const char *val = a + 1 < argc ? argv[a + 1] : NULL;

		if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
			usage(stdout);
			return 0;
		} else if (strcmp(arg, "--core-debug") == 0) {
			core_debug = true;
			continue;
		} else if (strcmp(arg, "--achievements") == 0) {
			ra.enabled = true;
			continue;
		} else if (strcmp(arg, "--test-no-game-info-ext") == 0) {
			lw_frontend_test_no_game_info_ext();
			continue;
		} else if (arg[0] != '-') {
			if (rom) {
				usage(stderr);
				return 2;
			}
			rom = arg;
			continue;
		}
		if (!val) {
			fprintf(stderr, "%s needs a value\n", arg);
			return 2;
		}
		a++;
		if (strcmp(arg, "--frames") == 0) {
			if (!lw_cli_parse_count(val, MAX_FRAMES, &frames) || frames == 0) {
				fprintf(stderr, "bad --frames: %s\n", val);
				return 2;
			}
		} else if (strcmp(arg, "--test-crash") == 0) {
			if (!lw_cli_parse_count(val, MAX_FRAMES, &crash_frame) || crash_frame == 0) {
				fprintf(stderr, "bad --test-crash: %s\n", val);
				return 2;
			}
		} else if (strcmp(arg, "--test-reset-frame") == 0) {
			if (!lw_cli_parse_count(val, MAX_FRAMES, &reset_frame) || reset_frame == 0) {
				fprintf(stderr, "bad --test-reset-frame: %s\n", val);
				return 2;
			}
		} else if (strcmp(arg, "--test-slow-set") == 0) {
			if (!lw_cli_parse_count(val, MAX_SLOW_SET_MS, &slow_set_ms) || slow_set_ms == 0) {
				fprintf(stderr, "bad --test-slow-set: %s\n", val);
				return 2;
			}
			lw_cheevos_test_slow_set((unsigned)slow_set_ms);
		} else if (strcmp(arg, "--test-retry-ms") == 0) {
			if (!lw_cli_parse_count(val, MAX_RETRY_MS, &retry_ms) || retry_ms == 0) {
				fprintf(stderr, "bad --test-retry-ms: %s\n", val);
				return 2;
			}
			lw_cheevos_test_retry((unsigned)retry_ms);
		} else if (strcmp(arg, "--test-ra-steps") == 0) {
			ra_steps = val;
		} else if (strcmp(arg, "--hash-every") == 0) {
			if (!lw_cli_parse_count(val, MAX_FRAMES, &hash_every)) {
				fprintf(stderr, "bad --hash-every: %s\n", val);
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
		} else if (strcmp(arg, "--dump") == 0) {
			dump = val;
		} else if (strcmp(arg, "--system-dir") == 0) {
			config.system_dir = val;
		} else if (strcmp(arg, "--save-dir") == 0) {
			save_dir = val;
		} else if (strcmp(arg, "--state-dir") == 0) {
			state_dir = val;
		} else if (strcmp(arg, "--test-state") == 0) {
			char save[24];
			const char *comma = strchr(val, ',');

			if (!comma || (size_t)(comma - val) >= sizeof save) {
				fprintf(stderr, "bad --test-state: %s\n", val);
				return 2;
			}
			memcpy(save, val, (size_t)(comma - val));
			save[comma - val] = '\0';
			if (!lw_cli_parse_count(save, MAX_FRAMES, &state_save) ||
			    !lw_cli_parse_count(comma + 1, MAX_FRAMES, &state_load)) {
				fprintf(stderr, "bad --test-state: %s\n", val);
				return 2;
			}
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
	if ((state_save || state_load) && !state_dir) {
		fprintf(stderr, "--test-state needs --state-dir\n");
		return 2;
	}
	if (!lw_cli_set_log_levels(log_spec, core_debug))
		return 2;
	config.options = options.settings;
	config.option_count = options.count;

	memset(&platform, 0, sizeof platform);
	platform.user = &fr;
	platform.video = on_video;
	platform.audio = on_audio;
	platform.input_state = on_input_state;

	if (!lw_frontend_init(&platform, &config))
		return 1;
	if (ra_login) {
		status = lw_ra_login_command(ra_login, &ra, "Linux");
		goto out;
	}
	/* Any core's game: it goes to the core that takes it (#115). */
	if (!lw_cli_read_rom(rom, lw_frontend_extensions(), &game, load_error, sizeof load_error) ||
	    !lw_frontend_load(rom, game.archive_file, game.data, game.size))
		goto out;
	{
		struct lw_core_info info;

		lw_frontend_core_info(&info);
		lw_crash_posix_set_core(info.id);
	}
	{
		size_t ram_size, clock_size;
		void *ram = lw_frontend_memory(RETRO_MEMORY_SAVE_RAM, &ram_size);
		void *rtc = lw_frontend_memory(RETRO_MEMORY_RTC, &clock_size);

		if (!lw_battery_open(&battery, NULL, save_dir, rom, ram, ram_size, rtc, clock_size,
		                     clock_ms()))
			goto out;
	}
	if (state_dir && !lw_savestate_open(state_dir, 0, rom, NULL))
		goto out;
	if (ra.enabled && lw_ra_start(&ra, "Linux")) {
		lw_cheevos_load_game(game.hash_path, game.data, game.size);
		/* With a slow set, leave while it is still being built. */
		if (ra_steps) {
			if (!run_ra_steps(ra_steps, game.hash_path, game.data, game.size))
				goto out;
		} else if (retry_ms)
			lw_ra_wait_retries(30000);
		else
			lw_ra_wait_ready(slow_set_ms ? 0 : 15000);
	}

	/* Allocate once, outside the frame loop. */
	lw_frontend_av_info(&av);
	fr.capacity = (size_t)av.max_width * av.max_height * 4;
	fr.pixels = malloc(fr.capacity);
	if (!fr.pixels) {
		LW_LOGE(MOD, "out of memory for the frame buffer");
		goto out;
	}

	for (i = 1; i <= frames; i++) {
		lw_frontend_run_frame();
		if (i == crash_frame)
			lw_crash_posix_test();
		lw_cheevos_do_frame();
		lw_cheevos_poll();
		lw_battery_tick(&battery, clock_ms());
		if (i == state_save || i == state_load) {
			struct lw_savestate_frame sf = { fr.pixels, fr.width, fr.height,
				                         (size_t)fr.width * lw_pixel_bytes(fr.format),
				                         fr.format };
			enum lw_savestate_result r = i == state_save ? lw_savestate_save(0, &sf)
			                                             : lw_savestate_load(0, lw_cheevos_hardcore());
			char text[64];

			lw_savestate_message(r, 0, text, sizeof text);
			LW_LOGI(MOD, "frame %lu: %s", i, text);
			if (r != LW_SAVESTATE_SAVED && r != LW_SAVESTATE_LOADED)
				goto out;
		}
		if (i == reset_frame) {
			lw_frontend_reset();
			lw_cheevos_reset();
			LW_LOGI(MOD, "game reset at frame %lu", i);
		}
		if (fr.too_big) {
			LW_LOGE(MOD, "frame %lu is larger than the declared maximum %ux%u",
			        i, av.max_width, av.max_height);
			goto out;
		}
		if ((hash_every && i % hash_every == 0) || i == frames) {
			if (!fr.width) {
				LW_LOGE(MOD, "no frame produced after %lu frames", i);
				goto out;
			}
			printf("frame %lu %016llx %ux%u %s\n", i, (unsigned long long)lw_frame_hash(fr.pixels, fr.width, fr.height,
			               (size_t)fr.width * lw_pixel_bytes(fr.format), fr.format),
			       fr.width, fr.height, lw_pixel_format_name(fr.format));
		}
	}
	LW_LOGI(MOD, "%lu frames: %lu video calls (%lu dupes), %.1f audio frames per frame",
	        frames, fr.video_calls, fr.dupes, (double)fr.audio_frames / (double)frames);

	if (dump && !dump_ppm(&fr, dump))
		goto out;
	status = 0;
out:
	lw_battery_flush(&battery, clock_ms()); /* written at once */
	if (lw_battery_failures(&battery))
		status = 1;
	lw_battery_close(&battery);
	lw_savestate_close();
	lw_ra_stop(5000);
	lw_frontend_deinit();
	free(fr.pixels);
	free(game.data);
	return status;
}
