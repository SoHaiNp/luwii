/* fileno and fsync with -std=c99: glibc and newlib. */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "core/save_file.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/log.h"

#define MOD "save"

static bool exists(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0;
}

static bool tmp_name(char *out, const char *path)
{
	int len = snprintf(out, LW_SAVE_PATH_MAX, "%s.tmp", path);

	return len > 0 && len < LW_SAVE_PATH_MAX;
}

/* path.kept, path.kept2...: the first free name. */
static bool keep_aside(const char *path, char *kept, size_t kept_size)
{
	char name[LW_SAVE_PATH_MAX];
	unsigned n;

	for (n = 1; n <= LW_SAVE_KEEP_MAX; n++) {
		int len = n == 1 ? snprintf(name, sizeof name, "%s.kept", path)
		                 : snprintf(name, sizeof name, "%s.kept%u", path, n);

		if (len <= 0 || len >= (int)sizeof name)
			return false;
		if (exists(name))
			continue;
		if (rename(path, name) != 0) {
			LW_LOGE(MOD, "cannot rename %s to %s: %s", path, name, strerror(errno));
			return false;
		}
		if (kept_size)
			snprintf(kept, kept_size, "%s", name);
		return true;
	}
	LW_LOGE(MOD, "%s: %d files already kept aside, none free", path, LW_SAVE_KEEP_MAX);
	return false;
}

/* The whole file in a malloc'd buffer of exactly *size bytes (at most max
 * + 1: enough to see that it is too long). NULL with errno set on error. */
static unsigned char *read_whole(FILE *f, size_t max, size_t *size)
{
	unsigned char *buf = malloc(max + 1);
	size_t n;

	if (!buf) {
		errno = ENOMEM;
		return NULL;
	}
	n = fread(buf, 1, max + 1, f);
	if (ferror(f)) {
		int err = errno ? errno : EIO;

		free(buf);
		errno = err;
		return NULL;
	}
	*size = n;
	return buf;
}

enum lw_save_load lw_save_file_load(const char *path, void *mem, size_t size, char *kept,
                                    size_t kept_size)
{
	char tmp[LW_SAVE_PATH_MAX];
	unsigned char *buf;
	size_t got = 0;
	FILE *f;

	if (kept_size)
		kept[0] = '\0';
	if (!tmp_name(tmp, path)) {
		LW_LOGE(MOD, "path too long: %s", path);
		return LW_SAVE_FAILED;
	}
	if (exists(tmp)) {
		if (exists(path)) {
			/* Stopped while writing it: it may be cut short. */
			if (remove(tmp) != 0)
				LW_LOGW(MOD, "cannot delete the unfinished %s: %s", tmp, strerror(errno));
			else
				LW_LOGW(MOD, "%s: an unfinished write was dropped, the save before it kept",
				        path);
		} else if (rename(tmp, path) != 0) {
			LW_LOGE(MOD, "cannot rename %s to %s: %s", tmp, path, strerror(errno));
			return LW_SAVE_FAILED;
		} else {
			LW_LOGW(MOD, "%s: recovered from %s (the last write stopped just before the end)",
			        path, tmp);
		}
	}
	f = fopen(path, "rb");
	if (!f) {
		if (errno == ENOENT)
			return LW_SAVE_NONE;
		LW_LOGE(MOD, "cannot open %s: %s", path, strerror(errno));
		return LW_SAVE_FAILED;
	}
	buf = read_whole(f, size, &got);
	fclose(f);
	if (!buf) {
		LW_LOGE(MOD, "cannot read %s: %s", path, strerror(errno));
		return LW_SAVE_FAILED;
	}
	if (got != size) {
		free(buf);
		if (!keep_aside(path, kept, kept_size))
			return LW_SAVE_FAILED;
		LW_LOGW(MOD, "%s has %s%lu bytes, the game %lu: kept aside as %s, the game starts "
		             "without it",
		        path, got > size ? "more than " : "", (unsigned long)(got > size ? size : got),
		        (unsigned long)size, kept_size ? kept : "(another name)");
		return LW_SAVE_KEPT_ASIDE;
	}
	memcpy(mem, buf, size);
	free(buf);
	LW_LOGI(MOD, "loaded %s (%lu bytes)", path, (unsigned long)size);
	return LW_SAVE_LOADED;
}

bool lw_save_file_write(const char *path, const void *data, size_t size)
{
	char tmp[LW_SAVE_PATH_MAX];
	FILE *f;
	bool ok;

	if (!tmp_name(tmp, path)) {
		LW_LOGE(MOD, "path too long: %s", path);
		return false;
	}
	f = fopen(tmp, "wb");
	if (!f) {
		LW_LOGE(MOD, "cannot create %s: %s", tmp, strerror(errno));
		return false;
	}
	ok = fwrite(data, 1, size, f) == size && fflush(f) == 0 && fsync(fileno(f)) == 0;
	if (!ok)
		LW_LOGE(MOD, "cannot write %s: %s", tmp, strerror(errno ? errno : EIO));
	if (fclose(f) != 0 && ok) {
		LW_LOGE(MOD, "cannot close %s: %s", tmp, strerror(errno));
		ok = false;
	}
	if (!ok) {
		remove(tmp);
		return false;
	}
	if (rename(tmp, path) == 0)
		return true;
	if (errno != EEXIST) {
		/* path.tmp stays whole: the next load takes it if path is gone. */
		LW_LOGE(MOD, "cannot rename %s to %s: %s", tmp, path, strerror(errno));
		return false;
	}
	/* libfat (the Wii) does not replace an existing file. */
	if (remove(path) != 0) {
		LW_LOGE(MOD, "cannot replace %s: %s", path, strerror(errno));
		remove(tmp);
		return false;
	}
	if (rename(tmp, path) != 0) {
		/* path.tmp stays whole: the next load takes it. */
		LW_LOGE(MOD, "cannot rename %s to %s: %s", tmp, path, strerror(errno));
		return false;
	}
	return true;
}
