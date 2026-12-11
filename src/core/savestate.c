/* Save states (#103): see savestate.h. */
#include "core/savestate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "core/battery.h"
#include "core/cheevos.h"
#include "core/log.h"
#include "core/png.h"
#include "core/save_file.h"
#include "core/state_file.h"

#define MOD "state"
#define FILE_MAX (64u * 1024 * 1024) /* a larger "state" is no state of these cores */

enum phase {
	PHASE_IDLE,
	PHASE_STATE,  /* the old picture's delete and the state handed over */
	PHASE_PICTURE /* the state written, the picture handed over */
};

static struct {
	bool open, made;
	char dir[LW_SAVE_PATH_MAX];
	size_t keep_len;
	char game[LW_SAVE_PATH_MAX];
	unsigned current;
	uint32_t *picture;
	struct lw_savestate_io io;
	bool has_io;
	/* The save under way (io): its slot, picture, sizes, time. */
	enum phase phase;
	unsigned slot, failures_before, picture_failures;
	unsigned char *png;
	size_t png_size, total, mem, achv;
	uint32_t began;
} s;

/* Milliseconds for the log (any start). */
static uint32_t now_ms(void)
{
	return lw_log_now_ms();
}

static bool state_path(char *out, size_t size, unsigned slot)
{
	char ext[16];

	snprintf(ext, sizeof ext, ".state%u", slot + 1);
	return lw_battery_path(out, size, s.dir, s.game, ext) &&
	       strlen(out) + sizeof ".png" <= size && strlen(out) <= LW_SAVE_PATH_LEN_MAX - 4;
}

static bool picture_path(char *out, size_t size, unsigned slot)
{
	if (!state_path(out, size, slot))
		return false;
	strcat(out, ".png");
	return true;
}

/* A file whose write stopped between the delete and the rename is
 * path.tmp alone, whole (save_file.h): put in place. */
static void recover(const char *path)
{
	char tmp[LW_SAVE_PATH_MAX + 4];
	struct stat st;

	if (stat(path, &st) == 0)
		return;
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	if (stat(tmp, &st) == 0 && rename(tmp, path) == 0)
		LW_LOGI(MOD, "%s put in place from its .tmp (a write stopped before its rename)", path);
}

/* The whole file, malloc'd; NULL if missing (*missing) or unreadable. */
static unsigned char *read_file(const char *path, size_t *size, bool *missing)
{
	FILE *f;
	struct stat st;
	unsigned char *data;

	*size = 0;
	*missing = false;
	recover(path);
	if (stat(path, &st) != 0) {
		*missing = true;
		return NULL;
	}
	if (st.st_size <= 0 || (unsigned long)st.st_size > FILE_MAX) {
		LW_LOGE(MOD, "%s: %ld bytes, not a state", path, (long)st.st_size);
		return NULL;
	}
	f = fopen(path, "rb");
	if (!f) {
		LW_LOGE(MOD, "cannot open %s", path);
		return NULL;
	}
	data = malloc((size_t)st.st_size);
	if (data && fread(data, 1, (size_t)st.st_size, f) != (size_t)st.st_size) {
		LW_LOGE(MOD, "cannot read %s", path);
		free(data);
		data = NULL;
	}
	fclose(f);
	if (data)
		*size = (size_t)st.st_size;
	return data;
}

static void make_dir(void)
{
	char path[LW_SAVE_PATH_MAX];
	char *p;

	if (s.made)
		return;
	memcpy(path, s.dir, sizeof path);
	for (p = path + s.keep_len + 1; p < path + strlen(path); p++) {
		if (*p != '/')
			continue;
		*p = '\0';
		mkdir(path, 0777);
		*p = '/';
	}
	mkdir(path, 0777); /* there already: fine */
	/* Tried again at the next save if it is still missing (the write
	 * then fails, logged). */
	{
		struct stat st;

		s.made = stat(path, &st) == 0 && S_ISDIR(st.st_mode);
	}
}

unsigned lw_savestate_find(const char *dir, const char *game_path, unsigned *newest, time_t *when_out)
{
	char path[LW_SAVE_PATH_MAX], ext[16];
	time_t when = 0;
	unsigned k, found = 0;

	*newest = 0;
	for (k = 0; k < LW_SAVESTATE_SLOTS; k++) {
		struct stat st;

		snprintf(ext, sizeof ext, ".state%u.tmp", k + 1);
		if (!lw_battery_path(path, sizeof path, dir, game_path, ext))
			continue;
		/* The file, else its .tmp alone. */
		path[strlen(path) - 4] = '\0';
		if (stat(path, &st) != 0) {
			path[strlen(path)] = '.';
			if (stat(path, &st) != 0)
				continue;
		}
		if (!S_ISREG(st.st_mode))
			continue;
		found |= 1u << k;
		/* As lw_savestate_open: the first of the newest time. */
		if (st.st_mtime > when) {
			when = st.st_mtime;
			*newest = k;
		}
	}
	if (when_out)
		*when_out = when;
	return found;
}

