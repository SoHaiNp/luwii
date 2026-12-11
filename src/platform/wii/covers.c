/* The game list's box art on the Wii (#16): core/cover.h's files read
 * from base/covers/<system>/ into GPU textures, kept while the list shows.
 *
 * A game's cover: <name without its extension>.png (the player's own,
 * read first: decoded, shrunk into LW_COVER_W x LW_COVER_H, tiled as
 * RGBA8) or .cmp (tools/covers.py's: read straight into a CMPR texture).
 * Textures are kept up to CACHE_BYTES, the least recently drawn dropped
 * first (never one of the draw under way: list.c marks those first);
 * lw_wii_covers_close frees them all when
 * the list goes, so that a game has its memory.
 */
#define _DEFAULT_SOURCE
#include <errno.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <gccore.h>

#include "core/cover.h"
#include "core/log.h"
#include "core/png.h"
#include "platform/wii/tile.h"
#include "platform/wii/wii.h"

#define MOD "list"

#define CACHE_BYTES (4u << 20) /* 26 .png covers of 168 x 240 */
#define CACHE_MAX 64          /* the 6 x 3 grid's 18, three times over and more */
#define PNG_FILE_MAX (8u << 20) /* a larger .png is not read */
#define DIR_MAX 256
#define NAME_MAX_LEN 300

struct entry {
	bool used;
	size_t game;
	uint32_t drawn;     /* the stamp of the last draw that showed it */
	void *tex;
	size_t bytes;
	struct lw_wii_video_cover cover;
	GXTexObj obj;
};

static struct {
	char dir[DIR_MAX]; /* base/covers/<system> */
	struct entry cache[CACHE_MAX];
	size_t bytes;
	uint32_t stamp;
	/* For the log, once per showing. */
	unsigned loaded, missing, failed;
	uint32_t load_ms;
} cv;

void lw_wii_covers_open(const char *base, const char *system)
{
	lw_wii_covers_close();
	snprintf(cv.dir, sizeof cv.dir, "%s/" LW_COVER_DIR "/%s", base, system);
	cv.loaded = cv.missing = cv.failed = 0;
	cv.load_ms = 0;
}

static void drop(struct entry *e)
{
	free(e->tex);
	cv.bytes -= e->bytes;
	memset(e, 0, sizeof *e);
}

void lw_wii_covers_close(void)
{
	size_t i;

	if (cv.loaded || cv.missing || cv.failed)
		LW_LOGI(MOD, "covers: %u read, %u game%s without one, %u could not be read, %lu ms "
		        "reading them", cv.loaded, cv.missing, cv.missing == 1 ? "" : "s", cv.failed,
		        (unsigned long)cv.load_ms);
	for (i = 0; i < CACHE_MAX; i++)
		if (cv.cache[i].used)
			drop(&cv.cache[i]);
	cv.bytes = 0;
	cv.loaded = cv.missing = cv.failed = 0;
	cv.load_ms = 0;
}

void lw_wii_covers_frame(void)
{
	cv.stamp++;
}

static struct entry *find(size_t game)
{
	size_t i;

	for (i = 0; i < CACHE_MAX; i++)
		if (cv.cache[i].used && cv.cache[i].game == game)
			return &cv.cache[i];
	return NULL;
}

/* Room for bytes more: the least recently drawn dropped, never one of this
 * draw (stamp). A free entry, or NULL. */
static struct entry *room_for(size_t bytes)
{
	for (;;) {
		struct entry *free_one = NULL, *oldest = NULL;
		size_t i;

		for (i = 0; i < CACHE_MAX; i++) {
			struct entry *e = &cv.cache[i];

			if (!e->used) {
				if (!free_one)
					free_one = e;
			} else if (e->drawn != cv.stamp && (!oldest || e->drawn - oldest->drawn > (1u << 31))) {
				oldest = e;
			}
		}
		if (free_one && cv.bytes + bytes <= CACHE_BYTES)
			return free_one;
		if (!oldest)
			return NULL;
		drop(oldest);
	}
}

/* The whole file at path, or NULL (*size its bytes); missing: errno ENOENT. */
static void *read_file(const char *path, size_t max, size_t *size)
{
	FILE *f = fopen(path, "rb");
	struct stat st;
	void *buf;

	if (!f)
		return NULL;
	if (fstat(fileno(f), &st) != 0) {
		int err = errno;

		fclose(f);
		errno = err;
		return NULL;
	}
	if (st.st_size <= 0 || (size_t)st.st_size > max) {
		fclose(f);
		errno = EFBIG;
		return NULL;
	}
	buf = malloc((size_t)st.st_size);
	if (buf && fread(buf, 1, (size_t)st.st_size, f) != (size_t)st.st_size) {
		free(buf);
		buf = NULL;
		errno = EIO;
	}
	fclose(f);
	*size = (size_t)st.st_size;
	return buf;
}

