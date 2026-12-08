/* SPDX-License-Identifier: MIT */
/* Several cores in one program (#115): each game goes to the core that
 * takes it, and a core's game plays the same after another core's ran in
 * between (cores keep their state in globals: with the names prefixed,
 * each its own). As the Wii plays them, in one process: GB, NES, GB, NES.
 *
 *   test_cores <gb rom> <nes rom>
 *
 * Built with the default CORES (the generated table); the Makefile gives
 * it tests/roms/dmg-acid2/dmg-acid2.gb and a ROM tests/nes_rom.py writes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/frame_hash.h"
#include "core/frontend.h"
#include "core/log.h"
#include "libretro/libretro.h"

#define FRAMES 180

static int failures;

#define CHECK(cond, ...)                                                       \
	do {                                                                   \
		if (!(cond)) {                                                 \
			fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);   \
			fprintf(stderr, __VA_ARGS__);                          \
			fputc('\n', stderr);                                   \
			failures++;                                            \
		}                                                              \
	} while (0)

static uint64_t last_hash;
static unsigned frames_seen;

static void video(void *user, const void *pixels, unsigned width, unsigned height, size_t pitch,
                  enum lw_pixel_format format)
{
	(void)user;
	if (pixels)
		last_hash = lw_frame_hash(pixels, width, height, pitch, format);
	frames_seen++;
}

static size_t audio(void *user, const int16_t *frames, size_t count)
{
	(void)user;
	(void)frames;
	return count;
}

static void input_poll(void *user)
{
	(void)user;
}

static int16_t input_state(void *user, unsigned port, unsigned device, unsigned index, unsigned id)
{
	(void)user;
	(void)port;
	(void)device;
	(void)index;
	(void)id;
	return 0;
}

static void *read_file(const char *path, size_t *size)
{
	FILE *f = fopen(path, "rb");
	void *data = NULL;
	long n;

	if (!f)
		return NULL;
	if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 && fseek(f, 0, SEEK_SET) == 0 &&
	    (data = malloc((size_t)n)) && fread(data, 1, (size_t)n, f) == (size_t)n)
		*size = (size_t)n;
	else {
		free(data);
		data = NULL;
	}
	fclose(f);
	return data;
}

struct played {
	uint64_t hash;
	char id[32];
	double fps;
	size_t state_size;
};

/* Loads the game, runs FRAMES frames, unloads it. */
static int play(const char *path, struct played *out)
{
	struct lw_core_info info;
	struct lw_av_info av;
	size_t size = 0;
	void *data = read_file(path, &size);
	unsigned i;

	memset(out, 0, sizeof *out);
	if (!data) {
		fprintf(stderr, "FAIL cannot read %s\n", path);
		failures++;
		return 0;
	}
	if (!lw_frontend_load(path, NULL, data, size)) {
		fprintf(stderr, "FAIL %s did not load\n", path);
		failures++;
		free(data);
		return 0;
	}
	lw_frontend_core_info(&info);
	lw_frontend_av_info(&av);
	snprintf(out->id, sizeof out->id, "%s", info.id);
	out->fps = av.fps;
	out->state_size = lw_frontend_state_size();
	frames_seen = 0;
	last_hash = 0;
	for (i = 0; i < FRAMES; i++)
		lw_frontend_run_frame();
	CHECK(frames_seen == FRAMES, "%s: %u frames drawn of %u", path, frames_seen, FRAMES);
	out->hash = last_hash;
	lw_frontend_unload();
	free(data);
	printf("  %-9s %s: frame %u %016llx, %.4f fps, state %lu bytes\n", out->id, path, FRAMES,
	       (unsigned long long)out->hash, out->fps, (unsigned long)out->state_size);
	return 1;
}

int main(int argc, char **argv)
{
	static const struct lw_platform platform = { NULL, video, audio, input_poll, input_state };
	struct lw_core_info info;
	struct played gb1, nes1, gb2, nes2;
	const char *ext;
	size_t k;

	if (argc != 3) {
		fprintf(stderr, "usage: test_cores <gb rom> <nes rom>\n");
		return 2;
	}
	lw_log_init(NULL, NULL, NULL);

	/* Before init: the table, as the game list asks for it. */
	CHECK(lw_frontend_core_count() == 2, "%u cores linked, 2 expected (CORES)",
	      (unsigned)lw_frontend_core_count());
	for (k = 0; k < lw_frontend_core_count(); k++) {
		lw_frontend_core_info_of(k, &info);
		printf("  core %u: %s (%s), %s %s: %s\n", (unsigned)k, info.id, info.system, info.name,
		       info.version, info.extensions);
	}
	CHECK(lw_frontend_core_for("Game.gb") == 0, "a .gb goes to the first core");
	CHECK(lw_frontend_core_for("dir.x/Game.GBC") == 0, "a .GBC goes to the first core");
	CHECK(lw_frontend_core_for("Game.nes") == 1, "a .nes goes to the second core");
	CHECK(lw_frontend_core_for("Game.fds") == 1, "a .fds goes to the second core");
	CHECK(lw_frontend_core_for("Game.zip") == -1, "a .zip names no core by itself");
	CHECK(lw_frontend_core_for(".nes") == -1, "a hidden name has no extension");
	CHECK(lw_frontend_core_for("Game") == -1, "no extension, no core");

	if (!lw_frontend_init(&platform, NULL)) {
		fprintf(stderr, "FAIL lw_frontend_init\n");
		return 1;
	}
	ext = lw_frontend_extensions();
	CHECK(strstr(ext, "gb") && strstr(ext, "nes"), "every core's extensions: %s", ext);
	printf("  extensions: %s\n", ext);
	CHECK(!lw_frontend_load("Game.txt", NULL, "x", 1), "a file no core takes is refused");

	play(argv[1], &gb1);
	play(argv[2], &nes1);
	play(argv[1], &gb2);
	play(argv[2], &nes2);
	CHECK(strcmp(gb1.id, "gambatte") == 0, "the GB game went to %s", gb1.id);
	CHECK(strcmp(nes1.id, "fceumm") == 0, "the NES game went to %s", nes1.id);
	CHECK(gb1.hash && gb1.hash == gb2.hash,
	      "the GB game's frame %u differs after the NES game ran (%016llx, %016llx)", FRAMES,
	      (unsigned long long)gb1.hash, (unsigned long long)gb2.hash);
	CHECK(nes1.hash && nes1.hash == nes2.hash,
	      "the NES game's frame %u differs after the GB game ran again (%016llx, %016llx)",
	      FRAMES, (unsigned long long)nes1.hash, (unsigned long long)nes2.hash);
	CHECK(gb1.fps > 59.6 && gb1.fps < 59.8, "GB at %.4f fps", gb1.fps);
	CHECK(nes1.fps > 60.0 && nes1.fps < 60.2, "NES at %.4f fps", nes1.fps);
	CHECK(gb1.state_size == gb2.state_size && gb1.state_size > 0, "GB state sizes");
	CHECK(nes1.state_size == nes2.state_size && nes1.state_size > 0, "NES state sizes");
	/* After the last game, the current core is its. */
	lw_frontend_core_info(&info);
	CHECK(strcmp(info.id, "fceumm") == 0, "the current core after a NES game: %s", info.id);

	lw_frontend_deinit();
	if (failures) {
		fprintf(stderr, "test_cores: %d check(s) failed\n", failures);
		return 1;
	}
	printf("test_cores: all checks passed\n");
	return 0;
}