bool lw_savestate_open(const char *dir, size_t keep_len, const char *game_path,
                       const struct lw_savestate_io *io)
{
	char path[LW_SAVE_PATH_MAX];

	lw_savestate_close();
	if (strlen(dir) >= sizeof s.dir || strlen(game_path) >= sizeof s.game ||
	    keep_len > strlen(dir)) {
		LW_LOGE(MOD, "the states' folder or the game's path is too long: no save states");
		return false;
	}
	strcpy(s.dir, dir);
	strcpy(s.game, game_path);
	s.keep_len = keep_len;
	if (io) {
		s.io = *io;
		s.has_io = true;
	}
	/* The last slot's name is the longest (.state10, its .png). */
	if (!picture_path(path, sizeof path, LW_SAVESTATE_SLOTS - 1)) {
		LW_LOGE(MOD, "the states' paths are too long: no save states");
		return false;
	}
	s.open = true;
	(void)lw_savestate_find(s.dir, s.game, &s.current, NULL);
	return true;
}

void lw_savestate_close(void)
{
	/* A save under way goes on in the writer (it has its own copies). */
	free(s.picture);
	free(s.png);
	memset(&s, 0, sizeof s);
}

unsigned lw_savestate_current(void)
{
	return s.current;
}

/* Writes data at once (no io), as the writer would; false: it failed. */
static bool write_now(const char *path, const void *data, size_t size)
{
	struct stat st;
	char tmp[LW_SAVE_PATH_MAX + 4];

	if (data)
		return lw_save_file_write(path, data, size);
	/* A .tmp left by a write that stopped goes too: save_file.c would put
	 * it back in place. */
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	if (stat(tmp, &st) == 0)
		(void)remove(tmp);
	return remove(path) == 0 || stat(path, &st) != 0; /* not there: fine */
}

static void log_saved(const char *path)
{
	LW_LOGI(MOD, "saved slot %u: %s, %lu bytes (core %lu, achievements %lu), picture %lu bytes, "
	             "in %lu ms",
	        s.slot + 1, path, (unsigned long)s.total, (unsigned long)s.mem,
	        (unsigned long)s.achv, (unsigned long)s.png_size, (unsigned long)(now_ms() - s.began));
}

enum lw_savestate_result lw_savestate_save(unsigned slot, const struct lw_savestate_frame *frame)
{
	char path[LW_SAVE_PATH_MAX], pic[LW_SAVE_PATH_MAX];
	struct lw_state_layout l;
	size_t mem = lw_frontend_state_size(), achv = lw_cheevos_progress_size();
	unsigned char *buf;
	bool ok;

	if (!s.open || slot >= LW_SAVESTATE_SLOTS)
		return LW_SAVESTATE_NO_GAME;
	if (s.phase != PHASE_IDLE)
		return LW_SAVESTATE_SAVING;
	if (!mem) {
		LW_LOGW(MOD, "the core cannot save states (its state size is 0)");
		return LW_SAVESTATE_UNSUPPORTED;
	}
	if (!lw_state_layout(&l, mem, achv) || !state_path(path, sizeof path, slot) ||
	    !picture_path(pic, sizeof pic, slot))
		return LW_SAVESTATE_NO_MEMORY;
	buf = malloc(l.total);
	if (!buf) {
		LW_LOGE(MOD, "out of memory for a state of %lu bytes", (unsigned long)l.total);
		return LW_SAVESTATE_NO_MEMORY;
	}
	if (!lw_frontend_state_save(buf + l.mem_at, mem)) {
		free(buf);
		return LW_SAVESTATE_UNSUPPORTED;
	}
	if (achv && !lw_cheevos_progress_save(buf + l.achv_at, achv)) {
		/* Saved without it: loading it starts the achievements over. */
		if (!lw_state_layout(&l, mem, 0)) {
			free(buf);
			return LW_SAVESTATE_NO_MEMORY;
		}
		achv = 0;
	}
	lw_state_frame(buf, &l);
	s.slot = slot;
	s.mem = mem;
	s.achv = achv;
	s.total = l.total;
	s.began = now_ms();
	free(s.png);
	s.png = NULL;
	s.png_size = 0;
	if (frame && frame->pixels)
		s.png = lw_png_encode_frame(frame->pixels, frame->width, frame->height, frame->pitch,
		                            frame->format, &s.png_size);
	make_dir();
	/* The old picture goes first, then the state, then the new picture:
	 * whenever the writes stop, a slot's picture is its state's moment, or
	 * there is none. */
	if (s.has_io) {
		s.failures_before = s.io.failures(s.io.user, LW_SAVESTATE_WRITE_STATE);
		s.picture_failures = s.io.failures(s.io.user, LW_SAVESTATE_WRITE_PICTURE);
		ok = s.io.write(s.io.user, LW_SAVESTATE_WRITE_PICTURE, pic, NULL, 0) &&
		     s.io.write(s.io.user, LW_SAVESTATE_WRITE_STATE, path, buf, l.total);
		free(buf);
		if (!ok) {
			LW_LOGE(MOD, "the card is still busy with the last save state: not saved");
			return LW_SAVESTATE_WRITE_FAILED;
		}
		s.phase = PHASE_STATE;
		return LW_SAVESTATE_SAVING;
	}
	if (!write_now(pic, NULL, 0))
		LW_LOGW(MOD, "the old picture of slot %u could not be deleted", slot + 1);
	ok = write_now(path, buf, l.total);
	free(buf);
	if (!ok) {
		free(s.png);
		s.png = NULL;
		return LW_SAVESTATE_WRITE_FAILED;
	}
	s.current = slot;
	if (!s.png || !write_now(pic, s.png, s.png_size))
		LW_LOGW(MOD, "slot %u saved without its picture%s", slot + 1,
		        s.png ? " (it could not be written)" : "");
	free(s.png);
	s.png = NULL;
	log_saved(path);
	return LW_SAVESTATE_SAVED;
}

