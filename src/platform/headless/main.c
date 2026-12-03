/* Headless runner: no window, no audio device, no input.
 *
 * Runs a ROM for N frames through the frontend and the statically linked
 * core, prints a hash of the framebuffer, and can dump the last frame as a
 * PPM image. Used by the automated tests (tests/acid2.py) and for comparing
 * a frame between machines (the hash does not depend on byte order).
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

#include "core/frontend.h"
#include "core/log.h"

#define MOD "run"
#define MAX_OPTIONS 32
#define MAX_ROM_SIZE (64u * 1024 * 1024)
#define MAX_FRAMES 10000000ul /* about 46 hours of emulated time at 60 fps */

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

static unsigned bytes_per_pixel(enum lw_pixel_format f)
{
	return f == LW_PIXEL_XRGB8888 ? 4 : 2;
}

static const char *format_name(enum lw_pixel_format f)
{
	switch (f) {
	case LW_PIXEL_XRGB8888:
		return "xrgb8888";
	case LW_PIXEL_RGB565:
		return "rgb565";
	default:
		return "0rgb1555";
	}
}

static void on_video(void *user, const void *pixels, unsigned width, unsigned height,
                     size_t pitch, enum lw_pixel_format format)
{
	struct frame *fr = user;
	size_t row = (size_t)width * bytes_per_pixel(format);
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

/* Reads one pixel as an integer, whatever the host byte order, without the
 * bits the format leaves unused (cores may leave garbage there). */
static uint32_t pixel_at(const struct frame *fr, size_t i)
{
	if (fr->format == LW_PIXEL_XRGB8888) {
		uint32_t p;
		memcpy(&p, fr->pixels + i * 4, 4);
		return p & 0x00FFFFFFu;
	} else {
		uint16_t p;
		memcpy(&p, fr->pixels + i * 2, 2);
		return fr->format == LW_PIXEL_0RGB1555 ? p & 0x7FFFu : p;
	}
}

/* FNV-1a 64 over the pixel values, each fed little-endian, so a Wii (big
 * endian) and a PC produce the same hash for the same picture. */
static uint64_t frame_hash(const struct frame *fr)
{
	uint64_t h = 0xcbf29ce484222325ull;
	size_t n = (size_t)fr->width * fr->height, i;
	unsigned bytes = bytes_per_pixel(fr->format), b;

	for (i = 0; i < n; i++) {
		uint32_t p = pixel_at(fr, i);
		for (b = 0; b < bytes; b++) {
			h ^= (p >> (8 * b)) & 0xFF;
			h *= 0x100000001b3ull;
		}
	}
	return h;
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
		to_rgb888(fr, pixel_at(fr, i), rgb);
		fwrite(rgb, 1, 3, f);
	}
	ok = !ferror(f);
	if (fclose(f) != 0)
		ok = 0;
	if (!ok)
		LW_LOGE(MOD, "error writing %s", path);
	return ok;
}

