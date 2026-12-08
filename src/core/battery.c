#include "core/battery.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "core/log.h"
#include "core/osd.h"

#define MOD "save"
#define HEADING "BATTERY SAVE"

static const char *const kind_ext[LW_BATTERY_KINDS] = { ".srm", ".rtc" };
static const char *const kind_name[LW_BATTERY_KINDS] = { "save RAM", "clock" };

/* The clock wraps: a before b, with at most 2^31 ms between them. */
static bool before(uint32_t a, uint32_t b)
{
	return (int32_t)(a - b) < 0;
}

static bool own_write(void *user, unsigned slot, const char *path, const void *data, size_t size)
{
	struct lw_battery *b = user;

	(void)slot;
	if (!lw_save_file_write(path, data, size))
		b->own_failures++;
	return true;
}

static unsigned own_failures(void *user)
{
	return ((struct lw_battery *)user)->own_failures;
}

bool lw_battery_path(char *out, size_t size, const char *save_dir, const char *game_path,
                     const char *ext)
{
	const char *name = strrchr(game_path, '/'), *dot;
	size_t stem;
	int len;

	name = name ? name + 1 : game_path;
	dot = strrchr(name, '.');
	stem = dot && dot != name ? (size_t)(dot - name) : strlen(name);
	if (!stem || stem > 4096)
		return false;
	len = snprintf(out, size, "%s/%.*s%s", save_dir, (int)stem, name, ext);
	return len > 0 && (size_t)len < size;
}

static bool exists(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0;
}

/* One move of lw_battery_adopt, to undo. */
struct adopt_move {
	char from[LW_SAVE_PATH_MAX], to[LW_SAVE_PATH_MAX];
};

/* path plus suffix ("" or ".tmp") into out. */
static bool with_suffix(char *out, size_t size, const char *path, const char *suffix)
{
	int len = snprintf(out, size, "%s%s", path, suffix);

	return len > 0 && (size_t)len < size;
}

const char *lw_battery_adopt(const char *old_dir, const char *dir, const char *game_path)
{
	/* A save is the file and its .tmp (save_file.h: the .tmp alone can be
	 * the only whole copy), so both move together, or neither. */
	static const char *const suffix[2] = { "", ".tmp" };
	struct adopt_move moves[LW_BATTERY_KINDS * 2];
	unsigned n = 0, k, s;
	bool skipped = false, undone = true;

	for (k = 0; k < LW_BATTERY_KINDS; k++) {
		char from[LW_SAVE_PATH_MAX], to[LW_SAVE_PATH_MAX];
		char f[2][LW_SAVE_PATH_MAX], t[2][LW_SAVE_PATH_MAX];
		bool here = false, there = false;

		if (!lw_battery_path(from, sizeof from, old_dir, game_path, kind_ext[k]) ||
		    !lw_battery_path(to, sizeof to, dir, game_path, kind_ext[k]))
			continue;
		for (s = 0; s < 2; s++) {
			if (!with_suffix(f[s], sizeof f[s], from, suffix[s]) ||
			    !with_suffix(t[s], sizeof t[s], to, suffix[s]))
				goto next_kind;
			here |= exists(f[s]);
			there |= exists(t[s]);
		}
		if (!here)
			continue;
		if (there) {
			LW_LOGW(MOD, "%s is not moved: %s has the game's %s already (it is used)", from,
			        dir, kind_name[k]);
			skipped = true;
			continue;
		}
		for (s = 0; s < 2; s++) {
			if (!exists(f[s]))
				continue;
			if (rename(f[s], t[s]) != 0) {
				LW_LOGW(MOD, "could not move %s to %s (%s)", f[s], t[s], strerror(errno));
				goto failed;
			}
			/* Arrays of one size (checked below at compile time): a
			 * plain copy (snprintf made GCC warn of a truncation that
			 * cannot happen). */
			{
				typedef char same_size[sizeof moves[0].from == sizeof f[0] &&
				                       sizeof moves[0].to == sizeof t[0] ? 1 : -1];
				(void)sizeof(same_size);
			}
			memcpy(moves[n].from, f[s], sizeof f[s]);
			memcpy(moves[n].to, t[s], sizeof t[s]);
			n++;
			LW_LOGI(MOD, "moved %s to %s (#109: a folder per console and core)", f[s], t[s]);
		}
next_kind:;
	}
	return dir;

failed:
	while (n > 0) {
		n--;
		if (rename(moves[n].to, moves[n].from) != 0) {
			LW_LOGE(MOD, "could not move %s back to %s (%s)", moves[n].to, moves[n].from,
			        strerror(errno));
			undone = false;
		}
	}
	/* The old folder only if it holds all the game's saves again: else
	 * some are in dir already (skipped, or not moved back). */
	if (skipped || !undone) {
		LW_LOGW(MOD, "the game's saves are read from %s; what is left in %s stays there", dir,
		        old_dir);
		return dir;
	}
	LW_LOGW(MOD, "the game's saves stay in %s this time", old_dir);
	return old_dir;
}