enum lw_savestate_result lw_savestate_poll(void)
{
	char path[LW_SAVE_PATH_MAX], pic[LW_SAVE_PATH_MAX];

	switch (s.phase) {
	case PHASE_IDLE:
		return LW_SAVESTATE_SAVED;
	case PHASE_STATE:
		if (!s.io.done(s.io.user, LW_SAVESTATE_WRITE_PICTURE) ||
		    !s.io.done(s.io.user, LW_SAVESTATE_WRITE_STATE))
			return LW_SAVESTATE_SAVING;
		if (s.io.failures(s.io.user, LW_SAVESTATE_WRITE_STATE) != s.failures_before) {
			/* The slot holds its old state (save_file.h), with no picture. */
			s.phase = PHASE_IDLE;
			free(s.png);
			s.png = NULL;
			return LW_SAVESTATE_WRITE_FAILED;
		}
		s.current = s.slot;
		if (s.io.failures(s.io.user, LW_SAVESTATE_WRITE_PICTURE) != s.picture_failures)
			LW_LOGW(MOD, "the old picture of slot %u could not be deleted (the new one is "
			             "written over it)", s.slot + 1);
		s.failures_before = s.io.failures(s.io.user, LW_SAVESTATE_WRITE_PICTURE);
		if (s.png && picture_path(pic, sizeof pic, s.slot) &&
		    s.io.write(s.io.user, LW_SAVESTATE_WRITE_PICTURE, pic, s.png, s.png_size)) {
			free(s.png);
			s.png = NULL;
			s.phase = PHASE_PICTURE;
			return LW_SAVESTATE_SAVING;
		}
		LW_LOGW(MOD, "slot %u saved without its picture", s.slot + 1);
		break;
	case PHASE_PICTURE:
		if (!s.io.done(s.io.user, LW_SAVESTATE_WRITE_PICTURE))
			return LW_SAVESTATE_SAVING;
		if (s.io.failures(s.io.user, LW_SAVESTATE_WRITE_PICTURE) != s.failures_before)
			LW_LOGW(MOD, "slot %u saved without its picture (it could not be written)",
			        s.slot + 1);
		break;
	}
	s.phase = PHASE_IDLE;
	free(s.png);
	s.png = NULL;
	if (state_path(path, sizeof path, s.slot))
		log_saved(path);
	return LW_SAVESTATE_SAVED;
}

enum lw_savestate_result lw_savestate_load(unsigned slot, bool hardcore)
{
	char path[LW_SAVE_PATH_MAX];
	struct lw_state_parts parts;
	unsigned char *data, *before = NULL;
	size_t size, now_size;
	bool missing;
	enum lw_state_kind kind;
	enum lw_savestate_result r = LW_SAVESTATE_LOADED;
	uint32_t began = now_ms();

