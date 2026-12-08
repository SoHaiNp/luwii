/* Games inside .zip files (#81): the first file in a zip whose extension the
 * core accepts, read into memory. A small reader of our own on zlib's
 * inflate; libzip is not needed for one file out of a small archive.
 *
 *   struct lw_zip_source src = { user, archive_size, read_at };
 *   r = lw_zip_find_game(&src, "gb|gbc|dmg", LW_ZIP_GAME_MAX, &game);
 *   if (r != LW_ZIP_OK) show lw_zip_result_text(r)
 *   ... game.data, game.size ...
 *   free(game.data)
 *
 * What it reads: the end of central directory record, the central
 * directory (in its order: "first" is the order the files were added in),
 * then the chosen file's local header and its data, "stored" (method 0) or
 * "deflate" (method 8), checked against the CRC-32 the zip holds. The
 * archive is read through a callback, a piece at a time: it is never in
 * memory whole, and the compressed data goes through a small buffer, so a
 * game costs its own size and little more.
 *
 * Skipped: folders, and files whose name starts with '.' or that sit in
 * "__MACOSX/" (macOS puts a "._Game.gb" resource file there, which is no
 * game). Refused: encrypted files, Zip64, multi-part archives and other
 * methods. The game's size is checked against the limit before anything
 * is allocated for it.
 *
 * Pure C on zlib: unit tested on Linux (tests/unit/test_zip.c). Errors are
 * logged in detail (module "zip"); lw_zip_result_text gives the plain
 * words for the player.
 */
#ifndef LUWII_CORE_ZIP_H
#define LUWII_CORE_ZIP_H

#include <stdbool.h>
#include <stddef.h>

/* The largest Game Boy cartridge is 8 MiB (MBC5): a bigger file in a zip is
 * no Game Boy game, and is refused before memory is allocated for it. */
#define LW_ZIP_GAME_MAX (8ul * 1024 * 1024)
#define LW_ZIP_NAME_MAX 255 /* bytes of a file's name in the zip, folders included */
/* A Game Boy game's zip has a few files; a central directory bigger than
 * this is not one. */
#define LW_ZIP_DIR_MAX (1ul * 1024 * 1024)

enum lw_zip_result {
	LW_ZIP_OK,
	LW_ZIP_DAMAGED,     /* not a zip, cut short, a bad header, or the data does not match its CRC */
	LW_ZIP_NO_GAME,     /* no file with an extension the core accepts */
	LW_ZIP_TOO_LARGE,   /* the game is larger than the limit */
	LW_ZIP_UNSUPPORTED, /* encrypted, Zip64, multi-part, or a method other than stored and deflate */
	LW_ZIP_NO_MEMORY,
	LW_ZIP_READ_ERROR   /* the source could not be read */
};

/* The archive. read copies n bytes at offset into buf; false if it cannot
 * (offset + n never exceeds size: the reader checks first). */
struct lw_zip_source {
	void *user;
	size_t size;
	bool (*read)(void *user, size_t offset, void *buf, size_t n);
};

struct lw_zip_game {
	void *data; /* malloc'd; the caller frees it */
	size_t size;
	char name[LW_ZIP_NAME_MAX + 1]; /* the file's name in the zip, folders included */
};

/* True for a name ending in ".zip", case ignored. */
bool lw_zip_is_zip_name(const char *path);

/* Finds the first file whose extension is in extensions (as libretro's
 * valid_extensions: "gb|gbc|dmg", case ignored) and reads it, at most
 * max_size bytes. On LW_ZIP_OK, out holds the game; otherwise out->data is
 * NULL and the reason has been logged. */
enum lw_zip_result lw_zip_find_game(const struct lw_zip_source *src, const char *extensions,
                                    size_t max_size, struct lw_zip_game *out);

/* What a zip holds, by kind (#114): the extensions of its files (those
 * lw_zip_find_game could pick for some core: not folders, hidden files or
 * __MACOSX/), so that one answer serves every core. */
#define LW_ZIP_KINDS_MAX 47
struct lw_zip_kinds {
	char exts[LW_ZIP_KINDS_MAX + 1]; /* lower case, '|' between: "nes", "gb|txt", "" */
	bool unknown; /* a name too long to read, or more kinds than fit: may be a game */
};

/* Reads only the end record and the central directory, nothing
 * decompressed. LW_ZIP_OK with out filled, or why the directory could not
 * be read. Logs at debug level only: a list of hundreds of zips stays
 * quiet. */
enum lw_zip_result lw_zip_kinds(const struct lw_zip_source *src, struct lw_zip_kinds *out);

/* Whether k holds a file with one of extensions (case ignored). */
bool lw_zip_kinds_have(const struct lw_zip_kinds *k, const char *extensions);

/* Whether the zip holds a file with one of extensions, as
 * lw_zip_find_game would pick: reads only the end record and the central
 * directory, nothing decompressed (for the game list, #114). LW_ZIP_OK,
 * LW_ZIP_NO_GAME, or why the directory could not be read (also
 * LW_ZIP_UNSUPPORTED when no game was found but a name too long to read
 * might be one). Logs at debug level only (lw_zip_kinds). */
enum lw_zip_result lw_zip_has_game(const struct lw_zip_source *src, const char *extensions);

/* The same on an archive in memory. */
enum lw_zip_result lw_zip_find_game_in_memory(const void *zip, size_t zip_size,
                                              const char *extensions, size_t max_size,
                                              struct lw_zip_game *out);

/* What went wrong, in plain words, for the player's screen. */
const char *lw_zip_result_text(enum lw_zip_result r);

#endif