void lw_battery_init(struct lw_battery *b, const struct lw_battery_io *io)
{
	memset(b, 0, sizeof *b);
	if (io && io->write) {
		b->io = *io;
	} else {
		b->io.user = b;
		b->io.write = own_write;
		b->io.failures = own_failures;
		b->own_io = true;
	}
	b->failures_seen = b->io.failures ? b->io.failures(b->io.user) : 0;
}

bool lw_battery_add(struct lw_battery *b, enum lw_battery_kind kind, const char *path,
                    void *mem, size_t size, uint32_t now_ms)
{
	struct lw_battery_part *p = &b->part[kind];
	char kept[LW_SAVE_PATH_MAX];
	bool mem_on_card = false;

	if (!mem || !size)
		return true;
	if (b->own_io)
		b->io.user = b; /* b may have been copied since init */
	if (strlen(path) > LW_SAVE_PATH_LEN_MAX) {
		LW_LOGE(MOD, "path too long (more than %u characters): %s",
		        (unsigned)LW_SAVE_PATH_LEN_MAX, path);
		lw_osd_push(LW_OSD_PROBLEM, HEADING, "Path too long: not saving", NULL);
		return true;
	}
	p->seen = malloc(size);
	if (!p->seen) {
		LW_LOGE(MOD, "out of memory for the %s (%lu bytes)", kind_name[kind],
		        (unsigned long)size);
		return false;
	}
	p->mem = mem;
	p->size = size;
	strcpy(p->path, path);
	switch (lw_save_file_load(path, mem, size, kept, sizeof kept)) {
	case LW_SAVE_LOADED:
		p->on = true;
		mem_on_card = true;
		break;
	case LW_SAVE_NONE:
		LW_LOGI(MOD, "no %s yet: %s (%lu bytes) written in a few seconds", kind_name[kind],
		        path, (unsigned long)size);
		p->on = true;
		break;
	case LW_SAVE_KEPT_ASIDE:
		lw_osd_push(LW_OSD_PROBLEM, HEADING, "Wrong size: old file kept aside", NULL);
		p->on = true;
		break;
	case LW_SAVE_KEEP_FULL:
		LW_LOGE(MOD, "the %s will not be saved this time: %s is left as it is",
		        kind_name[kind], path);
		lw_osd_push(LW_OSD_PROBLEM, HEADING, "Too many kept files: not saved", NULL);
		p->on = false;
		break;
	case LW_SAVE_FAILED:
		LW_LOGE(MOD, "the %s will not be saved this time: %s is left as it is",
		        kind_name[kind], path);
		lw_osd_push(LW_OSD_PROBLEM, HEADING, "Unreadable: progress not saved", NULL);
		p->on = false;
		break;
	}
	memcpy(p->seen, mem, size);
	/* No file on the card (or it went aside): written once the quiet time
	 * passes, changed or not. The clock above all: Gambatte sets it from
	 * the time the game starts, and only a game that sets its clock
	 * changes it; without the file, it would start again each time. */
	p->dirty = !mem_on_card;
	p->changed_ms = p->dirty_ms = now_ms;
	b->next_check_ms = now_ms + LW_BATTERY_CHECK_MS;
	return true;
}

bool lw_battery_open(struct lw_battery *b, const struct lw_battery_io *io, const char *save_dir,
                     const char *game_path, void *save_ram, size_t save_ram_size, void *rtc,
                     size_t clock_size, uint32_t now_ms)
{
	void *mem[LW_BATTERY_KINDS] = { save_ram, rtc };
	size_t size[LW_BATTERY_KINDS] = { save_ram_size, clock_size };
	unsigned k;

	lw_battery_init(b, io);
	if (!save_dir) {
		if (save_ram_size || clock_size)
			LW_LOGI(MOD, "no save directory: the game's battery save is not kept");
		return true;
	}
	if (!save_ram_size && !clock_size) {
		LW_LOGI(MOD, "the game has no battery save");
		return true;
	}
	for (k = 0; k < LW_BATTERY_KINDS; k++) {
		char path[LW_SAVE_PATH_MAX];

		if (!mem[k] || !size[k])
			continue;
		if (!lw_battery_path(path, sizeof path, save_dir, game_path, kind_ext[k])) {
			LW_LOGE(MOD, "no file name for the %s of %s in %s", kind_name[k], game_path,
			        save_dir);
			lw_osd_push(LW_OSD_PROBLEM, HEADING, "Path too long: not saving", NULL);
			continue;
		}
		if (!lw_battery_add(b, (enum lw_battery_kind)k, path, mem[k], size[k], now_ms))
			return false;
	}
	return true;
}