static void *read_file(const char *path, size_t *size)
{
	FILE *f = fopen(path, "rb");
	unsigned char *data = NULL;
	long len;

	if (!f) {
		LW_LOGE(MOD, "cannot open %s: %s", path, strerror(errno));
		return NULL;
	}
	if (fseek(f, 0, SEEK_END) != 0 || (len = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) {
		LW_LOGE(MOD, "cannot get the size of %s", path);
		goto out;
	}
	if (len == 0 || (unsigned long)len > MAX_ROM_SIZE) {
		LW_LOGE(MOD, "%s: unexpected size %ld bytes", path, len);
		goto out;
	}
	data = malloc((size_t)len);
	if (!data) {
		LW_LOGE(MOD, "out of memory reading %s", path);
		goto out;
	}
	if (fread(data, 1, (size_t)len, f) != (size_t)len) {
		LW_LOGE(MOD, "short read on %s", path);
		free(data);
		data = NULL;
		goto out;
	}
	*size = (size_t)len;
out:
	fclose(f);
	return data;
}

static void usage(FILE *out)
{
	fprintf(out,
	        "usage: luwii-headless [options] <rom>\n"
	        "  --frames N        frames to run (default 300, at most 10000000)\n"
	        "  --hash-every N    also print the hash every N frames (default: only the last)\n"
	        "  --option KEY=VAL  set a core option (repeatable; unknown keys or values fail)\n"
	        "  --dump FILE.ppm   write the last frame as a PPM image\n"
	        "  --system-dir DIR  directory for BIOS files (default: none)\n"
	        "  --core-debug      show the core's debug log lines\n");
}

/* A plain decimal count from 0 to MAX_FRAMES (no sign, no spaces). */
static int parse_count(const char *s, unsigned long *out)
{
	char *end;

	if (*s < '0' || *s > '9')
		return 0;
	errno = 0;
	*out = strtoul(s, &end, 10);
	return errno == 0 && !*end && *out <= MAX_FRAMES;
}

int main(int argc, char **argv)
{
	static char option_buf[MAX_OPTIONS][256];
	struct lw_option_setting options[MAX_OPTIONS];
	struct lw_frontend_config config;
	struct lw_platform platform;
	struct lw_av_info av;
	struct frame fr;
	unsigned long frames = 300, hash_every = 0, i;
	const char *rom = NULL, *dump = NULL;
	void *data = NULL;
	size_t size = 0;
	int status = 1;
	int a;

	clock_gettime(CLOCK_MONOTONIC, &t0);
	lw_log_init(clock_ms, log_to_stderr, NULL);

	memset(&config, 0, sizeof config);
	memset(&fr, 0, sizeof fr);
	for (a = 1; a < argc; a++) {
		const char *arg = argv[a];
		const char *val = a + 1 < argc ? argv[a + 1] : NULL;

		if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0) {
			usage(stdout);
			return 0;
		} else if (strcmp(arg, "--core-debug") == 0) {
			config.log_core_debug = true;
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
			if (!parse_count(val, &frames) || frames == 0) {
				fprintf(stderr, "bad --frames: %s\n", val);
				return 2;
			}
		} else if (strcmp(arg, "--hash-every") == 0) {
			if (!parse_count(val, &hash_every)) {
				fprintf(stderr, "bad --hash-every: %s\n", val);
				return 2;
			}
		} else if (strcmp(arg, "--option") == 0) {
			char *eq;
			size_t n = config.option_count;

			if (n == MAX_OPTIONS || strlen(val) >= sizeof option_buf[0] ||
			    !(eq = strchr(strcpy(option_buf[n], val), '=')) || eq == option_buf[n]) {
				fprintf(stderr, "bad --option (KEY=VALUE, at most %d): %s\n", MAX_OPTIONS, val);
				return 2;
			}
			*eq = '\0';
			options[n].key = option_buf[n];
			options[n].value = eq + 1;
			config.option_count = n + 1;
		} else if (strcmp(arg, "--dump") == 0) {
			dump = val;
		} else if (strcmp(arg, "--system-dir") == 0) {
			config.system_dir = val;
		} else {
			fprintf(stderr, "unknown option %s\n", arg);
			usage(stderr);
			return 2;
		}
	}
	if (!rom) {
		usage(stderr);
		return 2;
	}
	config.options = options;

	memset(&platform, 0, sizeof platform);
	platform.user = &fr;
	platform.video = on_video;
	platform.audio = on_audio;
	platform.input_state = on_input_state;

	if (!lw_frontend_init(&platform, &config))
		return 1;
	if (!(data = read_file(rom, &size)) || !lw_frontend_load(rom, data, size))
		goto out;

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
			printf("frame %lu %016llx %ux%u %s\n", i, (unsigned long long)frame_hash(&fr),
			       fr.width, fr.height, format_name(fr.format));
		}
	}
	LW_LOGI(MOD, "%lu frames: %lu video calls (%lu dupes), %.1f audio frames per frame",
	        frames, fr.video_calls, fr.dupes, (double)fr.audio_frames / (double)frames);

	if (dump && !dump_ppm(&fr, dump))
		goto out;
	status = 0;
out:
	lw_frontend_deinit();
	free(fr.pixels);
	free(data);
	return status;
}
