#include "platform/wii/log_rotate.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define PATH_LEN 512

/* dir/stem.log for n 0, dir/stem.n.log otherwise. */
static bool log_name(char *out, const char *dir, const char *stem, unsigned n)
{
	int len = n ? snprintf(out, PATH_LEN, "%s/%s.%u.log", dir, stem, n)
	            : snprintf(out, PATH_LEN, "%s/%s.log", dir, stem);

	return len > 0 && len < PATH_LEN;
}

static bool exists(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0;
}

bool lw_log_rotate(const char *dir, const char *stem, unsigned keep, char *err, size_t err_size)
{
	char from[PATH_LEN], to[PATH_LEN];
	unsigned n;

	if (err_size)
		err[0] = '\0';
	if (keep < 2)
		return true;
	/* The oldest first, so that every rename goes to a free name. */
	if (!log_name(to, dir, stem, keep - 1))
		goto too_long;
	if (exists(to) && remove(to) != 0) {
		snprintf(err, err_size, "cannot delete %s: %s", to, strerror(errno));
		return false;
	}
	for (n = keep - 1; n >= 1; n--) {
		if (!log_name(from, dir, stem, n - 1) || !log_name(to, dir, stem, n))
			goto too_long;
		if (!exists(from))
			continue;
		if (exists(to)) { /* moved up the step before: only another writer */
			snprintf(err, err_size, "%s is in the way", to);
			return false;
		}
		if (rename(from, to) != 0) {
			snprintf(err, err_size, "cannot rename %s to %s: %s", from, to, strerror(errno));
			return false;
		}
	}
	return true;
too_long:
	snprintf(err, err_size, "path too long in %s", dir);
	return false;
}