bool lw_battery_active(const struct lw_battery *b)
{
	unsigned k;

	for (k = 0; k < LW_BATTERY_KINDS; k++)
		if (b->part[k].on)
			return true;
	return false;
}

unsigned lw_battery_failures(struct lw_battery *b)
{
	return b->io.failures ? b->io.failures(b->io.user) : 0;
}

/* A write failed since the last look: everything is written again, after
 * LW_BATTERY_RETRY_MS, and the player told (not too often). */
static void check_failures(struct lw_battery *b, uint32_t now_ms)
{
	unsigned failures = lw_battery_failures(b), k;

	if (failures == b->failures_seen)
		return;
	LW_LOGW(MOD, "%u write%s of the battery save failed: writing everything again in %u s",
	        failures - b->failures_seen, failures - b->failures_seen == 1 ? "" : "s",
	        LW_BATTERY_RETRY_MS / 1000);
	b->failures_seen = failures;
	for (k = 0; k < LW_BATTERY_KINDS; k++) {
		struct lw_battery_part *p = &b->part[k];

		if (p->on && !p->dirty) {
			p->dirty = true;
			p->dirty_ms = now_ms;
		}
	}
	b->retry_wait = true;
	b->retry_ms = now_ms + LW_BATTERY_RETRY_MS;
	if (!b->warned || !before(now_ms, b->warned_ms + LW_BATTERY_WARN_MS)) {
		lw_osd_push(LW_OSD_PROBLEM, HEADING, "Could not write the save", NULL);
		b->warned = true;
		b->warned_ms = now_ms;
	}
}

/* Compares the memory with the last copy, keeping the new one. */
static void look(struct lw_battery_part *p, uint32_t now_ms)
{
	if (memcmp(p->mem, p->seen, p->size) == 0)
		return;
	memcpy(p->seen, p->mem, p->size);
	if (!p->dirty)
		p->dirty_ms = now_ms;
	p->dirty = true;
	p->changed_ms = now_ms;
}

static void hand_over(struct lw_battery *b, unsigned k)
{
	struct lw_battery_part *p = &b->part[k];

	if (!b->io.write(b->io.user, k, p->path, p->seen, p->size))
		return; /* the slot is busy: at the next check */
	p->dirty = false;
	b->writes++;
}

void lw_battery_tick(struct lw_battery *b, uint32_t now_ms)
{
	unsigned k;

	if (before(now_ms, b->next_check_ms) || !lw_battery_active(b))
		return;
	b->next_check_ms = now_ms + LW_BATTERY_CHECK_MS;
	check_failures(b, now_ms);
	if (b->retry_wait && before(now_ms, b->retry_ms))
		return;
	b->retry_wait = false;
	for (k = 0; k < LW_BATTERY_KINDS; k++) {
		struct lw_battery_part *p = &b->part[k];

		if (!p->on)
			continue;
		look(p, now_ms);
		if (p->dirty && (now_ms - p->changed_ms >= LW_BATTERY_QUIET_MS ||
		                 now_ms - p->dirty_ms >= LW_BATTERY_MAX_WAIT_MS))
			hand_over(b, k);
	}
}

bool lw_battery_flush(struct lw_battery *b, uint32_t now_ms)
{
	bool done = true;
	unsigned k;

	check_failures(b, now_ms);
	for (k = 0; k < LW_BATTERY_KINDS; k++) {
		struct lw_battery_part *p = &b->part[k];

		if (!p->on)
			continue;
		look(p, now_ms);
		if (p->dirty)
			hand_over(b, k);
		done = done && !p->dirty;
	}
	return done;
}

void lw_battery_close(struct lw_battery *b)
{
	unsigned k;

	if (lw_battery_active(b))
		LW_LOGI(MOD, "battery save: %lu write%s handed over, %u failed", b->writes,
		        b->writes == 1 ? "" : "s", lw_battery_failures(b));
	for (k = 0; k < LW_BATTERY_KINDS; k++)
		free(b->part[k].seen);
	memset(b, 0, sizeof *b);
}
