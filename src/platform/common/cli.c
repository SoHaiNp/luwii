#include "platform/common/cli.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/extensions.h"
#include "core/log.h"
#include "core/zip.h"

#define MOD "cli"
#define MAX_ROM_SIZE (64ul * 1024 * 1024)

bool lw_cli_add_option(struct lw_cli_options *opts, const char *arg)
{
	size_t n = opts->count;
	char *eq;

	if (n == LW_CLI_MAX_OPTIONS || strlen(arg) >= sizeof opts->text[0]) {
		LW_LOGE(MOD, "bad --option (at most %d, each under %u characters): %s",
		        LW_CLI_MAX_OPTIONS, (unsigned)sizeof opts->text[0], arg);
		return false;
	}
	strcpy(opts->text[n], arg);
	eq = strchr(opts->text[n], '=');
	if (!eq || eq == opts->text[n]) {
		LW_LOGE(MOD, "bad --option (KEY=VALUE): %s", arg);
		return false;
	}
	*eq = '\0';
	opts->settings[n].key = opts->text[n];
	opts->settings[n].value = eq + 1;
	opts->count = n + 1;
	return true;
}

bool lw_cli_parse_count(const char *s, unsigned long max, unsigned long *out)
{
	char *end;

	if (*s < '0' || *s > '9')
		return false;
	errno = 0;
	*out = strtoul(s, &end, 10);
	return errno == 0 && !*end && *out <= max;
}

bool lw_cli_set_log_levels(const char *cli_spec, bool core_debug)
{
	const char *spec = cli_spec ? cli_spec : getenv("LUWII_LOG");

	if (!lw_log_set_levels(spec)) {
		LW_LOGE(MOD, "bad %s (e.g. debug, or warn,http=debug): %s",
		        cli_spec ? "--log-level" : "LUWII_LOG", spec);
		return false;
	}
	if (core_debug && !lw_log_set_module_level("core", 'D')) {
		LW_LOGE(MOD, "--core-debug: too many log level rules");
		return false;
	}
	return true;
}

void *lw_cli_read_file(const char *path, size_t *size)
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

static bool file_read(void *user, size_t offset, void *buf, size_t n)
{
	FILE *f = user;

	return offset <= (size_t)LONG_MAX && fseek(f, (long)offset, SEEK_SET) == 0 &&
	       fread(buf, 1, n, f) == n;
}

/* The zip at path, opened: game NULL asks lw_zip_has_game (problems at
 * debug level), else lw_zip_find_game. */
/* Opens the zip at path for its game (game) or only its kinds (kinds,
 * logged at debug level: for the game list, #114). */
static enum lw_zip_result open_zip(const char *path, const char *extensions,
                                   struct lw_zip_game *game, struct lw_zip_kinds *kinds)
{
	FILE *f = fopen(path, "rb");
	struct lw_zip_source src;
	long len;
	enum lw_zip_result r;
	char lvl = game ? 'E' : 'D';

	if (!f) {
		lw_log(MOD, lvl, "cannot open %s: %s", path, strerror(errno));
		return LW_ZIP_READ_ERROR;
	}
	if (fseek(f, 0, SEEK_END) != 0 || (len = ftell(f)) < 0) {
		lw_log(MOD, lvl, "cannot get the size of %s", path);
		fclose(f);
		return LW_ZIP_READ_ERROR;
	}
	src.user = f;
	src.size = (size_t)len;
	src.read = file_read;
	r = game ? lw_zip_find_game(&src, extensions, LW_ZIP_GAME_MAX, game)
	         : lw_zip_kinds(&src, kinds);
	fclose(f);
	return r;
}

enum lw_zip_result lw_cli_zip_kinds(const char *path, struct lw_zip_kinds *out)
{
	out->exts[0] = '\0';
	out->unknown = false;
	return open_zip(path, NULL, NULL, out);
}

bool lw_cli_zip_listed(enum lw_zip_result r, const struct lw_zip_kinds *k,
                       const char *extensions, bool *zip_without_game)
{
	/* A zip that cannot be read stays: opening it says why. So does one
	 * with a name too long to read (it might be the game). */
	*zip_without_game = r == LW_ZIP_OK && !k->unknown && !lw_zip_kinds_have(k, extensions);
	return !*zip_without_game;
}

bool lw_cli_is_game_file(const char *dir, const char *name, const char *extensions,
                         bool *zip_without_game)
{
	char path[1024];
	struct lw_zip_kinds k;

	*zip_without_game = false;
	if (!lw_extension_game_file(name, extensions))
		return false;
	if (!lw_zip_is_zip_name(name) ||
	    snprintf(path, sizeof path, "%s/%s", dir, name) >= (int)sizeof path)
		return true;
	return lw_cli_zip_listed(lw_cli_zip_kinds(path, &k), &k, extensions, zip_without_game);
}

bool lw_cli_read_rom(const char *path, const char *extensions, struct lw_cli_rom *out,
                     char *err, size_t err_size)
{
	const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
	struct lw_zip_game game;
	enum lw_zip_result r;
	int len;

	memset(out, 0, sizeof *out);
	if (err_size)
		err[0] = '\0';
	if (!lw_zip_is_zip_name(path)) {
		len = snprintf(out->hash_path, sizeof out->hash_path, "%s", path);
		if (len < 0 || (size_t)len >= sizeof out->hash_path) {
			LW_LOGE(MOD, "the path is too long: %s", path);
			snprintf(err, err_size, "The game's path is too long.");
			return false;
		}
		if (!(out->data = lw_cli_read_file(path, &out->size))) {
			snprintf(err, err_size, "The game could not be read.");
			return false;
		}
		return true;
	}
	r = open_zip(path, extensions, &game, NULL);
	if (r != LW_ZIP_OK) {
		LW_LOGE(MOD, "%s: %s", path, lw_zip_result_text(r));
		snprintf(err, err_size, "%s", lw_zip_result_text(r));
		return false;
	}
	len = snprintf(out->hash_path, sizeof out->hash_path, "%s#%s", base, game.name);
	if (len < 0 || (size_t)len >= sizeof out->hash_path) {
		LW_LOGE(MOD, "the names are too long: %s#%s", base, game.name);
		snprintf(err, err_size, "The game's name is too long.");
		free(game.data);
		return false;
	}
	out->archive_file = out->hash_path + strlen(base) + 1;
	LW_LOGI(MOD, "%s: %s, %lu bytes", path, game.name, (unsigned long)game.size);
	out->data = game.data;
	out->size = game.size;
	return true;
}

bool lw_cli_rom_dir(const char *rom, char *out, size_t size)
{
	const char *slash = strrchr(rom, '/');
	int len;

	if (!slash)
		len = snprintf(out, size, ".");
	else if (slash == rom)
		len = snprintf(out, size, "/");
	else
		len = snprintf(out, size, "%.*s", (int)(slash - rom), rom);
	return len > 0 && (size_t)len < size;
}