	if (!s.open || slot >= LW_SAVESTATE_SLOTS || !state_path(path, sizeof path, slot))
		return LW_SAVESTATE_NO_GAME;
	if (s.phase != PHASE_IDLE)
		return LW_SAVESTATE_SAVING;
	if (hardcore) {
		LW_LOGI(MOD, "load of slot %u refused: hardcore is on", slot + 1);
		return LW_SAVESTATE_HARDCORE;
	}
	now_size = lw_frontend_state_size();
	if (!now_size) {
		LW_LOGW(MOD, "the core cannot load states (its state size is 0)");
		return LW_SAVESTATE_UNSUPPORTED;
	}
	data = read_file(path, &size, &missing);
	if (!data) {
		if (missing)
			LW_LOGI(MOD, "slot %u is empty", slot + 1);
		return missing ? LW_SAVESTATE_EMPTY : LW_SAVESTATE_READ_FAILED;
	}
	kind = lw_state_parse(data, size, &parts);
	if (kind == LW_STATE_COMPRESSED) {
		LW_LOGW(MOD, "%s is a compressed RetroArch state: not read (RetroArch can save "
		             "uncompressed ones: savestate_file_compression = false)",
		        path);
		free(data);
		return LW_SAVESTATE_COMPRESSED;
	}
	if (kind == LW_STATE_BAD) {
		LW_LOGE(MOD, "%s is damaged or of another version (%lu bytes)", path,
		        (unsigned long)size);
		free(data);
		return LW_SAVESTATE_REFUSED;
	}
	/* The moment now, to put back if the core refuses the state halfway. */
	before = malloc(now_size);
	if (!before || !lw_frontend_state_save(before, now_size)) {
		LW_LOGE(MOD, "cannot keep the game's moment before loading (%lu bytes): not loaded",
		        (unsigned long)now_size);
		free(before);
		free(data);
		return LW_SAVESTATE_NO_MEMORY;
	}
	if (!lw_frontend_state_load(parts.mem, parts.mem_size)) {
		if (!lw_frontend_state_load(before, now_size))
			LW_LOGE(MOD, "the game's moment before could not be put back either");
		else
			LW_LOGI(MOD, "the game goes on from before the load");
		r = LW_SAVESTATE_REFUSED;
	} else {
		lw_cheevos_progress_load(kind == LW_STATE_RASTATE ? parts.achv : NULL, parts.achv_size);
		s.current = slot;
		LW_LOGI(MOD, "loaded slot %u: %s, %lu bytes (%s, core %lu, achievements %lu), in %lu ms",
		        slot + 1, path, (unsigned long)size,
		        kind == LW_STATE_RAW ? "no header" : "RASTATE", (unsigned long)parts.mem_size,
		        (unsigned long)parts.achv_size, (unsigned long)(now_ms() - began));
	}
	free(before);
	free(data);
	return r;
}

void lw_savestate_slot_info(unsigned slot, struct lw_savestate_slot *out)
{
	char path[LW_SAVE_PATH_MAX];
	struct stat st;
	unsigned char *png;
	size_t size;
	bool missing;

	memset(out, 0, sizeof *out);
	free(s.picture);
	s.picture = NULL;
	if (!s.open || slot >= LW_SAVESTATE_SLOTS || !state_path(path, sizeof path, slot))
		return;
	recover(path);
	if (stat(path, &st) != 0)
		return;
	out->used = true;
	out->saved = st.st_mtime;
	if (!picture_path(path, sizeof path, slot))
		return;
	png = read_file(path, &size, &missing);
	if (!png)
		return;
	s.picture = lw_png_decode(png, size, &out->width, &out->height);
	free(png);
	if (!s.picture)
		LW_LOGW(MOD, "the picture %s cannot be read", path);
	out->picture = s.picture;
}

void lw_savestate_message(enum lw_savestate_result r, unsigned slot, char *out, size_t size)
{
	unsigned n = slot + 1;

	switch (r) {
	case LW_SAVESTATE_SAVED:
		snprintf(out, size, "Saved to slot %u", n);
		break;
	case LW_SAVESTATE_LOADED:
		snprintf(out, size, "Loaded slot %u", n);
		break;
	case LW_SAVESTATE_SAVING:
		snprintf(out, size, "Saving...");
		break;
	case LW_SAVESTATE_EMPTY:
		snprintf(out, size, "Slot %u is empty", n);
		break;
	case LW_SAVESTATE_UNSUPPORTED:
		snprintf(out, size, "This emulator cannot save states");
		break;
	case LW_SAVESTATE_HARDCORE:
		snprintf(out, size, "No Load state in hardcore mode");
		break;
	case LW_SAVESTATE_NO_MEMORY:
		snprintf(out, size, "Out of memory (see the log)");
		break;
	case LW_SAVESTATE_WRITE_FAILED:
		snprintf(out, size, "Could not write to the card (see the log)");
		break;
	case LW_SAVESTATE_READ_FAILED:
		snprintf(out, size, "Could not read slot %u (see the log)", n);
		break;
	case LW_SAVESTATE_COMPRESSED:
		snprintf(out, size, "Slot %u: compressed by RetroArch", n);
		break;
	case LW_SAVESTATE_REFUSED:
		snprintf(out, size, "Slot %u does not fit this game", n);
		break;
	default:
		snprintf(out, size, "No game");
		break;
	}
}
