/* Command-line helpers shared by the PC programs (headless runner, SDL2).
 * Not part of src/core: the Wii backend starts from the Homebrew Channel. */
#ifndef LUWII_PLATFORM_COMMON_CLI_H
#define LUWII_PLATFORM_COMMON_CLI_H

#include <stdbool.h>
#include <stddef.h>

#include "core/frontend.h"
#include "core/zip.h"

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

/* Log levels from --log-level (cli_spec; NULL if not given), else from the
 * LUWII_LOG environment variable, else INFO (see lw_log_set_levels).
 * core_debug (--core-debug) adds core=debug (one rule more: refused if
 * the text already has LW_LOG_MODULE_RULES). false, with a message on
 * stderr, if the levels are malformed. */
bool lw_cli_set_log_levels(const char *cli_spec, bool core_debug);

#define LW_CLI_LOG_HELP \
	"  --log-level SPEC    log detail: error, warn, info (default) or debug,\n" \
	"                      and MODULE=LEVEL rules, e.g. warn,http=debug\n" \
	"                      (also read from the LUWII_LOG environment variable)\n" \
	"  --core-debug        show the core's debug log lines (same as core=debug)\n"

/* Reads a whole ROM into a malloc'd buffer (at most 64 MB). Logs and
 * returns NULL on error. */
void *lw_cli_read_file(const char *path, size_t *size);

/* A game read by lw_cli_read_rom. */
struct lw_cli_rom {
	void *data; /* malloc'd: the caller frees it */
	size_t size;
	/* The name achievements identify the game by (lw_cheevos_load_game,
	 * which hashes data): the path of a loose ROM; for a zip, its file
	 * name, '#', and the game's name inside ("Game.zip#Game.gb", as
	 * RetroArch writes it). rcheevos picks the console by the extension:
	 * with ".zip" it takes the game for an arcade one and hashes its
	 * name, so the game's own extension must come last. */
	char hash_path[512];
	/* For a zip, the game's name inside it (in hash_path, after the '#':
	 * valid while this struct is); NULL for a loose ROM. */
	const char *archive_file;
};

/* Reads a game: a loose ROM whole (lw_cli_read_file), or, for a name
 * ending in ".zip", the first file inside whose extension is in
 * extensions (the core's: "gb|gbc|dmg"), at most LW_ZIP_GAME_MAX bytes
 * (core/zip.h). Battery saves stay named after path (Game.zip:
 * Game.srm), as for a loose Game.gb. false: the reason is logged, and
 * err holds it in plain words for the player's screen. */
bool lw_cli_read_rom(const char *path, const char *extensions, struct lw_cli_rom *out,
                     char *err, size_t err_size);

/* What the zip at path holds, by kind (core/zip.h's lw_zip_kinds: only
 * its directory read, logged at debug level). */
enum lw_zip_result lw_cli_zip_kinds(const char *path, struct lw_zip_kinds *out);

/* Whether a zip read so (r, k) goes in the list of a core taking
 * extensions: one that holds such a file, one that cannot be read (opening
 * it says why) or that may hold anything. zip_without_game: set when it is
 * left out (#114: the other console's zips). */
bool lw_cli_zip_listed(enum lw_zip_result r, const struct lw_zip_kinds *k,
                       const char *extensions, bool *zip_without_game);

/* Whether dir/name is a game for the core: a name with one of extensions
 * (core/extensions.h: not hidden), or a .zip that lw_cli_zip_listed keeps
 * (its directory read each time: the Wii's list keeps the answers in
 * core/zip_index.h). */
bool lw_cli_is_game_file(const char *dir, const char *name, const char *extensions,
                         bool *zip_without_game);

/* The folder of the ROM file ("." for a bare file name): the PC programs'
 * default save directory. false if it does not fit in size. */
bool lw_cli_rom_dir(const char *rom, char *out, size_t size);

#endif
