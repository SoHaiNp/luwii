#include "platform/common/cli.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/log.h"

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
