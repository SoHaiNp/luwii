/* Command-line helpers shared by the PC programs (headless runner, SDL2).
 * Not part of src/core: the Wii backend starts from the Homebrew Channel. */
#ifndef LUWII_PLATFORM_COMMON_CLI_H
#define LUWII_PLATFORM_COMMON_CLI_H

#include <stdbool.h>
#include <stddef.h>

#include "core/frontend.h"

#define LW_CLI_MAX_OPTIONS 32

/* Core options given as repeated "--option KEY=VALUE". */
struct lw_cli_options {
	struct lw_option_setting settings[LW_CLI_MAX_OPTIONS];
	char text[LW_CLI_MAX_OPTIONS][256];
	size_t count;
};

/* Adds "KEY=VALUE"; false (and a message on stderr) if malformed or full. */
bool lw_cli_add_option(struct lw_cli_options *opts, const char *arg);

/* A plain decimal number from 0 to max: digits only, no sign or spaces. */
bool lw_cli_parse_count(const char *s, unsigned long max, unsigned long *out);

/* Reads a whole ROM into a malloc'd buffer (at most 64 MB). Logs and
 * returns NULL on error. */
void *lw_cli_read_file(const char *path, size_t *size);

#endif