/* The player's .png: decoded, shrunk, tiled as RGBA8. */
static bool load_png(const char *path, size_t game)
{
	size_t size, bytes;
	unsigned w, h, fw, fh, tw, th;
	unsigned char *file = read_file(path, PNG_FILE_MAX, &size);
	uint32_t *argb, *fit, *padded;
	struct entry *e;
	void *tex;
	unsigned x, y;

	if (!file) {
		int err = errno;

		if (err != ENOENT)
			LW_LOGW(MOD, "covers: cannot read %s: %s", path,
			        err == EFBIG ? "empty, or over 8 MB" : strerror(err));
		errno = err; /* missing or not: the caller's question */
		return false;
	}
	argb = lw_png_decode(file, size, &w, &h);
	free(file);
	if (!argb) {
		LW_LOGW(MOD, "covers: %s is not a PNG LuWii reads (8-bit RGB or RGBA, at most %dx%d)",
		        path, LW_PNG_MAX_SIDE, LW_PNG_MAX_SIDE);
		return false;
	}
	fit = lw_cover_fit(argb, w, h, &fw, &fh);
	free(argb);
	lw_tile_size(fw, fh, LW_PIXEL_XRGB8888, &tw, &th, &bytes);
	/* The texture's whole blocks, the edge pixels repeated into the
	 * padding: a filtered cover drawn larger blends them, not black. */
	padded = fit ? malloc(sizeof *padded * tw * th) : NULL;
	e = padded ? room_for(bytes) : NULL;
	tex = e ? memalign(32, bytes) : NULL;
	if (!tex) {
		free(fit);
		free(padded);
		LW_LOGW(MOD, "covers: no memory for %s", path);
		return false;
	}
	for (y = 0; y < th; y++)
		for (x = 0; x < tw; x++)
			padded[y * tw + x] = fit[(y < fh ? y : fh - 1) * fw + (x < fw ? x : fw - 1)];
	free(fit);
	lw_tile_argb(tex, tw, padded, tw, th, tw);
	free(padded);
	DCFlushRange(tex, bytes);
	e->used = true;
	e->game = game;
	e->tex = tex;
	e->bytes = bytes;
	e->cover.pic_w = fw;
	e->cover.pic_h = fh;
	e->cover.tex_w = tw;
	e->cover.tex_h = th;
	GX_InitTexObj(&e->obj, tex, (u16)tw, (u16)th, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
	cv.bytes += bytes;
	return true;
}

/* tools/covers.py's .cmp: its header checked, its texture read as it is. */
static bool load_cmp(const char *path, size_t game)
{
	unsigned char head[LW_COVER_HEADER];
	struct lw_cover_cmp c;
	struct stat st;
	struct entry *e;
	void *tex = NULL;
	FILE *f = fopen(path, "rb");

	if (!f) {
		int err = errno;

		if (err != ENOENT)
			LW_LOGW(MOD, "covers: cannot read %s: %s", path, strerror(err));
		errno = err;
		return false;
	}
	if (fstat(fileno(f), &st) != 0 || fread(head, 1, sizeof head, f) != sizeof head ||
	    !lw_cover_cmp_header(head, sizeof head, (size_t)st.st_size, &c)) {
		fclose(f);
		LW_LOGW(MOD, "covers: %s is not a cover LuWii reads (make it again with "
		        "tools/covers.py)", path);
		return false;
	}
	e = room_for(c.tex_bytes);
	tex = e ? memalign(32, c.tex_bytes) : NULL;
	if (!tex || fread(tex, 1, c.tex_bytes, f) != c.tex_bytes) {
		const char *why = tex ? "cannot be read" : "no memory for it";

		fclose(f);
		free(tex);
		LW_LOGW(MOD, "covers: %s: %s", path, why);
		return false;
	}
	fclose(f);
	DCFlushRange(tex, c.tex_bytes);
	e->used = true;
	e->game = game;
	e->tex = tex;
	e->bytes = c.tex_bytes;
	e->cover.pic_w = c.w;
	e->cover.pic_h = c.h;
	e->cover.tex_w = c.tex_w;
	e->cover.tex_h = c.tex_h;
	GX_InitTexObj(&e->obj, tex, (u16)c.tex_w, (u16)c.tex_h, GX_TF_CMPR, GX_CLAMP, GX_CLAMP,
	              GX_FALSE);
	cv.bytes += c.tex_bytes;
	return true;
}

bool lw_wii_covers_load(size_t game, const char *file_name, unsigned *w, unsigned *h)
{
	char stem[NAME_MAX_LEN], path[DIR_MAX + NAME_MAX_LEN + 8], *dot;
	struct entry *e = find(game);
	uint32_t t0 = lw_log_now_ms();
	bool ok, png_missing, cmp_missing = false;

	if (e) {
		e->drawn = cv.stamp;
		*w = e->cover.pic_w;
		*h = e->cover.pic_h;
		return true;
	}
	*w = *h = 0;
	snprintf(stem, sizeof stem, "%s", file_name);
	dot = strrchr(stem, '.');
	if (dot && dot != stem)
		*dot = '\0';
	snprintf(path, sizeof path, "%s/%s.png", cv.dir, stem);
	/* The player's own first; one that cannot be read leaves the tool's. */
	errno = 0;
	ok = load_png(path, game);
	png_missing = !ok && errno == ENOENT;
	if (!ok) {
		snprintf(path, sizeof path, "%s/%s.cmp", cv.dir, stem);
		errno = 0;
		ok = load_cmp(path, game);
		cmp_missing = !ok && errno == ENOENT;
	}
	cv.load_ms += lw_log_now_ms() - t0;
	if (!ok) {
		if (png_missing && cmp_missing)
			cv.missing++;
		else
			cv.failed++;
		return false;
	}
	cv.loaded++;
	e = find(game);
	e->drawn = cv.stamp;
	GX_InitTexObjLOD(&e->obj, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
	*w = e->cover.pic_w;
	*h = e->cover.pic_h;
	return true;
}

bool lw_wii_covers_get(size_t game, const struct lw_cover_rect *at, struct lw_wii_video_cover *out)
{
	struct entry *e = find(game);

	if (!e)
		return false;
	e->drawn = cv.stamp;
	*out = e->cover;
	out->obj = &e->obj;
	out->x = at->x;
	out->y = at->y;
	out->w = at->w;
	out->h = at->h;
	return true;
}
